#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# T-PRIV-4: a normal session leaves no recently-used, backup or temp files
# outside allowed locations, and leftovers are 0600.
# Runs inside xvfb-run + dbus-run-session. usage: t-priv-4.sh PREFIX OUTDIR
set -u
PFX=$1; OUT=$2; mkdir -p "$OUT"
export XDG_DATA_DIRS=$PFX/share:${XDG_DATA_DIRS:-/usr/share}
export GSETTINGS_SCHEMA_DIR=$PFX/share/glib-2.0/schemas GSETTINGS_BACKEND=memory
export HOME=$(mktemp -d) XDG_RUNTIME_DIR=$(mktemp -d); chmod 700 "$XDG_RUNTIME_DIR"
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME
DOCS=$(mktemp -d); TMPREF=$(mktemp -d)
ID=org.example.GeditObsidianite; OBJ=/org/example/GeditObsidianite
act() { gdbus call --session --dest $ID --object-path "$1" --method org.gtk.Actions.Activate "$2" "[]" "{}" > /dev/null 2>&1; }
printf '# notes\n\nsome *markdown*\n' > "$DOCS/notes.md"
printf 'plain text\n' > "$DOCS/plain.txt"
seq 1 700000 > "$DOCS/big.txt"
# another application's history must survive untouched
mkdir -p "$HOME/.local/share"
cat > "$HOME/.local/share/recently-used.xbel" <<'XBEL'
<?xml version="1.0" encoding="UTF-8"?>
<xbel version="1.0"
      xmlns:bookmark="http://www.freedesktop.org/standards/desktop-bookmarks"
      xmlns:mime="http://www.freedesktop.org/standards/shared-mime-info"
>
  <bookmark href="file:///srv/other-app/report.pdf" added="2026-12-01T10:00:00.000000Z" modified="2026-12-01T10:00:00.000000Z" visited="2026-12-01T10:00:00.000000Z">
    <info>
      <metadata owner="http://freedesktop.org">
        <mime:mime-type type="application/pdf"/>
        <bookmark:applications>
          <bookmark:application name="other-app" exec="&apos;other-app %u&apos;" modified="2026-12-01T10:00:00.000000Z" count="1"/>
        </bookmark:applications>
      </metadata>
    </info>
  </bookmark>
</xbel>
XBEL
XBEL_SHA=$(sha256sum < "$HOME/.local/share/recently-used.xbel")
touch "$TMPREF/ref"; sleep 1
"$PFX/bin/ledit" "$DOCS/notes.md" > "$OUT/app.log" 2>&1 &
pid=$!
for i in $(seq 1 40); do gdbus introspect --session --dest $ID --object-path $OBJ/window/1 > /dev/null 2>&1 && break; sleep 0.5; done
sleep 1
act $OBJ/window/1 markdown-source-mode; act $OBJ/window/1 markdown-source-mode; sleep 1
act $OBJ/window/1 save; sleep 1
"$PFX/bin/ledit" "$DOCS/plain.txt" >> "$OUT/app.log" 2>&1; sleep 1
act $OBJ/window/1 save; sleep 1
"$PFX/bin/ledit" "$DOCS/big.txt" >> "$OUT/app.log" 2>&1; sleep 2
act $OBJ quit; sleep 2
kill $pid 2>/dev/null; wait $pid 2>/dev/null

{
  echo "# files created or modified during the session"
  for d in "$HOME" "$XDG_RUNTIME_DIR" "$DOCS" /tmp /var/tmp; do
    find "$d" -xdev -newer "$TMPREF/ref" -type f -not -path "$TMPREF/*" -not -path "$OUT/*" -printf '%m %u %p\n' 2>/dev/null
  done
} | sort -u -k3 | sed -e "s|$HOME|\$HOME|" -e "s|$XDG_RUNTIME_DIR|\$XDG_RUNTIME_DIR|" -e "s|$DOCS|\$DOCS|" | sort -k3 > "$OUT/t-priv-4.files"

fail=0
# recently-used list (default: off): no entry for our documents, and the
# other application's history is intact.
X="$HOME/.local/share/recently-used.xbel"
grep -q "$DOCS" "$X" && { echo "FAIL documents added to recently-used.xbel"; fail=1; }
grep -q 'file:///srv/other-app/report.pdf' "$X" || { echo "FAIL other application's history lost"; fail=1; }
[ "$(sha256sum < "$X")" = "$XBEL_SHA" ] && echo "recently-used.xbel unchanged" || echo "NOTE recently-used.xbel rewritten by GTK (entries checked above)"
# app state files are 0600 and inside the app's own dirs
while read -r mode user path; do
  case "$path" in
    '$HOME/.config/ledit/'*|'$HOME/.local/share/ledit/'*)
      [ "$mode" = 600 ] || { echo "FAIL $path mode $mode"; fail=1; } ;;
    '$DOCS/'*) ;;                                   # the documents themselves (saved by the user)
    '$HOME/.local/share/recently-used.xbel') ;;     # checked above
    '$XDG_RUNTIME_DIR/'*) ;;                        # runtime dir (tmpfs, per user)
    '$HOME/.cache/fontconfig/'*) ;;                 # fontconfig cache (toolkit, not app data)
    '$HOME/.config/enchant/'*)                      # spell plugin: enchant personal word lists (upstream)
      echo "NOTE enchant personal dictionary $path ($mode): library-managed, not temp/backup/recent" ;;
    *) echo "FAIL unexpected file: $path ($mode)"; fail=1 ;;
  esac
done < <(grep -v '^#' "$OUT/t-priv-4.files")
# no backup or temp leftovers next to the documents
ls -A "$DOCS" | grep -vE '^(notes\.md|plain\.txt|big\.txt)$' && { echo "FAIL leftovers in document dir"; fail=1; }
cat "$OUT/t-priv-4.files"; [ -f "$HOME/.local/share/recently-used.xbel" ] && cp "$HOME/.local/share/recently-used.xbel" "$OUT/recently-used.xbel"
[ $fail -eq 0 ] && echo "T-PRIV-4 PASS" || echo "T-PRIV-4 FAIL"
