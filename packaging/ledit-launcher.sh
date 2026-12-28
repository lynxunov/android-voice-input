#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# /usr/bin/ledit in the .deb and .rpm packages (D-PKG-7).
# ledit needs GLib >= 2.80. On older systems (Ubuntu 22.04, Zorin OS 17,
# Linux Mint 21, Debian 12) the package's own GLib in /usr/lib/ledit/glib is
# used; everywhere else the system's. ledit removes the folder from
# LD_LIBRARY_PATH again once it runs, so programs it starts are not affected.
P=/usr/lib/ledit
v=
for f in /usr/lib/x86_64-linux-gnu/libglib-2.0.so.0 /lib/x86_64-linux-gnu/libglib-2.0.so.0 \
	/usr/lib64/libglib-2.0.so.0 /usr/lib/libglib-2.0.so.0; do
	[ -e "$f" ] || continue
	r=$(readlink -f "$f")
	v=${r##*.so.0.}
	v=${v%%.*}
	break
done
case $v in
'' | *[!0-9]*) v=99999 ;;
esac
if [ "$v" -lt 8000 ] && [ -d "$P/glib/lib" ]; then
	LEDIT_GLIB_COMPAT=$P/glib/lib
	LD_LIBRARY_PATH=$P/glib/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
	export LEDIT_GLIB_COMPAT LD_LIBRARY_PATH
	# The package's GLib looks for GIO modules (settings backend, GVfs) in
	# the Debian/Ubuntu folder; point it at this system's when that is absent.
	if [ -z "${GIO_MODULE_DIR:-}" ] && [ ! -d /usr/lib/x86_64-linux-gnu/gio/modules ]; then
		for d in /usr/lib64/gio/modules /usr/lib/gio/modules; do
			if [ -d "$d" ]; then
				GIO_MODULE_DIR=$d
				export GIO_MODULE_DIR
				break
			fi
		done
	fi
fi
exec "$P/ledit" "$@"
