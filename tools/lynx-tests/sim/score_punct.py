"""Score sentence-boundary placement: reference vs hypothesis (aligned on words)."""
import sys, json, re, difflib, collections
meta=json.load(open('clips/meta.json'))
def words(t):
    out=[]
    for w in t.split():
        core=re.sub(r"^[^\w]+|[^\w]+$","",w).lower()
        if not core: continue
        out.append((core, bool(re.search(r"[.!?…]+[\"')\]]*$",w))))
    return out
def score(ref,hyp):
    R=words(ref); H=words(hyp)
    sm=difflib.SequenceMatcher(None,[w for w,_ in R],[w for w,_ in H],autojunk=False)
    tp=fp=fn=0; wrong_cap=0
    for a,b,n in sm.get_matching_blocks():
        for k in range(n):
            r=R[a+k][1]; h=H[b+k][1]
            # the final word always ends a sentence; skip it
            if a+k==len(R)-1: continue
            if r and h: tp+=1
            elif h and not r: fp+=1
            elif r and not h: fn+=1
    return tp,fp,fn
rows=[l.rstrip('\n').split('\t') for l in open(sys.argv[1]) if l.strip()]
agg=collections.defaultdict(lambda:[0,0,0]); detail=[]
for clip,mode,fix,text in rows:
    tp,fp,fn=score(meta[clip]['ref'],text)
    a=agg[(mode,fix)]; a[0]+=tp;a[1]+=fp;a[2]+=fn
    detail.append((clip,mode,fix,tp,fp,fn,text))
print('%-14s %-4s  TP FP(false stop) FN(missed stop)'%('mode','fix'))
for k,v in sorted(agg.items()): print('%-14s %-4s  %2d %2d %2d'%(k[0],k[1],*v))
if len(sys.argv)>2:
    for d in sorted(detail): print(d[0],d[1],'fix='+d[2],'FP=%d FN=%d'%(d[4],d[5]),'|',d[6])
