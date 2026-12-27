# thinking pauses at real word boundaries (word times from Parakeet Ultra on the untouched clip)
import subprocess,os,re,random,numpy as np
SR=16000; rng=random.Random(11); nr=np.random.default_rng(11); f0=lambda n:(nr.standard_normal(n)*0.0006).astype('f4')
src=[l.rstrip('\n').split('\t') for c in('de','en') for l in open(c+'.tsv').readlines()[:60]]; ref={l.split('\t')[0]:l.rstrip('\n').split('\t')[1] for c in('de','en') for l in open(c+'.ref')}
src=[s for c in('de','en') for s in [x for x in src if x[2]==c and 8<=os.path.getsize(x[1])/64000<=20][:14]]
open('w.tsv','w').writelines('\t'.join(s)+'\n' for s in src)
# word times: java ... E2EMainKt parakeet-ultra MODEL w.tsv w.out seg=0 group=0 words=w.words   (E2E = that java call up to E2EMainKt)
subprocess.run(os.environ['E2E'].split()+['parakeet-ultra',os.environ['ULTRA'],'w.tsv','w.out','seg=0','group=0','words=w.words'],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
clips=[[(int(q.split(':')[0]),) for q in l.rstrip('\n').split('\t')[1].split(' ')] for l in open('w.words')]
assert len(clips)==len(src),(len(clips),len(src))
T=open('pause.tsv','w');G=open('pause.ref','w')
for i,(s,w) in enumerate(zip(src,clips)):
    x=np.fromfile(s[1],'<f4'); x=x/np.abs(x).max()*.5; cuts=[]
    for fr in(.36,.68):
        k=min(range(2,len(w)-2),key=lambda k:abs(k-fr*len(w))); t=w[k][0]*16
        z=range(max(0,t-1600),t+640,80); cuts.append(min(z,key=lambda q:float((x[q:q+320]**2).sum()))+160)
    g=[int(rng.uniform(.5,1.3)*SR) for _ in cuts]
    y=np.concatenate([f0(3000),x[:cuts[0]],f0(g[0]),x[cuts[0]:cuts[1]],f0(g[1]),x[cuts[1]:],f0(3000)]); y=y+f0(len(y))
    p=os.path.abspath(f'f32/pause_{i}.f32'); y.astype('<f4').tofile(p); T.write(f'pause_{i}\t{p}\ten,de\n'); G.write(f'pause_{i}\t{ref[s[0]]}\n')
