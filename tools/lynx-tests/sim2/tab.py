import json, sys
f = sys.argv[1]; P = sys.argv[2].split(',')
r = json.load(open(f)); items = sorted({k.split('|')[0] for k in r})
print('%-16s' % 'item', ''.join('%8s' % p[:8] for p in P))
for it in items:
    print('%-16s' % it[:16], ''.join('%8.3f' % r[f'{it}|{p}']['wer']['wer'] if f'{it}|{p}' in r else '%8s' % '-' for p in P))
def m(p):
    v = [r[f'{it}|{p}']['wer']['wer'] for it in items if f'{it}|{p}' in r]; return sum(v) / len(v) if v else float('nan')
print('%-16s' % 'MEAN', ''.join('%8.3f' % m(p) for p in P))
print('%-16s' % 'n', ''.join('%8d' % len([1 for it in items if f'{it}|{p}' in r]) for p in P))
print('%-16s' % 'dec passes', ''.join('%8d' % sum(r[f'{it}|{p}']['stats']['dec_passes'] for it in items if f'{it}|{p}' in r) for p in P))
print('%-16s' % 'dec tokens', ''.join('%8d' % sum(r[f'{it}|{p}']['stats']['dec_tokens'] for it in items if f'{it}|{p}' in r) for p in P))
print('%-16s' % 'enc seconds', ''.join('%8d' % sum(r[f'{it}|{p}']['stats']['enc_s'] for it in items if f'{it}|{p}' in r) for p in P))
