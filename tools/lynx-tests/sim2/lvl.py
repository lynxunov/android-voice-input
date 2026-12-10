# Level range per recording (p90 - p10 of 30 ms frame levels over a 4 s window): the level gate's situation check.
# python3 lvl.py   (all audio/*.wav)
import soundfile as sf, numpy as np, sys, glob, os
FR=480
def stats(p):
    x,_=sf.read(p,dtype='float32'); n=len(x)//FR
    e=10*np.log10(np.mean(x[:n*FR].reshape(n,FR)**2,axis=1)+1e-12)
    W=133
    if n<W+10: return None
    win=np.lib.stride_tricks.sliding_window_view(e,W)
    p90=np.percentile(win,90,axis=1); p10=np.percentile(win,10,axis=1); p25=np.percentile(win,25,axis=1)
    r=p90-p10; r25=p90-p25
    return np.percentile(r,[10,50,90]), np.percentile(r25,[10,50,90]), np.mean(r<20), np.mean(r<25)
for p in sorted(glob.glob('audio/*.wav')):
    s=stats(p)
    if s is None: continue
    a,b,f20,f25=s
    print(f'{os.path.basename(p)[:34]:34s} p90-p10 {a[0]:5.1f} {a[1]:5.1f} {a[2]:5.1f} | p90-p25 {b[0]:5.1f} {b[1]:5.1f} {b[2]:5.1f} | <20 {f20:.2f} <25 {f25:.2f}')
