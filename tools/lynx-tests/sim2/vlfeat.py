"""Per-30 ms-frame features for the recording-animation study (cached in feat/*.npz)."""
import numpy as np, os, hashlib, pipe
from scipy.signal import butter, sosfilt
SOS_LP = butter(4, 900, 'low', fs=16000, output='sos')
SOS_HP = butter(2, 70, 'high', fs=16000, output='sos')

def vad_flags(x):
    v = pipe.AndroidVad(3, 150, 300); pcm = pipe.to16(x); n = len(x) // 480
    return np.array([v.is_speech(pcm[i*480:(i+1)*480]) for i in range(n)], bool)

def nac_frames(sig, n, lo=40, hi=229):
    """max normalised autocorrelation over lags lo..hi (16 kHz: 400..70 Hz) on [prev+cur frame]; returns (value, lag)."""
    val = np.zeros(n); lag = np.zeros(n, int)
    for i in range(1, n):
        w = sig[(i-1)*480:(i+1)*480].astype(np.float64); w = w - w.mean(); N = len(w)
        if np.dot(w, w) < 1e-10: continue
        F = np.fft.rfft(w, 2*N); r = np.fft.irfft(F * np.conj(F))[:N]
        c = np.concatenate([[0], np.cumsum(w*w)])          # energy of w[0:k]
        lags = np.arange(lo, hi+1)
        e1 = c[N - lags]                                    # sum w[0:N-l]^2
        e2 = c[N] - c[lags]                                 # sum w[l:N]^2
        v = r[lags] / np.sqrt(e1 * e2 + 1e-20)
        k = int(np.argmax(v)); val[i] = v[k]; lag[i] = lags[k]
    return val, lag

def lowshare(x, n):
    out = np.zeros(n); f = np.fft.rfftfreq(480, 1/16000); m = (f >= 70) & (f <= 1000)
    win = np.hanning(480)
    for i in range(n):
        S = np.abs(np.fft.rfft(x[i*480:(i+1)*480] * win))**2; t = S.sum()
        out[i] = S[m].sum() / t if t > 0 else 0
    return out

def features2(x, n):
    """The Kotlin implementation (VoiceLevel 1.13.0): time-domain low-band share and NAC at 8 kHz."""
    hp = sosfilt(SOS_HP, x); lp = sosfilt(SOS_LP, hp)
    e_hp = np.sum(hp[:n*480].reshape(n, 480)**2, axis=1); e_lp = np.sum(lp[:n*480].reshape(n, 480)**2, axis=1)
    low2 = np.where(e_hp > 0, e_lp / np.maximum(e_hp, 1e-30), 0)
    d2 = lp[::2]
    v = np.zeros(n)
    for i in range(1, n):
        w = d2[(i-1)*240:(i+1)*240].astype(np.float64); w = w - w.mean(); N = len(w)
        if np.dot(w, w) < 1e-12: continue
        best = 0.0
        for lag in range(20, 115):
            p, q = w[:N-lag], w[lag:]
            dd = np.dot(p, q)
            if dd > 0:
                vv = dd / np.sqrt(np.dot(p, p) * np.dot(q, q) + 1e-30)
                if vv > best: best = vv
        v[i] = best
    return dict(low2=low2, nlp2=v)

def features(x, key):
    os.makedirs('feat', exist_ok=True)
    fn = 'feat/' + hashlib.md5(key.encode()).hexdigest() + '.npz'
    if os.path.exists(fn):
        d = np.load(fn); d = {k: d[k] for k in d.files}
        if 'nlp2' not in d:
            d.update(features2(x, len(x) // 480)); np.savez(fn, **d)
        return d
    n = len(x) // 480
    hp = sosfilt(SOS_HP, x); lp = sosfilt(SOS_LP, hp)
    P = np.mean(x[:n*480].reshape(n, 480)**2, axis=1)
    fl = vad_flags(x)
    nv, nl = nac_frames(hp, n)
    lv, ll = nac_frames(lp, n)
    d = dict(P=P, fl=fl, nac=nv, naclag=nl, nlp=lv, nlplag=ll, low=lowshare(hp, n))
    d.update(features2(x, n))
    np.savez(fn, **d); return d
