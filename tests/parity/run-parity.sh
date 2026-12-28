#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Differential parity run: unmodified gedit 51.1 install vs fork install.
# usage: run-parity.sh BASELINE_PREFIX FORK_PREFIX OUTDIR [BASELINE_BUILD FORK_BUILD]
# Needs: xvfb-run, dbus-run-session, gdbus, cc, pkg-config.
set -euo pipefail
BP=$1; FP=$2; OUT=$3; BB=${4:-}; FB=${5:-}
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$OUT"
LIBDIR=lib/x86_64-linux-gnu
BAPP=$BP/bin/gedit; FAPP=$FP/bin/ledit
result() { echo "$1 $2" | tee -a "$OUT/summary.txt"; }
: > "$OUT/summary.txt"

# ---- build the harness twice -------------------------------------------------
build_harness() { # prefix pcname out
  PKG_CONFIG_PATH=$1/$LIBDIR/pkgconfig:${PKG_CONFIG_PATH:-} \
  cc -O1 -g -o "$3" "$HERE/par-harness.c" $(PKG_CONFIG_PATH=$1/$LIBDIR/pkgconfig:${PKG_CONFIG_PATH:-} pkg-config --cflags --libs "$2") \
     -Wl,-rpath,$1/$LIBDIR/${4}
}
build_harness "$BP" gedit "$OUT/par-baseline" gedit
build_harness "$FP" ledit "$OUT/par-fork" ledit
DATA_DIRS=${XDG_DATA_DIRS:-/usr/local/share:/usr/share}
# Log lines carry the program name and a timestamp: drop them before comparing.
run_b() { GSETTINGS_BACKEND=memory GSETTINGS_SCHEMA_DIR=$BP/share/glib-2.0/schemas XDG_DATA_DIRS=$BP/share:$DATA_DIRS xvfb-run -a "$OUT/par-baseline" "$@" 2>&1 | grep -v '^(par-' | grep -v '^$' || true; }
run_f() { GSETTINGS_BACKEND=memory GSETTINGS_SCHEMA_DIR=$FP/share/glib-2.0/schemas XDG_DATA_DIRS=$FP/share:$DATA_DIRS xvfb-run -a "$OUT/par-fork" "$@" 2>&1 | grep -v '^(par-' | grep -v '^$' || true; }

python3 -I "$HERE/make-fixtures.py" "$OUT/fixtures" > /dev/null

# ---- T-PAR-1 -----------------------------------------------------------------
if [ -n "$BB" ] && [ -n "$FB" ]; then
  meson test -C "$BB" --list 2>/dev/null | grep -E 'validate-' | sed -E 's/.*[:/] *//' | sort > "$OUT/t-par-1.baseline.list"
  meson test -C "$FB" --list 2>/dev/null | grep -E 'validate-' | sed -E 's/.*[:/] *//' | sort > "$OUT/t-par-1.fork.list"
  meson test -C "$FB" --no-rebuild $(cat "$OUT/t-par-1.fork.list") > "$OUT/t-par-1.fork.log" 2>&1 && f1=0 || f1=$?
  meson test -C "$BB" --no-rebuild > "$OUT/t-par-1.baseline.log" 2>&1 && b1=0 || b1=$?
  if cmp -s "$OUT/t-par-1.baseline.list" "$OUT/t-par-1.fork.list" && [ $f1 -eq 0 ] && [ $b1 -eq 0 ]; then
    result T-PAR-1 "PASS upstream_tests=$(wc -l < "$OUT/t-par-1.fork.list") baseline_rc=$b1 fork_rc=$f1"
  else
    result T-PAR-1 "FAIL baseline_rc=$b1 fork_rc=$f1"
  fi
fi

# ---- T-PAR-2 -----------------------------------------------------------------
fail2=0; n2=0
mkdir -p "$OUT/rt-baseline" "$OUT/rt-fork"
for f in "$OUT"/fixtures/*.txt; do
  name=$(basename "$f"); [ "$name" = search.txt ] && continue
  cp "$f" "$OUT/rt-baseline/$name"; cp "$f" "$OUT/rt-fork/$name"
  timeout 90 xvfb-run -a dbus-run-session -- "$HERE/roundtrip-one.sh" "$BAPP" org.gnome.gedit "$BP" "$OUT/rt-baseline/$name" 2>/dev/null || true
  timeout 90 xvfb-run -a dbus-run-session -- "$HERE/roundtrip-one.sh" "$FAPP" org.example.GeditObsidianite "$FP" "$OUT/rt-fork/$name" 2>/dev/null || true
  hb=$(sha256sum < "$OUT/rt-baseline/$name" | cut -d' ' -f1); hf=$(sha256sum < "$OUT/rt-fork/$name" | cut -d' ' -f1)
  ho=$(sha256sum < "$f" | cut -d' ' -f1)
  same=$([ "$hb" = "$hf" ] && echo identical || echo DIFFERENT)
  echo "$name original=$ho baseline=$hb fork=$hf $same" >> "$OUT/t-par-2.txt"
  n2=$((n2+1)); [ "$hb" = "$hf" ] || fail2=$((fail2+1))
done
result T-PAR-2 "$([ $fail2 -eq 0 ] && echo PASS || echo FAIL) files=$n2 differing=$fail2"

# ---- T-PAR-3 -----------------------------------------------------------------
run_b search "$OUT/fixtures/search.txt" > "$OUT/t-par-3.baseline.txt" 2>"$OUT/t-par-3.baseline.err"
run_f search "$OUT/fixtures/search.txt" > "$OUT/t-par-3.fork.txt" 2>"$OUT/t-par-3.fork.err"
if cmp -s "$OUT/t-par-3.baseline.txt" "$OUT/t-par-3.fork.txt" && [ -s "$OUT/t-par-3.fork.txt" ]; then
  result T-PAR-3 "PASS cases=$(grep -c replace-all "$OUT/t-par-3.fork.txt")"
else
  result T-PAR-3 FAIL
fi

# ---- T-PAR-4 (scripted part) ---------------------------------------------------
run_b undo > "$OUT/t-par-4.undo.baseline.txt" 2>/dev/null
run_f undo > "$OUT/t-par-4.undo.fork.txt" 2>/dev/null
u=$(cmp -s "$OUT/t-par-4.undo.baseline.txt" "$OUT/t-par-4.undo.fork.txt" && [ -s "$OUT/t-par-4.undo.fork.txt" ] && echo ok || echo diff)
cli=ok
for args in "--version" "--help" "--list-encodings" "--help-all"; do
  # Expected differences: program name, display name and version number.
  norm() { sed -E -e 's/ledit/PROG/g' -e 's/\bgedit\b/PROG/g' -e 's/Obsidianite/PROG/g' -e 's/Version [0-9.]+/Version N/'; }
  b=$(XDG_DATA_DIRS=$BP/share:$DATA_DIRS GSETTINGS_SCHEMA_DIR=$BP/share/glib-2.0/schemas "$BAPP" $args 2>&1 | norm)
  f=$(XDG_DATA_DIRS=$FP/share:$DATA_DIRS GSETTINGS_SCHEMA_DIR=$FP/share/glib-2.0/schemas "$FAPP" $args 2>&1 | norm)
  printf '%s\n' "$b" > "$OUT/t-par-4.cli${args}.baseline.txt"; printf '%s\n' "$f" > "$OUT/t-par-4.cli${args}.fork.txt"
  [ "$b" = "$f" ] || cli=diff
done
result T-PAR-4 "scripted undo=$u cli=$cli (manual items: audit/parity-checklist.md)"

# ---- T-PAR-5 -----------------------------------------------------------------
mkdir -p "$OUT/t-par-5.baseline" "$OUT/t-par-5.fork"
run_f languages > "$OUT/t-par-5.languages"
: > "$OUT/t-par-5.status"
while read -r lang; do
  [ -n "$lang" ] || continue
  # exit status per language and build (the library aborts on some specs)
  GSETTINGS_BACKEND=memory GSETTINGS_SCHEMA_DIR=$BP/share/glib-2.0/schemas XDG_DATA_DIRS=$BP/share:$DATA_DIRS \
    xvfb-run -a "$OUT/par-baseline" highlight "$OUT/t-par-5.baseline" "$lang" > /dev/null 2>&1 && sb=0 || sb=$?
  GSETTINGS_BACKEND=memory GSETTINGS_SCHEMA_DIR=$FP/share/glib-2.0/schemas XDG_DATA_DIRS=$FP/share:$DATA_DIRS \
    xvfb-run -a "$OUT/par-fork" highlight "$OUT/t-par-5.fork" "$lang" > /dev/null 2>&1 && sf=0 || sf=$?
  echo "$lang baseline_rc=$sb fork_rc=$sf" >> "$OUT/t-par-5.status"
done < "$OUT/t-par-5.languages"
nlang=$(wc -l < "$OUT/t-par-5.languages")
ncrash=$(grep -vc 'baseline_rc=0 fork_rc=0' "$OUT/t-par-5.status" || true)
statusdiff=$(awk '{split($2,a,"=");split($3,b,"="); if (a[2]!=b[2]) n++} END{print n+0}' "$OUT/t-par-5.status")
if diff -r "$OUT/t-par-5.baseline" "$OUT/t-par-5.fork" > "$OUT/t-par-5.diff" && [ "$nlang" -gt 0 ] && [ "$statusdiff" -eq 0 ]; then
  result T-PAR-5 "PASS languages=$nlang identical_tag_ranges=$(ls "$OUT/t-par-5.fork" | wc -l) upstream_library_aborts_in_both=$ncrash"
else
  result T-PAR-5 "FAIL languages=$nlang status_mismatch=$statusdiff (see t-par-5.diff)"
fi
