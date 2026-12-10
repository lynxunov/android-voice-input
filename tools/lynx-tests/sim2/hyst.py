import numpy as np, soundfile as sf, glob
def states(x, lo=20, hi=None):
    n=len(x)//480; db=10*np.log10(np.mean(x[:n*480].reshape(n,480)**2,axis=1)+1e-12); bg=False; out=[]
    for i in range(n):
        w=db[max(0,i-132):i+1]; p10,p90=np.percentile(w,[10,90],method='lower'); r=p90-p10
        if len(w)<33: out.append(False); continue
        if hi is None: bg = r < lo
        else: bg = (r < lo) if not bg else (r < hi)
        out.append(bg)
    return np.array(out)
for pat in ['audio/r*.pink15.wav','audio/r*.pink25.wav','audio/r*.clean.wav','audio/r*.m5.wav']:
    fs=sorted(glob.glob(pat)); a=[];b=[];fa=[];fb=[]
    for f in fs:
        x,_=sf.read(f,dtype='float32'); s0=states(x); s1=states(x,20,23)
        a.append(np.sum(s0[1:]!=s0[:-1])); b.append(np.sum(s1[1:]!=s1[:-1])); fa.append(s0.mean()); fb.append(s1.mean())
    print(pat, 'switches/item no-hyst %.1f hyst %.1f | bg share %.2f -> %.2f'%(np.mean(a),np.mean(b),np.mean(fa),np.mean(fb)))
