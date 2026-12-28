# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by ci/build-deps.sh and by PREFIX/obsidianite-env.sh (DECISIONS.md
# D-BUILD-10). Keeps a Homebrew/Linuxbrew installation from leaking into the
# build: its binutils `ld` searches Homebrew's lib directory first and links
# Homebrew's libffi/libmount/libblkid, which need a newer glibc than the
# system has (Ubuntu 22.04: "undefined reference to `__isoc23_sscanf@GLIBC_2.38'").
#  - the system tool directories go in front of PATH (Homebrew-only tools such
#    as ninja stay usable behind them);
#  - Homebrew entries are removed from the library, header, pkg-config, data
#    and typelib search variables.

obs_is_brew() { # path → 0 if it lies inside a Homebrew/Linuxbrew prefix
	case "$1" in
		*/linuxbrew/*|*/.linuxbrew|*/.linuxbrew/*|/home/linuxbrew|/home/linuxbrew/*) return 0 ;;
	esac
	[ -n "${HOMEBREW_PREFIX:-}" ] && case "$1" in "$HOMEBREW_PREFIX"|"$HOMEBREW_PREFIX"/*) return 0 ;; esac
	return 1
}

obs_strip_brew() { # colon list → the same list without Homebrew entries
	obs_out=
	obs_rest=$1
	while [ -n "$obs_rest" ]; do
		obs_e=${obs_rest%%:*}
		case "$obs_rest" in *:*) obs_rest=${obs_rest#*:} ;; *) obs_rest= ;; esac
		[ -z "$obs_e" ] && continue
		obs_is_brew "$obs_e" && continue
		obs_out=${obs_out:+$obs_out:}$obs_e
	done
	printf '%s' "$obs_out"
}

for obs_v in LD_LIBRARY_PATH LIBRARY_PATH CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH \
             PKG_CONFIG_PATH XDG_DATA_DIRS GI_TYPELIB_PATH ACLOCAL_PATH; do
	eval "obs_val=\${$obs_v:-}"
	if [ -n "$obs_val" ]; then
		obs_val=$(obs_strip_brew "$obs_val")
		if [ -n "$obs_val" ]; then export "$obs_v=$obs_val"; else unset "$obs_v"; fi
	fi
done
# System compiler, linker, assembler and pkg-config before anything else.
PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:$PATH"
export PATH
unset obs_v obs_val obs_out obs_rest obs_e
