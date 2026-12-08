import re,collections,sys
d=collections.defaultdict(list)
for f in sys.argv[1:]:
    for l in open(f):
        m=re.match(r'(\S+)\s+(\S+)\s+(\S+)\s+WER=([\d.]+)',l)
        if m: d[(m[1],m[3])].append(float(m[4]))
sc=[];vs=[]
for (s,v) in d:
    if s not in sc: sc.append(s)
    if v not in vs: vs.append(v)
print('%-15s'%'scenario',*['%9s'%v for v in vs])
for s in sc:
    print('%-15s'%s,*['%9.2f'%(sum(d[(s,v)])/len(d[(s,v)])) if d[(s,v)] else '%9s'%'-' for v in vs])
print('%-15s'%'MEAN',*['%9.2f'%(sum(sum(d[(s,v)])/len(d[(s,v)]) for s in sc if d[(s,v)])/len([s for s in sc if d[(s,v)]])) for v in vs])
