#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# T-PKG-2: build from an extracted release tarball only, then run T-PAR-1
# (the upstream meson test suite: same tests, same count, all pass).
# Run from the top of the extracted tree. Uses only this tree, the pinned
# dependency tarballs (fetched and sha256-verified by ci/build-deps.sh) and
# system packages.
# usage: ci/clean-room.sh WORKDIR
set -euo pipefail
cd "$(dirname "$0")/.."
W=${1:?workdir}; mkdir -p "$W"; W=$(cd "$W" && pwd)
DEPS=$W/deps-prefix
./ci/build-deps.sh "$DEPS" "" "$W/downloads"
. "$DEPS/obsidianite-env.sh"
NATIVE=()
[ -n "${MESON_NATIVE_FILE:-}" ] && NATIVE=(--native-file "$MESON_NATIVE_FILE")
# shellcheck disable=SC2086
CFLAGS="$OBS_CFLAGS" LDFLAGS="$OBS_LDFLAGS" \
  meson setup "${NATIVE[@]}" "$W/build" . --prefix="$W/install" --buildtype=release \
  -Db_lto=true -Db_pie=true -Dwerror=true -Dwarning_level=3 $OBS_MESON_ARGS
ninja -C "$W/build"
meson test -C "$W/build" --no-rebuild --print-errorlogs --no-suite gui --no-suite obsidianite | tee "$W/t-par-1.txt"
n=$(meson test -C "$W/build" --list --no-suite gui --no-suite obsidianite 2>/dev/null | grep -c 'validate-')
ok=$(grep -E 'validate-' "$W/t-par-1.txt" | grep -cE ' OK ')
echo "T-PAR-1 upstream_tests=$n ok=$ok" | tee -a "$W/t-par-1.txt"
[ "$n" = 8 ] && [ "$ok" = 8 ] && echo "T-PKG-2 PASS" | tee -a "$W/t-par-1.txt"
