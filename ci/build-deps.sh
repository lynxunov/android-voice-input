#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Fetches (separate, logged step), verifies (sha256 from deps.lock), patches
# and builds the pinned dependencies into PREFIX, then writes
# PREFIX/obsidianite-env.sh for building ledit against them.
#
# usage: ci/build-deps.sh PREFIX [--fetch-only|--offline] [DOWNLOAD_DIR]
# env:   CC                  C compiler (default cc)
#        OBS_BUILD_GLIB      auto (default): build the pinned GLib only when the
#                            system GLib is older than 2.78; yes; no
#        OBS_INTROSPECTION   auto (default): GObject introspection data only
#                            when the system GLib is used; yes; no
#        OBS_PYTHON          Python >= 3.10 that runs meson (default: the
#                            system python3, then python3 from PATH)
#        PKG_CONFIG          pkg-config to use (default: /usr/bin/pkg-config)
#        MESON_NATIVE_FILE   optional meson --native-file
#
# Works on Ubuntu 22.04 / Zorin OS 17 and later (see README.md, DECISIONS.md
# D-BUILD-8, D-DEP-7, D-DEP-8).
set -euo pipefail
PREFIX=${1:?usage: ci/build-deps.sh PREFIX [--fetch-only|--offline] [DOWNLOAD_DIR]}
MODE=${2:-}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
DLDIR=${3:-$ROOT/deps/downloads}
mkdir -p "$DLDIR" deps/build "$PREFIX"
PREFIX=$(cd "$PREFIX" && pwd)
LOG=deps/fetch.log
die() { printf 'build-deps: %s\n' "$*" >&2; exit 1; }
note() { printf 'build-deps: %s\n' "$*"; }

lock() { # name → "version sha256 url [patch]"
	grep -E "^$1[[:space:]]" deps.lock | awk '{print $2, $3, $4, $5}'
}

# ---------------------------------------------------------------- 0. tools ---
# Keep Homebrew/Linuxbrew out of the build (its ld links Homebrew libraries
# built for a newer glibc), D-BUILD-10.
. "$ROOT/ci/host-env.sh"
OBS_LD=$(command -v ld || true)
obs_is_brew "$OBS_LD" && die "the linker on PATH is Homebrew's ($OBS_LD); install binutils from your distribution"
PKG_CONFIG=${PKG_CONFIG:-$(command -v /usr/bin/pkg-config || command -v pkg-config || true)}
[ -n "$PKG_CONFIG" ] || die "pkg-config not found (apt install pkg-config)"
export PKG_CONFIG
SYS_PKG_CONFIG_PATH=${PKG_CONFIG_PATH:-}

py_ok() { "$1" -c 'import sys; sys.exit(0 if sys.version_info >= (3, 10) else 1)' 2> /dev/null; }
if [ -n "${OBS_PYTHON:-}" ]; then
	py_ok "$OBS_PYTHON" || die "OBS_PYTHON=$OBS_PYTHON is not Python >= 3.10"
elif [ -x /usr/bin/python3 ] && py_ok /usr/bin/python3; then
	OBS_PYTHON=/usr/bin/python3
elif command -v python3 > /dev/null && py_ok "$(command -v python3)"; then
	OBS_PYTHON=$(command -v python3)
else
	die "Python >= 3.10 is required (meson 1.12)"
fi

if [ "${OBS_BUILD_GLIB:-auto}" = auto ]; then
	if PKG_CONFIG_PATH=$SYS_PKG_CONFIG_PATH "$PKG_CONFIG" --atleast-version=2.78 gio-2.0 2> /dev/null; then
		OBS_BUILD_GLIB=no
	else
		OBS_BUILD_GLIB=yes
	fi
fi
if [ "${OBS_INTROSPECTION:-auto}" = auto ]; then
	# A private GLib does not match the system's GLib-2.0.gir and g-ir-scanner.
	if [ "$OBS_BUILD_GLIB" = no ] && command -v g-ir-scanner > /dev/null &&
	   PKG_CONFIG_PATH=$SYS_PKG_CONFIG_PATH "$PKG_CONFIG" --exists gobject-introspection-1.0; then
		OBS_INTROSPECTION=yes
	else
		OBS_INTROSPECTION=no
	fi
fi

# Preflight: everything the build needs, with the Debian/Ubuntu package.
missing=()
need_cmd() { command -v "$1" > /dev/null || missing+=("$2"); }
need_pc() { PKG_CONFIG_PATH=$SYS_PKG_CONFIG_PATH "$PKG_CONFIG" --exists "$1" || missing+=("$2"); }
need_cmd "${CC:-cc}" build-essential
need_cmd ninja ninja-build
need_cmd cmake cmake
need_cmd curl curl
need_cmd patch patch
need_cmd xz xz-utils
need_cmd msgfmt gettext
need_pc 'gtk+-3.0 >= 3.24' libgtk-3-dev
need_pc libxml-2.0 libxml2-dev
need_pc icu-uc libicu-dev
need_pc 'gsettings-desktop-schemas >= 42' gsettings-desktop-schemas-dev
need_pc 'libhandy-1 >= 1.6' libhandy-1-dev
need_pc fontconfig libfontconfig-dev
if [ "$OBS_BUILD_GLIB" = yes ]; then
	need_pc libffi libffi-dev
	need_pc 'libpcre2-8 >= 10.32' libpcre2-dev
	need_pc zlib zlib1g-dev
	need_pc mount libmount-dev
	"$OBS_PYTHON" -c 'import packaging' 2> /dev/null || missing+=(python3-packaging)
else
	need_cmd glib-compile-resources libglib2.0-dev-bin
fi
[ "$OBS_INTROSPECTION" = yes ] && need_pc gobject-introspection-1.0 libgirepository1.0-dev
if [ ${#missing[@]} -gt 0 ] && [ "$MODE" != --fetch-only ]; then
	die "missing build requirements; on Debian/Ubuntu/Zorin: sudo apt install $(printf '%s\n' "${missing[@]}" | sort -u | tr '\n' ' ')"
fi

# ---------------------------------------------- 1. fetch (only network step) ---
want=(meson libgedit-amtk libgedit-gfls libgedit-gtksourceview libgedit-tepl cmark-gfm)
[ "$OBS_BUILD_GLIB" = yes ] && want=(glib "${want[@]}")
for name in "${want[@]}"; do
	read -r ver sha url patch < <(lock "$name") || die "$name missing from deps.lock"
	f="$DLDIR/$(basename "$url")"
	if [ ! -f "$f" ]; then
		[ "$MODE" = --offline ] && die "missing (offline): $f"
		echo "$(date -u +%FT%TZ) fetch $name $ver $url" >> "$LOG"
		curl -fsSL -o "$f.part" "$url" && mv "$f.part" "$f"
	fi
	echo "$sha  $f" | sha256sum -c --quiet - || die "sha256 mismatch: $f"
	note "verified $name $ver"
done
[ "$MODE" = --fetch-only ] && exit 0

# ------------------------------------------------- 2. flags and environment ---
. "$ROOT/ci/toolchain-flags.sh"
note "compiler $(command -v "${CC:-cc}"), linker $OBS_LD, pkg-config $PKG_CONFIG"
[ -n "$OBS_HARDEN_MISSING" ] && note "compiler lacks:$OBS_HARDEN_MISSING (using the rest)"
RPATH="-Wl,-rpath,$PREFIX/lib"
export CFLAGS="$HARDEN_CFLAGS" LDFLAGS="$HARDEN_LDFLAGS $RPATH"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig:$PREFIX/share/pkgconfig${SYS_PKG_CONFIG_PATH:+:$SYS_PKG_CONFIG_PATH}"
export LD_LIBRARY_PATH="$PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export XDG_DATA_DIRS="$PREFIX/share:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
export PATH="$PREFIX/bin:$PATH"
[ "$OBS_INTROSPECTION" = yes ] && export GI_TYPELIB_PATH="$PREFIX/lib/girepository-1.0${GI_TYPELIB_PATH:+:$GI_TYPELIB_PATH}"

unpack() { # tarball [patch] → fresh source dir
	local t=$1 p=${2:-}
	local d=deps/build/src-$(basename "$t" | sed -e 's/\.orig\.tar\..*//' -e 's/\.tar\..*//')
	rm -rf "$d"; mkdir -p "$d"; tar -C "$d" --strip-components=1 -xf "$t"
	if [ -n "$p" ]; then (cd "$d" && patch -p1 < "$ROOT/$p" > /dev/null); fi
	echo "$d"
}
tarball() { read -r _v _s url _p < <(lock "$1"); echo "$DLDIR/$(basename "$url")"; }

# meson (pinned), run by OBS_PYTHON through a wrapper in PREFIX/bin
read -r MESON_VER _s _u _p < <(lock meson)
rm -rf "$PREFIX/lib/obsidianite-meson"
mkdir -p "$PREFIX/lib/obsidianite-meson" "$PREFIX/bin"
tar -C "$PREFIX/lib/obsidianite-meson" --strip-components=1 -xzf "$(tarball meson)"
cat > "$PREFIX/bin/meson" << EOF
#!/bin/sh
# meson $MESON_VER pinned by ledit (deps.lock)
exec "$OBS_PYTHON" "$PREFIX/lib/obsidianite-meson/meson.py" "\$@"
EOF
chmod 0755 "$PREFIX/bin/meson"
MESON=("$PREFIX/bin/meson")
[ "$("${MESON[@]}" --version)" = "$MESON_VER" ] || die "meson wrapper does not run"
note "meson $MESON_VER ($OBS_PYTHON)"
NATIVE=()
[ -n "${MESON_NATIVE_FILE:-}" ] && NATIVE=(--native-file "$MESON_NATIVE_FILE")
GI_OPT=false; [ "$OBS_INTROSPECTION" = yes ] && GI_OPT=true

meson_build() { # name srcdir [meson options...]
	local n=$1 s=$2; shift 2
	rm -rf "deps/build/$n"
	"${MESON[@]}" setup "${NATIVE[@]}" "deps/build/$n" "$s" --prefix="$PREFIX" --libdir=lib \
		--buildtype=release -Db_pie=true --wrap-mode=nodownload "$@"
	ninja -C "deps/build/$n" install
}

# ------------------------------------------------- 3. GLib (when too old) ---
if [ "$OBS_BUILD_GLIB" = yes ]; then
	# Keep loading the system's GIO modules (dconf settings backend, GVfs):
	# without them settings would not be saved and remote locations not open.
	SYS_GIOMODULEDIR=$(PKG_CONFIG_PATH=$SYS_PKG_CONFIG_PATH "$PKG_CONFIG" --variable=giomoduledir gio-2.0 2> /dev/null || true)
	note "building GLib $(lock glib | cut -d' ' -f1) (system GLib < 2.78); GIO modules from ${SYS_GIOMODULEDIR:-the prefix}"
	meson_build glib "$(unpack "$(tarball glib)")" \
		-Dintrospection=disabled -Dtests=false -Dinstalled_tests=false -Dman-pages=disabled \
		-Ddocumentation=false -Dsysprof=disabled -Dselinux=disabled -Dnls=enabled \
		${SYS_GIOMODULEDIR:+-Dgio_module_dir="$SYS_GIOMODULEDIR"}
fi

# --------------------------------------------- 4. libgedit-* (meson) ---
for n in libgedit-amtk libgedit-gfls libgedit-gtksourceview libgedit-tepl; do
	meson_build "$n" "$(unpack "$(tarball "$n")")" \
		-Dgtk_doc=false -Dtests=false -Dgobject_introspection=$GI_OPT
done

# --------------------------- 5. cmark-gfm (cmake, static, PIC) with its patch ---
read -r _v _s _u patch < <(lock cmark-gfm)
s=$(unpack "$(tarball cmark-gfm)" "$patch")
rm -rf deps/build/cmark-gfm
# cmark-gfm asks for CMake >= 3.0; CMake 4 refuses projects below 3.5 unless
# told the policy minimum (older CMake only warns that the variable is unused).
CFLAGS="$HARDEN_CFLAGS -fPIC" cmake -S "$s" -B deps/build/cmark-gfm -G Ninja -DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_POLICY_VERSION_MINIMUM=3.5 -Wno-dev \
	-DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib -DCMARK_TESTS=ON \
	-DCMARK_SHARED=OFF -DCMARK_STATIC=ON -DCMAKE_POSITION_INDEPENDENT_CODE=ON
ninja -C deps/build/cmark-gfm install

# ------------------------------------------------- 6. environment file ---
FORK_ARGS=""
[ "$OBS_INTROSPECTION" = no ] && FORK_ARGS="-Dintrospection=false"
mkdir -p "$PREFIX/share/obsidianite"
cp "$ROOT/ci/host-env.sh" "$PREFIX/share/obsidianite/host-env.sh"
cat > "$PREFIX/obsidianite-env.sh" << EOF
# ledit build environment, written by ci/build-deps.sh.
# Source it before configuring: . "$PREFIX/obsidianite-env.sh"
OBS_DEPS_PREFIX='$PREFIX'
# System toolchain first, no Homebrew library paths (D-BUILD-10)
. "\$OBS_DEPS_PREFIX/share/obsidianite/host-env.sh"
export PATH="\$OBS_DEPS_PREFIX/bin:\$PATH"
export PKG_CONFIG='$PKG_CONFIG'
export PKG_CONFIG_PATH="\$OBS_DEPS_PREFIX/lib/pkgconfig:\$OBS_DEPS_PREFIX/share/pkgconfig\${PKG_CONFIG_PATH:+:\$PKG_CONFIG_PATH}"
export LD_LIBRARY_PATH="\$OBS_DEPS_PREFIX/lib\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}"
export XDG_DATA_DIRS="\$OBS_DEPS_PREFIX/share:\${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
$( [ "$OBS_INTROSPECTION" = yes ] && echo "export GI_TYPELIB_PATH=\"\$OBS_DEPS_PREFIX/lib/girepository-1.0\${GI_TYPELIB_PATH:+:\$GI_TYPELIB_PATH}\"" )
# Hardening flags this compiler supports, and the run-time path to the deps
export OBS_CFLAGS='$HARDEN_CFLAGS'
export OBS_LDFLAGS='$HARDEN_LDFLAGS $RPATH'
# Extra meson options for ledit on this system
export OBS_MESON_ARGS='$FORK_ARGS'
EOF
note "deps installed in $PREFIX (GLib built: $OBS_BUILD_GLIB, introspection: $OBS_INTROSPECTION)"
note "next: . \"$PREFIX/obsidianite-env.sh\"  (see README.md, Building)"
