#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 ledit contributors
# SPDX-License-Identifier: GPL-2.0-or-later
"""T-UX-2: keybinding conflict audit.

Collects the accelerators declared in the source tree (application and
plugin accelerators, GtkSourceView key bindings of the widget sources when
given) and reports every key combination bound to more than one action.
Known, intended overlaps are listed in INTENDED with the reason; anything
else is an unintended conflict (exit status 1).

usage: keybinding-audit.py SRC_DIR [GTKSOURCEVIEW_SRC_DIR] > report.txt
"""
import os
import re
import sys
from collections import defaultdict

ACCEL_CALL = re.compile(r'add_accelerator\s*\(\s*[^,]+,\s*"([^"]+)"\s*,\s*"([^"]+)"\s*\)')
SET_ACCELS = re.compile(r'gtk_application_set_accels_for_action\s*\(\s*[^,]+,\s*"([^"]+)"\s*,\s*([^;]+?)\)\s*;', re.S)
ARRAY_ITEM = re.compile(r'accels\[0\]\s*=\s*"([^"]+)"\s*;\s*\n\s*(?:accels\[1\]\s*=\s*NULL;\s*\n\s*)?gtk_application_set_accels_for_action\s*\(\s*\w+\s*,\s*"([^"]+)"')
STATIC_ARRAY = re.compile(r'static const gchar \* const (\w+)\[\]\s*=\s*\{([^}]*)\}')
BINDING = re.compile(r'gtk_binding_entry_add_signal\s*\(\s*\w+\s*,\s*GDK_KEY_(\w+)\s*,\s*([^,]+?)\s*,\s*"([^"]+)"')

# (combination, frozenset of actions) → reason
INTENDED = {
    ('<primary><shift>m', frozenset({'win.markdown-source-mode', 'win.code-comment-plugin-uncomment'})):
        'D-KEY-1: resolved at runtime; the Markdown source mode drops Ctrl+Shift+M while the '
        'Code Comment plugin is loaded (gedit-app.c obs_update_markdown_accels), so only one '
        'action holds it at any time. Ctrl+Alt+M always toggles the source mode.',
}

def norm(accel):
    a = accel.strip().lower().replace('<control>', '<primary>').replace('<ctrl>', '<primary>')
    mods = sorted(re.findall(r'<[a-z]+>', a))
    key = re.sub(r'<[a-z]+>', '', a)
    return ''.join(mods) + key

def norm_binding(key, mods):
    m = []
    if 'CONTROL' in mods:
        m.append('<primary>')
    if 'SHIFT' in mods:
        m.append('<shift>')
    if 'MOD1' in mods:
        m.append('<alt>')
    return ''.join(sorted(m)) + key.lower()

def scan(root, table, widget=False):
    for dirpath, _, files in os.walk(root):
        for fn in files:
            if not fn.endswith('.c'):
                continue
            path = os.path.join(dirpath, fn)
            text = open(path, encoding='utf-8', errors='replace').read()
            rel = os.path.relpath(path, root)
            for m in ACCEL_CALL.finditer(text):
                table[norm(m.group(2))].add((m.group(1), rel))
            for m in ARRAY_ITEM.finditer(text):
                table[norm(m.group(1))].add((m.group(2), rel))
            arrays = {n: re.findall(r'"([^"]+)"', body) for n, body in STATIC_ARRAY.findall(text)}
            for m in SET_ACCELS.finditer(text):
                # third argument: an array name, or a conditional between arrays
                for name in re.findall(r'\w+', m.group(2)):
                    for accel in arrays.get(name, []):
                        table[norm(accel)].add((m.group(1), rel))
            if widget:
                for m in BINDING.finditer(text):
                    table[norm_binding(m.group(1), m.group(2))].add(('widget:' + m.group(3), rel))

def main():
    table = defaultdict(set)
    scan(sys.argv[1], table)
    widget_table = defaultdict(set)
    if len(sys.argv) > 2:
        scan(sys.argv[2], widget_table, widget=True)

    unintended = 0
    print('# accelerators: %d combinations' % len(table))
    for combo in sorted(table):
        actions = frozenset(a for a, _ in table[combo])
        users = sorted(table[combo])
        shadow = sorted(widget_table.get(combo, []))
        line = '%-28s %s' % (combo, ', '.join(f'{a} ({f})' for a, f in users))
        if shadow:
            line += '   [also widget binding: ' + ', '.join(a for a, _ in shadow) + ']'
        print(line)
        if len(actions) > 1:
            reason = INTENDED.get((combo, actions))
            if reason:
                print('    INTENDED:', reason)
            else:
                print('    CONFLICT')
                unintended += 1
    print('UNINTENDED_CONFLICTS=%d' % unintended)
    return 0 if unintended == 0 else 1

sys.exit(main())
