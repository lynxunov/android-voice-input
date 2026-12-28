#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Runs inside xvfb-run + dbus-run-session. usage: run-atspi.sh PREFIX OUTDIR
set -u
PFX=$1; OUT=$2; mkdir -p "$OUT"
HERE=$(cd "$(dirname "$0")" && pwd)
export XDG_DATA_DIRS=$PFX/share:${XDG_DATA_DIRS:-/usr/share}
export GSETTINGS_SCHEMA_DIR=$PFX/share/glib-2.0/schemas GSETTINGS_BACKEND=memory
export HOME=$(mktemp -d) XDG_RUNTIME_DIR=$(mktemp -d); chmod 700 "$XDG_RUNTIME_DIR"
export GTK_MODULES=gail:atk-bridge
ID=org.example.GeditObsidianite; OBJ=/org/example/GeditObsidianite
/usr/libexec/at-spi-bus-launcher --launch-immediately > /dev/null 2>&1 &
sleep 1
printf '# Title\n\ntext\n' > "$OUT/a.md"
seq 1 600000 > "$OUT/big.txt"
"$PFX/bin/ledit" "$OUT/a.md" > "$OUT/app.log" 2>&1 &
pid=$!
for i in $(seq 1 40); do gdbus introspect --session --dest $ID --object-path $OBJ/window/1 > /dev/null 2>&1 && break; sleep 0.5; done
sleep 2
# Markdown is rendered live in the editor view on open (no extra pane)
/usr/bin/python3.12 "$HERE/atspi-audit.py" ledit "$OUT/atspi-markdown.json"; r1=$?
# the Preferences dialog (its first page) — 1.1.0
gdbus call --session --dest $ID --object-path $OBJ --method org.gtk.Actions.Activate preferences "[]" "{}" > /dev/null 2>&1; sleep 3
/usr/bin/python3.12 "$HERE/atspi-audit.py" ledit "$OUT/atspi-prefs.json"; r3=$?
"$PFX/bin/ledit" "$OUT/big.txt" >> "$OUT/app.log" 2>&1; sleep 3
/usr/bin/python3.12 "$HERE/atspi-audit.py" ledit "$OUT/atspi-large.json"; r2=$?
gdbus call --session --dest $ID --object-path $OBJ --method org.gtk.Actions.Activate quit "[]" "{}" > /dev/null 2>&1
sleep 1; kill $pid 2>/dev/null
echo "ATSPI_DONE markdown_rc=$r1 prefs_rc=$r3 large_rc=$r2"
[ "$r1" -eq 0 ] && [ "$r2" -eq 0 ] && [ "$r3" -eq 0 ]
