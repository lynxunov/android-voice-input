import json, sys, collections, math
for f in sys.argv[1:]:
    r = json.load(open(f)); items = sorted({k.split('|')[0] for k in r}); pols = []
    for k in r:
        p = k.split('|')[1]
        if p not in pols: pols.append(p)
    print(f'== {f}')
    print('%-44s' % 'item' + ''.join('%8s' % p for p in pols))
    tot = collections.defaultdict(list); passes = collections.defaultdict(int); toks = collections.defaultdict(int)
    for it in items:
        row = '%-44s' % it[:44]
        for p in pols:
            k = f'{it}|{p}'
            if k in r:
                w = r[k]['wer']['wer']; row += '%8.3f' % w; tot[p].append(w); passes[p] += r[k]['stats']['dec_passes']; toks[p] += r[k]['stats']['dec_tokens']
            else: row += '%8s' % '-'
        print(row)
    print('%-44s' % 'MEAN (items with all)' + ''.join('%8.3f' % (sum(tot[p]) / len(tot[p])) if tot[p] else '%8s' % '-' for p in pols))
    print('%-44s' % 'decoder passes' + ''.join('%8d' % passes[p] for p in pols))
    print('%-44s' % 'decoded tokens' + ''.join('%8d' % toks[p] for p in pols))
