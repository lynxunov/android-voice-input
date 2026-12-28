#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# usage: compile-schemas.sh OUTDIR SCHEMA.xml...
# Compiles the given schema files (from different build dirs) into OUTDIR.
set -eu
out=$1; shift
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for f in "$@"; do cp "$f" "$tmp/"; done
glib-compile-schemas --strict --targetdir "$out" "$tmp"
