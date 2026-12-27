import re,sys,jiwer,unicodedata
def norm(s):
    s=unicodedata.normalize('NFC',s).lower().replace('ß','ss').replace('⏎',' ')
    s=re.sub(r'(?<=\d)[.,](?=\d{3}\b)','',s)
    s=re.sub(r"[’']",'',s); s=re.sub(r'%',' prozent ' if '--de' in sys.argv else ' percent ',s)
    s=re.sub(r'[^\w\s]',' ',s); return ' '.join(s.split())
def load(p,c=-1): return {l.split('\t')[0]:l.rstrip('\n').split('\t') for l in open(p,encoding='utf8')}
def score(ref,hyp):
    r={k:v[1] for k,v in load(ref).items()}; h=load(hyp); ks=[k for k in r if k in h]
    a=[norm(r[k]) for k in ks]; b=[norm(h[k][4]) or '' for k in ks]
    o=jiwer.process_words(a,b); c=jiwer.cer(a,b); aud=sum(float(h[k][1]) for k in ks); ms=sum(float(h[k][2]) for k in ks)
    # cased + punctuated token error: punctuation as own tokens, case kept
    def pt(s): return ' '.join(re.findall(r'\w+|[.,?!;:]',s.replace('ß','ss')))
    p=jiwer.wer([pt(r[k]) for k in ks],[pt(h[k][4]) for k in ks])
    return len(ks),100*o.wer,100*c,100*p,o.substitutions,o.deletions,o.insertions,aud/(ms/1000)
if __name__=='__main__':
    ref=sys.argv[1]
    for h in sys.argv[2:]:
        if h.startswith('--'): continue
        n,w,c,p,s,d,i,x=score(ref,h); print(f'{h:52s} n={n:3d} WER {w:5.2f} CER {c:5.2f} cased+punct {p:5.2f}  S{s} D{d} I{i}  {x:.2f}x')
