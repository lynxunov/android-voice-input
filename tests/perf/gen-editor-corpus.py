#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Deterministic corpus for tests/perf/editor-bench.c (D-PERF-7).
usage: gen-editor-corpus.py OUTDIR"""
import os, random, sys

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
W = ("lorem ipsum dolor sit amet consectetur adipiscing elit sed do eiusmod tempor "
     "incididunt ut labore et dolore magna aliqua enim ad minim veniam quis nostrud").split()

def words(r, n):
    return " ".join(r.choice(W) for _ in range(n))

def md_section(r, i):
    s = [f"## Section {i}\n\n"]
    s.append(f"{words(r, 12)} *{words(r, 2)}* and **{words(r, 2)}** with `code {i}`, "
             f"a [link](https://example.org/{i}) and [[Note {i}]] #tag{i % 50}.\n"
             f"{words(r, 14)} ==marked== ~~gone~~ $x_{i}^2$.\n\n")
    k = i % 8
    if k == 0:
        s.append("| Name | Value | Note |\n|:-----|------:|:----:|\n")
        s.extend(f"| row {j} | {j * i} | {words(r, 2)} |\n" for j in range(5))
        s.append("\n")
    elif k == 1:
        s.append("```python\n" + "".join(f"def f{j}(x):\n    return x * {j}  # {words(r, 3)}\n" for j in range(6)) + "```\n\n")
    elif k == 2:
        s.extend(f"- item {j} {words(r, 5)}\n  - nested {words(r, 3)}\n" for j in range(4))
        s.append("- [ ] open task\n- [x] done task\n\n")
    elif k == 3:
        s.append(f"> [!note] Callout {i}\n> {words(r, 10)}\n> {words(r, 8)}\n\n")
    elif k == 4:
        s.append(f"1. first {words(r, 4)}\n2. second\n3. third\n\n$$\n\\sum_{{k=0}}^{{{i}}} k^2\n$$\n\n")
    elif k == 5:
        s.append(f"> quote {words(r, 10)}\n>> nested {words(r, 4)}\n\n---\n\n")
    elif k == 6:
        s.append(f"<span style=\"color:red\">{words(r, 3)}</span> %% hidden {i} %% text[^{i}].\n\n[^{i}]: footnote {i}\n\n")
    else:
        s.append(f"{words(r, 30)}\n{words(r, 30)}\n\n")
    return "".join(s)

def gen_md(name, size):
    r = random.Random(size)
    parts, n, i = ["---\ntitle: Bench\ntags: [a, b]\n---\n# Benchmark\n\n"], 0, 0
    while n < size:
        p = md_section(r, i); parts.append(p); n += len(p); i += 1
    open(os.path.join(out, name), "w").write("".join(parts))

def gen_c(name, size):
    r = random.Random(size + 1)
    parts, n, i = ["#include <stdio.h>\n\n"], 0, 0
    while n < size:
        p = (f"/* {words(r, 8)} */\nstatic int\nfunc_{i} (int a, const char *s)\n{{\n"
             f"\tint x = a * {i};\n\tif (x > {i % 97}) {{\n\t\tprintf (\"%d %s {words(r, 3)}\\n\", x, s);\n\t}}\n"
             f"\treturn x + 0x{i:x}; // {words(r, 4)}\n}}\n\n")
        parts.append(p); n += len(p); i += 1
    open(os.path.join(out, name), "w").write("".join(parts))

def gen_txt(name, size):
    r = random.Random(size + 2)
    parts, n = [], 0
    while n < size:
        p = words(r, r.randint(4, 18)) + "\n"; parts.append(p); n += len(p)
    open(os.path.join(out, name), "w").write("".join(parts))

gen_md("md-100k.md", 100_000)
gen_md("md-1m.md", 1_000_000)
gen_md("md-4m.md", 4_000_000)
gen_md("md-8m.md", 8_000_000)
gen_c("code-2m.c", 2_000_000)
gen_c("code-12m.c", 12_000_000)
gen_txt("text-24m.txt", 24_000_000)
