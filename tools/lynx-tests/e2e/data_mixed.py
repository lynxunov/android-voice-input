# mixed-language dictation, thinking pauses, background noise - all from FLEURS test sentences not used in de/en.tsv
import os,random,numpy as np,soundfile as sf,glob
rng=random.Random(7); nr=np.random.default_rng(7); SR=16000
used={l.split('\t')[0] for c in('de','en') for l in open(c+'.tsv')}
def rows(l,c):
    seen=set();o=[]
    for r in open(f'models/{l}.tsv',encoding='utf8'):
        p=r.rstrip('\n').split('\t')
        if p[0] in seen or f'{c}_{p[0]}' in used: continue
        seen.add(p[0]); n=int(p[5])/SR if len(p)>5 else 9
        if 4<=n<=12: o.append((p[2],f'data/{l}/test/{p[1]}'))
    rng.shuffle(o); return o
def load(f):
    x,_=sf.read(f,dtype='float32'); x=x if x.ndim==1 else x[:,0]
    n=len(x)//480; e=np.sqrt((x[:n*480].reshape(n,480)**2).mean(1)); on=np.where(e>max(e.max()*0.03,1e-4))[0]   # trim silence
    x=x[max(0,(on[0]-4)*480):(on[-1]+5)*480]; return x/np.abs(x).max()*0.5
R={'de':rows('de_de','de'),'en':rows('en_us','en')}; it={k:iter(v) for k,v in R.items()}
def floor(n): return (nr.standard_normal(n)*0.0006).astype('f4')
def write(name,items):
    with open(name+'.tsv','w') as f,open(name+'.ref','w') as g:
        for i,(x,ref,langs) in enumerate(items):
            p=os.path.abspath(f'f32/{name}_{i}.f32'); np.clip(x,-1,1).astype('<f4').tofile(p); f.write(f'{name}_{i}\t{p}\t{langs}\n'); g.write(f'{name}_{i}\t{ref}\n')
    print(name,len(items),round(sum(len(x) for x,_,_ in items)/SR),'s')
def seq(langs,gaps):
    xs=[floor(4000)];t=[]
    for l,g in zip(langs,gaps):
        ref,f=next(it[l]); xs+=[load(f),floor(int(g*SR))]; t.append(ref)
    x=np.concatenate(xs); return x+floor(len(x)),' '.join(t),'en,de'
write('mix',[seq(rng.choice((['de','en','de'],['en','de','en'],['de','de','en'],['en','en','de'])),[rng.uniform(.5,1.2) for _ in range(3)]) for _ in range(20)])
write('mixfast',[seq(rng.choice((['de','en'],['en','de'])),[rng.uniform(.12,.25),.3]) for _ in range(16)])
def think(l):
    ref,f=next(it[l]); x=load(f); n=len(x)//480; e=np.sqrt((x[:n*480].reshape(n,480)**2).mean(1)); s=np.convolve(e,np.ones(3)/3,'same')
    cuts=[]
    for a,b in((.25,.45),(.55,.8)):
        i=int(n*a);j=int(n*b); cuts.append((i+int(np.argmin(s[i:j])))*480+240)
    x=np.concatenate([floor(4000),x[:cuts[0]],floor(int(rng.uniform(.5,1.3)*SR)),x[cuts[0]:cuts[1]],floor(int(rng.uniform(.5,1.3)*SR)),x[cuts[1]:],floor(4000)])
    return x+floor(len(x)),ref,'en,de'
write('think',[think(l) for l in ['de','en']*14])
import subprocess
def rms(x): return np.sqrt((x**2).mean())
pool=[load(f) for _,f in R['de'][-30:]+R['en'][-30:]]
def babble(n):
    y=np.zeros(n)
    for k in range(6):
        z=np.concatenate([pool[rng.randrange(len(pool))] for _ in range(1+n//(4*SR))]); y+=np.resize(z,n)
    return y
songs=[]
for f in sorted(glob.glob(os.environ['SONGS']+'/*'))[:6]:
    b=subprocess.run(['ffmpeg','-v','error','-ss','40','-t','40','-i',f,'-ac','1','-ar','16000','-f','f32le','-'],capture_output=True).stdout; songs.append(np.frombuffer(b,'<f4'))
def noisy(l,kind,snr):
    ref,f=next(it[l]); x=np.concatenate([floor(8000),load(f),floor(8000)]); n=babble(len(x)) if kind=='babble' else np.resize(songs[rng.randrange(len(songs))][rng.randrange(8*SR):],len(x))
    y=x+n*(rms(x)/rms(n)*10**(-snr/20)); return y/max(1,np.abs(y).max()),ref,'en,de'
write('noise',[noisy(l,k,s) for l in('de','en') for k in('babble','music') for s in(10,5) for _ in range(5)])
