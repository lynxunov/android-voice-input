"""Real speech + steady pink noise at 25 / 15 / 5 dB SNR (audio/rXX.pinkN.wav), refs copied."""
import numpy as np, soundfile as sf, glob, json, os
meta = json.load(open('audio/meta.json')); rng = np.random.default_rng(5)
def pink(n):
    w = rng.standard_normal(n); f = np.fft.rfft(w); k = np.arange(len(f)); k[0] = 1
    return np.fft.irfft(f / np.sqrt(k), n)
for f in sorted(glob.glob('audio/r*.clean.wav')):
    name = os.path.basename(f).split('.')[0]; x, _ = sf.read(f, dtype='float32'); act = np.sqrt(np.mean(x[np.abs(x) > 0.01] ** 2))
    for snr in (25, 15, 5):
        nz = pink(len(x)); nz = nz / np.sqrt(np.mean(nz ** 2)) * act / 10 ** (snr / 20)
        sf.write(f'audio/{name}.pink{snr}.wav', (x + nz).astype('float32'), 16000)
print('ok')
