"""Generate clean 16 kHz test utterances (TTS) with natural + 'thinking' pauses, plus reference texts."""
import json, numpy as np, soundfile as sf, scipy.signal as sg, sys, os
from piper import PiperVoice
SR=16000
V={}
def voice(name):
    if name not in V:
        V[name]=PiperVoice.load(f'models/piper/{name}.onnx')
    return V[name]
LES='en/en_US/lessac/medium/en_US-lessac-medium'; RYAN='en/en_US/ryan/medium/en_US-ryan-medium'; AMY='en/en_US/amy/medium/en_US-amy-medium'
THO='de/de_DE/thorsten/medium/de_DE-thorsten-medium'; EVA='de/de_DE/eva_k/x_low/de_DE-eva_k-x_low'
def tts(text,name,speed=1.0):
    from piper import SynthesisConfig
    v=voice(name)
    cfg=SynthesisConfig(length_scale=1.0/speed)
    parts=[]
    for c in v.synthesize(text,syn_config=cfg):
        parts.append(c.audio_float_array)
        sr=c.sample_rate
    x=np.concatenate(parts).astype(np.float32)
    return sg.resample_poly(x,SR,sr).astype(np.float32)
def sil(sec): return np.zeros(int(sec*SR),np.float32)
def norm(x,rms_db=-20):
    r=np.sqrt(np.mean(x**2)+1e-12); return x*(10**(rms_db/20)/r)

# Each utt: list of segments (text, voice, pause_after_seconds); reference = join of texts
UT={
 'en1':{'lang':'en','segs':[
   ("Add a new section to the knowledge base about Markdown syntax and canvas formatting.",LES,0.7),
   ("The plugin should show a rendered molecule when the user asks about",LES,1.6),   # thinking pause mid-sentence
   ("amphetamine or pregabalin.",LES,0.8),
   ("Please make the history menu easier to clear on mobile.",LES,0.0)]},
 'en2':{'lang':'en','segs':[
   ("The ETA jumps around way too often, so it is too inaccurate.",LES,0.8),
   ("Sometimes the model answers with a JSON object",LES,1.2),
   ("instead of plain text.",LES,0.8),
   ("I want mermaid diagrams, mind maps and decision trees as visualization options.",LES,0.0)]},
 'en3':{'lang':'en','segs':[
   ("Check the validator for SMILES strings, because it sometimes accepts a faulty molecule,",LES,2.4), # long thinking pause
   ("and then show the previous molecule again in the follow up question.",LES,0.0)]},
 'de1':{'lang':'de','segs':[
   ("Die Verlaufsansicht sollte sich auf dem Handy per Wischgeste leeren lassen.",THO,0.7),
   ("Außerdem soll das Plugin Tabellen und strukturierte Daten",THO,1.5),
   ("als Diagramm darstellen können.",THO,0.7),
   ("Das Menü braucht unten einen größeren Abstand.",THO,0.0)]},
 'de2':{'lang':'de','segs':[
   ("Wenn ich nach dem Molekül frage, soll immer die gerenderte Strukturformel erscheinen.",THO,0.8),
   ("Bitte füge Medikamente wie Pramipexol und Esketamin zur Datenbank hinzu.",THO,0.0)]},
 'mix1':{'lang':'mixed','segs':[
   ("Open the settings page and check the microphone permission.",LES,0.9),
   ("Danach bitte die Sprache auf Deutsch umstellen.",THO,0.9),
   ("Then start the recording again.",LES,0.0)]},
}
BG_TEXTS=[ # background speakers (never part of reference)
 ("The weather forecast for the weekend predicts heavy rain in the north and sunshine in the south of the country.",RYAN),
 ("Wir haben gestern noch lange über den neuen Fahrplan der Bahn gesprochen und waren uns nicht ganz einig.",EVA),
 ("Please remember to bring the documents for the meeting tomorrow morning, and do not forget the printed copies.",AMY),
 ("Der Bauarbeiter erklärte dem Kunden, dass die Lieferung des Materials sich leider um eine Woche verzögern wird.",EVA),
]
os.makedirs('clips',exist_ok=True)
meta={}
for k,u in UT.items():
    parts=[]
    for text,vn,pause in u['segs']:
        parts.append(tts(text,vn)); parts.append(sil(pause))
    x=np.concatenate([sil(0.6)]+parts+[sil(0.6)])
    x=norm(x,-20)
    sf.write(f'clips/{k}_clean.wav',x,SR,subtype='PCM_16')
    meta[k]={'lang':u['lang'],'ref':' '.join(t for t,_,_ in u['segs']),'dur':len(x)/SR}
    print(k,round(len(x)/SR,1),'s')
bg=[]
for i,(t,vn) in enumerate(BG_TEXTS):
    y=norm(tts(t,vn),-20); sf.write(f'clips/bg{i}.wav',y,SR,subtype='PCM_16'); print('bg',i,round(len(y)/SR,1))
json.dump(meta,open('clips/meta.json','w'),indent=1,ensure_ascii=False)
