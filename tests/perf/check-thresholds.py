#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare the T-PERF results in a run-perf.sh output directory with the
locked thresholds in tests/thresholds.toml. Prints one line per criterion and
exits 1 if any fails.  usage: check-thresholds.py THRESHOLDS.toml PERFDIR"""
import json, os, statistics, sys
try:
    import tomllib  # Python >= 3.11
except ImportError:  # Python 3.10 (Ubuntu 22.04): apt install python3-tomli
    import tomli as tomllib

th = tomllib.load(open(sys.argv[1], 'rb'))
d = sys.argv[2]
fails = 0

def res(name, ok, text):
    global fails
    fails += 0 if ok else 1
    print('%s %s %s' % (name, 'PASS' if ok else 'FAIL', text))

views = {os.path.basename(j['file']): j for j in map(json.loads, open(os.path.join(d, 'large-view.jsonl')))}
gib = views['mixed-1GiB.txt']
app = {r['command']: r for r in json.load(open(os.path.join(d, 't-perf-1-app.json')))['results']}['ledit-1GiB']
hwm = lambda f: statistics.median(int(x) for x in open(os.path.join(d, f)) if x.strip())

v = app['mean'] * 1000
res('T-PERF-1', v <= th['t-perf-1']['locked_ms'], 'app exec->document %.0f ms (locked %d)' % (v, th['t-perf-1']['locked_ms']))
v = max(gib['rss_peak_kib'], hwm('hwm-ledit-mixed-1GiB.txt.txt')) / 1024
res('T-PERF-2', v <= th['t-perf-2']['locked_mib'], 'peak RSS %.0f MiB (locked %d)' % (v, th['t-perf-2']['locked_mib']))
v = max(j['key_p99_ms'] for j in views.values())
res('T-PERF-3', v <= th['t-perf-3']['locked_ms'], 'key p99, worst corpus file %.2f ms (locked %g)' % (v, th['t-perf-3']['locked_ms']))
v = max(j['frame_p95_ms'] for j in views.values())
res('T-PERF-4', v <= th['t-perf-4']['locked_ms'], 'frame p95, worst corpus file %.2f ms (locked %g)' % (v, th['t-perf-4']['locked_ms']))
st = {r['command']: r['mean'] for r in json.load(open(os.path.join(d, 't-perf-5-startup.json')))['results']}
ds = (st['ledit'] / st['gedit-51.1'] - 1) * 100
dr = (hwm('hwm-ledit-ordinary.c.txt') / hwm('hwm-gedit-ordinary.c.txt') - 1) * 100
t5 = th['t-perf-5']
res('T-PERF-5', ds <= t5['max_startup_regression_pct'] and dr <= t5['max_rss_regression_pct'],
    'startup %+.1f %% (max %g), RSS %+.1f %% (max %g)' % (ds, t5['max_startup_regression_pct'], dr, t5['max_rss_regression_pct']))
opened = all(f in views for f in th['t-perf-6']['files'])
saves = [l.split()[0] for l in open(os.path.join(d, 't-perf-6-save.txt')) if l.strip()]
res('T-PERF-6', opened and saves and all(s == 'PASS' for s in saves),
    'opened %d/%d corpus files, saves %d/%d' % (sum(f in views for f in th['t-perf-6']['files']), len(th['t-perf-6']['files']),
                                              saves.count('PASS'), len(saves)))
sys.exit(1 if fails else 0)
