#!/usr/bin/env bash
# Dev-only screenshot tests: renders the app's Compose screens on the JVM (Paparazzi / Android layoutlib), no device.
# Works on a temporary copy of the repository with the Paparazzi plugin added, so the real build files stay untouched.
#   tools/lynx-tests/screenshots/run_screenshots.sh [record|verify]      (default: record)
# Output: tools/lynx-tests/screenshots/out/*.png
set -euo pipefail
MODE=${1:-record}
REPO=$(cd "$(dirname "$0")/../../.." && pwd)
WORK=${WORK:-$(mktemp -d)}; mkdir -p "$WORK"
OUT="$REPO/tools/lynx-tests/screenshots/out"
PAPARAZZI=${PAPARAZZI:-2.0.0-alpha05.1}

(cd "$REPO" && tar --exclude='./.gradle' --exclude='*/build' --exclude='./build' --exclude='*/.cxx' --exclude='./.git' \
  --exclude='./tools/lynx-tests/screenshots/out' -cf - .) | (cd "$WORK" && tar -xf -)
cd "$WORK"
# root: make the plugin available (not applied)
sed -i "0,/^plugins {/s//plugins {\n    id 'app.cash.paparazzi' version '$PAPARAZZI' apply false/" build.gradle
# app: apply it, add the test sources and JUnit
cat >> app/build.gradle <<GRADLE

// ---- added by run_screenshots.sh (dev-only, temporary copy) ----
apply plugin: 'app.cash.paparazzi'
android.sourceSets.test.java.srcDirs += file('../tools/lynx-tests/screenshots/src')
dependencies { testImplementation 'junit:junit:4.13.2' }
GRADLE
# a local JDK 21 is enough (the wrapper otherwise asks for a JetBrains runtime download)
[ -n "${USE_LOCAL_JDK:-}" ] && sed -i '/^toolchainVendor=/d; /^toolchainUrl/d' gradle/gradle-daemon-jvm.properties

TASK=$([ "$MODE" = verify ] && echo verifyPaparazziFDroidDebug || echo recordPaparazziFDroidDebug)
./gradlew --no-daemon ":app:$TASK" "${@:2}"
mkdir -p "$OUT"
rm -f "$OUT"/*.png
cp app/src/test/snapshots/images/*.png "$OUT"/ 2>/dev/null || true
# animations (Paparazzi gif()): animated PNG, one frame per step
for v in app/src/test/snapshots/videos/*.png; do [ -e "$v" ] && cp "$v" "$OUT/$(basename "$v" .png).anim.png"; done
echo "screenshots: $OUT ($(ls "$OUT" | wc -l) files)"
