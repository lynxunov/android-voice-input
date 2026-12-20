#!/bin/sh
# 1.13.0: host test of the model-through-descriptor loading (lynx_fd_files.c). Needs root (drops to uid 65534),
# clang + libc++ (static, like the NDK), a ggml/gguf whisper model and optionally 16 kHz mono f32 audio.
#   MODEL=ggml-tiny.bin [AUDIO=x.f32] [BUILD=/tmp/fdload] tools/lynx-tests/native/run_fdload_test.sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
BUILD=${BUILD:-/tmp/lynx-fdload}
: "${MODEL:?set MODEL to a whisper model file}"
rm -rf "$BUILD"
cmake -S "$HERE/fdload" -B "$BUILD" -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_CXX_FLAGS="-stdlib=libc++" -DCMAKE_SHARED_LINKER_FLAGS="-stdlib=libc++ -static-libstdc++ -lc++abi" \
  -DCMAKE_EXE_LINKER_FLAGS="-stdlib=libc++ -static-libstdc++ -lc++abi" -DTRANSCRIBE_BUILD_TESTS=OFF > "$BUILD.cmake.log"
cmake --build "$BUILD" --target fdload_test fdstream_test > "$BUILD.build.log"
echo "== wrapped fopen/stat in the libraries"
for l in $(find "$BUILD" \( -name "libtranscribe.so*" -o -name "libggml-base.so*" -o -name "libggml.so*" \) -type f); do
  printf '%s: %s wrapper(s), exported: %s\n' "$(basename "$l")" "$(nm "$l" | grep -cE " t __wrap_(fopen|stat)$")" "$(nm -D --defined-only "$l" | grep -cE " __wrap_(fopen|stat)$" || true)"
done
echo "== stream check"
"$BUILD/fdstream_test" "$MODEL"
echo "== load test"
"$BUILD/fdload_test" "$MODEL" ${AUDIO:-}
