#!/usr/bin/env bash
# JVM tests for the pure-Kotlin parts of the fork (no Android SDK needed).
#   KOTLINC=/path/to/kotlinc COROUTINES=/path/to/kotlinx-coroutines-core-jvm.jar tools/lynx-tests/jvm/run_jvm_tests.sh
# Also type-checks MultiModelRunner/PauseSegmenter/TextPolish against the real shared types (Android classes are stubbed).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
SH="$HERE/../../../shared/src/main/java/org/futo/voiceinput/shared"
KC=${KOTLINC:-kotlinc}
CP=${COROUTINES:?set COROUTINES to kotlinx-coroutines-core-jvm.jar}
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
q() { grep -v "^warning\|JAVA_TOOL_OPTIONS\|_JAVA_OPTIONS" || true; }

echo "== text rules";   "$KC" "$HERE/TextPolishTest.kt" "$SH/whisper/TextPolish.kt" -include-runtime -d "$OUT/tp.jar" 2>&1 | q; java -cp "$OUT/tp.jar" TextPolishTestKt 2>&1 | q
echo "== segmenter";    "$KC" "$HERE/SegmenterTest.kt" "$HERE/StubWebRtc.kt" "$SH/whisper/PauseSegmenter.kt" -cp "$CP" -include-runtime -d "$OUT/seg.jar" 2>&1 | q; java -cp "$OUT/seg.jar:$CP" SegmenterTestKt 2>&1 | q
echo "== voice level";  "$KC" "$HERE/VoiceLevelTest.kt" "$SH/VoiceLevel.kt" -include-runtime -d "$OUT/vl.jar" 2>&1 | q; java -cp "$OUT/vl.jar" VoiceLevelTestKt 2>&1 | q
echo "== glossary (real GlossaryProcessor, stubbed Android)"
"$KC" "$HERE/GlossaryTest.kt" "$HERE"/stubs/*.kt "$SH/types/Language.kt" "$SH/types/ModelData.kt" "$SH/types/ModelInferenceCallback.kt" \
  "$SH/whisper/Dictionary.kt" "$SH/whisper/ModelManager.kt" "$SH/whisper/MultiModelRunner.kt" "$SH/whisper/PauseSegmenter.kt" \
  "$SH/whisper/TextPolish.kt" "$SH/whisper/BlankResult.kt" "$SH/ggml/WhisperGGML.kt" -cp "$CP" -include-runtime -d "$OUT/gl.jar" 2>&1 | q
java -cp "$OUT/gl.jar:$CP" GlossaryTestKt 2>&1 | q
echo "all JVM checks done"
