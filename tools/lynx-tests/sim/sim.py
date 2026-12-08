"""Simulation of the app's pipeline (VAD chunking -> per-chunk Whisper) with optional front-end conditioning.
Not the app's engine (faster-whisper), but the same chunking logic, so conditioning/segmentation variants can be compared."""
import numpy as np, scipy.signal as sg, webrtcvad, re, jiwer, json, time, sys
SR=16000; FR=480
FRAME_S=FR/SR

# ---------------- conditioning ----------------
def hpf(x,fc=90):
    sos=sg.butter(2,fc/(SR/2),'high',output='sos'); return sg.sosfilt(sos,x).astype(np.float32)

class Cond:
    """Causal front-end: high-pass, noise-floor tracking, slow AGC on speech level, relative-level gate."""
    def __init__(self,hp=True,agc=True,gate_db=None,agc_target_db=-22,max_gain_db=30,floor_win_s=1.5):
        self.hp=hp; self.agc=agc; self.gate_db=gate_db; self.t=agc_target_db; self.gmax=max_gain_db; self.fw=floor_win_s
    def run(self,x):
        x=hpf(x) if self.hp else x.astype(np.float32)
        n=len(x)//FR; fr=x[:n*FR].reshape(n,FR)
        e=np.sqrt(np.mean(fr**2,axis=1)+1e-12)               # frame rms
        el=20*np.log10(e)
        # noise floor: running min of smoothed energy over a window; speech level: running high percentile
        W=int(self.fw/FRAME_S); S=int(4.0/FRAME_S)
        floor=np.zeros(n); lvl=np.zeros(n)
        for i in range(n):
            a=max(0,i-W+1); floor[i]=np.percentile(el[a:i+1],10)
            b=max(0,i-S+1); seg=el[b:i+1]; lvl[i]=np.percentile(seg,90)
        # gain: bring the speech level to target, only if clearly above floor
        g=np.zeros(n); cur=0.0
        for i in range(n):
            want=0.0
            if self.agc:
                if lvl[i]-floor[i]>8: want=np.clip(self.t-lvl[i],-6,self.gmax)
                else: want=cur            # no speech seen: hold
                a=0.25 if want>cur else 0.02  # attack (gain up) slow vs release fast? gain up is the slow direction
                cur=cur+(want-cur)*(0.08 if want>cur else 0.4)
            g[i]=cur
        # relative-level gate: frames far below the user's level (and not near floor) are background -> attenuate
        att=np.zeros(n)
        if self.gate_db is not None:
            for i in range(n):
                if el[i]<lvl[i]-self.gate_db: att[i]=-15.0
            # smooth attenuation to avoid clicks
            att=sg.lfilter(*sg.butter(1,0.3),att)
        out=x[:n*FR].reshape(n,FR)*(10**((g+att)/20))[:,None]
        y=np.concatenate([out.reshape(-1),x[n*FR:]]).astype(np.float32)
        y=np.tanh(y*1.0) if self.agc else y   # soft limiter
        return y.astype(np.float32),el,floor,lvl

# ---------------- VAD/segmentation (port of PauseSegmenter.kt) ----------------
def vad_frames(x,mode,sp_ms=60,si_ms=90,snr_gate=None,el=None,floor=None):
    v=webrtcvad.Vad(mode); n=len(x)//FR; out=np.zeros(n,bool)
    pcm=(np.clip(x,-1,1)*32767).astype(np.int16)
    raw=np.array([v.is_speech(pcm[i*FR:(i+1)*FR].tobytes(),SR) for i in range(n)])
    if snr_gate is not None:
        raw=raw & (el[:n]>floor[:n]+snr_gate)
    # hysteresis like the lib's speech/silence duration
    sp=max(1,sp_ms//30); si=max(1,si_ms//30); state=False; run_s=run_n=0
    for i in range(n):
        if raw[i]: run_s+=1; run_n=0
        else: run_n+=1; run_s=0
        if not state and run_s>=sp: state=True
        elif state and run_n>=si: state=False
        out[i]=state
    return out

def segment(x,gap_ms=350,mode=0,vad_override=None,min_speech=27):
    n=len(x)//FR
    flags=vad_override if vad_override is not None else vad_frames(x,mode)
    gapf=max(2,int(np.ceil(gap_ms/30)))
    chunks=[]; start=0; speech=0; silent=0; last=0
    TAIL=1600; HEAD=2400; MAX=SR*25
    scanned=0
    for i in range(n):
        scanned=(i+1)*FR
        if flags[i]: speech+=1; silent=0; last=scanned
        else: silent+=1
        if speech>=min_speech and silent>=gapf:
            cut=min(len(x),last+TAIL); chunks.append((start,cut)); 
            start=max(cut,scanned-HEAD); speech=0; silent=0; last=0
        elif scanned-start>=MAX:
            chunks.append((start,scanned)); start=scanned; speech=0; silent=0; last=0
    if speech>0: chunks.append((start,len(x)))
    return chunks

def chunk_has_speech(c,mode=3):
    v=webrtcvad.Vad(mode); pcm=(np.clip(c,-1,1)*32767).astype(np.int16); n=len(c)//FR
    if n==0: return False
    k=sum(v.is_speech(pcm[i*FR:(i+1)*FR].tobytes(),SR) for i in range(n))
    return k>=5 and k*5>=n

# ---------------- whisper ----------------
_models={}
def whisper(name):
    if name not in _models:
        from faster_whisper import WhisperModel
        _models[name]=WhisperModel(f'models/faster-whisper-{name}',device='cpu',compute_type='int8',cpu_threads=2)
    return _models[name]
def transcribe_chunk(m,c,allowed=('en','de'),prompt=None):
    # language detection restricted to allowed set
    lang,prob,allp=m.detect_language(c.astype(np.float32))
    cand=[(p,l) for l,p in allp if l in allowed]; lang=max(cand)[1]
    segs,info=m.transcribe(c.astype(np.float32),language=lang,beam_size=1,temperature=0.0,condition_on_previous_text=False,
        initial_prompt=prompt,vad_filter=False,without_timestamps=True)
    return ' '.join(s.text.strip() for s in segs).strip(),lang

def norm(t):
    t=t.lower(); t=re.sub(r"[^\w\s]",' ',t); return re.sub(r'\s+',' ',t).strip()
def wer(ref,hyp): return jiwer.wer(norm(ref),norm(hyp)) if norm(hyp) else 1.0

def collapse_loops(text):
    """Port of the Kotlin LoopGuard (see TextPolish.kt)."""
    w=text.split()
    if len(w)<6: return text
    key=lambda x: re.sub(r"[^\w]","",x.lower())
    changed=True
    while changed:
        changed=False
        n_max=min(12,len(w)//3)
        for n in range(n_max,0,-1):
            need=4 if n==1 else 3
            i=0
            while i+n*need<=len(w):
                reps=1
                while i+n*(reps+1)<=len(w) and all(key(w[i+k])==key(w[i+reps*n+k]) for k in range(n)): reps+=1
                if reps>=need:
                    w=w[:i+n]+w[i+n*reps:]; changed=True
                else: i+=1
            if changed: break
    return ' '.join(w)

def run_pipeline(x,m,cfg):
    """cfg: dict(cond=Cond|None, gap=350, vad_mode=0, veto=True, snr_gate=None, ctx=True, strip_ctx_period=False)"""
    cond=cfg.get('cond'); 
    if cond is not None: y,el,floor,lvl=cond.run(x)
    else:
        y=x.astype(np.float32); n=len(y)//FR; el=20*np.log10(np.sqrt(np.mean(y[:n*FR].reshape(n,FR)**2,axis=1)+1e-12)); 
        W=int(1.5/FRAME_S); floor=np.array([np.percentile(el[max(0,i-W+1):i+1],10) for i in range(n)]); lvl=None
    flags=vad_frames(y,cfg.get('vad_mode',0),snr_gate=cfg.get('snr_gate'),el=el if cond is not None else el,floor=floor)
    G=cfg.get('vad_rel_gate')
    if G is not None:
        # VAD-side gate only (audio untouched): a frame counts as speech only if it is within G dB of the
        # recent speech level (running 90th percentile of frame energy over 4 s, causal).
        n=len(flags); S=int(4.0/FRAME_S); lv=np.array([np.percentile(el[max(0,i-S+1):i+1],90) for i in range(n)])
        flags=flags & (el[:n]>lv-G)
    ch=segment(y,cfg.get('gap',350),vad_override=flags)
    G2=cfg.get('chunk_rel_veto')
    if G2 is not None and ch:
        # chunk-level dominance: drop chunks whose speech level is far below the loudest chunk (= background talkers)
        lv=[]
        for s0,e0 in ch:
            f0=s0//FR; f1=min(len(flags),e0//FR); idx=[i for i in range(f0,f1) if flags[i]]
            lv.append(np.sqrt(np.mean(np.concatenate([y[i*FR:(i+1)*FR]**2 for i in idx]))+1e-12) if idx else 0.0)
        top=max(lv)
        ch=[c for c,l in zip(ch,lv) if l>0 and 20*np.log10(l/top+1e-12)>-G2] or [max(ch,key=lambda a:a[1]-a[0])]
    outs=[]; ctx=''; kept=0
    for s,e in ch:
        c=y[s:e]
        if cfg.get('veto',True) and not chunk_has_speech(c): continue
        kept+=1
        t,l=transcribe_chunk(m,c,prompt=(ctx[-200:] if (cfg.get('ctx',True) and ctx) else None))
        if cfg.get('loopguard',False): t=collapse_loops(t)
        if t: outs.append(t); ctx=(ctx+' '+t).strip()
    if not outs and ch:   # fallback: longest
        s,e=max(ch,key=lambda a:a[1]-a[0]); t,l=transcribe_chunk(m,y[s:e]); outs=[t]
    return ' '.join(outs),len(ch),kept
