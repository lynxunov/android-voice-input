"""Situation detector study: per-frame 'background sound' decision variants on all corpora (+ steady pink noise)."""
import numpy as np, soundfile as sf, glob, os, sys, json
import pipe
SR, FR = 16000, 480
def pink(n, rng):
    w = rng.standard_normal(n); f = np.fft.rfft(w); k = np.arange(len(f)); k[0] = 1
    return np.fft.irfft(f / np.sqrt(k), n)
def feats(x):
    n = len(x) // FR; pcm = pipe.to16(x); vad = pipe.AndroidVad(0, 60, 90)
    fl = np.array([vad.is_speech(pcm[i * FR:(i + 1) * FR]) for i in range(n)])
    el = 10 * np.log10(np.mean(x[:n * FR].reshape(n, FR) ** 2, axis=1) + 1e-12)
    out = {}
    for W in (133, 266):
        p90 = np.array([np.percentile(el[max(0, i - W + 1):i + 1], 90) for i in range(n)])
        p10 = np.array([np.percentile(el[max(0, i - W + 1):i + 1], 10) for i in range(n)])
        out[f'r{W}'] = p90 - p10
    out['vr'] = np.array([fl[max(0, i - 132):i + 1].mean() for i in range(n)])
    out['n'] = n
    return out
items = []
for f in sorted(glob.glob('audio/*.wav')):
    b = os.path.basename(f)[:-4]
    if b.endswith('.raw'): continue
    lab = 'quiet' if b.endswith('.clean') else 'bg'
    items.append((b, lab, f))
rng = np.random.default_rng(5); extra = []
for f in sorted(glob.glob('audio/r*.clean.wav')):
    x, _ = sf.read(f, dtype='float32'); act = np.sqrt(np.mean(x[np.abs(x) > 0.01] ** 2))
    for snr in (25, 15, 5):
        nz = pink(len(x), rng); nz = nz / np.sqrt(np.mean(nz ** 2)) * act / 10 ** (snr / 20)
        extra.append((os.path.basename(f)[:-10] + f'.pink{snr}', 'quiet' if snr >= 25 else 'bg' if snr <= 5 else '?', (x + nz).astype('float32')))
R = {}
for b, lab, f in items + extra:
    x = f if isinstance(f, np.ndarray) else sf.read(f, dtype='float32')[0]
    F = feats(x); R[b] = (lab, F)
    sel = slice(66, None)   # after 2 s
    d = {'r4<20': (F['r133'][sel] < 20).mean(), 'r8<20': (F['r266'][sel] < 20).mean(), 'r8<18': (F['r266'][sel] < 18).mean(),
         'r4<20|vr>.95': ((F['r133'][sel] < 20) | (F['vr'][sel] > 0.95)).mean(), 'r8<20|vr>.95': ((F['r266'][sel] < 20) | (F['vr'][sel] > 0.95)).mean()}
    print(f'{b[:30]:30s} {lab:5s} ' + ' '.join(f'{k}={v:.2f}' for k, v in d.items()) + f"  med r4 {np.median(F['r133']):.1f} r8 {np.median(F['r266']):.1f} vr {np.median(F['vr']):.2f}", flush=True)
