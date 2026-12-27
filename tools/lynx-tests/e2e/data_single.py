# FLEURS test subset -> f32, every k-th distinct sentence. Needs models/{de_de,en_us}.tsv and data/{de_de,en_us}/test/*.wav (huggingface.co/datasets/google/fleurs, data/*/test.tsv + audio/test.tar.gz)
import csv,os,soundfile as sf,numpy as np,sys
N=int(sys.argv[1]) if len(sys.argv)>1 else 120
os.makedirs('f32',exist_ok=True)
for l,c in (('de_de','de'),('en_us','en')):
    seen=set(); rows=[]
    for r in open(f'models/{l}.tsv',encoding='utf8'):
        p=r.rstrip('\n').split('\t')
        if p[0] in seen: continue
        seen.add(p[0]); rows.append(p)
    step=len(rows)/N; pick=[rows[int(i*step)] for i in range(N)]
    with open(f'{c}.tsv','w') as f, open(f'{c}.ref','w') as g:
        for p in pick:
            x,sr=sf.read(f'data/{l}/test/{p[1]}',dtype='float32'); assert sr==16000
            if x.ndim>1:x=x[:,0]
            o=f'f32/{c}_{p[1][:-4]}.f32'; x.astype('<f4').tofile(o)
            f.write(f'{c}_{p[0]}\t{os.path.abspath(o)}\t{c}\n'); g.write(f'{c}_{p[0]}\t{p[2]}\n')
    print(c,len(pick),len(rows))
