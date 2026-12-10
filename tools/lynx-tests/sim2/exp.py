import soundfile as sf, json, sys, time, pipe, numpy as np
INF = float('inf')
FB = (0.0, 0.2, 0.4, 0.6, 0.8, 1.0)
POL = {
 'cur':      dict(gap=350, temps=FB, nsp_th=0.6),
 'cur100':   dict(gap=100, temps=FB, nsp_th=0.6),
 'A':        dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True),
 'B':        dict(gap=350, temps=(0.0,), nsp_th=INF, blank=True),
 'A_m7':     dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, max_s=7, smart_cut=True),
 'B_m10':    dict(gap=350, temps=(0.0,), nsp_th=INF, blank=True, max_s=10, smart_cut=True),
 'B_m7':     dict(gap=350, temps=(0.0,), nsp_th=INF, blank=True, max_s=7, smart_cut=True),
 'B_m5':     dict(gap=350, temps=(0.0,), nsp_th=INF, blank=True, max_s=5, smart_cut=True),
 'B_m7_noctx': dict(gap=350, temps=(0.0,), nsp_th=INF, blank=True, max_s=7, smart_cut=True, ctx=False),
 'B100':     dict(gap=100, temps=(0.0,), nsp_th=INF, blank=True),
 'B200':     dict(gap=200, temps=(0.0,), nsp_th=INF, blank=True),
 'A100':     dict(gap=100, temps=(0.0,), nsp_th=0.6, blank=True),
 'Bc3':      dict(gap=350, temps=(0.0,), nsp_th=INF, blank=True, ctx_gate=lambda d: len(d['text'].split()) >= 3 and d['lp'] > -1.0),
 'Bfb':      dict(gap=350, temps=FB, nsp_th=INF, blank=True),
 'Afb':      dict(gap=350, temps=FB, nsp_th=0.6, blank=True),
 'L':        dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True),
 'L200':     dict(gap=200, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True),
 'L100':     dict(gap=100, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True),
 'Lg':       dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, ctx_gate=lambda d: d['lp'] > -1.0),
 'Lr6':      dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, rel_gate=6),
 'Lr9':      dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, rel_gate=9),
 'Lr12':     dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, rel_gate=12),
 'L200r9':   dict(gap=200, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, rel_gate=9),
 'Lr9nd':    dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, rel_gate=9, rel_nodrop=True),
 'Lra9':     dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, rel_gate=9, rel_nodrop=True, rel_act_s=5.0),
 'Lra6':     dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, rel_gate=6, rel_nodrop=True, rel_act_s=5.0),
 'cur200':   dict(gap=200, temps=FB, nsp_th=0.6),
 'Lh':       dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, dup_drop=True, ctx_rate=0.5),
 'Lra9h':    dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, rel_gate=9, rel_nodrop=True, rel_act_s=5.0, dup_drop=True, ctx_rate=0.5),
 'Lh2':      dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True),
 'Lh2_100':  dict(gap=100, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True),
 'Lh2_200':  dict(gap=200, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True),
 'Lra9h2':   dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, rel_gate=9, rel_nodrop=True, rel_act_s=5.0, dup_drop=True, ctx_rate=0.5, ctx_good=True),
 'Lm9h2':    dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, loop_retry=True, rel_gate=9, rel_nodrop=True, rel_act_s=1e9, gate_at_max=True, dup_drop=True, ctx_rate=0.5, ctx_good=True),
 'F':        dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False),
 'Fa':       dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=5.0),
 'Fm':       dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=1e9, gate_at_max=True),
 'F200':     dict(gap=200, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False),
 'Fa200':    dict(gap=200, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=5.0),
 'Fa275':    dict(gap=275, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=5.0),
 'Fa12':     dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=12, rel_nodrop=True, rel_act_s=5.0),
 'Fa8s':     dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0),
 'Fx':       dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=5.0, rel_range=20),
 'Fx8s':     dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20),
 'Fx200':    dict(gap=200, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=5.0, rel_range=20),
 'Fxs':      dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=5.0, rel_range=20, smart_cut=True),
 'Fs':       dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, smart_cut=True),
 'F3':       dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, lg_long_need=3),
 'Fx3':      dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=5.0, rel_range=20, lg_long_need=3),
 'Fx8s3':    dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3),
 'Fa3':      dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=5.0, lg_long_need=3),
 'X500': dict(gap=500, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3),
 'X700': dict(gap=700, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3),
 'X250': dict(gap=250, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3),
 'A200': dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3, gate_gap_ms=200),
 'A500': dict(gap=500, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3, gate_gap_ms=200),
 'Auto': dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3, auto_gap=(350, 250)),
 'Auto200': dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3, auto_gap=(350, 200)),
 'C1': dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3, cont_gap=(14, 26, 250, 350)),
 'C1b': dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3, range_s=8.0, cont_gap=(14, 26, 250, 350)),
 'C2b': dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3, range_s=8.0, cont_gap=(12, 24, 225, 350)),
 'Auto8': dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3, range_s=8.0, auto_gap=(350, 250)),
 'AutoH': dict(gap=350, temps=(0.0,), nsp_th=0.6, blank=True, interj=True, loop_retry=True, dup_drop=True, ctx_rate=0.5, ctx_good=True, rep_rule=False, rel_gate=9, rel_nodrop=True, rel_act_s=8.0, rel_range=20, lg_long_need=3, auto_gap=(350, 250), hyst_db=3),
 'Lcr':      dict(gap=350, temps=FB, lp_th=-INF, nsp_th=INF, blank=True),
 'B100_m7':  dict(gap=100, temps=(0.0,), nsp_th=INF, blank=True, max_s=7, smart_cut=True),
}
def main():
    if len(sys.argv) < 4: return
    pols = sys.argv[1].split(','); items = sys.argv[2].split(','); out = sys.argv[3]
    meta = json.load(open('audio/meta.json'))
    res = json.load(open(out)) if __import__('os').path.exists(out) else {}
    for it in items:
        name, kind = it.rsplit('.', 1)
        x, _ = sf.read(f'audio/{name}.{kind}.wav', dtype='float32')
        ref = meta[name]['ref']
        allowed = ('en', 'de')
        for pn in pols:
            k = f'{it}|{pn}'
            if k in res: continue
            for s in pipe.STATS: pipe.STATS[s] = 0.0
            t = time.time()
            txt, ch, info = pipe.run(x, POL[pn], allowed=allowed)
            w = pipe.wer_parts(ref, txt)
            res[k] = dict(wer=w, garbage=pipe.garbage_words(txt), words=len(txt.split()), n_chunks=len(ch),
                          chunk_s=[round((e - s) / 16000, 1) for s, e, g in ch], stats=dict(pipe.STATS), text=txt,
                          info=info, secs=round(time.time() - t, 1))
            print(k, 'WER %.3f' % w['wer'], 'sub/del/ins', w['sub'], w['dele'], w['ins'], 'garb', res[k]['garbage'],
                  'chunks', len(ch), 'enc_s %.0f passes %d toks %d' % (pipe.STATS['enc_s'], pipe.STATS['dec_passes'], pipe.STATS['dec_tokens']), flush=True)
            json.dump(res, open(out, 'w'), indent=0, ensure_ascii=False)
            pipe.save_cache()
if __name__ == '__main__':
    main()
