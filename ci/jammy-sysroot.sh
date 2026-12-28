#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Builds the Ubuntu 22.04 ("jammy") sysroot that the binary packages are
# compiled against (ci/package-binary.sh, D-PKG-7). Packages built against the
# oldest supported system run on every newer one (glibc, GTK and the other
# system libraries only add symbols).
#
# usage: ci/jammy-sysroot.sh SYSROOT
# needs: apt-get, dpkg-deb, the Ubuntu archive key
#        (/usr/share/keyrings/ubuntu-archive-keyring.gpg, package ubuntu-keyring)
#
# Downloads with apt (signature and hashes checked by apt) into SYSROOT.apt,
# unpacks with dpkg-deb -x and writes SYSROOT/PACKAGES.txt (name, version,
# sha256 of every .deb). Nothing is installed on the build machine.
set -euo pipefail
S=${1:?usage: ci/jammy-sysroot.sh SYSROOT}
KEY=/usr/share/keyrings/ubuntu-archive-keyring.gpg
MIRROR=${OBS_UBUNTU_MIRROR:-http://archive.ubuntu.com/ubuntu}
[ -r "$KEY" ] || { echo "jammy-sysroot: $KEY missing (apt install ubuntu-keyring)" >&2; exit 1; }
mkdir -p "$S"
S=$(cd "$S" && pwd)
A=$S.apt
mkdir -p "$A"/etc/apt/apt.conf.d "$A"/etc/apt/preferences.d "$A"/etc/apt/sources.list.d \
	"$A"/var/lib/apt/lists/partial "$A"/var/cache/apt/archives/partial "$A"/var/lib/dpkg
: > "$A/var/lib/dpkg/status"
cat > "$A/etc/apt/sources.list" << EOF
deb [signed-by=$KEY] $MIRROR jammy main universe
deb [signed-by=$KEY] $MIRROR jammy-updates main universe
deb [signed-by=$KEY] $MIRROR jammy-security main universe
EOF
cat > "$A/apt.conf" << EOF
Dir "$A/";
Dir::State "$A/var/lib/apt/";
Dir::State::status "$A/var/lib/dpkg/status";
Dir::Cache "$A/var/cache/apt/";
Dir::Etc "$A/etc/apt/";
APT::Architecture "amd64";
APT::Architectures { "amd64"; };
APT::Install-Recommends "false";
Acquire::Languages "none";
EOF
export APT_CONFIG=$A/apt.conf
# Build: headers and libraries. Test: what a desktop session adds (settings
# backend, schemas, icons, pixbuf loaders, a dictionary).
PKGS=(libc6-dev linux-libc-dev libgtk-3-dev libhandy-1-dev libpeas-dev libgspell-1-dev
	libenchant-2-dev libxml2-dev libicu-dev libffi-dev libpcre2-dev zlib1g-dev libmount-dev
	libselinux1-dev libgirepository1.0-dev gsettings-desktop-schemas-dev libgcc-s1 libstdc++6
	libgdk-pixbuf2.0-bin librsvg2-common shared-mime-info gsettings-desktop-schemas
	dconf-gsettings-backend adwaita-icon-theme hunspell-en-us libglib2.0-bin)
apt-get -q update > /dev/null
apt-get -q install -d -y "${PKGS[@]}" > /dev/null
: > "$S/PACKAGES.txt"
for d in "$A"/var/cache/apt/archives/*.deb; do
	dpkg-deb -x "$d" "$S"
	printf '%s %s %s\n' "$(dpkg-deb -f "$d" Package)" "$(dpkg-deb -f "$d" Version)" \
		"$(sha256sum "$d" | cut -d' ' -f1)" >> "$S/PACKAGES.txt"
done
LC_ALL=C sort -o "$S/PACKAGES.txt" "$S/PACKAGES.txt"
# Absolute symbolic links may arrive as small files that hold the target
# (some unpackers refuse links that leave the folder). Development links
# (libfoo.so) become linker scripts, the dynamic loader link a script too.
find "$S/usr/lib" "$S/lib" -maxdepth 2 -name '*.so' -type f -size -200c -print0 |
	while IFS= read -r -d '' f; do
		c=$(head -c 200 "$f")
		case "$c" in
		/*) if [ -e "$S$c" ]; then printf 'INPUT(%s)\n' "$(basename "$c")" > "$f"; fi ;;
		esac
	done
ld="$S/lib64/ld-linux-x86-64.so.2"
if [ ! -L "$ld" ] && [ "$(head -c 1 "$ld")" = / ]; then
	printf 'INPUT(/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2)\n' > "$ld"
fi
echo "jammy-sysroot: $(wc -l < "$S/PACKAGES.txt") packages in $S"
