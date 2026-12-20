"""ESC-50 (CC BY-NC, Piczak 2015; HF ashraq/esc50) clips -> 16 kHz wav in audio_ev/: everyday non-speech sounds for the
recording-animation test (voice-only reaction). Usage: python3 prep_events.py /path/train-00000-*.parquet"""
import sys, io, os, numpy as np, soundfile as sf, pyarrow.parquet as pq
from scipy.signal import resample_poly
NONVOICE = ['keyboard_typing', 'mouse_click', 'door_wood_knock', 'footsteps', 'clapping', 'can_opening', 'glass_breaking',
            'water_drops', 'clock_tick', 'clock_alarm', 'pouring_water', 'door_wood_creaks', 'car_horn', 'dog',
            'vacuum_cleaner', 'washing_machine', 'engine', 'siren', 'church_bells', 'chirping_birds', 'brushing_teeth',
            'toilet_flush', 'hand_saw', 'rain', 'wind']
HUMAN = ['coughing', 'sneezing', 'laughing', 'breathing', 'snoring', 'crying_baby']
os.makedirs('audio_ev', exist_ok=True)
t = pq.read_table(sys.argv[1]).to_pylist(); per = {}
for r in t:
    c = r['category']
    if c not in NONVOICE + HUMAN or per.get(c, 0) >= 4: continue
    x, sr = sf.read(io.BytesIO(r['audio']['bytes']), dtype='float32')
    if x.ndim > 1: x = x.mean(1)
    x = resample_poly(x, 16000, sr).astype(np.float32)
    if np.sqrt(np.mean(x ** 2)) < 1e-4: continue
    kind = 'nv' if c in NONVOICE else 'hu'
    sf.write(f'audio_ev/{kind}.{c}.{per.get(c, 0)}.wav', x, 16000); per[c] = per.get(c, 0) + 1
print(len(os.listdir('audio_ev')), 'clips')
