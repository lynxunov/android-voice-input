import os
OUT = os.path.abspath(os.environ.get('OUT', 'out')); os.makedirs(OUT, exist_ok=True)
import sys, json, numpy as np, soundfile as sf
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'sim')); import os; os.chdir(os.environ.get('AUDIO', '.'))   # AUDIO: folder with models/piper (see ../sim)
import gen_clean as g
os.chdir(OUT)
NAMES = ["Siobhán Ní Bhriain", "Xochitl Cuauhtémoc", "Nguyễn Thị Phương", "Krzysztof Wojciechowski", "Ioannis Papadopoulos",
 "Manousos Oviedo", "Aoife Ó Súilleabháin", "Grzegorz Brzęczyszczykiewicz", "Szczepan Żółkiewski", "Llywelyn ap Gruffydd",
 "Tadhg Ó Murchú", "Niamh Ní Cheallaigh", "Joaquín Ybarra", "Zbigniew Przybylski", "Oluwaseun Adeyemi", "Chiamaka Okonkwo",
 "Bartholomäus Quednau", "Wenzel Przybilla", "Jørgen Kjærsgaard", "Eszter Szőllősi", "Xiaoyu Zhang", "Kaewkanya Srisuk",
 "Dmitrijs Ozoliņš", "Saoirse Mhic Giolla"]
EN = ["Please send the report to {} before Friday.", "I talked with {} yesterday about the project."]
DE = ["Bitte schick den Bericht an {} bis Freitag.", "Ich habe gestern mit {} über das Projekt gesprochen."]
os.chdir(os.environ.get('AUDIO', '.'))   # folder with models/piper (see ../sim)
meta = []
for ni, n in enumerate(NAMES):
    for lang, sents, voices in [('en', EN, [g.LES, g.RYAN, g.AMY]), ('de', DE, [g.THO, g.EVA])]:
        for si, s in enumerate(sents):
            for vi, v in enumerate(voices):
                x = g.norm(np.concatenate([g.sil(0.3), g.tts(s.format(n), v), g.sil(0.3)]))
                f = f'{OUT}/c{ni}_{lang}{si}_{vi}.wav'; sf.write(f, x, 16000)
                meta.append(dict(f=f, name=n, lang=lang, sent=si, voice=vi, ref=s.format(n)))
json.dump(meta, open(OUT + '/meta.json', 'w'), ensure_ascii=False, indent=0)
print(len(meta))
