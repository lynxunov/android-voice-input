#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Runs inside xvfb-run + dbus-run-session.
# usage: roundtrip-one.sh APP APP_ID PREFIX FILE
# Opens FILE in the app, activates win.save over D-Bus, quits.
set -u
APP=$1; ID=$2; PFX=$3; FILE=$4
OBJ=/${ID//.//}
export XDG_DATA_DIRS=$PFX/share:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}
export GSETTINGS_SCHEMA_DIR=$PFX/share/glib-2.0/schemas
export GSETTINGS_BACKEND=memory
export HOME=$(mktemp -d)
export XDG_RUNTIME_DIR=$(mktemp -d); chmod 700 "$XDG_RUNTIME_DIR"
actions() { gdbus call --session --dest "$ID" --object-path "$1" --method org.gtk.Actions.DescribeAll 2>/dev/null; }
"$APP" "$FILE" > "$FILE.app.log" 2>&1 &
pid=$!
# wait until the window exists and 'save' is enabled (document loaded)
for i in $(seq 1 60); do
  actions "$OBJ/window/1" | grep -q "'save': (true" && break
  sleep 0.5
done
before=$(stat -c '%i %Y %s' "$FILE" 2>/dev/null)
gdbus call --session --dest "$ID" --object-path "$OBJ/window/1" --method org.gtk.Actions.Activate save "[]" "{}" >/dev/null 2>&1
# wait for the save to finish: 'save' enabled again and file rewritten
for i in $(seq 1 40); do
  sleep 0.25
  now=$(stat -c '%i %Y %s' "$FILE" 2>/dev/null)
  [ "$now" != "$before" ] && actions "$OBJ/window/1" | grep -q "'save': (true" && break
done
gdbus call --session --dest "$ID" --object-path "$OBJ" --method org.gtk.Actions.Activate quit "[]" "{}" >/dev/null 2>&1
for i in $(seq 1 20); do kill -0 $pid 2>/dev/null || break; sleep 0.25; done
kill $pid 2>/dev/null; wait $pid 2>/dev/null
exit 0
