# long single-language dictation: 5 sentences, ordinary pauses
import numpy as np,random
exec(open(__file__.replace('data_long','data_mixed')).read().split("write('mix'")[0])
def longrec(l):
    xs=[floor(4000)];t=[]
    for _ in range(6):
        ref,f=next(it[l]); xs+=[load(f),floor(int(rng.uniform(.4,1.2)*SR))]; t.append(ref)
    x=np.concatenate(xs); return x+floor(len(x)),' '.join(t),l
write('long',[longrec(l) for l in ['de','en','de','en','de','en']])
