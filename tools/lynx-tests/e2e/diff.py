import sys; sys_argv=sys.argv
from score import *
r=load(sys.argv[1]); 
for f in sys.argv[2:]:
    if f.startswith('--'): continue
    h=load(f); print('=====',f)
    for k in r:
        if k not in h: continue
        a,b=norm(r[k][1]),norm(h[k][4]); o=jiwer.process_words(a or 'x',b)
        d=[(' '.join(a.split()[c.ref_start_idx:c.ref_end_idx]),' '.join(b.split()[c.hyp_start_idx:c.hyp_end_idx])) for c in o.alignments[0] if c.type!='equal']
        if d: print(k,h[k][3],d)
