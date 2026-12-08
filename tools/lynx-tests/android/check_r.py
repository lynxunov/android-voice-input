#!/usr/bin/env python3
"""Every `R.<type>.<name>` used in app/ and shared/ Kotlin must exist in that module's res/ (non-transitive R classes).
usage: check_r.py <repo_root> <R_app.kt> <R_shared.kt>"""
import re, os, sys
root, ra, rs = sys.argv[1:4]
def load(p):
    cur = None; s = set()
    for l in open(p):
        m = re.match(r"\s+object (\w+) \{", l)
        if m: cur = m.group(1); continue
        m = re.match(r"\s+const val (\w+):", l)
        if m: s.add((cur, m.group(1)))
    return s
RA, RS = load(ra), load(rs); bad = 0
for mod in ("app", "shared"):
    for d, _, fs in os.walk(os.path.join(root, mod, "src/main")):
        for f in fs:
            if not f.endswith(".kt"): continue
            p = os.path.join(d, f); src = open(p, encoding="utf-8").read()
            tab = RS if (mod == "shared" or ("import org.futo.voiceinput.shared.R\n" in src and "import org.futo.voiceinput.R\n" not in src)) else RA
            for m in re.finditer(r"(?<![\w.])R\.(\w+)\.(\w+)", src):
                if (m.group(1), m.group(2)) not in tab:
                    print(f"{os.path.relpath(p, root)}: R.{m.group(1)}.{m.group(2)} not defined"); bad += 1
print(f"{bad} undefined resource reference(s)"); sys.exit(1 if bad else 0)
