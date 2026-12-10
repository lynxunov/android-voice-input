import os
OUT = os.path.abspath(os.environ.get('OUT', 'out')); os.makedirs(OUT, exist_ok=True)
import json, re, difflib, subprocess, unicodedata, pickle, random
D = [d for d in json.load(open(OUT + '/dec.json')) if not d['name'].startswith('Nguy')]
names = sorted({d['name'] for d in D})
def norm(t): return re.sub(r'\s+', ' ', re.sub(r"[^\w\s]", ' ', t.lower())).strip()
def has(out, name): return norm(name) in norm(out)
def span(ref, out, name):
    # words of out aligned to the name in ref
    r = norm(ref).split(); o = norm(out).split(); nw = norm(name).split()
    st = None
    for k in range(len(r)):
        if r[k:k + len(nw)] == nw: st = k; break
    sm = difflib.SequenceMatcher(a=r, b=o, autojunk=False)
    lo, hi = None, None
    for tag, i1, i2, j1, j2 in sm.get_opcodes():
        if i2 <= st or i1 >= st + len(nw):
            continue
        if tag == 'equal':
            a = max(i1, st); b = min(i2, st + len(nw)); jl = j1 + (a - i1); jh = j1 + (b - i1)
        else: jl, jh = j1, j2
        lo = jl if lo is None else min(lo, jl); hi = jh if hi is None else max(hi, jh)
    if lo is None or hi <= lo: return None
    return ' '.join(norm(out).split()[lo:hi])
# negatives: real decoded texts
cache = pickle.load(open(os.environ.get('SIM_CACHE_NEG', 'decode_cache.pkl'), 'rb'))
neg = [v['text'] for k, v in cache.items() if isinstance(v, dict) and v.get('text', '').strip()]
random.seed(3); random.shuffle(neg); neg = neg[:800]
lines = [(d['gl'], '|'.join(sorted(set(re.findall(r'\(Glossary: (.*)\)', '')) ))) for d in D]
# each clip: terms = the 5-name glossary used in decoding is unknown here; use target + 4 others deterministic
rows = []
for d in D:
    rnd = random.Random(hash(d['name']) % 1000); others = rnd.sample([n for n in names if n != d['name']], 4)
    rows.append((d['gl'], '|'.join(others + [d['name']])))
for t in neg: rows.append((t.replace('\t', ' ').replace('\n', ' '), '|'.join(names)))
open(OUT + '/nin.tsv', 'w').write('\n'.join(a + '\t' + b for a, b in rows) + '\n')
subprocess.run(['java', '-cp', os.environ.get('HARNESS', 'dict.jar'), 'NKt', OUT + '/nin.tsv', OUT + '/nout.tsv'], check=True, capture_output=True)
outs = [l.split('\t') for l in open(OUT + '/nout.tsv').read().split('\n')[:len(rows)]]
# heard-as: alias learned from the same voice, other sentence (raw glossary output span)
by = {(d['name'], d['lang'], d['sent'], d['voice']): d for d in D}
def alias_for(d):
    o = by.get((d['name'], d['lang'], 1 - d['sent'], d['voice']))
    if not o or has(o['gl'], d['name']): return None
    return span(o['ref'], o['gl'], d['name'])
def heard(text, alias, name):
    if not alias: return text
    ws = alias.split()
    pat = r'(?<![\w])' + r'[^\w]{0,3}'.join(re.escape(w) for w in ws) + r'(?![\w])'
    return re.sub(pat, name, text, flags=re.I)
res = {k: 0 for k in ['raw', 'gl', 'gl+fuzzy', 'gl+sounds', 'gl+fuzzy+sounds', 'gl+heard', 'gl+heard+fuzzy+sounds']}
for idx, d in enumerate(D):
    fz, sl, both = outs[idx]
    al = alias_for(d)
    res['raw'] += has(d['raw'], d['name']); res['gl'] += has(d['gl'], d['name'])
    res['gl+fuzzy'] += has(fz, d['name']); res['gl+sounds'] += has(sl, d['name']); res['gl+fuzzy+sounds'] += has(both, d['name'])
    h = heard(d['gl'], al, d['name']); res['gl+heard'] += has(h, d['name'])
    rowsH = None
    res['gl+heard+fuzzy+sounds'] += has(h, d['name']) or has(both, d['name'])
print('clips', len(D), {k: f'{v}/{len(D)} ({v/len(D):.0%})' for k, v in res.items()})
for lang in ['en', 'de']:
    ii = [i for i, d in enumerate(D) if d['lang'] == lang]
    print(lang, len(ii), 'gl', sum(has(D[i]['gl'], D[i]['name']) for i in ii), 'fuzzy', sum(has(outs[i][0], D[i]['name']) for i in ii), 'both', sum(has(outs[i][2], D[i]['name']) for i in ii))
negout = outs[len(D):]
fp_f = sum(1 for (t, _), o in zip(rows[len(D):], negout) if o[0] != t); fp_s = sum(1 for (t, _), o in zip(rows[len(D):], negout) if o[1] != t)
print('negatives', len(negout), 'changed by fuzzy', fp_f, 'by sounds-like', fp_s)
for (t, _), o in zip(rows[len(D):], negout):
    if o[1] != t: print('  FP:', t[:120], '=>', o[1][:120])
print('--- remaining misses (gl+fuzzy+sounds)')
for idx, d in enumerate(D):
    if not has(outs[idx][2], d['name']): print(' ', d['name'], '|', span(d['ref'], outs[idx][2], d['name']))
