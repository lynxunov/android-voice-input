#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# T-PERF measurements (plan §7.7). Run inside xvfb-run + dbus-run-session on
# an otherwise idle machine; caches are warm (no privilege to drop them).
# usage: run-perf.sh BUILDDIR CORPUSDIR BASELINE_PREFIX FORK_PREFIX OUTDIR [SECTIONS]
#        SECTIONS: any of "large app save" (default: all)
set -uo pipefail
B=$1; C=$2; BP=$3; FP=$4; OUT=$5; SECTIONS=${6:-large app save}
want() { case " $SECTIONS " in *" $1 "*) return 0;; esac; return 1; }
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$OUT"
PROBE=$OUT/startup-probe.so
# shellcheck disable=SC2046 # the flags are meant to be split
cc -O2 -shared -fPIC -o "$PROBE" "$HERE/startup-probe.c" $(pkg-config --cflags --libs gtk+-3.0)
export NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
DATA=${XDG_DATA_DIRS:-/usr/local/share:/usr/share}

# --- T-PERF-1..4, T-PERF-6 (open): large view, every corpus file -------------
if want large; then
: > "$OUT/large-view.jsonl"
for f in mixed-1GiB.txt mixed-100MiB.txt mixed-5GiB.txt single-line-1GiB.txt lines-10M.txt \
         crlf-256MiB.txt utf16le-256MiB.txt invalid-utf8-256MiB.txt; do
  GSETTINGS_SCHEMA_DIR=$B/tests/obsidianite GEDIT_OBSIDIANITE_STYLES_DIR=$B/theme \
    "$B/tests/obsidianite/test-gui-large-view" --perf "$C/$f" 2>>"$OUT/large-view.stderr" | tail -1 >> "$OUT/large-view.jsonl"
  echo "PERF_STEP large-view $f rc=$?"
done
fi

# --- application level: exec → window mapped and idle (probe), peak RSS -------
if want app; then
app() { # prefix binary file
  GSETTINGS_SCHEMA_DIR=$1/share/glib-2.0/schemas XDG_DATA_DIRS=$1/share:$DATA \
  OBS_PROBE_OUT=$OUT/hwm-$(basename "$2")-$(basename "$3").txt LD_PRELOAD=$PROBE \
  "$1/bin/$2" --standalone "$3" > /dev/null 2>&1
}
export -f app; export OUT PROBE DATA
rm -f "$OUT"/hwm-*.txt
cp "$HERE/../../gedit/gedit-window.c" "$OUT/ordinary.c"
# T-PERF-5: ordinary file, gedit 51.1 vs fork (default settings)
hyperfine -N --warmup 3 --runs 30 --export-json "$OUT/t-perf-5-startup.json" \
  -n gedit-51.1 "bash -c 'app $BP gedit $OUT/ordinary.c'" \
  -n ledit "bash -c 'app $FP ledit $OUT/ordinary.c'" > "$OUT/t-perf-5-hyperfine.txt" 2>&1
echo "PERF_STEP t-perf-5 rc=$?"
# Calibration against gedit 51.1: a 64 MiB file is the largest corpus size
# upstream still opens (max-file-size 80 MB); 1 GiB is refused by upstream.
head -c 67108864 "$C/mixed-100MiB.txt" > "$OUT/mixed-64MiB.txt"
hyperfine -N --warmup 1 --runs 5 --export-json "$OUT/calib-64MiB.json" \
  -n gedit-51.1-64MiB "bash -c 'app $BP gedit $OUT/mixed-64MiB.txt'" \
  -n ledit-64MiB "bash -c 'app $FP ledit $OUT/mixed-64MiB.txt'" \
  -n gedit-51.1-1GiB-refused "bash -c 'app $BP gedit $C/mixed-1GiB.txt'" > "$OUT/calib-64MiB.txt" 2>&1
echo "PERF_STEP calib rc=$?"
rm -f "$OUT/mixed-64MiB.txt"
# T-PERF-1/2 through the real application, 1 GiB file
hyperfine -N --warmup 1 --runs 10 --export-json "$OUT/t-perf-1-app.json" \
  -n ledit-1GiB "bash -c 'app $FP ledit $C/mixed-1GiB.txt'" > "$OUT/t-perf-1-app.txt" 2>&1
echo "PERF_STEP t-perf-1-app rc=$?"
fi

# --- T-PERF-6 (save): core save of the largest corpus files ------------------
if want save; then
W=$OUT/save-work; mkdir -p "$W"; : > "$OUT/t-perf-6-save.txt"
for f in lines-10M.txt mixed-5GiB.txt single-line-1GiB.txt crlf-256MiB.txt utf16le-256MiB.txt; do
  cp --reflink=auto "$C/$f" "$W/$f"
  before=$(sha256sum < "$W/$f" | cut -d' ' -f1)
  t0=$(date +%s.%N); "$B/tests/obsidianite/obs-large-cli" save "$W/$f" > /dev/null; rc=$?; t1=$(date +%s.%N)
  after=$(sha256sum < "$W/$f" | cut -d' ' -f1)
  expect=$( (printf 'EDIT\n'; cat "$W/$f") | sha256sum | cut -d' ' -f1)
  "$B/tests/obsidianite/obs-large-cli" save "$W/$f" "EDIT
" > /dev/null; rc2=$?
  edited=$(sha256sum < "$W/$f" | cut -d' ' -f1)
  ok=FAIL; [ $rc = 0 ] && [ $rc2 = 0 ] && [ "$before" = "$after" ] && [ "$edited" = "$expect" ] && ok=PASS
  printf '%s %s unmodified_save_s=%.2f same_sha=%s edited_sha_ok=%s\n' "$ok" "$f" "$(echo "$t1 - $t0" | bc)" \
    "$([ "$before" = "$after" ] && echo yes || echo no)" "$([ "$edited" = "$expect" ] && echo yes || echo no)" >> "$OUT/t-perf-6-save.txt"
  rm -f "$W/$f"
done
fi
echo PERF_DONE
