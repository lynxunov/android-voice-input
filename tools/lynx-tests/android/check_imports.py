#!/usr/bin/env python3
"""Flags use of a repo-internal top-level symbol (class/object/fun/val, incl. extension funs) that lives in another
package and is not imported. Catches 'Unresolved reference' import slips in files that cannot be compiled without AGP
(Compose etc.). Heuristic: may list a few false positives (shadowing names); every hit must be looked at.
usage: check_imports.py <repo_root>"""
import re, sys, os
root = sys.argv[1]
files = []
for d, _, fs in os.walk(root):
    if any(x in d for x in ("/build", "/tools", "/.git", "/androidTest", "/src/test")): continue
    files += [os.path.join(d, f) for f in fs if f.endswith(".kt")]

def strip(code):
    code = re.sub(r"/\*.*?\*/", " ", code, flags=re.S)
    code = re.sub(r"//[^\n]*", " ", code)
    def s(m):
        body = m.group(0)
        tmpl = re.findall(r"\$\{([^}]*)\}", body) + re.findall(r"\$([A-Za-z_]\w*)", body)
        return " " + " ".join(tmpl) + " "
    code = re.sub(r'"""(?:.|\n)*?"""', s, code)
    code = re.sub(r'"(?:[^"\\\n]|\\.)*"', s, code)
    code = re.sub(r"'(?:[^'\\\n]|\\.)'", " ", code)
    return code

DECL = re.compile(r"^(?:@[\w.]+(?:\([^)]*\))?\s+)*((?:(?:private|internal|public|inline|suspend|data|enum|sealed|abstract|open|const|operator|infix|tailrec|annotation|value|fun)\s+)*)"
                  r"(fun|val|var|class|object|interface|typealias)\s+(?:<[^>]+>\s*)?(?:[\w<>?,. ]+?\.)?(\w+)", re.M)
info = {}          # path -> (pkg, imports, code)
decls = {}         # name -> {pkg: is_ext}
for p in files:
    src = open(p, encoding="utf-8").read()
    pkg = (re.search(r"^package\s+([\w.]+)", src, re.M) or [None, ""])[1]
    imps = set(re.findall(r"^import\s+([\w.*]+)(?:\s+as\s+(\w+))?", src, re.M))
    code = strip(src)
    info[p] = (pkg, imps, code, src)
    for m in DECL.finditer(src):
        mods, kind, name = m.group(1), m.group(2), m.group(3)
        if "private" in mods: continue
        head = src[m.start():m.end()]
        ext = bool(re.search(r"(fun|val|var)\s+(?:<[^>]+>\s*)?[\w<>?,. ]+?\.\w+$", head))
        decls.setdefault(name, {}).setdefault(pkg, ext)

# names that collide with unrelated members/stdlib/enum entries (named args `shape =`, TipKind.Error entry, stdlib toFloatArray)
IGNORE = {"shape", "Error", "toFloatArray"}
bad = 0
for p, (pkg, imps, code, src) in sorted(info.items()):
    own = set(m.group(3) for m in DECL.finditer(src))
    imported = {i.split(".")[-1] for i, a in imps} | {a for i, a in imps if a}
    stars = {i[:-2] for i, a in imps if i.endswith(".*")}
    seen = set()
    for m in re.finditer(r"(?<![\w])([A-Za-z_]\w*)", code):
        t = m.group(1)
        if t in seen or t not in decls or t in own: continue
        pk = decls[t]
        if pkg in pk: continue
        before = code[max(0, m.start() - 12):m.start()]
        dotted = before.rstrip().endswith(".") or before.endswith("?.")
        after = code[m.end():m.end() + 3].lstrip()
        if re.search(r"(val|var|fun)\s+$", before) : continue          # declaring something new with that name
        if after.startswith("=") and not after.startswith("==") and not dotted: continue   # named arg / assignment
        if dotted and not any(pk.values()): continue                   # member access that is not an extension
        if t in imported: continue
        if any(s in pk for s in stars): continue
        if t in ("it", "this") or t in IGNORE: continue
        seen.add(t)
        print(f"{os.path.relpath(p, root)}: '{t}' (declared in {', '.join(sorted(pk))}) is not imported")
        bad += 1
print(f"{bad} possible missing import(s)")
sys.exit(1 if bad else 0)
