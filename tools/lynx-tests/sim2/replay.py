# cache-only replay of a policy; logs LoopGuard and dup-drop events with chunk duration
import sys, json, pipe, soundfile as sf, re
from exp import POL
EV = []; CUR = {}
_dec = pipe.decode; _lid = pipe.detect_lang
class Miss(Exception): pass
def dec(mname, audio, lang, prompt, temps, **kw):
    key = (mname, pipe.hashlib.md5(audio.tobytes()).hexdigest(), lang, prompt, tuple(temps), kw.get('comp_th', 2.4), kw.get('lp_th', -1.0), kw.get('nsp_th', 0.6))
    if key not in pipe._cache: raise Miss()
    CUR['dur'] = len(audio) / pipe.SR; CUR['lp'] = pipe._cache[key]['lp']
    return pipe._cache[key]
def lid(audio, allowed):
    key = ('lid', pipe.hashlib.md5(audio.tobytes()).hexdigest(), tuple(allowed))
    if key not in pipe._cache: raise Miss()
    return pipe._cache[key]
_lg = pipe.loop_guard
def lg(t):
    o = _lg(t)
    if o != t: EV.append(dict(kind='lg', item=CUR['item'], dur=round(CUR['dur'], 1), lp=round(CUR['lp'], 2), nin=len(t.split()), nout=len(o.split()), inp=t, out=o))
    return o
pipe.decode = dec; pipe.detect_lang = lid; pipe.loop_guard = lg
pol = POL[sys.argv[1]]; meta = json.load(open('audio/meta.json'))
for it in sys.argv[2].split(','):
    name, kind = it.rsplit('.', 1); CUR['item'] = it
    x, _ = sf.read(f'audio/{name}.{kind}.wav', dtype='float32')
    try: pipe.run(x, pol)
    except Miss: print('MISS', it)
json.dump(EV, open(sys.argv[3], 'w'), indent=1, ensure_ascii=False)
print(len(EV), 'events')
