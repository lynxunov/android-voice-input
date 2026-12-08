import sys, json, glob, zlib, numpy as np, soundfile as sf, time
sys.path.insert(0,'tools')
import degrade as d, sim
model=sys.argv[1]; variants=sys.argv[2].split(','); scen=sys.argv[3].split(','); clips=sys.argv[4].split(',')
meta=json.load(open('clips/meta.json')); bgs=[sf.read(f)[0].astype(np.float32) for f in sorted(glob.glob('clips/bg*.wav'))]
m=sim.whisper(model)
V={
 'base':dict(),
 'hpf':dict(cond=sim.Cond(hp=True,agc=False)),
 'hpf_agc':dict(cond=sim.Cond(hp=True,agc=True)),
 'hpf_agc_gate':dict(cond=sim.Cond(hp=True,agc=True,gate_db=18)),
 'hpf_agc_snr':dict(cond=sim.Cond(hp=True,agc=True),snr_gate=6),
 'full':dict(cond=sim.Cond(hp=True,agc=True,gate_db=18),snr_gate=6),
 'gate12':dict(cond=sim.Cond(hp=False,agc=False,gate_db=12)),
 'gate18':dict(cond=sim.Cond(hp=False,agc=False,gate_db=18)),
 'gate24':dict(cond=sim.Cond(hp=False,agc=False,gate_db=24)),
 'agc':dict(cond=sim.Cond(hp=False,agc=True)),
 'agc_gate18':dict(cond=sim.Cond(hp=False,agc=True,gate_db=18)),
 'gvad12':dict(vad_rel_gate=12),
 'gvad18':dict(vad_rel_gate=18),
 'gvad24':dict(vad_rel_gate=24),
 'noctx':dict(ctx=False),
 'crv12':dict(chunk_rel_veto=12),
 'crv18':dict(chunk_rel_veto=18),
 'loopg':dict(loopguard=True),
 'crv12_loopg':dict(chunk_rel_veto=12,loopguard=True),
 'gate18_loopg':dict(cond=sim.Cond(hp=False,agc=False,gate_db=18),loopguard=True),
 'gate24_loopg':dict(cond=sim.Cond(hp=False,agc=False,gate_db=24),loopguard=True),
 'noveto':dict(veto=False),
 'mode2':dict(vad_mode=2),
}
res=[]
for sc in scen:
    for cl in clips:
        clean=sf.read(f'clips/{cl}_clean.wav')[0].astype(np.float32)
        d.rng=np.random.default_rng(zlib.crc32(f'{sc}|{cl}'.encode()))
        x=d.build(sc,clean,bgs)
        for vn in variants:
            t=time.time(); hyp,nch,kept=sim.run_pipeline(x,m,V[vn]); w=sim.wer(meta[cl]['ref'],hyp)
            res.append(dict(model=model,scen=sc,clip=cl,variant=vn,wer=round(w,3),chunks=nch,kept=kept,sec=round(time.time()-t,1),hyp=hyp))
            print(f"{sc:15s} {cl:5s} {vn:14s} WER={w:.2f} chunks={nch}/{kept} {time.time()-t:.0f}s",flush=True)
json.dump(res,open(f'res_{model}_{"-".join(variants)}_{"-".join(scen)}.json','w'),indent=1,ensure_ascii=False)
