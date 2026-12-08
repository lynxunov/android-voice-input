#!/usr/bin/env python3
"""Emit a Kotlin stub of an Android module's R class from its res/ folder (for type-checking without AGP).
usage: gen_r_stub.py <res_dir> <package> <out.kt>"""
import sys, os, re, xml.etree.ElementTree as ET
res, pkg, out = sys.argv[1:4]
T = {k: set() for k in "string plurals array style color dimen bool integer drawable mipmap raw xml id attr layout font anim menu".split()}
KIND = {"string": "string", "plurals": "plurals", "string-array": "array", "integer-array": "array", "array": "array",
        "style": "style", "color": "color", "dimen": "dimen", "bool": "bool", "integer": "integer", "attr": "attr", "item": None}
for d in sorted(os.listdir(res)):
    p = os.path.join(res, d)
    if not os.path.isdir(p): continue
    base = d.split("-")[0]
    for f in os.listdir(p):
        stem = f.rsplit(".", 1)[0]
        if base == "values":
            if not f.endswith(".xml"): continue
            for e in ET.parse(os.path.join(p, f)).getroot():
                n = e.get("name")
                k = KIND.get(e.tag)
                if n and k:
                    T[k].add(n.replace(".", "_"))
                if e.tag == "style" and n: T["style"].add(n.replace(".", "_"))
        elif base in T:
            T[base].add(stem)
            if f.endswith(".xml") and base in ("layout", "menu", "drawable"):
                for m in re.finditer(r'@\+id/([A-Za-z0-9_]+)', open(os.path.join(p, f), encoding="utf-8").read()):
                    T["id"].add(m.group(1))
with open(out, "w") as o:
    o.write(f"package {pkg}\nobject R {{\n")
    for k, names in T.items():
        o.write(f"    object {k} {{\n")
        for n in sorted(names):
            o.write(f"        const val {n}: Int = 0\n")
        o.write("    }\n")
    o.write("}\n")
