"""Kotlin VoiceLevel (v.jar, voicelevel_main.kt) == the Python model of vl3.py ('kt:2'), per 100 ms read."""
import numpy as np, glob, os, subprocess, tempfile, soundfile as sf
from vlfeat import features
from vl3_model import floor_voice, weights_kt, load, at_level, room
def reads(fv, L):
    # the app's binning: a 30 ms frame counts for the 100 ms read in which it is completed
    m = L // 1600; t = (np.arange(len(fv)) * 480 + 480 + 1599) // 1600 - 1; keep = t < m
    s = np.bincount(t[keep], fv[keep], minlength=m)[:m]; c = np.bincount(t[keep], minlength=m)[:m]
    return 1 - 0.1 ** (24 * np.sqrt(s / np.maximum(c, 1)))
JAR = os.environ.get('VL_JAR', 'v.jar'); T = tempfile.mkdtemp()
files = sorted(glob.glob('audio/r*.clean.wav'))[:2] + sorted(glob.glob('audio_ev/nv.*.wav'))[:6] + sorted(glob.glob('audio/r*.m5.wav'))[:2]
worst = 0
for f in files:
    y = load(f)[:16000*20]; x = np.concatenate([room(32000, 1), at_level(y, -26) + room(len(y), 2)]) if 'audio_ev' in f else y
    F = features(x, f'check|{f}'); F['low2'] = np.where(F['P'] < 1e-11, 0, F['low2']); py = reads(floor_voice(F['P']) * weights_kt(F), len(x))
    x.astype('<f4').tofile(f'{T}/x.f32'); open(f'{T}/x.flags', 'wb').write(bytes(int(v) for v in F['fl']))
    subprocess.run(['java', '-cp', JAR, 'VKt', f'{T}/x.f32', f'{T}/x.flags', f'{T}/x.out'], check=True, capture_output=True)
    kt = np.loadtxt(f'{T}/x.out')[:, 1]; n = min(len(kt), len(py)); d = np.abs(kt[:n] - py[:n])
    worst = max(worst, d.max()); print(f'{os.path.basename(f)[:34]:34s} reads {n}  max |kotlin-python| {d.max():.4f}  mean {d.mean():.5f}')
print('OK' if worst < 0.05 else 'MISMATCH', f'(worst {worst:.4f})')
