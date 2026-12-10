#!/usr/bin/env bash
# Kotlin type-check of everything that can be compiled WITHOUT Gradle/AGP/Compose, against a real android.jar.
# Catches 'Unresolved reference' / missing-import / wrong-signature slips before a Gradle build does.
#   ANDROID_JAR=/path/android.jar COROUTINES=/path/kotlinx-coroutines-core-jvm.jar [KOTLINC=...] tools/lynx-tests/android/run_android_typecheck.sh
# (android.jar: any API 34+ platform jar, e.g. $ANDROID_HOME/platforms/android-36/android.jar)
# Covered: all shared/ non-Compose code (AudioRecognizer, Models, types, whisper, util, ggml) + app Settings, SafBackedModel,
#          ModelUriStore, Util (Compose part cut off). Not covered: Compose UI files (checked by check_imports.py + R-name check).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../../.." && pwd)
KC=${KOTLINC:-kotlinc}; AJ=${ANDROID_JAR:?set ANDROID_JAR}; CO=${COROUTINES:?set COROUTINES}
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
SH=$ROOT/shared/src/main/java/org/futo/voiceinput/shared; A=$ROOT/app/src/main/java/org/futo/voiceinput
python3 "$HERE/gen_r_stub.py" "$ROOT/shared/src/main/res" org.futo.voiceinput.shared "$OUT/R_shared.kt"
python3 "$HERE/gen_r_stub.py" "$ROOT/app/src/main/res" org.futo.voiceinput "$OUT/R_app.kt"
python3 "$HERE/trim.py" "$ROOT" "$OUT"
echo "== kotlinc type-check"
"$KC" "$HERE"/stubs/*.kt "$HERE"/stubs_app/*.kt "$OUT"/*.kt \
  "$SH/SoundPlayer.kt" "$SH/VoiceLevel.kt" "$SH/AudioRecognizer.kt" "$SH/Models.kt" "$SH"/types/*.kt "$SH"/whisper/*.kt "$SH"/util/*.kt "$SH"/ggml/*.kt \
  "$A/settings/Settings.kt" "$A/models/SafBackedModel.kt" "$A/models/ModelUriStore.kt" "$A/models/StorageAccess.kt" \
  -cp "$AJ:$CO" -d "$OUT/classes" < /dev/null 2>&1 | { grep -v "^warning\|JAVA_TOOL\|_JAVA_OPTIONS" || true; } | tee "$OUT/log.txt"
if grep -q "error:" "$OUT/log.txt"; then echo "TYPECHECK FAILED"; exit 1; fi
echo "== StorageAccess.realPathFromDocumentId (runs against android.jar: the function touches no Android API)"
"$KC" "$HERE/StorageAccessTest.kt" -cp "$OUT/classes:$AJ" -Xfriend-paths="$OUT/classes" -d "$OUT/sa" < /dev/null 2>&1 | { grep -v "^warning\|JAVA_TOOL\|_JAVA_OPTIONS" || true; }
KLIB=$(dirname "$(readlink -f "$(command -v "$KC")")")/../lib
java -cp "$OUT/sa:$OUT/classes:$KLIB/kotlin-stdlib.jar:$AJ" StorageAccessTestKt
echo "== resource names + imports (Compose files included)"
python3 "$HERE/check_imports.py" "$ROOT"
python3 "$HERE/check_r.py" "$ROOT" "$OUT/R_app.kt" "$OUT/R_shared.kt"
echo "android type-check OK"
