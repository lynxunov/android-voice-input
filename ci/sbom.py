#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 ledit contributors
# SPDX-License-Identifier: GPL-2.0-or-later
"""CycloneDX 1.5 SBOM for a ledit build.

Components:
  * pinned source dependencies from deps.lock (sha256, download URL, patches);
  * runtime shared libraries the built binaries link to, resolved to Debian
    packages (dpkg) when ldd and dpkg-query are available.

Deterministic: sorted output, timestamp from SOURCE_DATE_EPOCH, serial number
derived from the content.

usage: sbom.py SRC_DIR BUILD_DIR OUT.json
"""
import datetime
import hashlib
import json
import os
import re
import subprocess
import sys
import uuid

def run(cmd):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, check=False).stdout
    except FileNotFoundError:
        return ''

def deps_lock(src):
    comps = []
    for line in open(os.path.join(src, 'deps.lock'), encoding='utf-8'):
        if not line.strip() or line.lstrip().startswith('#') or line.startswith('name'):
            continue
        f = line.split()
        if len(f) < 4:
            continue
        name, ver, sha, url = f[:4]
        patches = f[4:]
        c = {
            'type': 'library',
            'bom-ref': f'src:{name}@{ver}',
            'name': name,
            'version': ver,
            'hashes': [{'alg': 'SHA-256', 'content': sha}],
            'purl': f'pkg:generic/{name}@{ver}?download_url={url}',
            'externalReferences': [{'type': 'distribution', 'url': url}],
            'scope': 'required',
        }
        if name == 'cmark-gfm':
            c['licenses'] = [{'license': {'id': 'BSD-2-Clause'}}]
            c['description'] = 'Statically linked into libgedit-51.so'
        elif name == 'gedit-upstream':
            c['licenses'] = [{'license': {'id': 'GPL-2.0-or-later'}}]
            c['description'] = 'Upstream base of the fork (tag 51.1)'
        else:
            c['licenses'] = [{'license': {'id': 'LGPL-3.0-or-later' if 'tepl' in name or 'amtk' in name or 'gfls' in name else 'LGPL-2.1-or-later'}}]
            c['description'] = 'Built from source'
        if patches:
            diffs = []
            for p in patches:
                text = open(os.path.join(src, p), encoding='utf-8').read()
                diffs.append({'type': 'unofficial', 'diff': {'text': {'contentType': 'text/x-diff', 'content': text}}})
            c['pedigree'] = {'patches': diffs}
        comps.append(c)
    return comps

def linked_packages(build):
    targets = []
    for root, _, files in os.walk(build):
        for fn in files:
            p = os.path.join(root, fn)
            if fn == 'ledit' or (fn.endswith('.so') and ('/gedit/' in p or '/plugins/' in p)):
                targets.append(p)
    libs = set()
    for t in sorted(targets):
        for line in run(['ldd', t]).splitlines():
            m = re.search(r'=>\s+(/\S+)', line)
            if m and '/opt/' not in m.group(1) and build not in m.group(1):
                libs.add(os.path.realpath(m.group(1)))
    pkgs = {}
    for lib in sorted(libs):
        out = run(['dpkg-query', '-S', lib]) or run(['dpkg-query', '-S', lib.replace('/usr/lib/', '/lib/', 1)])
        m = re.match(r'([^:]+):?([^:]*):\s', out)
        if not m:
            continue
        pkg = m.group(1)
        ver = run(['dpkg-query', '-W', '-f', '${Version}', pkg]).strip()
        arch = run(['dpkg-query', '-W', '-f', '${Architecture}', pkg]).strip()
        pkgs[pkg] = (ver, arch)
    comps = []
    for pkg, (ver, arch) in sorted(pkgs.items()):
        comps.append({
            'type': 'library',
            'bom-ref': f'deb:{pkg}@{ver}',
            'name': pkg,
            'version': ver,
            'purl': f'pkg:deb/ubuntu/{pkg}@{ver}?arch={arch}&distro=ubuntu-24.04',
            'scope': 'required',
        })
    return comps

def font_revision(path):
    """fontRevision (Fixed 16.16) of the 'head' table of a TrueType file."""
    import struct
    with open(path, 'rb') as f:
        data = f.read()
    num = struct.unpack('>H', data[4:6])[0]
    for i in range(num):
        tag, _, off, _ = struct.unpack('>4sIII', data[12 + 16 * i:28 + 16 * i])
        if tag == b'head':
            rev = struct.unpack('>i', data[off + 4:off + 8])[0]
            return '%.3f' % (rev / 65536.0)
    return 'unknown'

def bundled_fonts(src):
    """The fonts installed with the application (data/fonts, SIL OFL 1.1)."""
    comps = []
    d = os.path.join(src, 'data', 'fonts')
    for name in sorted(os.listdir(d)):
        if not name.endswith('.ttf'):
            continue
        path = os.path.join(d, name)
        with open(path, 'rb') as f:
            digest = hashlib.sha256(f.read()).hexdigest()
        family = 'Rubik' if name.startswith('Rubik') else 'KaTeX'
        comps.append({
            'type': 'file',
            'bom-ref': 'font:' + name,
            'name': name,
            'group': family,
            'version': font_revision(path),
            'hashes': [{'alg': 'SHA-256', 'content': digest}],
            'licenses': [{'license': {'id': 'OFL-1.1'}}],
            'scope': 'required',
            'description': 'Bundled font of the Markdown preview (%s), data/fonts/%s' % (family, name),
        })
    return comps

def embedded_data():
    """Third-party data compiled into the program."""
    return [{
        'type': 'library',
        'bom-ref': 'lucide-static@1.91.0',
        'name': 'lucide-static',
        'group': 'Lucide',
        'version': '1.91.0',
        'purl': 'pkg:npm/lucide-static@1.91.0',
        'licenses': [{'license': {'id': 'ISC'}}, {'license': {'id': 'MIT'}}],
        'scope': 'required',
        'description': 'SVG path data of 13 icons (callout icons of the Markdown preview), '
                       'embedded in gedit/obsidianite/gedit-obs-md-live.c; notice in data/licenses/LICENSE-Lucide.txt',
    }]

def main():
    src, build, out = sys.argv[1], sys.argv[2], sys.argv[3]
    epoch = os.environ.get('SOURCE_DATE_EPOCH')
    if epoch is None:
        with open(os.path.join(src, 'SOURCE_DATE_EPOCH')) as f:
            epoch = f.read().strip()
    epoch = int(epoch)
    ts = datetime.datetime.fromtimestamp(epoch, datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')
    components = deps_lock(src) + linked_packages(build) + bundled_fonts(src) + embedded_data()
    bom = {
        'bomFormat': 'CycloneDX',
        'specVersion': '1.5',
        'version': 1,
        'metadata': {
            'timestamp': ts,
            'tools': {'components': [{'type': 'application', 'name': 'ci/sbom.py', 'version': '1.0.0'}]},
            'component': {
                'type': 'application',
                'bom-ref': 'ledit@1.6.0',
                'name': 'ledit',
                'version': '1.6.0',
                'licenses': [{'license': {'id': 'GPL-2.0-or-later'}}],
                'description': 'Unofficial fork of gedit 51.1',
            },
        },
        'components': components,
        'dependencies': [{'ref': 'ledit@1.6.0', 'dependsOn': sorted(c['bom-ref'] for c in components)}],
    }
    body = json.dumps(bom, sort_keys=True, indent=1)
    bom['serialNumber'] = 'urn:uuid:' + str(uuid.uuid5(uuid.NAMESPACE_URL, hashlib.sha256(body.encode()).hexdigest()))
    with open(out, 'w', encoding='utf-8') as f:
        json.dump(bom, f, sort_keys=True, indent=1)
        f.write('\n')
    print(f'{out}: {len(components)} components')

if __name__ == '__main__':
    main()
