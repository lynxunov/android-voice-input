# short phrases in three languages (EN/DE/FR) with 1-3 s pauses. tri: synthetic voices (piper), trireal: MInDS-14 (real callers)
import glob,json,random,os,io,sys,numpy as np,warnings; warnings.filterwarnings('ignore')
from piper import PiperVoice, SynthesisConfig
from scipy.signal import resample_poly
import pyarrow.parquet as pq, soundfile as sf
rng=random.Random(5); nr=np.random.default_rng(5); SR=16000
V={os.path.basename(f)[:-5]:PiperVoice.load(f) for f in glob.glob('tts/v/*.onnx')}
by={l:[k for k in sorted(V) if k.startswith(l)] for l in('en','de','fr')}
def say(v,t,speed,accent=None):
    vo=V[v]; cfg=SynthesisConfig(length_scale=speed)
    if accent:   # another language's sounds spoken by this voice
        old=vo.config.espeak_voice; vo.config.espeak_voice=accent
    a=np.concatenate([c.audio_float_array for c in vo.synthesize(t,cfg)])
    if accent: vo.config.espeak_voice=old
    sr=vo.config.sample_rate; g=np.gcd(sr,SR); a=resample_poly(a,SR//g,sr//g).astype('f4')
    e=np.abs(a)>0.02*np.abs(a).max(); i=np.where(e)[0]; return a[max(0,i[0]-400):i[-1]+800]/np.abs(a).max()
def room(x,lvl,snr):
    ir=np.zeros(3200); ir[0]=1; t=np.arange(200,3200); ir[200:]=nr.standard_normal(3000)*np.exp(-t/700)*0.03
    y=np.convolve(x,ir)[:len(x)]*lvl; n=np.cumsum(nr.standard_normal(len(y))); n=n-np.convolve(n,np.ones(200)/200,'same'); n=n/n.std()+nr.standard_normal(len(y))*.3
    return (y+n*lvl*.15*10**(-snr/20)).astype('f4')
S={'en':["This is a test.","How are you today?","I will be there soon.","Please call me back.","That sounds good.","See you tomorrow."],
   'de':["Dies ist ein Test.","Wie geht es dir?","Ich komme gleich.","Das klingt gut.","Bis morgen dann.","Ruf mich bitte zurück."],
   'fr':["Je m'appelle Thomas.","Comment ça va ?","Je suis en retard.","À demain, bonne soirée.","C'est très bien.","Où est la gare ?"]}
def out(name,items):
    with open(name+'.tsv','w') as f,open(name+'.ref','w') as g,open(name+'.parts','w') as h:
        for i,(x,ref,parts) in enumerate(items):
            p=os.path.abspath(f'f32/{name}_{i}.f32'); np.clip(x,-1,1).astype('<f4').tofile(p); f.write(f'{name}_{i}\t{p}\ten,de,fr\n'); g.write(f'{name}_{i}\t{ref}\n'); h.write(f'{name}_{i}\t{parts}\n')
    print(name,len(items),round(sum(len(x) for x,_,_ in items)/SR),'s')
def rec(ph,lo=1.,hi=3.):
    xs=[np.zeros(int(SR*rng.uniform(.3,.8)))];parts=[]
    for l,a,t in ph:
        xs+=[a*rng.uniform(.7,1)]; parts.append(l); xs.append(np.zeros(int(SR*rng.uniform(lo,hi))))
    x=np.concatenate(xs); return room(x,rng.choice([.08,.2,.4]),rng.choice([20,30])),' '.join(t for _,_,t in ph),','.join(parts)
it=[]
for k in range(44):
    exact=k<16; order=['en','de','fr'] if exact else rng.sample(['en','de','fr'],3); acc=k%4==3
    names=["Thomas","Lukas","Marie","Anna"]; dv=rng.choice(by['de']); ph=[]
    for l in order:
        t=S[l][0] if exact else rng.choice(S[l]); t=t.replace('Thomas',names[k%4]); sp=rng.uniform(.8,1.15)
        a=say(dv,t,sp,{'en':'en-us','fr':'fr'}.get(l)) if acc and l!='de' else say(dv if l=='de' else rng.choice(by[l]),t,sp)
        ph.append((l,a,t))
    it.append(rec(ph))
out('tri',it)
P={}
for l,c in(('en','en-GB'),('de','de-DE'),('fr','fr-FR')):
    t=pq.read_table(f'tts/m_{c}.parquet').to_pylist(); q=[]
    for r in t:
        a,sr=sf.read(io.BytesIO(r['audio']['bytes']),dtype='float32'); d=len(a)/sr; w=len(r['transcription'].split())
        if d<7 and 3<=w<=12:
            a=resample_poly(a,SR//np.gcd(sr,SR),sr//np.gcd(sr,SR)).astype('f4'); e=np.abs(a)>0.04*np.abs(a).max(); i=np.where(e)[0]; a=a[max(0,i[0]-800):i[-1]+1600]/np.abs(a).max()
            if 1.<len(a)/SR<4.5: q.append((l,a,r['transcription']))
    rng.shuffle(q); P[l]=iter(q*3); print(l,len(q))
it=[]
for k in range(30):
    o=rng.sample(['en','de','fr'],3) if k%3 else rng.choices(['en','de','fr'],k=4)
    it.append(rec([next(P[l]) for l in o],.6,2.))
out('trireal',it)
# aba: two languages, one short phrase between phrases of the other language; one: recordings of a single short phrase
rng=random.Random(9); it=[]
for k in range(30):
    a,b=rng.sample(['en','de','fr'],2); vo={l:rng.choice(by[l]) for l in(a,b)}; seq=[[a,b,a],[a,a,b],[a,b,b],[a,b,a,b]][k%4]; used=set(); ph=[]
    for l in seq:
        t=rng.choice([t for t in S[l] if t not in used]); used.add(t); ph.append((l,say(vo[l],t,rng.uniform(.8,1.15)),t))
    it.append(rec(ph,.7,2.))
out('aba',it)
it=[]
for k in range(48):
    l=['en','de','fr'][k%3]; t=rng.choice(S[l]); it.append(rec([(l,say(rng.choice(by[l]),t,rng.uniform(.8,1.15)),t)],.5,.8))
out('one',it)
# mono: one phrase of a real caller, only its own language enabled
rng=random.Random(11); it=[]
for k in range(60):
    l=['en','de','fr'][k%3]; it.append(rec([next(P[l])],.4,.8))
out('mono',it)
L=open('mono.tsv').read().split('\n'); open('mono.tsv','w').write('\n'.join(x.replace('en,de,fr',['en','de','fr'][i%3]) if x else x for i,x in enumerate(L)))
# 1.17.0: brisk short sentences (median 0.7 s) in a room (reverberation, breaths, noise at SNR dB), pauses of LO..HI seconds
rng=random.Random(21); base=[]
for k in range(40):
    exact=k<20; order=['en','de','fr'] if exact or k%2 else rng.sample(['en','de','fr'],3); ph=[]
    for l in order:
        t=S[l][0] if exact else rng.choice(S[l]); t=t.replace('Thomas',["Thomas","Lukas","Marie","Anna"][k%4]); ph.append((l,say(rng.choice(by[l]),t,rng.uniform(.5,.75)),t))
    base.append(ph)
def breath(n):
    w=nr.standard_normal(n); w=w-np.convolve(w,np.ones(12)/12,'same')*.4; return w/w.std()*np.hanning(n)
def real(ph,lo,hi,snr):
    xs=[np.zeros(int(SR*rng.uniform(.4,.8)))]; parts=[]
    for l,a,t in ph:
        g=np.zeros(int(SR*rng.uniform(lo,hi)))
        if rng.random()<.6: n=min(len(g),int(SR*rng.uniform(.2,.35))); g[-n:]+=breath(n)*.012
        xs+=[a*rng.uniform(.7,1),g]; parts.append(l)
    x=np.concatenate(xs); ir=np.zeros(9600); ir[0]=1; t=np.arange(160,9600); ir[160:]=nr.standard_normal(9440)*np.exp(-t/(.4*SR/6.9))*.035
    y=np.convolve(x,ir)[:len(x)]*rng.choice([.1,.2,.35]); f=np.fft.rfft(nr.standard_normal(len(y))); k=np.arange(len(f))+1; f/=np.sqrt(k/len(f)+.002); n=np.fft.irfft(f,len(y)); n/=n.std()
    e=np.sqrt((y[:len(y)//480*480].reshape(-1,480)**2).mean(1)); return (y+n*np.percentile(e,85)*10**(-snr/20)).astype('f4'),' '.join(t for _,_,t in ph),','.join(parts)
for name,lo,hi,snr in(('f04',.3,.5,22),('f05',.5,.7,22),('f10',.5,1.5,22),('f05n',.5,.7,12)):
    rng=random.Random(5); nr=np.random.default_rng(5); out(name,[real(ph,lo,hi,snr) for ph in base])
