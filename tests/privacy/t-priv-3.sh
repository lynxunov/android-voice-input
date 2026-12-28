#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# T-PRIV-3: socket trace of a full application session. Every connect/sendto/
# sendmsg must use AF_UNIX (X11, D-Bus, AT-SPI) or AF_NETLINK (kernel); any
# AF_INET/AF_INET6 address fails the test. The session opens a Markdown file
# full of remote references (images, links, raw HTML, autolinks), shows the
# preview, opens a large file, searches it and quits.
# Runs inside xvfb-run + dbus-run-session. usage: t-priv-3.sh PREFIX OUTDIR
set -u
PFX=$1; OUT=$2; mkdir -p "$OUT"
export XDG_DATA_DIRS=$PFX/share:${XDG_DATA_DIRS:-/usr/share}
export GSETTINGS_SCHEMA_DIR=$PFX/share/glib-2.0/schemas GSETTINGS_BACKEND=memory
export HOME=$(mktemp -d) XDG_RUNTIME_DIR=$(mktemp -d); chmod 700 "$XDG_RUNTIME_DIR"
DOCS=$(mktemp -d)
ID=org.example.GeditObsidianite; OBJ=/org/example/GeditObsidianite
act() { gdbus call --session --dest $ID --object-path "$1" --method org.gtk.Actions.Activate "$2" "${3:-[]}" "{}" > /dev/null 2>&1; }
cat > "$DOCS/remote.md" <<'MD'
---
cover: https://example.com/cover.png
links: [https://example.com/a, "[[https://example.com/b]]"]
---
# Remote references

<style>
@import url("https://example.org/import.css");
@font-face { font-family: X; src: url(https://example.org/f.woff2); }
h1 { background: url(https://example.org/h1.png); color: red; }
.c { background-image: url('//example.net/c.png'); }
</style>
<span class="c" style="background:url(https://example.org/span.png); font-family: url(https://x.example)">styled</span>
![[https://example.com/embed.png]] ![[remote.png|300]] [[https://example.com/wiki]]
$\href{https://example.com/m}{x} + \url{https://example.com/u} + \includegraphics{https://example.com/i.png}$

![remote png](https://example.com/a.png) ![remote http](http://192.0.2.1/b.gif)
![protocol-relative](//example.net/c.png) ![data](data:image/png;base64,iVBORw0KGgo=)

<img src="https://example.org/tracker.gif"> <iframe src="https://example.org/"></iframe>
<link rel="stylesheet" href="https://example.org/s.css">

[https link](https://example.com/) [mailto](mailto:a@example.com) www.example.com https://example.com/auto

[ref]: https://example.com/ref "title"
[x][ref] ![img ref][ref]
MD
seq 1 700000 > "$DOCS/big.txt"
"$PFX/bin/ledit" --version > /dev/null
# Remote GIO locations would be fetched by the GVFS daemons, not by the
# editor process: record every session-bus message that mentions a remote URI.
dbus-monitor --session > "$OUT/dbus-monitor.log" 2>&1 &
mon=$!
strace -f -qq -e trace=connect,sendto,sendmsg -o "$OUT/connect.log" \
  "$PFX/bin/ledit" "$DOCS/remote.md" > "$OUT/app-t-priv-3.log" 2>&1 &
pid=$!
for i in $(seq 1 60); do gdbus introspect --session --dest $ID --object-path $OBJ/window/1 > /dev/null 2>&1 && break; sleep 0.5; done
sleep 1
act $OBJ/window/1 markdown-source-mode; act $OBJ/window/1 markdown-source-mode; sleep 2
"$PFX/bin/ledit" "$DOCS/big.txt" >> "$OUT/app-t-priv-3.log" 2>&1; sleep 3
act $OBJ/window/1 goto-line; sleep 1
act $OBJ/window/1 markdown-source-mode; act $OBJ/window/1 markdown-source-mode; sleep 1
act $OBJ quit; sleep 2
for i in $(seq 1 20); do kill -0 $pid 2>/dev/null || break; sleep 0.5; done
kill $pid 2>/dev/null; wait $pid 2>/dev/null

kill $mon 2>/dev/null; wait $mon 2>/dev/null
remote_dbus=$(grep -iE '(https?|ftp|davs?|smb|sftp)://' "$OUT/dbus-monitor.log" | grep -vc 'dbus/1.0/introspect.dtd')
total=$(grep -cE 'connect\(|sendto\(|sendmsg\(' "$OUT/connect.log")
grep -oE 'sa_family=AF_[A-Z0-9]+' "$OUT/connect.log" | sort | uniq -c > "$OUT/connect.families"
bad=$(grep -E 'sa_family=AF_INET6?\b' "$OUT/connect.log" | wc -l)
{
  echo "T-PRIV-3 socket trace (strace -f connect,sendto,sendmsg)"
  echo "syscalls traced: $total"
  echo "address families:"; cat "$OUT/connect.families"
  echo "AF_INET/AF_INET6 calls: $bad"
  echo "session-bus messages naming a remote URI (GVFS): $remote_dbus"
  if [ "$total" -gt 0 ] && [ "$bad" -eq 0 ] && [ "$remote_dbus" -eq 0 ]; then echo "T-PRIV-3 PASS"; else echo "T-PRIV-3 FAIL"; fi
} | tee "$OUT/t-priv-3.txt"
[ "$bad" -eq 0 ] && [ "$total" -gt 0 ] && [ "$remote_dbus" -eq 0 ]
