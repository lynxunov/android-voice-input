#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Binary packages: ledit_<version>-1_amd64.deb and ledit-<version>-1.x86_64.rpm
# (D-PKG-7). Never commits, pushes or uploads.
#
# usage: ci/package-binary.sh SYSROOT [OUTDIR] [DOWNLOAD_DIR]
#   SYSROOT       Ubuntu 22.04 sysroot from ci/jammy-sysroot.sh
#   DOWNLOAD_DIR  deps.lock tarballs (fetched and checked by ci/build-deps.sh)
# env: OBS_PKG_MAINTAINER  "Name <mail>" for the packages (set it before publishing;
#                          default: a placeholder address under .invalid)
#      OBS_PKG_HOMEPAGE    project page (default: none)
#      OBS_PKG_WORK        work folder (default: _pkgbuild)
# needs: gcc, meson, ninja, cmake, pkg-config, patchelf, dpkg-deb, rpmbuild,
#        msgfmt, itstool, python3 (packaging), the host's GLib 2.80 tools
#
# Everything is compiled against the oldest supported system (the sysroot)
# and installed with prefix /usr. Private libraries live in /usr/lib/ledit:
#   ledit, libgedit-51.so, plugins/   the program
#   deps/lib     libgedit-amtk/gfls/gtksourceview/tepl, and copies of ICU 70,
#                libxml2 and gspell from the sysroot (sonames that differ
#                between distributions)
#   deps/share   language definitions, styles, translations of the above
#   glib/lib     GLib 2.80, used by /usr/bin/ledit only when the system GLib
#                is older (packaging/ledit-launcher.sh)
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
S=$(cd "${1:?usage: ci/package-binary.sh SYSROOT [OUTDIR] [DOWNLOAD_DIR]}" && pwd)
OUT=${2:-$ROOT/dist-out}
DLDIR=${3:-$ROOT/deps/downloads}
WORK=${OBS_PKG_WORK:-$ROOT/_pkgbuild}
MAINT=${OBS_PKG_MAINTAINER:-ledit contributors <noreply@ledit.invalid>}
HOMEPAGE=${OBS_PKG_HOMEPAGE:-}
VERSION=$(sed -n "s/^ *version: '\([0-9.]*\)'.*/\1/p" "$ROOT/meson.build" | head -1)
PRIV=/usr/lib/ledit
DEPS=$PRIV/deps
GLIBP=$PRIV/glib
STAGE=$WORK/stage
die() { printf 'package-binary: %s\n' "$*" >&2; exit 1; }
note() { printf 'package-binary: %s\n' "$*"; }
[ -n "$VERSION" ] || die "no version in meson.build"
[ -f "$S/PACKAGES.txt" ] || die "$S is not a sysroot from ci/jammy-sysroot.sh"
for c in gcc meson ninja cmake pkg-config patchelf dpkg-deb rpmbuild msgfmt itstool; do
	command -v "$c" > /dev/null || die "$c not found"
done
rm -rf "$WORK"
# itstool (user manual) needs a Python with the libxml2 module; the default
# python3 may be a newer one without it
mkdir -p "$WORK/bin"
if ! itstool --version > /dev/null 2>&1; then
	for py in python3.12 python3.11 python3.10; do
		if command -v "$py" > /dev/null && "$py" -c 'import libxml2' 2> /dev/null; then
			printf '#!/bin/sh\nexec %s %s "$@"\n' "$(command -v "$py")" "$(command -v itstool)" > "$WORK/bin/itstool"
			chmod 0755 "$WORK/bin/itstool"
			break
		fi
	done
fi
export PATH="$WORK/bin:$PATH"
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$(cat "$ROOT/SOURCE_DATE_EPOCH")}
export LC_ALL=C.UTF-8 TZ=UTC
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
mkdir -p "$WORK/src" "$WORK/build" "$STAGE"

# -------------------------------------------------------------- sources ---
"$ROOT/ci/build-deps.sh" "$WORK/fetch" --fetch-only "$DLDIR" > /dev/null
lock() { grep -E "^$1[[:space:]]" "$ROOT/deps.lock" | awk '{print $2, $3, $4, $5}'; }
unpack() { # name → source dir (sha256 checked again)
	local sha url patch t d
	read -r _ sha url patch < <(lock "$1")
	t="$DLDIR/$(basename "$url")"
	echo "$sha  $t" | sha256sum -c --quiet - || die "sha256 mismatch: $t"
	d="$WORK/src/$1"
	mkdir -p "$d"
	tar -C "$d" --strip-components=1 -xf "$t"
	if [ -n "$patch" ]; then (cd "$d" && patch -p1 < "$ROOT/$patch" > /dev/null); fi
	echo "$d"
}

# ------------------------------------------------ toolchain (sysroot) ---
# GCC not configured for a sysroot still takes its headers from --sysroot,
# but libraries and start files only from explicit -B/-L folders.
# The private GLib and libraries come first (before the sysroot's GLib 2.72).
export CC="gcc --sysroot=$S -B$S/usr/lib/x86_64-linux-gnu/ -L$S$GLIBP/lib -L$S$DEPS/lib -L$S/usr/lib/x86_64-linux-gnu -L$S/lib/x86_64-linux-gnu"
# shellcheck source=ci/toolchain-flags.sh
. "$ROOT/ci/toolchain-flags.sh"
unset PKG_CONFIG_PATH LD_LIBRARY_PATH
export PKG_CONFIG=pkg-config
export PKG_CONFIG_SYSROOT_DIR=$S
export PKG_CONFIG_LIBDIR=$S$GLIBP/lib/pkgconfig:$S$DEPS/lib/pkgconfig:$S/usr/lib/x86_64-linux-gnu/pkgconfig:$S/usr/share/pkgconfig:$S/usr/lib/pkgconfig
RPL="-Wl,-rpath-link,$S$GLIBP/lib:$S$DEPS/lib:$S/usr/lib/x86_64-linux-gnu:$S/lib/x86_64-linux-gnu"
export CFLAGS="$HARDEN_CFLAGS" LDFLAGS="$HARDEN_LDFLAGS $RPL -Wl,-rpath,$DEPS/lib"
REUSE=no
if [ "${OBS_PKG_REUSE_DEPS:-}" = 1 ] && [ -f "$S$DEPS/lib/libgedit-tepl-6.so.5" ] && [ -f "$S$DEPS/lib/libcmark-gfm.a" ]; then
	REUSE=yes   # development only: keep the libraries a previous run built
else
	rm -rf "${S:?}$PRIV"
fi
note "ledit $VERSION, sysroot $S ($(grep -c . "$S/PACKAGES.txt") packages)"

meson_build() { # name srcdir prefix [options] → installed into the sysroot
	local n=$1 s=$2 p=$3
	shift 3
	if [ "$REUSE" = yes ]; then note "reused $n"; return 0; fi
	meson setup "$WORK/build/$n" "$s" --prefix="$p" --libdir=lib --buildtype=release \
		-Db_pie=true --wrap-mode=nodownload "$@" > "$WORK/build/$n.log" 2>&1 ||
		{ tail -30 "$WORK/build/$n.log"; die "configure $n failed"; }
	ninja -C "$WORK/build/$n" >> "$WORK/build/$n.log" 2>&1 ||
		{ tail -30 "$WORK/build/$n.log"; die "build $n failed"; }
	DESTDIR=$S meson install -C "$WORK/build/$n" --no-rebuild >> "$WORK/build/$n.log" 2>&1 ||
		{ tail -30 "$WORK/build/$n.log"; die "install $n failed"; }
	note "built $n"
}

# GLib 2.80 (for systems with an older one); GIO modules of Debian/Ubuntu
meson_build glib "$(unpack glib)" "$GLIBP" \
	-Dintrospection=disabled -Dtests=false -Dinstalled_tests=false -Dman-pages=disabled \
	-Ddocumentation=false -Dsysprof=disabled -Dselinux=disabled -Dnls=enabled \
	-Dgio_module_dir=/usr/lib/x86_64-linux-gnu/gio/modules
# Link against it, not the sysroot's GLib 2.72: meson turns -l into paths
# using the -L order of each pkg-config answer, which may list the system
# folder first. Hide the sysroot's development links (the sysroot belongs to
# this build).
for l in glib-2.0 gobject-2.0 gio-2.0 gmodule-2.0 gthread-2.0; do
	for f in "$S/usr/lib/x86_64-linux-gnu/lib$l".{so,a}; do
		if [ -e "$f" ] || [ -L "$f" ]; then mv "$f" "$f.jammy"; fi
	done
done
for n in libgedit-amtk libgedit-gfls libgedit-gtksourceview libgedit-tepl; do
	meson_build "$n" "$(unpack "$n")" "$DEPS" -Dgtk_doc=false -Dtests=false -Dgobject_introspection=false
done
cm=$(unpack cmark-gfm)
[ "$REUSE" = yes ] || {
CFLAGS="$HARDEN_CFLAGS -fPIC" cmake -S "$cm" -B "$WORK/build/cmark-gfm" -G Ninja -DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_POLICY_VERSION_MINIMUM=3.5 -Wno-dev -DCMAKE_AR="$(command -v ar)" -DCMAKE_RANLIB="$(command -v ranlib)" \
	-DCMAKE_INSTALL_PREFIX="$DEPS" -DCMAKE_INSTALL_LIBDIR=lib -DCMARK_TESTS=OFF \
	-DCMARK_SHARED=OFF -DCMARK_STATIC=ON -DCMAKE_POSITION_INDEPENDENT_CODE=ON > "$WORK/build/cmark.log" 2>&1
ninja -C "$WORK/build/cmark-gfm" >> "$WORK/build/cmark.log" 2>&1
DESTDIR=$S ninja -C "$WORK/build/cmark-gfm" install >> "$WORK/build/cmark.log" 2>&1 || die "cmark-gfm failed"
note "built cmark-gfm"
}

# ledit itself, into the package tree
B=$WORK/build/ledit
meson setup "$B" "$ROOT" --prefix=/usr --libdir=lib --sysconfdir=/etc --buildtype=release \
	-Db_lto=true -Db_pie=true -Dintrospection=false -Dgtk_doc=false -Ddeps_datadir="$DEPS/share" \
	> "$B.log" 2>&1 || { tail -30 "$B.log"; die "configure ledit failed"; }
ninja -C "$B" >> "$B.log" 2>&1 || { tail -30 "$B.log"; die "build ledit failed"; }
DESTDIR=$STAGE meson install -C "$B" --no-rebuild >> "$B.log" 2>&1 || die "install ledit failed"
note "built ledit"

# ------------------------------------------------------ package tree ---
T=$STAGE
mkdir -p "$T$DEPS/lib" "$T$GLIBP/lib"
# deps: shared libraries and run-time data only
cp -a "$S$DEPS/lib/"libgedit-*.so.* "$T$DEPS/lib/"
cp -a "$S$DEPS/share" "$T$DEPS/"
rm -rf "$T$DEPS/share/gtk-doc" "$T$DEPS/share/gir-1.0" "$T$DEPS/share/man"
# copies from the sysroot whose sonames differ between distributions
for l in libicuuc.so.70 libicui18n.so.70 libicudata.so.70 libxml2.so.2 libgspell-1.so.2; do
	cp -aL "$S/usr/lib/x86_64-linux-gnu/$l" "$T$DEPS/lib/$l"
done
cp -a "$S/usr/share/locale" "$WORK/sys-locale"
find "$WORK/sys-locale" -name 'gspell-1.mo' | while read -r m; do
	d=$T$DEPS/share/locale/${m#"$WORK/sys-locale/"}
	mkdir -p "$(dirname "$d")"
	cp "$m" "$d"
done
# GLib: the libraries and their translations
for l in libglib-2.0 libgobject-2.0 libgio-2.0 libgmodule-2.0 libgthread-2.0; do
	cp -a "$S$GLIBP/lib/$l.so.0" "$S$GLIBP/lib/$l.so.0."* "$T$GLIBP/lib/"
done
mkdir -p "$T$GLIBP/share"
cp -a "$S$GLIBP/share/locale" "$T$GLIBP/share/"
# the program moves behind the launcher
mv "$T/usr/bin/ledit" "$T$PRIV/ledit"
install -m 0755 "$ROOT/packaging/ledit-launcher.sh" "$T/usr/bin/ledit"
# not needed at run time
rm -rf "$T/usr/include" "$T/usr/lib/pkgconfig" "$T/usr/share/gtk-doc"
# libraries find their neighbours (ICU, libxml2 and gspell have no run path)
for l in "$T$DEPS/lib/"lib{icuuc,icui18n,icudata}.so.70 "$T$DEPS/lib/libxml2.so.2" "$T$DEPS/lib/libgspell-1.so.2"; do
	patchelf --set-rpath '$ORIGIN' "$l"
done
# strip (debug data stays out of the packages), docs, compressed man pages
find "$T" -type f \( -name '*.so*' -o -path "$T$PRIV/ledit" \) -exec sh -c \
	'for f; do file -b "$f" | grep -q ELF && strip --strip-unneeded --remove-section=.comment --remove-section=.note "$f"; done' sh {} +
find "$T/usr/share/man" -type f -name '*.[0-9]' -exec gzip -9n {} +
# no folders of the build machine left in the files (meson's run path rewrite)
find "$T$PRIV" -type f \( -name '*.so*' -o -path "$T$PRIV/ledit" \) -print0 |
	xargs -0 python3 -I "$ROOT/ci/elf-scrub-rpath.py" > /dev/null
if grep -rlF -e "$S" -e "$WORK" "$T" > "$WORK/leaks.txt"; then
	die "build folders in: $(head -3 "$WORK/leaks.txt" | tr '\n' ' ')"
fi
D=$T/usr/share/doc/ledit
mkdir -p "$D/bundled"
cp "$ROOT/COPYING" "$ROOT/AUTHORS" "$ROOT/README.md" "$D/"
gzip -9n < "$ROOT/CHANGELOG.md" > "$D/changelog.gz"
# the compatibility command shares the manual page
ln -s ledit.1.gz "$T/usr/share/man/man1/gedit-obsidianite.1.gz"
# deliberate choices that lintian would report (Debian/Ubuntu tool)
mkdir -p "$T/usr/share/lintian/overrides"
cat > "$T/usr/share/lintian/overrides/ledit" << 'EOF2'
# Private copy: newer distributions ship libxml2 with another soname (D-PKG-7)
ledit: embedded-library libxml2 [usr/lib/ledit/deps/lib/libxml2.so.2]
# GLib's own libgthread is an empty compatibility library
ledit: library-not-linked-against-libc [usr/lib/ledit/glib/lib/libgthread-2.0.so.0.*]
# ICU's data library has no code
ledit: shared-library-lacks-prerequisites [usr/lib/ledit/deps/lib/libicudata.so.70]
# The Markdown preview loads its own KaTeX fonts (fonts-katex is not on every system)
ledit: duplicate-font-file also in (fonts-katex) [usr/share/ledit/fonts/*]
EOF2
for n in libgedit-amtk libgedit-gfls libgedit-gtksourceview libgedit-tepl; do
	mkdir -p "$D/bundled/$n" && cp -r "$WORK/src/$n/LICENSES/." "$D/bundled/$n/"
done
mkdir -p "$D/bundled/glib" "$D/bundled/cmark-gfm"
cp "$WORK/src/glib/COPYING" "$D/bundled/glib/"
cp "$cm/COPYING" "$D/bundled/cmark-gfm/"
for p in libicu70 libxml2 libgspell-1-2; do
	mkdir -p "$D/bundled/$p" && cp "$S/usr/share/doc/$p/copyright" "$D/bundled/$p/"
done
grep -E '^(libicu70|libxml2|libgspell-1-2) ' "$S/PACKAGES.txt" > "$D/bundled/ubuntu-22.04-packages.txt"
cat > "$D/copyright" << EOF
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: ledit
Comment: ledit is an unofficial fork of gedit 51.1 (see AUTHORS).
 Licenses of the bundled libraries: bundled/*/

Files: *
Copyright: 1998-2026 the gedit team; 2026 the ledit contributors
License: GPL-2.0-or-later
 On Debian systems the full text is in /usr/share/common-licenses/GPL-2;
 also in /usr/share/doc/ledit/COPYING.
EOF
# permissions and times (reproducible)
find "$T" -type d -exec chmod 0755 {} +
find "$T" -type f -perm /111 -exec chmod 0755 {} +
find "$T" -type f ! -perm /111 -exec chmod 0644 {} +
# shared libraries and plugins are not executables
find "$T" -type f -name '*.so*' -exec chmod 0644 {} +
find "$T" -exec touch -h -d "@$SOURCE_DATE_EPOCH" {} +

# ------------------------------------------------------- dependencies ---
# sonames the package needs from the system (everything outside the tree)
mapfile -t NEEDED < <(find "$T" -type f -exec sh -c 'for f; do readelf -d "$f" 2>/dev/null | sed -n "s/.*(NEEDED).*\[\(.*\)\]/\1/p"; done' sh {} + | LC_ALL=C sort -u)
declare -A DEB=(
	[libc.so.6]="libc6 (>= 2.35)" [libm.so.6]="libc6 (>= 2.35)"
	[libglib-2.0.so.0]="libglib2.0-0 (>= 2.72)" [libgobject-2.0.so.0]="libglib2.0-0 (>= 2.72)"
	[libgio-2.0.so.0]="libglib2.0-0 (>= 2.72)" [libgmodule-2.0.so.0]="libglib2.0-0 (>= 2.72)"
	[libgtk-3.so.0]="libgtk-3-0 (>= 3.24.33)" [libgdk-3.so.0]="libgtk-3-0 (>= 3.24.33)"
	[libpango-1.0.so.0]="libpango-1.0-0 (>= 1.50)" [libpangocairo-1.0.so.0]="libpangocairo-1.0-0 (>= 1.50)"
	[libpangoft2-1.0.so.0]="libpangoft2-1.0-0 (>= 1.50)" [libcairo.so.2]="libcairo2 (>= 1.16)"
	[libcairo-gobject.so.2]="libcairo-gobject2 (>= 1.16)" [libgdk_pixbuf-2.0.so.0]="libgdk-pixbuf-2.0-0 (>= 2.42)"
	[libatk-1.0.so.0]="libatk1.0-0 (>= 2.36)" [libfontconfig.so.1]="libfontconfig1 (>= 2.13)"
	[libhandy-1.so.0]="libhandy-1-0 (>= 1.6)" [libpeas-1.0.so.0]="libpeas-1.0-0 (>= 1.32)"
	[libpeas-gtk-1.0.so.0]="libpeas-1.0-0 (>= 1.32)" [libenchant-2.so.2]="libenchant-2-2 (>= 2.3)"
	[libstdc++.so.6]="libstdc++6 (>= 12)" [libgcc_s.so.1]="libgcc-s1 (>= 12)"
	[liblzma.so.5]="liblzma5" [libz.so.1]="zlib1g (>= 1:1.2.11)" [libffi.so.8]="libffi8"
	[libpcre2-8.so.0]="libpcre2-8-0 (>= 10.39)" [libmount.so.1]="libmount1 (>= 2.37)"
	[libdl.so.2]="libc6 (>= 2.35)" [libpthread.so.0]="libc6 (>= 2.35)" [ld-linux-x86-64.so.2]="libc6 (>= 2.35)"
	[libharfbuzz.so.0]="libharfbuzz0b (>= 2.7)"
)
PRIVATE_RE='^lib(gedit-51|gedit-amtk-5|gedit-gfls-1|gedit-gtksourceview-300|gedit-tepl-6|gspell-1|icuuc|icui18n|icudata|xml2|glib-2.0|gobject-2.0|gio-2.0|gmodule-2.0|gthread-2.0)\.so'
deps=()
for n in "${NEEDED[@]}"; do
	if [ -n "${DEB[$n]:-}" ]; then
		deps+=("${DEB[$n]}")
	elif ! [[ $n =~ $PRIVATE_RE ]] || [ ! -e "$(find "$T" -name "$n" -print -quit)" ]; then
		[[ $n =~ $PRIVATE_RE ]] || die "no Debian package known for $n (add it to ci/package-binary.sh)"
	fi
done
deps+=("libglib2.0-0 (>= 2.72)" "dconf-gsettings-backend | gsettings-backend" "gsettings-desktop-schemas" "hicolor-icon-theme")
DEPENDS=$(printf '%s\n' "${deps[@]}" | LC_ALL=C sort -u | paste -sd, | sed 's/,/, /g')
printf '%s\n' "${NEEDED[@]}" > "$WORK/needed-sonames.txt"

# --------------------------------------------------------------- .deb ---
DEBROOT=$WORK/deb
rm -rf "$DEBROOT"
cp -a "$T" "$DEBROOT"
mkdir -p "$DEBROOT/DEBIAN"
printf 'ledit (%s-1) unstable; urgency=medium\n\n  * Binary package of ledit %s (see changelog.gz).\n\n -- %s  %s\n' \
	"$VERSION" "$VERSION" "$MAINT" "$(date -u -R -d "@$SOURCE_DATE_EPOCH")" | gzip -9n > "$DEBROOT/usr/share/doc/ledit/changelog.Debian.gz"
touch -d "@$SOURCE_DATE_EPOCH" "$DEBROOT/usr/share/doc/ledit/changelog.Debian.gz"
(cd "$DEBROOT" && find . -path ./DEBIAN -prune -o -type f -printf '%P\0' | LC_ALL=C sort -z |
	xargs -0 md5sum > DEBIAN/md5sums)
SIZE=$(du -sk --exclude=DEBIAN "$DEBROOT" | cut -f1)
{
	echo "Package: ledit"
	echo "Version: $VERSION-1"
	echo "Architecture: amd64"
	echo "Maintainer: $MAINT"
	echo "Installed-Size: $SIZE"
	echo "Depends: $DEPENDS"
	echo "Recommends: hunspell-en-us | hunspell-dictionary | myspell-dictionary"
	echo "Conflicts: gedit-obsidianite"
	echo "Section: editors"
	echo "Priority: optional"
	[ -n "$HOMEPAGE" ] && echo "Homepage: $HOMEPAGE"
	echo "Description: text editor with live Markdown preview (fork of gedit)"
	echo " ledit (\"Let's edit\") is a fork of gedit 51.1 with the Obsidianite theme,"
	echo " a live Markdown preview, fast opening of very large files and an"
	echo " Obsidian style editing experience. It keeps gedit's plugins and keyboard"
	echo " shortcuts."
	echo " ."
	echo " Private copies of the libgedit libraries, ICU 70, libxml2 and gspell are"
	echo " in /usr/lib/ledit; a private GLib is used only on systems older than"
	echo " GLib 2.80 (Ubuntu 22.04, Debian 12)."
} > "$DEBROOT/DEBIAN/control"
chmod 0644 "$DEBROOT/DEBIAN/"*
find "$DEBROOT/DEBIAN" -exec touch -h -d "@$SOURCE_DATE_EPOCH" {} +
DEB_OUT=$OUT/ledit_${VERSION}-1_amd64.deb
dpkg-deb --root-owner-group -Zxz -z9 --build "$DEBROOT" "$DEB_OUT" > /dev/null
note "$(basename "$DEB_OUT") $(du -h "$DEB_OUT" | cut -f1)"

# --------------------------------------------------------------- .rpm ---
R=$WORK/rpm
mkdir -p "$R"/{BUILD,RPMS,SOURCES,SPECS,SRPMS,BUILDROOT}
FILES=$WORK/rpm-files.txt
(cd "$T" && find . -mindepth 1 \( -type f -o -type l \) -printf '/%P\n' | LC_ALL=C sort) > "$FILES"
# own the private folders, not system ones
(cd "$T" && find ./usr/lib/ledit ./usr/share/ledit ./usr/share/doc/ledit ./usr/share/help/*/ledit -type d -printf '%%dir %p\n' | sed 's#^%dir \./#%dir /#' | LC_ALL=C sort) >> "$FILES"
URL_LINE=""
[ -n "$HOMEPAGE" ] && URL_LINE="URL:            $HOMEPAGE"
OBS_MAINT=$MAINT python3 -I - "$ROOT/packaging/ledit.spec.in" "$R/SPECS/ledit.spec" "$VERSION" "$T" "$FILES" "$URL_LINE" << 'PY'
import sys
src, dst, ver, stage, files, url = sys.argv[1:7]
s = open(src).read()
fl = []
for line in open(files):
    line = line.rstrip("\n")
    if not line.startswith("%dir"):
        line = '"' + line + '"' if " " in line else line
    fl.append(line)
import os, time
cl = "* %s %s - %s-1\n- Binary package of ledit %s (see /usr/share/doc/ledit/changelog.gz)" % (
    time.strftime("%a %b %d %Y", time.gmtime(int(os.environ["SOURCE_DATE_EPOCH"]))), os.environ["OBS_MAINT"], ver, ver)
s = s.replace("@CHANGELOG@", cl)
s = s.replace("@VERSION@", ver).replace("@STAGE@", stage).replace("@URL_LINE@", url).replace("@FILES@", "\n".join(fl))
open(dst, "w").write(s)
PY
rpmbuild -bb --quiet --define "_topdir $R" --define "_rpmfilename %%{NAME}-%%{VERSION}-%%{RELEASE}.%%{ARCH}.rpm" \
	--define "packager $MAINT" "$R/SPECS/ledit.spec" > "$WORK/rpmbuild.log" 2>&1 ||
	{ tail -30 "$WORK/rpmbuild.log"; die "rpmbuild failed"; }
RPM_OUT=$OUT/ledit-${VERSION}-1.x86_64.rpm
cp "$R/RPMS/ledit-${VERSION}-1.x86_64.rpm" "$RPM_OUT"
touch -d "@$SOURCE_DATE_EPOCH" "$DEB_OUT" "$RPM_OUT"
note "$(basename "$RPM_OUT") $(du -h "$RPM_OUT" | cut -f1)"
(cd "$OUT" && sha256sum "$(basename "$DEB_OUT")" "$(basename "$RPM_OUT")")
