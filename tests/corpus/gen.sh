#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Generates the T-PERF / T-LAZY corpus OUTSIDE the source tree.
# usage: tests/corpus/gen.sh OUTDIR [--small]
# Deterministic (fixed seed); prints sha256 of every file to OUTDIR/SHA256SUMS.
set -euo pipefail
OUT=${1:?outdir}; SMALL=${2:-}
HERE=$(cd "$(dirname "$0")" && pwd)
case "$(cd "$OUT" 2>/dev/null && pwd || echo "$OUT")" in "$(cd "$HERE/../.." && pwd)"*) echo "refusing to write inside the source tree"; exit 1;; esac
mkdir -p "$OUT"
cc -O2 -o "$OUT/gen-corpus" "$HERE/gen-corpus.c"
G="$OUT/gen-corpus"
MiB=$((1024*1024)); GiB=$((1024*MiB))
if [ "$SMALL" = --small ]; then MULT=64; else MULT=1; fi   # --small: 1/64 sizes for smoke runs
"$G" mixed $((100*MiB/MULT)) "$OUT/mixed-100MiB.txt"
"$G" mixed $((GiB/MULT)) "$OUT/mixed-1GiB.txt"
"$G" mixed $((5*GiB/MULT)) "$OUT/mixed-5GiB.txt"
"$G" lines $((10000000/MULT)) "$OUT/lines-10M.txt"
"$G" single $((GiB/MULT)) "$OUT/single-line-1GiB.txt"
"$G" crlf $((256*MiB/MULT)) "$OUT/crlf-256MiB.txt"
"$G" utf16 $((256*MiB/MULT)) "$OUT/utf16le-256MiB.txt"
"$G" invalid-utf8 $((256*MiB/MULT)) "$OUT/invalid-utf8-256MiB.txt"
(cd "$OUT" && sha256sum *.txt > SHA256SUMS)
rm -f "$G"
