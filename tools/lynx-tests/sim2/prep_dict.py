"""Dictation over music: TTS dictation (close to the mic) + a song played in the room (room version) at a given SNR."""
import numpy as np, soundfile as sf, json
SR = 16000
import os
CLIPS = os.environ.get('CLIPS', 'clips')   # output of ../sim/gen_clean.py
cm = json.load(open(f'{CLIPS}/meta.json'))
meta = json.load(open('audio/meta.json'))
def clip(k): x, _ = sf.read(f'{CLIPS}/{k}_clean.wav', dtype='float32'); return x
def act_rms(x):
    f = 800; n = len(x) // f; e = np.sqrt(np.mean(x[:n * f].reshape(n, f) ** 2, axis=1) + 1e-12)
    return float(np.sqrt(np.mean(e[e > e.max() * 10 ** (-25 / 20)] ** 2)))
sets = {'dEN': ['en1', 'en2', 'en3'], 'dDE': ['de1', 'de2'], 'dMIX': ['en1', 'de1', 'mix1']}
for sname, keys in sets.items():
    parts = []; ref = []
    for k in keys:
        parts += [np.zeros(int(1.2 * SR), np.float32), clip(k)]; ref.append(cm[k]['ref'])
    parts.append(np.zeros(int(1.0 * SR), np.float32))
    sp = np.concatenate(parts); sp = sp / act_rms(sp) * 10 ** (-20 / 20)
    sf.write(f'audio/{sname}.clean.wav', sp, SR)
    meta[sname] = {'lang': 'mixed', 'ref': ' '.join(ref)}
    for song, off in [('HILA_-_Give_Me_the_Same', 30), ('Rxbyn_-_Bad_Side', 20), ('Keine_Lust_-_Jonny_M', 20)]:
        m, _ = sf.read(f'audio/{song}.room.wav', dtype='float32')
        m = m[off * SR: off * SR + len(sp)]
        for snr in (5, 0):
            y = sp + m / act_rms(m) * act_rms(sp) * 10 ** (-snr / 20)
            y = y / max(1.0, np.abs(y).max())
            nm = f'{sname}_{song.split("_")[0]}{snr}'
            sf.write(f'audio/{nm}.mus.wav', y.astype(np.float32), SR)
            meta[nm] = {'lang': 'mixed', 'ref': ' '.join(ref)}
json.dump(meta, open('audio/meta.json', 'w'), indent=1, ensure_ascii=False)
print(sorted(k for k in meta if k.startswith('d')))
