"""Per song chunk: words expected from the lyrics line timings vs words transcribed (finds skipped / empty / cut-short chunks).
   python3 under.py res.json <policy> [x = list the chunks]"""
import json, sys, re, ast
from pipe import norm
m = json.load(open('audio/meta.json')); r = json.load(open(sys.argv[1])); P = sys.argv[2]
tot = dict(n=0, exp=0, got=0, skip=0, empty=0, partial=0, lost_skip=0, lost_empty=0, lost_partial=0)
for k, v in r.items():
    it, p = k.split('|')
    if p != P: continue
    name = it.rsplit('.', 1)[0]
    if 'lines' not in m[name]: continue
    lines = m[name]['lines']
    if isinstance(lines, str): lines = ast.literal_eval(lines)
    for c in v['info']:
        exp = sum(len(norm(t).split()) * max(0, min(e, c['e']) - max(s, c['s'])) / max(1e-3, e - s) for s, e, t in lines)
        got = len(norm(c['text']).split())
        tot['n'] += 1; tot['exp'] += exp; tot['got'] += got
        if exp >= 6 and got < 0.4 * exp:
            kind = 'skip' if c['skipped'] else ('empty' if got == 0 else 'partial')
            tot[kind] += 1; tot['lost_' + kind] += exp - got
            if len(sys.argv) > 3: print(it[:20], '%5.1f-%5.1f' % (c['s'], c['e']), kind, 'exp %.0f got %d' % (exp, got), 'lp', c['lp'], 'nsp', c['nsp'], 'T', c['T'])
print(P, {a: round(b) for a, b in tot.items()})
