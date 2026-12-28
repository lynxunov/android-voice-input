# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by ci/*.sh. Sets HARDEN_CFLAGS and HARDEN_LDFLAGS to the hardening
# flags of plan §2.2 that ${CC:-cc} and the C library support (DECISIONS.md
# D-BUILD-8). Older toolchains get the strongest subset instead of a failed
# build: GCC 11 (Ubuntu 22.04, Zorin OS 17) has no -ftrivial-auto-var-init,
# and its glibc implements _FORTIFY_SOURCE=3 only with GCC >= 12 (level 2 is
# used there).

obs_cc=${CC:-cc}

obs_probe_cflag() { # flag... → 0 if the compiler accepts them without a warning
	printf 'int main(void){return 0;}\n' |
		$obs_cc -Werror "$@" -x c -o /dev/null - > /dev/null 2>&1
}

obs_probe_fortify() { # level → 0 if the C library really uses that level here
	# glibc 2.35 (Ubuntu 22.04) silently uses level 2 for _FORTIFY_SOURCE=3
	# with GCC < 12; later versions warn. Check the level glibc selected.
	printf '#include <string.h>\n#if !defined __USE_FORTIFY_LEVEL || __USE_FORTIFY_LEVEL < %s\n#error level\n#endif\nint main(int c, char **v){char b[8]; strcpy(b, v[0]); return b[0] + c;}\n' "$1" |
		$obs_cc -O2 -Werror -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE="$1" -x c -o /dev/null - > /dev/null 2>&1
}

HARDEN_CFLAGS="-O2 -g -fstack-protector-strong"
OBS_HARDEN_MISSING=""
for obs_f in -fstack-clash-protection -ftrivial-auto-var-init=zero; do
	if obs_probe_cflag "$obs_f"; then
		HARDEN_CFLAGS="$HARDEN_CFLAGS $obs_f"
	else
		OBS_HARDEN_MISSING="$OBS_HARDEN_MISSING $obs_f"
	fi
done
case "$(uname -m)" in
	x86_64)  obs_arch_flag=-fcf-protection=full ;;
	aarch64) obs_arch_flag=-mbranch-protection=standard ;;
	*)       obs_arch_flag= ;;
esac
if [ -n "$obs_arch_flag" ]; then
	if obs_probe_cflag "$obs_arch_flag"; then
		HARDEN_CFLAGS="$HARDEN_CFLAGS $obs_arch_flag"
	else
		OBS_HARDEN_MISSING="$OBS_HARDEN_MISSING $obs_arch_flag"
	fi
fi
if obs_probe_fortify 3; then
	OBS_FORTIFY_LEVEL=3
elif obs_probe_fortify 2; then
	OBS_FORTIFY_LEVEL=2
	OBS_HARDEN_MISSING="$OBS_HARDEN_MISSING -D_FORTIFY_SOURCE=3(using 2)"
else
	OBS_FORTIFY_LEVEL=
	OBS_HARDEN_MISSING="$OBS_HARDEN_MISSING -D_FORTIFY_SOURCE"
fi
[ -n "$OBS_FORTIFY_LEVEL" ] && HARDEN_CFLAGS="$HARDEN_CFLAGS -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=$OBS_FORTIFY_LEVEL"

HARDEN_LDFLAGS=""
for obs_f in -Wl,-z,relro -Wl,-z,now -Wl,-z,noexecstack; do
	if obs_probe_cflag "$obs_f"; then
		HARDEN_LDFLAGS="$HARDEN_LDFLAGS $obs_f"
	else
		OBS_HARDEN_MISSING="$OBS_HARDEN_MISSING $obs_f"
	fi
done
HARDEN_LDFLAGS=${HARDEN_LDFLAGS# }
export HARDEN_CFLAGS HARDEN_LDFLAGS OBS_FORTIFY_LEVEL OBS_HARDEN_MISSING
unset obs_f obs_arch_flag
