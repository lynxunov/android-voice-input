#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# T-SEC-5: malicious inputs against the real application. For each input the
# editor is started on the file, the relevant feature is triggered over D-Bus (Markdown: rendered live on
# open, then source mode on and off),
# and the main loop must answer a D-Bus call within 5 s of each step (no
# hang); the process must stay alive and its peak RSS (VmHWM) must stay under
# the case's cap.
# Runs inside xvfb-run + dbus-run-session.
# usage: t-sec-5.sh PREFIX OUTDIR SINGLE_LINE_1GIB_FILE [SEC_REGEX_BIN]
set -u
PFX=$1; OUT=$2; BIG=$3; RX=${4:-}
mkdir -p "$OUT"; W=$(mktemp -d)
export XDG_DATA_DIRS=$PFX/share:${XDG_DATA_DIRS:-/usr/share}
export GSETTINGS_SCHEMA_DIR=$PFX/share/glib-2.0/schemas GSETTINGS_BACKEND=memory
ID=org.example.GeditObsidianite; OBJ=/org/example/GeditObsidianite
RES=$OUT/t-sec-5.txt; : > "$RES"; : > "$OUT/actions.txt"
fail=0
alive_call() { # → seconds the main loop needed to answer, or "timeout"
  local t0 t1
  t0=$(date +%s.%N)
  if timeout 5 gdbus call --session --dest $ID --object-path $OBJ/window/1 --method org.gtk.Actions.List > /dev/null 2>&1; then
    t1=$(date +%s.%N); printf '%.2f' "$(echo "$t1 - $t0" | bc)"
  else echo timeout; fi
}
act() { timeout 5 gdbus call --session --dest $ID --object-path $OBJ/window/1 --method org.gtk.Actions.Activate "$1" "[]" "{}" > /dev/null 2>&1; }
run_case() { # name file cap_mib [action]
  local name=$1 file=$2 cap=$3 action=${4:-} pid t0 up=timeout r1 r2 hwm ok=PASS
  t0=$(date +%s.%N)
  "$PFX/bin/ledit" "$file" > "$OUT/app-$name.log" 2>&1 &
  pid=$!
  for i in $(seq 1 20); do
    if timeout 5 gdbus call --session --dest $ID --object-path $OBJ/window/1 --method org.gtk.Actions.List > /dev/null 2>&1; then
      up=$(printf '%.2f' "$(echo "$(date +%s.%N) - $t0" | bc)"); break; fi
    sleep 0.25
  done
  sleep 1; r1=$(alive_call)
  if [ -n "$action" ]; then
    # Markdown is rendered live on open; the action (source mode) is switched
    # on and off again, which re-renders the document
    act "$action"; sleep 0.5; act "$action"; sleep 0.5
    # the action must have been enabled and its state be off again
    st=$(timeout 5 gdbus call --session --dest $ID --object-path $OBJ/window/1 --method org.gtk.Actions.Describe "$action" 2>&1)
    echo "$name describe($action): $st" >> "$OUT/actions.txt"
    case "$st" in *"(true, signature '', [<false>])"*) ;; *) ok=FAIL ;; esac
  fi
  r2=$(alive_call)
  sleep 1
  command -v import > /dev/null && import -window root "$OUT/shot-$name.png" 2>/dev/null
  hwm=$(awk '/VmHWM/ {print int($2/1024)}' /proc/$pid/status 2>/dev/null || echo dead)
  kill -0 $pid 2>/dev/null || ok=FAIL
  [ "$up" = timeout ] && ok=FAIL
  case "$up" in timeout) ;; *) [ "$(echo "$up > 5" | bc)" = 1 ] && ok=FAIL ;; esac
  [ "$r1" = timeout ] || [ "$r2" = timeout ] && ok=FAIL
  [ "$hwm" = dead ] || [ "$hwm" -gt "$cap" ] && ok=FAIL
  timeout 5 gdbus call --session --dest $ID --object-path $OBJ --method org.gtk.Actions.Activate quit "[]" "{}" > /dev/null 2>&1
  for i in $(seq 1 20); do kill -0 $pid 2>/dev/null || break; sleep 0.25; done
  kill -9 $pid 2>/dev/null; wait $pid 2>/dev/null
  [ "$ok" = FAIL ] && fail=1
  echo "$ok $name window_responsive_after_s=$up answer_s=$r1 after_action_s=$r2 action=${action:-none} peak_rss_mib=$hwm cap_mib=$cap" | tee -a "$RES"
}

# inputs
python3 -I - "$W" <<'PY'
import sys, os
w = sys.argv[1]
with open(os.path.join(w, 'nest-quote.md'), 'w') as f:
    f.write('> ' * 10000 + 'deep\n')
with open(os.path.join(w, 'nest-list.md'), 'w') as f:
    # 10 000 nested list items on one line ("- - - … x"), and ordered ones
    f.write('- ' * 10000 + 'x\n\n' + '1. ' * 10000 + 'y\n')
with open(os.path.join(w, 'nest-emph.md'), 'w') as f:
    f.write('*' * 10000 + 'x' + '*' * 10000 + '\n' + '[' * 10000 + 'y' + ']' * 10000 + '\n')
# 1.1.0: objects drawn by the preview
with open(os.path.join(w, 'md-math.md'), 'w') as f:
    # deep \\frac nesting, \\left without end, huge matrix, 2 000 inline formulas
    f.write('$$' + '\\frac{' * 5000 + 'x' + '}' * 5000 + '$$\n\n')
    f.write('$$' + '\\left(' * 3000 + 'y$$\n\n')
    f.write('$$\\begin{matrix}' + ('&'.join(['a'] * 200) + '\\\\') * 200 + '\\end{matrix}$$\n\n')
    f.write(' '.join('$x^{%d}$' % i for i in range(2000)) + '\n')
with open(os.path.join(w, 'md-table.md'), 'w') as f:
    # wider and longer than the table limits (64 columns, 4 096 rows)
    f.write('|' + '|'.join('h%d' % i for i in range(100)) + '|\n')
    f.write('|' + '|'.join('-' for i in range(100)) + '|\n')
    for r in range(6000):
        f.write('|' + '|'.join('c' for i in range(100)) + '|\n')
with open(os.path.join(w, 'md-css.md'), 'w') as f:
    # 20 000 CSS rules, 5 000 styled spans, a 4 000-item front matter
    f.write('---\n' + ''.join('k%d: [%s]\n' % (i, ', '.join(['v'] * 20)) for i in range(4000)) + '---\n')
    f.write('<style>\n' + ''.join('.c%d h1 strong { color: #%06x; font-size: 300%%; }\n' % (i, i) for i in range(20000)) + '</style>\n')
    # (5 lines of 1 000: since 1.2.0 a line over 256 KiB shows the document as source)
    for k in range(5):
        f.write(''.join('<span class="c%d" style="color:red;background:url(x)">s</span>' % i for i in range(k * 1000, k * 1000 + 1000)) + '\n')
with open(os.path.join(w, 'md-callout.md'), 'w') as f:
    f.write('> [!note] ' * 2000 + 'deep\n\n')
    f.write(''.join('> [!tip]- t%d\n> body\n\n' % i for i in range(3000)))
# 1.2.0: elements revealed by the cursor, lazy lines, images looked up in a vault
with open(os.path.join(w, 'md-links.md'), 'w') as f:
    f.write('See ' + ' '.join('[l%d](https://x.org/%d)' % (i, i) for i in range(5000)) + '\n\n')
    f.write(''.join('- [ ] task %d [link](u%d) [[w%d]]\n' % (i, i, i) for i in range(20000)))
with open(os.path.join(w, 'md-lazy.md'), 'w') as f:
    f.write(''.join('- item %d\n**bold %d** and *em* [l](u)\n\n' % (i, i) for i in range(20000)))
    f.write('> ' * 3000 + 'q\n' + ''.join('**lazy %d** ' % i for i in range(5000)) + '\n')
vault = os.path.join(w, 'vault')
os.makedirs(os.path.join(vault, '.obsidian'))
with open(os.path.join(vault, '.obsidian', 'app.json'), 'w') as f:
    f.write('{"attachmentFolderPath": "../../../../etc"}')
for d in range(50):
    p = os.path.join(vault, *['d%d' % k for k in range(d % 12)], 'x%d' % d)
    os.makedirs(p, exist_ok=True)
    for i in range(700):
        open(os.path.join(p, 'f%d.png' % i), 'w').close()
with open(os.path.join(vault, 'md-images.md'), 'w') as f:
    f.write(''.join('![[missing-%d.png]]\n![](sub/m%d.png)\n![[f%d.png]]\n' % (i, i, i % 700) for i in range(3000)))
with open(os.path.join(w, 'md-long-line.md'), 'w') as f:
    # one line of 580 KB (20 000 links): shown as source (D-MD-25)
    f.write('See ' + ' '.join('[l%d](https://x.org/%d)' % (i, i) for i in range(20000)) + '\n')
with open(os.path.join(w, 'invalid-utf8.txt'), 'wb') as f:
    f.write(b'valid start\n' + bytes(range(128, 256)) * 400 + b'\n\xc3\x28 \xa0\xa1 \xe2\x28\xa1 \xf0\x28\x8c\xbc\n')
PY
ln -s /dev/zero "$W/zero-link.txt"
mkfifo "$W/fifo.txt"

run_case single-line-1GiB "$BIG" 200
run_case md-nesting-quote-10k "$W/nest-quote.md" 512 markdown-source-mode
run_case md-nesting-list-10k "$W/nest-list.md" 512 markdown-source-mode
run_case md-nesting-inline-10k "$W/nest-emph.md" 512 markdown-source-mode
run_case md-math-1.1 "$W/md-math.md" 512 markdown-source-mode
run_case md-table-1.1 "$W/md-table.md" 512 markdown-source-mode
run_case md-css-1.1 "$W/md-css.md" 512 markdown-source-mode
run_case md-callout-1.1 "$W/md-callout.md" 512 markdown-source-mode
run_case md-links-1.2 "$W/md-links.md" 512 markdown-source-mode
run_case md-lazy-1.2 "$W/md-lazy.md" 512 markdown-source-mode
run_case md-images-1.2 "$W/vault/md-images.md" 512 markdown-source-mode
run_case md-long-line-1.2 "$W/md-long-line.md" 512 markdown-source-mode
run_case invalid-utf8 "$W/invalid-utf8.txt" 256
run_case dev-zero-symlink "$W/zero-link.txt" 512
( sleep 30; exec 3>"$W/fifo.txt"; ) > /dev/null 2>&1 &
run_case fifo "$W/fifo.txt" 256
kill %1 2>/dev/null

if [ -n "$RX" ]; then
  "$RX" 65536 > "$OUT/sec-regex.txt" 2>&1
  worst=$(awk '{for(i=1;i<=NF;i++) if ($i ~ /^seconds=/) {split($i,a,"="); if (a[2]>m) m=a[2]}} END {print m+0}' "$OUT/sec-regex.txt")
  ok=PASS; [ "$(echo "$worst > 5" | bc)" = 1 ] && { ok=FAIL; fail=1; }
  grep -F 'pattern=a+!$' "$OUT/sec-regex.txt" | grep -q 'found=1' || { ok=FAIL; fail=1; }
  echo "$ok catastrophic-regex worst_s=$worst (see sec-regex.txt)" | tee -a "$RES"
fi
rm -rf "$W"
[ $fail = 0 ] && echo "T-SEC-5 PASS" | tee -a "$RES" || echo "T-SEC-5 FAIL" | tee -a "$RES"
exit $fail
