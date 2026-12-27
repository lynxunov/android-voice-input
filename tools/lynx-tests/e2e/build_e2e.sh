#!/usr/bin/env bash
# Builds the end-to-end harness (see E2EMain.kt).
#   BUILD=/tmp/lynx-e2e WEBRTC_VAD=/path/webrtcvad-2.0.10 KOTLINC=... COROUTINES=... JAVA_HOME=... [ENGINE=other transcribe.cpp checkout] tools/lynx-tests/e2e/build_e2e.sh
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../../.." && pwd); SH=$ROOT/shared/src/main/java/org/futo/voiceinput/shared
B=${BUILD:-/tmp/lynx-e2e}; mkdir -p "$B"
if [ -z "${KT_ONLY:-}" ]; then
  cmake -S "$HERE" -B "$B" -G Ninja -DWEBRTC_VAD="${WEBRTC_VAD:?}" -DTRANSCRIBE_BUILD_TESTS=OFF ${ENGINE:+-DENGINE="$ENGINE"} > "$B/cmake.log"
  cmake --build "$B" --target voiceinput lynxvad > "$B/build.log" || { tail -30 "$B/build.log"; exit 1; }
fi
J=$HERE/../jvm/stubs
python3 "$HERE/../android/gen_r_stub.py" "$ROOT/shared/src/main/res" org.futo.voiceinput.shared "$B/R_shared.kt"
"${KOTLINC:-kotlinc}" "$HERE"/*.kt "$B/R_shared.kt" "$J/Ctx.kt" "$J/Log.kt" "$J/Lru.kt" "$J/Stubs.kt" "$J/Annot.kt" "$J/Json.kt" \
  "$SH"/types/{Language,ModelData,ModelInferenceCallback}.kt "$SH/Models.kt" "$SH"/whisper/*.kt "$SH/ggml/WhisperGGML.kt" \
  -cp "${COROUTINES:?}" -include-runtime -d "$B/e2e.jar" > "$B/kt.log" 2>&1 || { grep -A3 "error" "$B/kt.log"; exit 1; }
echo "built: java -Dlib=$B -cp $B/e2e.jar:$COROUTINES E2EMainKt …"
