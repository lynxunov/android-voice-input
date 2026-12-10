import numpy as np, soundfile as sf, glob, os, pipe
def flags(x):
    v = pipe.AndroidVad(3, 150, 300); pcm = pipe.to16(x); n = len(x) // 480
    return np.array([v.is_speech(pcm[i*480:(i+1)*480]) for i in range(n)])
def vl(x, fl, q=50, nsw=0.1, rng=20, mul=1.0):
    n = len(fl); P = np.mean(x[:n*480].reshape(n, 480)**2, axis=1); db = 10*np.log10(P+1e-12); out = np.zeros(n)
    for i in range(n):
        w = db[max(0, i-132):i+1]; p10, p50, p90 = np.percentile(w, [10, q, 90], method='lower')
        bg = len(w) >= 33 and p90 - p10 < rng; fp = 10**((p50 if bg else p10)/10) * mul
        v = max(0, P[i]-fp); v = 0 if (len(w) < 33 and not fl[i]) else v
        out[i] = v if fl[i] else v*nsw
    # per 1600 read (approx 10/3 frames): aggregate by 100 ms bins
    m = len(x)//1600; t = np.arange(n)*480//1600; s = np.bincount(t, out, minlength=m)[:m]; c = np.bincount(t, minlength=m)[:m]
    return 1-0.1**(24*np.sqrt(s/np.maximum(c, 1)))
def mag(x):
    n = len(x)//1600; return 1-0.1**(24*np.sqrt(np.mean(x[:n*1600].reshape(n,1600)**2, axis=1)))
data = []
for f in sorted(glob.glob('audio/r*.m*.wav')):
    b = os.path.basename(f).split('.')[0]; y, _ = sf.read(f, dtype='float32'); c, _ = sf.read(f'audio/{b}.clean.wav', dtype='float32'); L = min(len(y), len(c))
    data.append((y[:L], c[:L], flags(y[:L])))
songs = [(sf.read(f, dtype='float32')[0][:16000*60],) for f in sorted(glob.glob('audio/*.room.wav'))[:4]]
songs = [(s[0], flags(s[0])) for s in songs]
cleans = [(sf.read(f, dtype='float32')[0],) for f in sorted(glob.glob('audio/r*.clean.wav'))[:3]]
cleans = [(c[0], flags(c[0])) for c in cleans]
for q, nsw, mul in [(50, .1, 1), (70, .1, 1), (80, .1, 1), (70, 0, 1), (50, .1, 2), (90, .1, 1), (70, .1, 2)]:
    cs, nv, wv = [], [], []
    for y, c, fl in data:
        m = vl(y, fl, q, nsw, mul=mul); t = mag(c)[:len(m)]; m = m[:len(t)]
        cs.append(np.corrcoef(m, t)[0, 1]); nv.append(m[t < .05].mean()); wv.append(m[t > .3].mean())
    sg = np.mean([vl(x, fl, q, nsw, mul=mul).mean() for x, fl in songs]); cl = np.mean([vl(x, fl, q, nsw, mul=mul).mean() for x, fl in cleans])
    print(f'q{q} nsw{nsw} mul{mul}: corr {np.mean(cs):.2f} no-voice {np.mean(nv):.2f} voice {np.mean(wv):.2f} songs {sg:.2f} clean {cl:.2f}', flush=True)
