import numpy as np, scipy.signal as sg, soundfile as sf
SR=16000
rng=np.random.default_rng(7)
def rms(x): return float(np.sqrt(np.mean(x**2)+1e-12))
def db(x): return 20*np.log10(x+1e-12)
def scale_to_db(x,target_db): return x*(10**(target_db/20)/rms(x))
def active_rms(x,thr_db=-45):
    # rms over frames above a threshold relative to peak frame (approximates 'speech level')
    f=800; n=len(x)//f; fr=x[:n*f].reshape(n,f); e=np.sqrt(np.mean(fr**2,axis=1)+1e-12)
    keep=e>(e.max()*10**(-25/20)); return float(np.sqrt(np.mean(e[keep]**2)))
def brown(n):
    w=rng.standard_normal(n); b=np.cumsum(w); b-=sg.lfilter(*sg.butter(1,20/(SR/2),'high'),b); return b/np.std(b)
def street(n):
    t=np.arange(n)/SR
    x=brown(n)*1.0
    x=sg.lfilter(*sg.butter(2,1200/(SR/2)),x)
    hum=sum(np.sin(2*np.pi*f*t+rng.uniform(0,6))*a for f,a in [(45,.6),(90,.5),(135,.3),(180,.2)])
    swell=0.6+0.4*np.sin(2*np.pi*0.13*t+1.0)
    tires=sg.lfilter(*sg.butter(2,[200/(SR/2),2500/(SR/2)],'band'),rng.standard_normal(n))*swell*0.8
    y=x+hum*0.5+tires
    # occasional horn
    for _ in range(max(1,int(n/SR/8))):
        s=rng.integers(0,max(1,n-SR)); d=int(rng.uniform(.3,.7)*SR); tt=np.arange(d)/SR
        h=(np.sin(2*np.pi*430*tt)+.6*np.sin(2*np.pi*860*tt)+.3*np.sin(2*np.pi*1290*tt))*np.hanning(d)*1.5
        y[s:s+d]+=h[:max(0,min(d,n-s))]
    return y/np.std(y)
def construction(n):
    t=np.arange(n)/SR
    base=sg.lfilter(*sg.butter(2,[100/(SR/2),6000/(SR/2)],'band'),rng.standard_normal(n))*0.5
    y=base.copy()
    # hammering / jackhammer impacts
    pos=0
    while pos<n:
        d=int(rng.uniform(.08,.16)*SR); burst=rng.standard_normal(d)*np.exp(-np.arange(d)/(0.03*SR))*6
        burst=sg.lfilter(*sg.butter(2,[300/(SR/2),5000/(SR/2)],'band'),burst)
        y[pos:pos+d]+=burst[:max(0,min(d,n-pos))]
        pos+=int(rng.uniform(.18,.55)*SR)
    drill=sum(np.sin(2*np.pi*120*k*t)*(1/k) for k in range(1,12))*(0.5+0.5*np.sin(2*np.pi*0.4*t))*0.3
    y+=drill
    return y/np.std(y)
def babble(n,clips,k=3,gains=None):
    out=np.zeros(n)
    for i in range(k):
        c=clips[i%len(clips)]; reps=int(np.ceil(n/len(c)))+1
        x=np.tile(np.concatenate([c,np.zeros(int(SR*rng.uniform(.2,.8)))]),reps); off=int(rng.uniform(0,len(c)))
        x=x[off:off+n]; out+=x*(1.0 if gains is None else gains[i])
    return out/np.std(out)
def bgturns(n,clips):
    """One or two other people talking in turns (clips separated by 0.8-3 s of silence), unrelated to the user."""
    out=np.zeros(n); t=int(rng.uniform(0,1.5)*SR); i=int(rng.integers(0,len(clips)))
    while t<n:
        c=clips[i%len(clips)]; seg=c[:max(0,min(len(c),n-t))]; out[t:t+len(seg)]+=seg; t+=len(c)+int(rng.uniform(.8,3.0)*SR); i+=1
    return out/ (np.std(out)+1e-9)
def music(n,lyrics=None):
    t=np.arange(n)/SR; bpm=108; beat=60/bpm
    chords=[[220,277.2,329.6],[196,246.9,293.7],[174.6,220,261.6],[196,246.9,293.7]]
    y=np.zeros(n)
    for b in range(int(n/SR/beat)+2):
        s=int(b*beat*SR); ch=chords[(b//4)%4]
        d=int(beat*SR*1.8); tt=np.arange(d)/SR
        env=np.minimum(1,tt/0.01)*np.exp(-tt*2.5)
        for f in ch:
            note=sum(np.sin(2*np.pi*f*h*tt)/h for h in range(1,7))
            y[s:s+d]+= (note*env)[:max(0,min(d,n-s))]*0.35
        # arpeggio melody
        f=ch[b%3]*2; dd=int(beat*SR*.5); tt2=np.arange(dd)/SR
        y[s:s+dd]+= (np.sin(2*np.pi*f*tt2)*np.exp(-tt2*6))[:max(0,min(dd,n-s))]*0.5
        # kick every beat, snare on 2,4
        dk=int(.12*SR); tk=np.arange(dk)/SR; kick=np.sin(2*np.pi*(120-400*tk)*tk)*np.exp(-tk*30)
        y[s:s+dk]+=kick[:max(0,min(dk,n-s))]*1.5
        if b%2==1:
            ds=int(.15*SR); sn=rng.standard_normal(ds)*np.exp(-np.arange(ds)/(.04*SR)); y[s:s+ds]+=sn[:max(0,min(ds,n-s))]*0.8
    y=y[:n]
    if lyrics is not None: y=y/np.std(y)+0.0
    return y/np.std(y)
def whisperize(x):
    """Whisper-like: keep magnitude spectrogram, random phase (no voicing), mild breathy tilt."""
    f,t,Z=sg.stft(x,SR,nperseg=512,noverlap=384)
    ph=np.exp(1j*rng.uniform(0,2*np.pi,Z.shape)); Z2=np.abs(Z)*ph
    _,y=sg.istft(Z2,SR,nperseg=512,noverlap=384)
    y=y[:len(x)]
    # whispers carry less low-frequency energy
    y=sg.lfilter(*sg.butter(2,250/(SR/2),'high'),y)
    return y.astype(np.float32)
def mix(target,noise,snr_db):
    n=len(target); noise=noise[:n] if len(noise)>=n else np.pad(noise,(0,n-len(noise)))
    ref=active_rms(target)
    nz=noise/rms(noise)*ref*10**(-snr_db/20)
    y=target+nz
    pk=np.max(np.abs(y))
    if pk>0.98: y=y*0.98/pk
    return y.astype(np.float32)
def build(kind,clean,bgs):
    n=len(clean)
    if kind=='clean': return clean
    if kind.startswith('street'): return mix(clean,street(n),float(kind.split('_')[1]))
    if kind.startswith('constr'): return mix(clean,construction(n),float(kind.split('_')[1]))
    if kind.startswith('babble'):   # near-field user vs 3 background voices
        return mix(clean,babble(n,bgs,3),float(kind.split('_')[1]))
    if kind.startswith('bgvoice'):  # user close to the phone, others talking in turns further away
        return mix(clean,bgturns(n,bgs),float(kind.split('_')[1]))
    if kind.startswith('music'):
        return mix(clean,music(n),float(kind.split('_')[1]))
    if kind.startswith('lyrics'):   # music + sung-like vocals (speech)
        m=music(n)+0.9*babble(n,bgs,1); return mix(clean,m,float(kind.split('_')[1]))
    if kind=='whisper_quiet':
        w=whisperize(clean); w=scale_to_db(w,-42); room=scale_to_db(rng.standard_normal(n),-62); return (w+room).astype(np.float32)
    if kind=='whisper_public':
        w=whisperize(clean); w=scale_to_db(w,-36); b=babble(n,bgs,4); st=street(n)
        amb=scale_to_db(b,-46)+scale_to_db(st,-44); return (w+amb).astype(np.float32)
    raise ValueError(kind)
