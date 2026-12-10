import os
OUT = os.path.abspath(os.environ.get('OUT', 'out')); os.makedirs(OUT, exist_ok=True)
import os, sys, json, random
os.environ['SIM_CACHE'] = OUT + '/cache.pkl'
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'sim2')); import pipe, soundfile as sf
meta = json.load(open(OUT + '/meta.json')); names = sorted({m['name'] for m in meta})
out = []
for i, m in enumerate(meta):
    x, _ = sf.read(m['f'], dtype='float32')
    mname = 'small.en' if m['lang'] == 'en' else 'small'
    rnd = random.Random(hash(m['name']) % 1000); others = rnd.sample([n for n in names if n != m['name']], 4)
    gl = sorted(others + [m['name']])
    prompt = ('(Glossary: ' if m['lang'] == 'en' else '(') + ', '.join(gl) + ')'
    r = dict(m)
    for key, p in [('raw', ''), ('gl', prompt)]:
        d = pipe.decode(mname, x, m['lang'], p, (0.0,))
        r[key] = d['text']
    out.append(r)
    if i % 20 == 0: print(i, r['raw'], '|', r['gl'], flush=True); pipe.save_cache()
pipe.save_cache(); json.dump(out, open(OUT + '/dec.json', 'w'), ensure_ascii=False, indent=0)
