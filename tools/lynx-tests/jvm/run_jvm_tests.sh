#!/usr/bin/env bash
# JVM tests for the pure-Kotlin parts of the fork (no Android SDK needed).
#   KOTLINC=/path/to/kotlinc COROUTINES=/path/to/kotlinx-coroutines-core-jvm.jar \
#   XZ_JAR=/path/to/xz-1.10.jar JSON_JAR=/path/to/json-20240303.jar tools/lynx-tests/jvm/run_jvm_tests.sh
# (xz: org.tukaani:xz:1.10, the app's; json: org.json:json, stands in for Android's org.json - both from Maven Central)
# Also type-checks MultiModelRunner/PauseSegmenter/TextPolish against the real shared types (Android classes are stubbed).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
SH="$HERE/../../../shared/src/main/java/org/futo/voiceinput/shared"
KC=${KOTLINC:-kotlinc}
CP=${COROUTINES:?set COROUTINES to kotlinx-coroutines-core-jvm.jar}
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
q() { grep -v "^warning\|JAVA_TOOL_OPTIONS\|_JAVA_OPTIONS" || true; }

echo "== text rules";   "$KC" "$HERE/TextPolishTest.kt" "$SH/whisper/TextPolish.kt" "$SH/whisper/SpokenNumbers.kt" -include-runtime -d "$OUT/tp.jar" 2>&1 | q; java -cp "$OUT/tp.jar" TextPolishTestKt 2>&1 | q
echo "== spoken numbers (1.15.0)"; "$KC" "$HERE/SpokenNumbersTest.kt" "$SH/whisper/SpokenNumbers.kt" "$SH/whisper/TextPolish.kt" -include-runtime -d "$OUT/sn.jar" 2>&1 | q; java -cp "$OUT/sn.jar" SpokenNumbersTestKt 2>&1 | q
echo "== text language (1.15.0)"; "$KC" "$HERE/TextLanguageTest.kt" "$HERE/StubWebRtc.kt" "$SH/whisper/TextLanguage.kt" "$SH/whisper/PhraseGroup.kt" "$SH/whisper/PauseSegmenter.kt" "$SH/whisper/LanguageCheck.kt" "$SH/whisper/TextPolish.kt" "$SH/whisper/SpokenNumbers.kt" -cp "$CP" -include-runtime -d "$OUT/tl.jar" 2>&1 | q; java -cp "$OUT/tl.jar:$CP" TextLanguageTestKt 2>&1 | q
echo "== kept audio, speed plan (1.15.0)"; "$KC" "$HERE/KeptAudioTest.kt" "$SH/KeptAudio.kt" "$HERE/../../../app/src/main/java/org/futo/voiceinput/speed/SpeedPlan.kt" -cp "$CP" -include-runtime -d "$OUT/ka.jar" 2>&1 | q; java -cp "$OUT/ka.jar:$CP" KeptAudioTestKt 2>&1 | q
echo "== segmenter";    "$KC" "$HERE/SegmenterTest.kt" "$HERE/StubWebRtc.kt" "$SH/whisper/PauseSegmenter.kt" -cp "$CP" -include-runtime -d "$OUT/seg.jar" 2>&1 | q; java -cp "$OUT/seg.jar:$CP" SegmenterTestKt 2>&1 | q
echo "== voice level";  "$KC" "$HERE/VoiceLevelTest.kt" "$SH/VoiceLevel.kt" -include-runtime -d "$OUT/vl.jar" 2>&1 | q; java -cp "$OUT/vl.jar" VoiceLevelTestKt 2>&1 | q
echo "== cpu threads";  "$KC" "$HERE/CpuThreadsTest.kt" "$SH/CpuThreads.kt" -include-runtime -d "$OUT/ct.jar" 2>&1 | q; java -cp "$OUT/ct.jar" CpuThreadsTestKt 2>&1 | q
echo "== glossary (real GlossaryProcessor, stubbed Android)"
"$KC" "$HERE/GlossaryTest.kt" "$HERE"/stubs/*.kt "$SH/types/Language.kt" "$SH/types/ModelData.kt" "$SH/types/ModelInferenceCallback.kt" \
  "$SH/whisper/Dictionary.kt" "$SH/whisper/ModelManager.kt" "$SH/whisper/MultiModelRunner.kt" "$SH/whisper/PauseSegmenter.kt" \
  "$SH/whisper/TextPolish.kt" "$SH/whisper/SpokenNumbers.kt" "$SH/whisper/TextLanguage.kt" "$SH/whisper/PhraseGroup.kt" "$SH/whisper/LanguageCheck.kt" "$SH/whisper/BlankResult.kt" "$SH/ggml/WhisperGGML.kt" -cp "$CP" -include-runtime -d "$OUT/gl.jar" 2>&1 | q
java -cp "$OUT/gl.jar:$CP" GlossaryTestKt 2>&1 | q
echo "== backup + dictionary import (+ GNU tar interop)"
XZ=${XZ_JAR:?set XZ_JAR to org.tukaani xz-1.10.jar}; JS=${JSON_JAR:?set JSON_JAR to org.json json.jar}
A="$HERE/../../../app/src/main/java/org/futo/voiceinput/backup"
"$KC" "$HERE/BackupTest.kt" "$A/Tar.kt" "$A/BackupFormat.kt" "$A/BackupArchive.kt" "$A/DictionaryImport.kt" "$SH/whisper/Dictionary.kt" \
  -cp "$XZ:$JS" -include-runtime -d "$OUT/bk.jar" 2>&1 | q
I="$OUT/interop"; mkdir -p "$I/src/models"
head -c 100000 /dev/urandom > "$I/src/models/$(printf 'L%.0s' $(seq 1 160)).bin"
echo hi > "$I/src/models/Größe ünïcödé.bin"
(cd "$I/src" && tar --format=gnu -cJf "$I/gnu.tar.xz" models)
java -cp "$OUT/bk.jar:$XZ:$JS" BackupTestKt "$I" 2>&1 | q
mkdir -p "$I/x" && tar -xJf "$I/interop.tar.xz" -C "$I/x"
n=$(find "$I/x" -type f | wc -l); big=$(find "$I/x" -name random.bin -size 1234567c | wc -l)
[ "$n" = 7 ] && [ "$big" = 1 ] && ls "$I/x/models" | grep -q "ünïcödé" && echo "GNU tar extracts our archive ok" || { echo "FAIL GNU tar extract ($n files)"; exit 1; }
echo "all JVM checks done"
