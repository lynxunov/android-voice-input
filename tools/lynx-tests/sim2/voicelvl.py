"""Recording animation: old (total loudness) vs VoiceLevel (voice above background) against the true voice level."""
import numpy as np, soundfile as sf, glob, os, subprocess, sys, tempfile
import pipe
# v.jar: voicelevel_main.kt + shared/.../VoiceLevel.kt compiled with kotlinc (-include-runtime)
JAR = os.environ.get('VL_JAR', 'v.jar')
TMP = tempfile.mkdtemp()
def flags(x):
    v = pipe.AndroidVad(3, 150, 300); pcm = pipe.to16(x); n = len(x) // 480
    return bytes(int(v.is_speech(pcm[i * 480:(i + 1) * 480])) for i in range(n))
def run(x):
    x.astype('<f4').tofile(f'{TMP}/x.f32'); open(f'{TMP}/x.flags', 'wb').write(flags(x))
    subprocess.run(['java', '-cp', JAR, 'VKt', f'{TMP}/x.f32', f'{TMP}/x.flags', f'{TMP}/x.out'], check=True)
    return np.loadtxt(f'{TMP}/x.out')
def mag(x):
    n = len(x) // 1600; r = np.sqrt(np.mean(x[:n * 1600].reshape(n, 1600) ** 2, axis=1)); return 1 - 0.1 ** (24 * r)
tot = {}
for f in sorted(glob.glob('audio/r*.m*.wav')) + sorted(glob.glob('audio/d*_*.mus.wav')):
    b = os.path.basename(f)[:-4]; base = b.split('.')[0] if b.startswith('r') else b.split('_')[0]
    cf = f'audio/{base}.clean.wav'
    if not os.path.exists(cf): continue
    y, _ = sf.read(f, dtype='float32'); c, _ = sf.read(cf, dtype='float32'); L = min(len(y), len(c)); y, c = y[:L], c[:L]
    if not b.startswith('r'):   # dictation over music: the clean track may be scaled/offset differently - skip if it does not fit
        g = np.dot(y, c) / np.dot(c, c); res = y - g * c
        if np.mean(res ** 2) > 4 * np.mean((g * c) ** 2): continue
        c = g * c
    o = run(y); t = mag(c)[:len(o)]; old, new = o[:, 0], o[:, 1]; voice = t > 0.3; none = t < 0.05
    k = 'real' if b.startswith('r') else 'dict'
    for name, m in (('old', old), ('new', new)):
        d = tot.setdefault((k, name), [[], [], []])
        d[0].append(np.corrcoef(m, t)[0, 1]); d[1].append(m[none].mean() if none.any() else np.nan); d[2].append(m[voice].mean() if voice.any() else np.nan)
for (k, name), d in sorted(tot.items()):
    print(f'{k} {name}: corr with true voice {np.nanmean(d[0]):.2f}, mean size without voice {np.nanmean(d[1]):.2f}, with voice {np.nanmean(d[2]):.2f}  (n={len(d[0])})')
for f in sorted(glob.glob('audio/*.room.wav'))[:6] + sorted(glob.glob('audio/r*.clean.wav'))[:3]:
    y, _ = sf.read(f, dtype='float32'); o = run(y)
    print(f'{os.path.basename(f)[:30]:30s} mean size old {o[:,0].mean():.2f} new {o[:,1].mean():.2f}')
