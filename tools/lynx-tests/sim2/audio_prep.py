"""Prepare 16 kHz mono test audio: JamendoLyrics songs (0-120 s) raw and 'room' (speaker -> room -> phone mic)."""
import numpy as np, scipy.signal as sg, soundfile as sf, subprocess, csv, json, os, sys, zlib
SR = 16000
JAM = os.environ.get('JAM', 'jamendolyrics')  # JamendoLyrics MultiLang (HF dataset jamendolyrics/jamendolyrics): mp3/, lines/, JamendoLyrics.csv
def load_mp3(p, secs=120):
    raw = subprocess.run(['ffmpeg', '-v', 'quiet', '-i', p, '-t', str(secs), '-ac', '1', '-ar', str(SR), '-f', 'f32le', '-'], capture_output=True, check=True).stdout
    return np.frombuffer(raw, np.float32).copy()
def room(x, seed):
    rng = np.random.default_rng(seed)
    rt60 = 0.35; n = int(rt60 * SR)
    t = np.arange(n) / SR
    rir = rng.standard_normal(n) * np.exp(-6.9 * t / rt60) * 0.25
    rir[0] = 1.0
    rir[int(0.004 * SR)] += 0.5                      # early reflection
    y = sg.fftconvolve(x, rir)[:len(x)]
    y = sg.sosfilt(sg.butter(2, [150 / (SR / 2), 7000 / (SR / 2)], 'band', output='sos'), y)   # phone speaker + mic band
    y = y / (np.sqrt(np.mean(y ** 2)) + 1e-9) * 10 ** (-24 / 20)
    pink = sg.lfilter([1], [1, -0.98], rng.standard_normal(len(y)))
    y = y + pink / np.std(pink) * 10 ** (-58 / 20)
    return np.clip(y, -1, 1).astype(np.float32)
def lines(name, secs=120):
    out = []
    for r in csv.DictReader(open(f'{JAM}/lines/{name}.csv', encoding='utf-8')):
        s, e = float(r['start_time']), float(r['end_time'])
        if e <= secs: out.append((s, e, r['lyrics_line']))
    return out
if __name__ == '__main__':
    os.makedirs('audio', exist_ok=True)
    meta = {}
    langs = {r['Filepath'][:-4]: {'English': 'en', 'German': 'de', 'French': 'fr', 'Spanish': 'es'}.get(r['Language'], 'en') for r in csv.DictReader(open(f'{JAM}/JamendoLyrics.csv'))}
    for f in sorted(os.listdir(f'{JAM}/mp3')):
        name = f[:-4]
        x = load_mp3(f'{JAM}/mp3/{f}')
        sf.write(f'audio/{name}.raw.wav', x, SR)
        sf.write(f'audio/{name}.room.wav', room(x, zlib.crc32(name.encode())), SR)
        L = lines(name)
        meta[name] = {'lang': langs.get(name, 'en'), 'ref': ' '.join(l[2] for l in L), 'lines': L, 'first_vocal': L[0][0] if L else None}
        print(name, meta[name]['lang'], len(L), 'lines, first vocal at', meta[name]['first_vocal'])
    json.dump(meta, open('audio/meta.json', 'w'), indent=1, ensure_ascii=False)
