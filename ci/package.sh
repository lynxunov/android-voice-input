#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Reproducible source release (plan §8.1). Never commits, pushes or uploads.
# usage: ci/package.sh [OUTDIR]
set -euo pipefail
cd "$(dirname "$0")/.."
REL=ledit-1.6.0
OUT=${1:-dist-out}
# No VCS metadata in a release tree: fall back to the release date.
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct 2>/dev/null || cat SOURCE_DATE_EPOCH)}
STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT

mkdir -p "$STAGE/$REL" "$OUT"
OUT=$(cd "$OUT" && pwd)
rsync -a --exclude-from=.distignore ./ "$STAGE/$REL/"
# normalize permissions (umask independent)
find "$STAGE/$REL" -type d -exec chmod 0755 {} +
find "$STAGE/$REL" -type f -perm /111 -exec chmod 0755 {} +
find "$STAGE/$REL" -type f ! -perm /111 -exec chmod 0644 {} +

(cd "$STAGE" && find $REL -type f | LC_ALL=C sort > "$OUT/MANIFEST.txt")
(cd "$STAGE" && find $REL -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum > "$OUT/SHA256SUMS")

# -T1: the xz stream must not depend on the number of CPUs (D-PKG-2).
tar --sort=name --mtime="@${SOURCE_DATE_EPOCH}" --owner=0 --group=0 --numeric-owner \
    --format=gnu -C "$STAGE" -cf - $REL | XZ_OPT=-9e xz -T1 > "$OUT/${REL}-src.tar.xz"
(cd "$OUT" && sha256sum ${REL}-src.tar.xz > ${REL}-src.tar.xz.sha256)
echo "$OUT/${REL}-src.tar.xz $(cut -d' ' -f1 "$OUT/${REL}-src.tar.xz.sha256")"
