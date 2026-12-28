#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Scripted T-LAZY-1, -2, -4 on the generated corpus.
# usage: run-t-lazy.sh BUILDDIR CORPUSDIR WORKDIR
set -euo pipefail
B=$1; C=$2; W=$3
CLI=$B/tests/obsidianite/obs-large-cli
mkdir -p "$W"
res() { echo "$1 $2" | tee -a "$W/t-lazy.txt"; }
: > "$W/t-lazy.txt"

# T-LAZY-1: search on the 1 GiB file vs grep -b (byte offsets of every match)
for needle in "consectetur" "na\xc3\xafve" "dolor sit"; do
  n=$(printf "$needle")
  "$CLI" search "$C/mixed-1GiB.txt" "$n" > "$W/search.obs"
  LC_ALL=C grep -boaF -- "$n" "$C/mixed-1GiB.txt" | cut -d: -f1 > "$W/search.grep"
  if cmp -s "$W/search.obs" "$W/search.grep"; then
    res T-LAZY-1 "PASS needle='$n' matches=$(wc -l < "$W/search.obs")"
  else
    res T-LAZY-1 "FAIL needle='$n' obs=$(wc -l < "$W/search.obs") grep=$(wc -l < "$W/search.grep")"
  fi
done

# T-LAZY-2: open -> save unmodified keeps sha256
for f in mixed-1GiB.txt single-line-1GiB.txt utf16le-256MiB.txt crlf-256MiB.txt invalid-utf8-256MiB.txt; do
  cp --reflink=auto "$C/$f" "$W/$f"
  before=$(sha256sum < "$W/$f" | cut -d' ' -f1)
  "$CLI" save "$W/$f" > /dev/null
  after=$(sha256sum < "$W/$f" | cut -d' ' -f1)
  [ "$before" = "$after" ] && res T-LAZY-2 "PASS $f" || res T-LAZY-2 "FAIL $f"
  rm -f "$W/$f"
done

# T-LAZY-4: kill -9 during save: file is either the original or the new content
f=mixed-1GiB.txt
cp --reflink=auto "$C/$f" "$W/$f"
orig=$(sha256sum < "$W/$f" | cut -d' ' -f1)
new=$( (printf 'PREFIX\n'; cat "$W/$f") | sha256sum | cut -d' ' -f1)
for delay in 0.05 0.2 0.5 1.0 2.0; do
  "$CLI" save "$W/$f" "PREFIX
" > /dev/null 2>&1 &
  pid=$!
  sleep "$delay"; kill -9 $pid 2>/dev/null || true; wait $pid 2>/dev/null || true
  now=$(sha256sum < "$W/$f" | cut -d' ' -f1)
  size=$(stat -c %s "$W/$f")
  if [ "$now" = "$orig" ]; then state=original; elif [ "$now" = "$new" ]; then state=new; else state=CORRUPT; fi
  leftovers=$(find "$W" -maxdepth 1 -name ".$f.obs-save-*" | wc -l)
  modes=$(find "$W" -maxdepth 1 -name ".$f.obs-save-*" -printf '%m ' )
  res T-LAZY-4 "$([ $state != CORRUPT ] && echo PASS || echo FAIL) kill_after=${delay}s state=$state size=$size temp_leftovers=$leftovers modes=${modes:-none}"
  # restore the original for the next round
  if [ "$state" = new ]; then cp --reflink=auto "$C/$f" "$W/$f"; fi
  find "$W" -maxdepth 1 -name ".$f.obs-save-*" -delete
done
rm -f "$W/$f"
