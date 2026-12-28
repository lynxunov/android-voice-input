# T-PAR-4 parity checklist (gedit 51.1 → gedit-obsidianite 1.0.1)

Scripted items ran on the release candidate against an unmodified gedit 51.1
build of the same dependency set (tests/parity/run-parity.sh, results in
audit/parity/). Manual items need a human tester on a real desktop session;
none of them was signed off during this build session.

| Item | How | Result |
|---|---|---|
| Undo / redo (50 inserts, 20 deletes, 30 undo, 10 redo; text, can-redo, modified) | scripted, `par-harness undo`, outputs compared | PASS (identical) |
| Command-line arguments (`--version`, `--help`, `--help-all`, `--list-encodings`) | scripted, outputs compared after replacing program name, display name and version | PASS (identical after normalization) |
| Open / save round trip (UTF-8, UTF-8 BOM, CRLF, no final newline, UTF-16 LE/BE BOM, ISO-8859-15, mixed endings, empty) | scripted (T-PAR-2), real app over D-Bus | PASS (byte-identical saves) |
| Session restore | — | N/A: gedit 51.1 has no session restore |
| Print and print preview | manual | NOT SIGNED OFF |
| Spell check (plugin: inline checking, language, suggestions) | manual | NOT SIGNED OFF |
| Drag and drop of files onto the window and between tab groups | manual | NOT SIGNED OFF |
| Reopen closed tab, tab groups, move to new window | manual | NOT SIGNED OFF |
| Plugins: file browser, sort, text size, modelines, code comment, draw spaces, word completion, time, doc info, bookmarks, quick highlight, smart spaces | manual | NOT SIGNED OFF |
| Code Comment plugin keeps Ctrl+Shift+M (D-KEY-1) | manual | NOT SIGNED OFF (code path reviewed only) |
| Preferences dialog: every upstream control present and working; Reset All | manual | NOT SIGNED OFF |
| Help (user manual opens in yelp as `help:gedit-obsidianite`) | manual | NOT SIGNED OFF |
| Encodings dialog, Save As with encoding / line ending choice | manual | NOT SIGNED OFF |
| Externally modified file notification and reload | manual | NOT SIGNED OFF |
| Auto-save and backup copies (when enabled) | manual | NOT SIGNED OFF |

Expected, intended differences (not regressions): application name, id, icon,
version, About dialog; the Obsidianite theme is on by default (turn it off in
Preferences → Font & Colors to get the upstream look); recently-used list off
by default; Markdown Preview menu item; large files (≥ 16 MiB or ≥ 250 000 (1.6.0; were 32 MiB / 500 000)
lines) open in the read-only large view instead of the editable view (D-LAZY-1).
