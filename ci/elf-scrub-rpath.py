#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Clear the leftover of a longer, older run path in ELF files (D-PKG-7).

Meson shortens a library's run path at installation by writing the new
string over the old one in .dynstr; the rest of the old string (here: folders
of the build machine) stays in the file after the new string's NUL. This
zeroes those bytes, up to the old string's NUL, and checks that nothing else
in the file refers to them. Python standard library only.

usage: elf-scrub-rpath.py FILE...   (prints the files it changed)
"""
import struct
import sys

DT_NULL, DT_NEEDED, DT_STRTAB, DT_SONAME, DT_RPATH, DT_RUNPATH = 0, 1, 5, 14, 15, 29


def sections(data):
    if data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        return None  # only 64-bit little-endian
    shoff, = struct.unpack_from("<Q", data, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 0x3A)
    out = []
    for i in range(shnum):
        name, typ, flags, addr, off, size, link, info, align, entsize = struct.unpack_from(
            "<IIQQQQIIQQ", data, shoff + i * shentsize)
        out.append(dict(name=name, type=typ, off=off, size=size, link=link, entsize=entsize, addr=addr))
    strtab = out[shstrndx]
    for s in out:
        end = data.index(b"\0", strtab["off"] + s["name"])
        s["sname"] = data[strtab["off"] + s["name"]:end].decode("latin-1")
    return out


def scrub(path):
    data = bytearray(open(path, "rb").read())
    secs = sections(data)
    if not secs:
        return False
    by = {s["sname"]: s for s in secs}
    if ".dynamic" not in by or ".dynstr" not in by:
        return False
    dyn, dstr = by[".dynamic"], by[".dynstr"]
    used = set()   # string offsets referred to
    paths = []
    for i in range(dyn["size"] // 16):
        tag, val = struct.unpack_from("<qQ", data, dyn["off"] + 16 * i)
        if tag == DT_NULL:
            break
        if tag in (DT_NEEDED, DT_SONAME, DT_RPATH, DT_RUNPATH):
            used.add(val)
        if tag in (DT_RPATH, DT_RUNPATH):
            paths.append(val)
    if ".dynsym" in by:
        ds = by[".dynsym"]
        for i in range(ds["size"] // 24):
            used.add(struct.unpack_from("<I", data, ds["off"] + 24 * i)[0])
    for vname in (".gnu.version_d", ".gnu.version_r"):
        # names of version definitions and needs: collect every 32-bit
        # value as a possible offset (conservative: may only add offsets)
        if vname in by:
            v = by[vname]
            for j in range(0, v["size"] - 3, 4):
                used.add(struct.unpack_from("<I", data, v["off"] + j)[0])
    changed = False
    base, size = dstr["off"], dstr["size"]
    for p in paths:
        start = base + p
        nul = data.index(b"\0", start)
        tail_end = nul + 1
        while tail_end < base + size and data[tail_end] != 0:
            tail_end += 1
        if tail_end == nul + 1:
            continue
        refs = [u for u in used if nul + 1 <= base + u < tail_end]
        if refs:
            raise SystemExit(f"{path}: bytes after the run path are referenced ({len(refs)}), not changed")
        data[nul + 1:tail_end] = bytes(tail_end - nul - 1)
        changed = True
    if changed:
        open(path, "r+b").write(data)
    return changed


if __name__ == "__main__":
    for f in sys.argv[1:]:
        if scrub(f):
            print(f)
