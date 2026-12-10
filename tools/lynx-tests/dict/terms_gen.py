import os
OUT = os.path.abspath(os.environ.get('OUT', 'out')); os.makedirs(OUT, exist_ok=True)
import sys, json, os, numpy as np, soundfile as sf
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'sim')); os.chdir(os.environ.get('AUDIO', '.')); import gen_clean as g   # AUDIO: folder with models/piper (see ../sim)
T = ["JSON", "YAML", "GitHub", "GitLab", "PyTorch", "Kubernetes", "PostgreSQL", "SQLite", "OAuth", "WebSocket", "Nginx", "Kotlin",
 "Jetpack Compose", "Gradle", "npm", "regex", "MathJax", "LaTeX", "Markdown", "Obsidian", "Hugging Face", "ONNX", "GGUF", "llama.cpp",
 "ChatGPT", "Qwen", "Wi-Fi", "USB-C", "HDMI", "macOS", "iOS", "Ubuntu", "F-Droid", "FUTO", "Whisper", "TypeScript", "JavaScript",
 "Docker", "Linux", "API"]
EN = "Can you check the {} settings again tomorrow?"
DE = "Kannst du morgen noch einmal die {} Einstellungen prüfen?"
meta = []
for ti, t in enumerate(T):
    for lang, s, voices in [('en', EN, [g.LES, g.RYAN]), ('de', DE, [g.THO])]:
        for vi, v in enumerate(voices):
            x = g.norm(np.concatenate([g.sil(0.3), g.tts(s.format(t), v), g.sil(0.3)]))
            f = f'{OUT}/t{ti}_{lang}_{vi}.wav'; sf.write(f, x, 16000)
            meta.append(dict(f=f, term=t, lang=lang, voice=vi, ref=s.format(t)))
json.dump(meta, open(OUT + '/meta.json', 'w'), ensure_ascii=False)
print(len(meta))
