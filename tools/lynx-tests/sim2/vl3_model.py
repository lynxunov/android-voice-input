"""Python model of VoiceLevel (shared by vl3.py and vlcheck.py)."""
import numpy as np, soundfile as sf
def load(f):
    x, sr = sf.read(f, dtype='float32'); x = x.mean(1) if x.ndim > 1 else x; return x
room = lambda n, seed: (np.random.default_rng(seed).standard_normal(n) * 10**(-60/20)).astype(np.float32)
def at_level(x, dbfs):
    a = np.abs(x); act = x[a > 0.1*a.max()] if a.max() > 0 else x; r = np.sqrt(np.mean(act**2)) + 1e-9
    return (x * 10**(dbfs/20) / r).astype(np.float32)

def floor_voice(P):
    n = len(P); db = 10*np.log10(P+1e-12); out = np.zeros(n)
    for i in range(n):
        w = db[max(0, i-132):i+1]; p10, p50, p90 = np.percentile(w, [10, 50, 90], method='lower')
        bg = len(w) >= 33 and p90 - p10 < 20; out[i] = max(0.0, P[i] - 10**((p50 if bg else p10)/10))
    return out

def reads(fv, L):
    m = L // 1600; t = np.arange(len(fv))*480//1600; t = t[:len(fv)]; s = np.bincount(t, fv, minlength=m)[:m]; c = np.bincount(t, minlength=m)[:m]
    return 1-0.1**(24*np.sqrt(s/np.maximum(c, 1)))

def display_new(r, ta=0.05, tr=0.18):
    out = np.empty(len(r)*6); cur = 0.0; dt = 1/60; k = 0
    for v in r:
        for f in range(6):
            tau = ta if v > cur else tr; cur += (v - cur) * (1 - np.exp(-dt/tau)); out[k] = cur; k += 1
    return out

def mag(c, L):
    n = L//1600; return 1-0.1**(24*np.sqrt(np.mean(c[:n*1600].reshape(n,1600)**2, axis=1)))

def sm(v, lo, hi): return np.clip((v - lo) / (hi - lo), 0, 1)

def gate_weights(F, g):
    fl = F['fl'].astype(float)
    if g == 'vad': return fl
    if g == 'nac': return fl * sm(F['nac'], .5, .7)
    if g == 'nlp': return fl * sm(F['nlp'], .6, .8)
    if g == 'nlp+low': return fl * sm(F['nlp'], .6, .8) * sm(F['low'], .3, .5)
    if g.startswith('nlp+low+run'):
        k = int(g[-1])
        v = (F['fl'] & (F['nlp'] > .7) & (F['low'] > .4)).astype(int)
        # voiced run of >= k frames (centred: frame counts if it belongs to such a run)
        run = np.zeros(len(v), bool); i = 0
        while i < len(v):
            if v[i]:
                j = i
                while j < len(v) and v[j]: j += 1
                if j - i >= k: run[i:j] = True
                i = j
            else: i += 1
        return fl * run * sm(F['nlp'], .6, .8) * sm(F['low'], .3, .5)
    if g.startswith('cont'):
        _, n, fr = g.split(':'); n = int(n); fr = float(fr)
        v = (F['fl'] & (F['nlp'] > .7) & (F['low'] > .4)).astype(float)
        c = np.convolve(v, np.ones(n), 'full')[:len(v)] / n     # share voiced in the last n frames
        return fl * sm(F['nlp'], .6, .8) * sm(F['low'], .3, .5) * (c < fr)
    if g.startswith('final'):
        _, k = g.split(':')
        v = (F['fl'] & (F['nlp'] > .7) & (F['low'] > .5)).astype(float)
        c = np.convolve(v, np.ones(25), 'full')[:len(v)] / 25
        return float(k) * fl * sm(F['nlp'], .6, .8) * sm(F['low'], .5, .7) * (c < .9)
    if g.startswith('kt'):
        _, k = g.split(':')
        v = (F['fl'] & (F['nlp2'] > .7) & (F['low2'] > .5)).astype(float)
        c = np.convolve(v, np.ones(25), 'full')[:len(v)] / 25
        return float(k) * fl * sm(F['nlp2'], .6, .8) * sm(F['low2'], .5, .7) * (c < .9)
    if g.startswith('gain'):
        _, k = g.split(':'); return float(k) * fl * sm(F['nlp'], .6, .8) * sm(F['low'], .3, .5)
    if g.startswith('lowx'):
        _, a, b = g.split(':'); return fl * sm(F['nlp'], .6, .8) * sm(F['low'], float(a), float(b))
    raise ValueError(g)


def weights_kt(F, k=2.0):
    fl = F['fl'].astype(float)
    v = (F['fl'] & (F['nlp2'] > .7) & (F['low2'] > .5)).astype(float)
    c = np.convolve(v, np.ones(25), 'full')[:len(v)] / 25
    return k * fl * sm(F['nlp2'], .6, .8) * sm(F['low2'], .5, .7) * (c < .9)
