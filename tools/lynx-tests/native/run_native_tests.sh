#!/usr/bin/env bash
# Native checks without the NDK:
#  1) unit test of ends_in_loop() (greedy-loop early stop), extracted from voiceinput.cpp;
#  2) optional: clang syntax/type check of voiceinput.cpp against transcribe.cpp headers
#     (TRANSCRIBE_INCLUDE=<transcribe.cpp>/include, JDK_HOME for jni.h).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../../.." && pwd)
SRC="$ROOT/app/src/main/cpp/voiceinput.cpp"
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
python3 - "$SRC" "$OUT/loop.inc" <<'PY'
import sys
s = open(sys.argv[1]).read()
def block(start):
    i = s.index(start); return s[i:s.index('\n}' + (';' if start.startswith('struct') else '') + '\n', i) + 4]
open(sys.argv[2], 'w').write(block('struct LoopWatch {') + '\n' + block('static bool ends_in_loop(const char *text) {') + '\n' +
                             block('static bool loop_poll(LoopWatch &w, const char *text) {'))
PY
echo "== ends_in_loop + loop_poll"
${CXX:-g++} -std=c++17 -Wall -DLOOP_INC="\"$OUT/loop.inc\"" -o "$OUT/t" "$HERE/loop_test.cpp" && "$OUT/t"
echo "== speech without words (lynx_gaps.h, 1.15.0)"
${CXX:-g++} -std=c++17 -Wall -O2 -o "$OUT/gaps" "$HERE/gaps_test.cpp" && "$OUT/gaps"
if [ -n "${TRANSCRIBE_INCLUDE:-}" ]; then
  echo "== voiceinput.cpp syntax check (clang, NDK-free shims)"
  JH=${JDK_HOME:-$(dirname "$(dirname "$(readlink -f "$(command -v javac || command -v java)")")")}
  mkdir -p "$OUT/shim/bits" "$OUT/shim/android"
  echo '#include <unistd.h>' > "$OUT/shim/bits/sysconf.h"
  cat > "$OUT/shim/android/log.h" <<'H'
#pragma once
enum { ANDROID_LOG_VERBOSE = 2, ANDROID_LOG_DEBUG = 3, ANDROID_LOG_INFO = 4, ANDROID_LOG_WARN = 5, ANDROID_LOG_ERROR = 6 };
extern "C" int __android_log_print(int prio, const char* tag, const char* fmt, ...);
H
  clang++ -std=c++17 -fsyntax-only -Wall -Wno-unused-parameter -Wno-unused-variable -Wno-c++20-extensions \
    -I"$OUT/shim" -I"$ROOT/app/src/main/cpp" -I"$TRANSCRIBE_INCLUDE" -I"$JH/include" -I"$JH/include/linux" \
    -include android/log.h "$SRC" && echo "voiceinput.cpp OK"
fi
