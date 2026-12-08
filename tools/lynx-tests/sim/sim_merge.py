"""Does re-reading same-language neighbours together (instead of chunk by chunk) fix pause-sentence stops / WER?"""
import sys, json, numpy as np, soundfile as sf
sys.path.insert(0,'tools')
import sim, jiwer
model=sys.argv[1]; clips=sys.argv[2].split(','); out=sys.argv[3]
m=sim.whisper(model); meta=json.load(open('clips/meta.json'))
rows=[]
for cl in clips:
    x=sf.read(f'clips/{cl}_clean.wav')[0].astype(np.float32)
    flags=sim.vad_frames(x,0); ch=sim.segment(x,350,vad_override=flags)
    items=[]; prev_end=None
    for s,e in ch:
        c=x[s:e]
        if not sim.chunk_has_speech(c): continue
        f0=s//sim.FR; f1=min(len(flags),e//sim.FR); sp=[i for i in range(f0,f1) if flags[i]]
        first=sp[0]*sim.FR; last=(sp[-1]+1)*sim.FR
        gap=0 if prev_end is None else int((first-prev_end)*1000/sim.SR); prev_end=last
        items.append((c,gap))
    # per chunk (what the app does)
    texts=[]; langs=[]; ctx=''
    for i,(c,gap) in enumerate(items):
        t,l=sim.transcribe_chunk(m,c,prompt=(ctx[-200:] if ctx else None)); texts.append(t); langs.append(l); ctx=(ctx+' '+t).strip()
        rows.append((cl,'perchunk',i,gap,l,t))
    # merged groups of consecutive same-language chunks (silence capped at 0.6 s), max 25 s
    groups=[]; 
    for i,(c,gap) in enumerate(items):
        if groups and langs[i]==groups[-1]['lang'] and groups[-1]['len']+len(c)+int(min(gap,600)*16)<=25*sim.SR:
            g=groups[-1]; g['audio']=np.concatenate([g['audio'],np.zeros(int(min(gap,600)*16),np.float32),c]); g['len']=len(g['audio'])
        else: groups.append(dict(lang=langs[i],audio=c.copy(),len=len(c),gap=gap))
    ctx=''; 
    for j,g in enumerate(groups):
        t,l=sim.transcribe_chunk(m,g['audio'],prompt=(ctx[-200:] if ctx else None)); ctx=(ctx+' '+t).strip()
        rows.append((cl,'merged',j,g['gap'],l,t))
    print(cl,len(items),'chunks ->',len(groups),'groups',flush=True)
with open(out,'w') as f:
    for r in rows: f.write('\t'.join(str(v).replace('\t',' ') for v in r)+'\n')
