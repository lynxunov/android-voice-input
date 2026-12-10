import os
OUT = os.path.abspath(os.environ.get('OUT', 'out')); os.makedirs(OUT, exist_ok=True)
import os, sys, json
os.environ['SIM_CACHE'] = OUT + '/cache.pkl'
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'sim2')); import pipe, soundfile as sf
meta = json.load(open(OUT + '/meta.json')); out = []
for m in meta:
    x, _ = sf.read(m['f'], dtype='float32')
    d = pipe.decode('small.en' if m['lang'] == 'en' else 'small', x, m['lang'], '', (0.0,)); out.append(dict(m, raw=d['text']))
pipe.save_cache(); json.dump(out, open(OUT + '/dec.json', 'w'), ensure_ascii=False, indent=0)
