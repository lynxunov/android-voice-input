"""Recording animation, round 2: richer voice-likeness gates (see vl2.py for the sets). Features cached by vlfeat."""
import numpy as np, soundfile as sf, glob, os, sys
from vlfeat import features
rng = np.random.default_rng(1)

from vl3_model import *
GATES = ['vad', 'final:2', 'kt:2']
res = {}; percat = {}
def add(grp, g, **m):
    d = res.setdefault((grp, g), {}); [d.setdefault(k, []).append(v) for k, v in m.items()]

ev = sorted(glob.glob('audio_ev/*.wav'))
for f in ev:
    kind = os.path.basename(f).split('.')[0]; cat = os.path.basename(f).split('.')[1]
    for lvl in (-26, -16):
        y = load(f); x = np.concatenate([room(32000, 1), at_level(y, lvl) + room(len(y), 2)])
        F = features(x, f'ev|{f}|{lvl}'); base = floor_voice(F['P'])
        for g in GATES:
            d = display_new(reads(base * gate_weights(F, g), len(x))[20:])
            add('A ' + kind, g, size=d.mean(), jumps=(d > .25).mean())
            if kind == 'nv': percat.setdefault((cat, g), []).append(d.mean())

speech = sorted(glob.glob('audio/r*.clean.wav')); nv = [f for f in ev if os.path.basename(f).startswith('nv.')]
for sfile in speech:
    c = at_level(load(sfile)[:16000*30], -26); L = len(c); x = c + room(L, 3)
    e = np.zeros(L, np.float32); r2 = np.random.default_rng(hash(sfile) % 1000)
    for k in range(6):
        clip = at_level(load(nv[r2.integers(len(nv))]), -26)[:32000]; p = int(r2.integers(0, L - len(clip))); e[p:p+len(clip)] += clip
    t = mag(c, L); tt = np.repeat(t, 6)
    for grp, xx in (('B speech+events', x + e), ('C clean speech', x)):
        F = features(xx, f'{grp}|{sfile}'); base = floor_voice(F['P'])
        for g in GATES:
            d = display_new(reads(base * gate_weights(F, g), L)); n6 = min(len(d), len(tt))
            add(grp, g, corr=np.corrcoef(d[:n6], tt[:n6])[0, 1], noVoice=d[:n6][np.repeat(t < .05, 6)[:n6]].mean(), voice=d[:n6][np.repeat(t > .3, 6)[:n6]].mean())
for f in sorted(glob.glob('audio/r*.m*.wav')):
    b = os.path.basename(f).split('.')[0]; y = load(f); c = load(f'audio/{b}.clean.wav'); L = min(len(y), len(c)); y, c = y[:L], c[:L]
    F = features(y, f'mus|{f}'); base = floor_voice(F['P']); t = mag(c, L); tt = np.repeat(t, 6)
    for g in GATES:
        d = display_new(reads(base * gate_weights(F, g), L)); n6 = min(len(d), len(tt))
        add('D speech over music', g, corr=np.corrcoef(d[:n6], tt[:n6])[0, 1], noVoice=d[:n6][np.repeat(t < .05, 6)[:n6]].mean(), voice=d[:n6][np.repeat(t > .3, 6)[:n6]].mean())
for (grp, g), d in sorted(res.items()):
    print(f'{grp:20s} {g:14s} ' + '  '.join(f'{k} {np.nanmean(v):.3f}' for k, v in d.items()), flush=True)
if '-c' in sys.argv:
    for g in ('final:2', 'kt:2'):
        print(g, ' '.join(f'{c}:{np.mean(percat[(c, g)]):.2f}' for c in sorted({c for c, _ in percat})))
