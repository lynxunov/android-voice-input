"""Dump per-chunk Whisper output + pause gaps for the thinking-pause clips (input for the Kotlin ChunkJoiner harness)."""
import sys, json, numpy as np, soundfile as sf
sys.path.insert(0,'tools')
import sim
model=sys.argv[1]; clips=sys.argv[2].split(','); out=sys.argv[3]
m=sim.whisper(model); meta=json.load(open('clips/meta.json'))
def strip_period(t):
    t=t.strip()
    while t and t[-1] in '.!?…': t=t[:-1]
    return t
rows=[]
for cl in clips:
    x=sf.read(f'clips/{cl}_clean.wav')[0].astype(np.float32)
    flags=sim.vad_frames(x,0); ch=sim.segment(x,350,vad_override=flags)
    prev_end=None
    for mode in ('ctx_plain','ctx_noperiod','noctx'):
        ctx=''; prev_end=None; idx=0
        for s,e in ch:
            c=x[s:e]
            if not sim.chunk_has_speech(c): continue
            f0=s//sim.FR; f1=min(len(flags),e//sim.FR)
            sp=[i for i in range(f0,f1) if flags[i]]
            if not sp: continue
            first=sp[0]*sim.FR; last=(sp[-1]+1)*sim.FR
            gap=0 if prev_end is None else int((first-prev_end)*1000/sim.SR)
            prev_end=last
            prompt=(ctx[-200:] if ctx and mode!='noctx' else None)
            t,l=sim.transcribe_chunk(m,c,prompt=prompt)
            if t:
                rows.append((cl,mode,idx,gap,l,t)); idx+=1
                full=(ctx+' '+t).strip()
                ctx=strip_period(full) if mode=='ctx_noperiod' else full
        print(cl,mode,idx,'chunks',flush=True)
with open(out,'w') as f:
    for r in rows: f.write('\t'.join(str(v).replace('\t',' ').replace('\n',' ') for v in r)+'\n')
