#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Deterministic fixture corpus for T-PAR-2/3 (open/save round trip, search)."""
import os
import sys

out = sys.argv[1]
os.makedirs(out, exist_ok=True)

base = ("Le café était fermé. Ça coûte 5 € — naïve façade.\n"
        "The quick brown fox jumps over the lazy dog.\n"
        "Testing indexing and searching in gedit: running, jumping.\n"
        "user@example and admin@host\n"
        "\tTabbed line with \\n literal\n"
        "Été été ÉTÉ\n")

files = {
    'utf8-lf.txt': base.encode('utf-8'),
    'utf8-crlf.txt': base.replace('\n', '\r\n').encode('utf-8'),
    'utf8-bom.txt': b'\xef\xbb\xbf' + base.encode('utf-8'),
    'utf8-no-final-newline.txt': base.rstrip('\n').encode('utf-8'),
    'utf16le-bom.txt': b'\xff\xfe' + base.encode('utf-16-le'),
    'utf16be-bom.txt': b'\xfe\xff' + base.encode('utf-16-be'),
    'latin1.txt': base.replace('€', 'EUR').replace('—', '-').replace('œ', 'oe').encode('iso-8859-15'),
    'mixed-endings.txt': b'one\ntwo\r\nthree\rfour\n',
    'empty.txt': b'',
}
for name, data in files.items():
    with open(os.path.join(out, name), 'wb') as f:
        f.write(data)

with open(os.path.join(out, 'search.txt'), 'w', encoding='utf-8') as f:
    for i in range(50):
        f.write(base)
print(len(files) + 1)
