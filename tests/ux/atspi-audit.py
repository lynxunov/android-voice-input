#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""T-UX-1: walk the AT-SPI tree of a running application and report
actionable widgets that have no accessible name, plus the focus chain.

usage: atspi-audit.py APP_NAME OUT.json   (run with the system python3 + gi)
"""
import json
import sys
import gi
gi.require_version('Atspi', '2.0')
from gi.repository import Atspi

ACTIONABLE = {
    Atspi.Role.PUSH_BUTTON, Atspi.Role.TOGGLE_BUTTON, Atspi.Role.CHECK_BOX,
    Atspi.Role.RADIO_BUTTON, Atspi.Role.MENU_ITEM, Atspi.Role.CHECK_MENU_ITEM,
    Atspi.Role.RADIO_MENU_ITEM, Atspi.Role.ENTRY, Atspi.Role.PASSWORD_TEXT,
    Atspi.Role.COMBO_BOX, Atspi.Role.SPIN_BUTTON, Atspi.Role.SLIDER,
    Atspi.Role.PAGE_TAB, Atspi.Role.TEXT, Atspi.Role.SCROLL_BAR,
}

def name_of(acc):
    try:
        n = acc.get_name() or ''
        if n.strip():
            return n
        # labelled-by relation counts as a name
        for rel in acc.get_relation_set() or []:
            if rel.get_relation_type() == Atspi.RelationType.LABELLED_BY and rel.get_n_targets() > 0:
                t = rel.get_target(0).get_name()
                if t and t.strip():
                    return t
    except Exception:
        pass
    return ''

def walk(acc, path, out, depth=0):
    if acc is None or depth > 60:
        return
    try:
        role = acc.get_role()
        states = acc.get_state_set()
        showing = states.contains(Atspi.StateType.SHOWING)
        focusable = states.contains(Atspi.StateType.FOCUSABLE)
    except Exception:
        return
    if showing and role in ACTIONABLE:
        out.append({'path': path, 'role': acc.get_role_name(), 'name': name_of(acc), 'focusable': focusable})
    try:
        n = acc.get_child_count()
    except Exception:
        n = 0
    for i in range(min(n, 2000)):
        try:
            child = acc.get_child_at_index(i)
        except Exception:
            continue
        walk(child, f'{path}/{i}', out, depth + 1)

def main():
    app_name, out_path = sys.argv[1], sys.argv[2]
    desktop = Atspi.get_desktop(0)
    app = None
    for i in range(desktop.get_child_count()):
        c = desktop.get_child_at_index(i)
        if c is not None and (c.get_name() or '') == app_name:
            app = c
    if app is None:
        print('application not found on the AT-SPI bus:', app_name)
        return 2
    items = []
    walk(app, app_name, items)
    unnamed = [x for x in items if not x['name']]
    report = {'app': app_name, 'actionable_showing': len(items), 'unnamed': unnamed,
              'focusable': sum(1 for x in items if x['focusable'])}
    with open(out_path, 'w') as f:
        json.dump(report, f, indent=1)
    print(f"actionable={len(items)} unnamed={len(unnamed)}")
    for x in unnamed:
        print('UNNAMED', x['role'], x['path'])
    return 0 if not unnamed else 1

sys.exit(main())
