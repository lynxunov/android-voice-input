"""Dictation sets from real read speech (LibriSpeech dev-clean sample, MLS German) with natural pauses, clean and with
a song played in the room at +5 / 0 dB. Writes audio/r{EN,DE,MIX}{k}.{clean,m5,m0}.wav and refs into audio/meta.json."""
import numpy as np, soundfile as sf, io, json, os, zlib, pyarrow.parquet as pq, scipy.signal as sg
SR = 16000
# ls_dummy.parquet: hf-internal-testing/librispeech_asr_dummy (clean split); mls_de_1h.parquet: facebook/multilingual_librispeech,
# German, 1-hour limited-supervision subset. Both as parquet with an 'audio' {bytes} column.
SP = os.environ.get('SPEECH', 'speech')
rng = np.random.default_rng(11)
def load(path, text_col):
    t = pq.read_table(path).to_pylist(); out = []
    for r in t:
        x, sr = sf.read(io.BytesIO(r['audio']['bytes']), dtype='float32')
        if x.ndim > 1: x = x.mean(axis=1)
        if sr != SR: x = sg.resample_poly(x, SR, sr).astype(np.float32)
        out.append((x, r[text_col]))
    return out
en = [u for u in load(f'{SP}/ls_dummy.parquet', 'text') if 3 * SR < len(u[0]) < 16 * SR]
de = [u for u in load(f'{SP}/mls_de_1h.parquet', 'transcript') if 3 * SR < len(u[0]) < 16 * SR]
print(len(en), 'en utts', len(de), 'de utts')
def act_rms(x):
    f = 800; n = len(x) // f; e = np.sqrt(np.mean(x[:n * f].reshape(n, f) ** 2, axis=1) + 1e-12)
    return float(np.sqrt(np.mean(e[e > e.max() * 10 ** (-25 / 20)] ** 2)))
meta = json.load(open('audio/meta.json'))
songs = ['HILA_-_Give_Me_the_Same', 'Rxbyn_-_Bad_Side', 'Keine_Lust_-_Jonny_M', 'Tom_Orlando_-_The_One__feat._Tina_G_', 'Veränderung_-_doromusis', 'LUNABLIND_-_Vision__Radio_Edit_']
groups = {}
ei = 0; di = 0
for k in range(3):
    groups[f'rEN{k}'] = [en[ei + j] for j in range(4)]; ei += 4
    groups[f'rDE{k}'] = [de[di + j] for j in range(3)]; di += 3
    groups[f'rMIX{k}'] = [en[ei], de[di], en[ei + 1], de[di + 1]]; ei += 2; di += 2
for gi, (name, utts) in enumerate(groups.items()):
    parts = [np.zeros(int(0.8 * SR), np.float32)]; ref = []
    for x, t in utts:
        x = x / act_rms(x) * 10 ** (-20 / 20)
        parts += [x.astype(np.float32), np.zeros(int(rng.uniform(0.4, 1.4) * SR), np.float32)]; ref.append(t)
    sp = np.concatenate(parts)
    sf.write(f'audio/{name}.clean.wav', sp, SR); meta[name] = {'lang': 'mixed', 'ref': ' '.join(ref)}
    song = songs[gi % len(songs)]
    m, _ = sf.read(f'audio/{song}.room.wav', dtype='float32')
    off = int(rng.uniform(15, 60) * SR); m = m[off: off + len(sp)]
    if len(m) < len(sp): m = np.concatenate([m, m[:len(sp) - len(m)]])
    for snr in (5, 0):
        y = sp + m / act_rms(m) * act_rms(sp) * 10 ** (-snr / 20)
        y = (y / max(1.0, np.abs(y).max())).astype(np.float32)
        sf.write(f'audio/{name}.m{snr}.wav', y, SR)
    print(name, round(len(sp) / SR, 1), 's', song)
json.dump(meta, open('audio/meta.json', 'w'), indent=1, ensure_ascii=False)
