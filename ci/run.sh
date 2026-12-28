#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# ledit CI pipeline (plan §6, adapted to this tree; see DECISIONS.md D-CI-*).
# Stages run in order; any failure stops the pipeline. Long jobs run in the
# background with their pid recorded and are waited on.
#
# usage: ci/run.sh [STAGE...]     (default: all stages)
# env:   DEPS_PREFIX (pinned deps, default /opt/obsidianite-deps)
#        FUZZ_SECONDS (default 3600), BUILD=build
#        stage "app": APP_PREFIX (installed prefix of BUILD), CORPUS (perf
#        corpus dir), optional BASELINE_PREFIX/BASELINE_BUILD (gedit 51.1)
set -euo pipefail
cd "$(dirname "$0")/.."
DEPS_PREFIX=${DEPS_PREFIX:-$HOME/.local/obsidianite-deps}
B=${BUILD:-build}
ARCH=$(uname -m)
FUZZ_SECONDS=${FUZZ_SECONDS:-3600}
# Paths, supported hardening flags and per-system meson options written by
# ci/build-deps.sh (D-BUILD-8).
if [ -f "$DEPS_PREFIX/obsidianite-env.sh" ]; then
  . "$DEPS_PREFIX/obsidianite-env.sh"
else
  . ci/toolchain-flags.sh
  OBS_CFLAGS=$HARDEN_CFLAGS OBS_LDFLAGS=$HARDEN_LDFLAGS OBS_MESON_ARGS=
fi
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct 2>/dev/null || cat SOURCE_DATE_EPOCH)}
mkdir -p audit fuzz-logs fuzz-out
STAGES=${*:-"lint audit-net build test sanitize fuzz egress strace app harden package"}
has() { case " $STAGES " in *" $1 "*) return 0;; esac; return 1; }

# 1. Lint
if has lint; then
  codespell -L caf,gir,te,oint,multline,clos --skip='tests/fuzz/corpus' gedit/obsidianite theme tests/obsidianite tests/fuzz ci README.md DECISIONS.md
  # gcc-only warning options in a gcc compile database are not errors for clang-tidy
  [ -f $B/compile_commands.json ] && clang-tidy -p $B --quiet --extra-arg=-Wno-unknown-warning-option \
    --checks='-*,clang-analyzer-*,bugprone-*,cert-*,-bugprone-easily-swappable-parameters,-bugprone-reserved-identifier,-cert-dcl37-c,-cert-dcl51-cpp,-bugprone-assignment-in-if-condition,-bugprone-narrowing-conversions,-bugprone-branch-clone,-bugprone-multi-level-implicit-pointer-conversion,-bugprone-casting-through-void,-bugprone-sizeof-expression,-clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling' \
    --warnings-as-errors='clang-analyzer-*' gedit/obsidianite/*.c > audit/static/clang-tidy-obsidianite.txt 2>&1 \
    || { cat audit/static/clang-tidy-obsidianite.txt; exit 1; }
  # cppcheck: no finding beyond the reviewed upstream baseline
  cppcheck --library=gtk --enable=warning,performance --std=c11 -q -j"$(nproc)" \
    --template='{file}:{severity}:{id}:{message}' gedit plugins 2> audit/static/cppcheck-fork.txt
  LC_ALL=C sort -u audit/static/cppcheck-fork.txt | LC_ALL=C comm -13 <(LC_ALL=C sort -u audit/static/cppcheck-baseline.txt) - > audit/static/cppcheck-new-vs-baseline.txt
  test ! -s audit/static/cppcheck-new-vs-baseline.txt || { cat audit/static/cppcheck-new-vs-baseline.txt; exit 1; }
  shellcheck -S warning install.sh
  python3 -I ci/keybinding-audit.py . > audit/ux/keybinding-audit.txt
  python3 -I theme/gen.py --tokens theme/obsidianite.tokens --contrast > audit/ux/contrast.txt
fi

# 2. Telemetry / network audit (the tree has gedit/, not src/)
if has audit-net; then
  LC_ALL=C grep -RInEl 'telemetr|analytic|sentry|crash.?report|SoupSession|libsoup|curl_|webkit|getaddrinfo' \
    gedit/ plugins/ 2>/dev/null | LC_ALL=C sort -u > audit/net.hits || true
  LC_ALL=C sort -u audit/net.allow > audit/net.allow.sorted
  LC_ALL=C comm -23 audit/net.hits audit/net.allow.sorted > audit/net.unreviewed
  test ! -s audit/net.unreviewed || { cat audit/net.unreviewed; exit 1; }
fi

# 3. Build (release flags of §2.1; -fPIE comes from b_pie, see D-BUILD-2)
if has build; then
  # shellcheck disable=SC2086
  [ -d $B ] || CFLAGS="$OBS_CFLAGS" LDFLAGS="$OBS_LDFLAGS" \
    meson setup $B --buildtype=release -Db_lto=true -Db_pie=true -Dwerror=true -Dwarning_level=3 $OBS_MESON_ARGS
  ninja -C $B
fi

# 4. Tests
if has test; then
  meson test -C $B --print-errorlogs --no-suite gui
  xvfb-run -a -s "-screen 0 1600x1000x24" meson test -C $B --print-errorlogs --suite gui
fi

# 5. Sanitizers (non-GUI suite with leak detection; GUI suite with toolkit suppressions)
if has sanitize; then
  [ -d $B-asan ] || meson setup $B-asan --buildtype=debugoptimized -Db_sanitize=address,undefined -Db_lundef=false -Dgtk_doc=false -Dfuzzing=disabled
  ninja -C $B-asan
  ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
    meson test -C $B-asan --print-errorlogs --no-suite gui
  ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 LSAN_OPTIONS=suppressions=$PWD/tests/sanitizers/lsan-gui.supp \
    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
    xvfb-run -a meson test -C $B-asan --print-errorlogs --suite gui
  # TSan: the large-document core (index worker thread + concurrent readers)
  [ -d $B-tsan ] || meson setup $B-tsan --buildtype=debugoptimized -Db_sanitize=thread -Db_lundef=false \
    -Dgtk_doc=false -Dfuzzing=disabled
  ninja -C $B-tsan tests/obsidianite/test-large-core
  TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1 $B-tsan/tests/obsidianite/test-large-core
fi

# 6. Fuzz: every harness, in parallel, background + wait on each pid
if has fuzz; then
  [ -d $B-fuzz ] || CC=clang meson setup $B-fuzz -Dc_args="-fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer" \
    -Dc_link_args="-fsanitize=address,undefined" -Db_lundef=false -Dfuzzing=enabled -Dgtk_doc=false -Duser_documentation=false
  ninja -C $B-fuzz tests/fuzz/fuzz-loader tests/fuzz/fuzz-piece-table tests/fuzz/fuzz-markdown tests/fuzz/fuzz-uri \
    tests/fuzz/fuzz-html tests/fuzz/fuzz-math
  pids=()
  for h in $B-fuzz/tests/fuzz/fuzz-*; do
    [ -f "$h" ] && [ -x "$h" ] || continue
    name=$(basename "$h")
    mkdir -p "fuzz-corpus/$name"; cp -n tests/fuzz/corpus/$name/* "fuzz-corpus/$name/" 2>/dev/null || true
    supp=
    # pango/fontconfig caches (D-TEST-13)
    [ "$name" = fuzz-math ] && supp=suppressions=$PWD/tests/fuzz/lsan-math.supp
    LSAN_OPTIONS=$supp ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 nohup "$h" -max_total_time=$FUZZ_SECONDS -timeout=5 -rss_limit_mb=2048 \
      -max_len=65536 -artifact_prefix=fuzz-out/$name- "fuzz-corpus/$name" > "fuzz-logs/$name.log" 2>&1 &
    pids+=($!)
  done
  rc=0
  for p in "${pids[@]}"; do wait "$p" || rc=1; done
  test "$rc" -eq 0
fi

# 7. Egress test: the suite without a network namespace
if has egress; then
  unshare -rn meson test -C $B --no-rebuild --print-errorlogs --no-suite gui
  unshare -rn xvfb-run -a meson test -C $B --no-rebuild --print-errorlogs --suite gui
fi

# 8. Socket trace of the test suites: only AF_UNIX connects allowed
if has strace; then
  mkdir -p audit/privacy
  strace -f -qq --seccomp-bpf -e trace=connect,sendto,sendmsg -o audit/privacy/connect-tests-nongui.log meson test -C $B --no-rebuild --no-suite gui
  strace -f -qq --seccomp-bpf -e trace=connect,sendto,sendmsg -o audit/privacy/connect-tests-gui.log xvfb-run -a meson test -C $B --no-rebuild --suite gui
  ! grep -hE 'sa_family=AF_INET6?\b' audit/privacy/connect-tests-nongui.log audit/privacy/connect-tests-gui.log
fi

# 8b. Application level, on an installed prefix of this build (APP_PREFIX):
#     T-PRIV-3/-4, T-SEC-5, T-UX-1, parity vs gedit 51.1 (BASELINE_PREFIX,
#     BASELINE_BUILD) and T-PERF (CORPUS from tests/corpus/gen.sh).
if has app; then
  : "${APP_PREFIX:?APP_PREFIX: installed prefix of this build}"
  X() { xvfb-run -a -s "-screen 0 1600x1000x24" dbus-run-session -- "$@"; }
  X tests/privacy/t-priv-3.sh "$APP_PREFIX" audit/privacy
  X tests/privacy/t-priv-4.sh "$APP_PREFIX" audit/privacy
  W=$(mktemp -d); X tests/ux/run-atspi.sh "$APP_PREFIX" "$W"; cp "$W"/atspi-*.json audit/ux/
  L=$APP_PREFIX/lib/$ARCH-linux-gnu
  cc -O1 -g -o "$W/sec-regex" tests/security/sec-regex.c \
    $(PKG_CONFIG_PATH=$L/pkgconfig:$PKG_CONFIG_PATH pkg-config --cflags --libs ledit) -Wl,-rpath,$L/ledit
  X tests/security/t-sec-5.sh "$APP_PREFIX" audit/security "${CORPUS:?CORPUS}/single-line-1GiB.txt" "$W/sec-regex"
  rm -rf "$W"
  if [ -n "${BASELINE_PREFIX:-}" ]; then
    tests/parity/run-parity.sh "$BASELINE_PREFIX" "$APP_PREFIX" audit/parity "${BASELINE_BUILD:-}" "${BASELINE_BUILD:+$B}"
    ! grep -q FAIL audit/parity/summary.txt
    X tests/perf/run-perf.sh "$B" "$CORPUS" "$BASELINE_PREFIX" "$APP_PREFIX" audit/perf
    python3 -I tests/perf/check-thresholds.py tests/thresholds.toml audit/perf | tee audit/perf/t-perf-summary.txt
  fi
  { echo "# audit/connect.log: strace -f -e trace=connect,sendto,sendmsg. Pass: no AF_INET/AF_INET6 address."
    echo "## 1. application session (tests/privacy/t-priv-3.sh): remote-reference Markdown with preview on, large file, quit"
    cat audit/privacy/connect.log
    echo "## 2. non-GUI test suite"; cat audit/privacy/connect-tests-nongui.log 2>/dev/null
    echo "## 3. GUI test suite"; cat audit/privacy/connect-tests-gui.log 2>/dev/null
    echo "## AF_INET/AF_INET6 calls: $(cat audit/privacy/connect.log audit/privacy/connect-tests-*.log 2>/dev/null | grep -cE 'sa_family=AF_INET6?\b')"
  } > audit/connect.log
fi

# 9. Hardening verify + SBOM
if has harden; then
  mkdir -p audit/checksec
  for f in $B/gedit/ledit $B/gedit/libgedit-51.so $B/plugins/*/lib*.so; do
    checksec --output=csv --file="$f"
  done > audit/checksec/checksec.csv
  ! grep -vE '^Full RELRO,Canary found,NX enabled,(PIE enabled|DSO),' audit/checksec/checksec.csv
  python3 ci/sbom.py . $B audit/sbom.cdx.json
  python3 ci/sbom-validate.py audit/sbom.cdx.json
fi

# 10. Package (§8)
if has package; then
  ./ci/package.sh
fi
echo "CI OK"
