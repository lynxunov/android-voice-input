#!/usr/bin/env python3
"""Cuts the Compose-only parts out of two mixed files so the rest can be type-checked without Compose.
usage: trim.py <repo_root> <out_dir>"""
import re, sys, os
root, out = sys.argv[1:3]
os.makedirs(out, exist_ok=True)

# app Util.kt: everything from the Modifier.recognizerSurfaceClickable composable on is Compose
p = os.path.join(root, "app/src/main/java/org/futo/voiceinput/Util.kt")
src = open(p, encoding="utf-8").read()
src = re.sub(r"^import androidx\.compose\..*\n", "", src, flags=re.M)
src = src[:src.index("fun Modifier.recognizerSurfaceClickable")]
open(os.path.join(out, "UtilTrimmed.kt"), "w", encoding="utf-8").write(src)

# shared RecognizerView.kt: keep only RecognizerViewSettings + RecognizerViewListener
p = os.path.join(root, "shared/src/main/java/org/futo/voiceinput/shared/RecognizerView.kt")
src = open(p, encoding="utf-8").read()
imps = "".join(l for l in src.splitlines(True) if l.startswith("import org.futo.voiceinput.shared.") and not l.startswith("import org.futo.voiceinput.shared.ui.") or l.startswith("import org.futo.voiceinput.shared.ui.MicrophoneDeviceState"))
def block(pat):
    i = re.search(pat, src, re.M).start()
    return src[i:i + re.search(r"^[)}]\s*$", src[i:], re.M).end()]
open(os.path.join(out, "RecognizerViewTrim.kt"), "w", encoding="utf-8").write(
    "package org.futo.voiceinput.shared\n" + imps + "\n" + block(r"^data class RecognizerViewSettings\(") + "\n" + block(r"^interface RecognizerViewListener \{") + "\n")
