# lynx-tests

Checks that run **without** Gradle / the Android SDK (only `android/` needs a platform `android.jar`). Not part of the Gradle build.

## jvm/ – Kotlin checks (fast)
```
KOTLINC=/path/to/kotlinc COROUTINES=/path/to/kotlinx-coroutines-core-jvm.jar tools/lynx-tests/jvm/run_jvm_tests.sh
```
- `TextPolishTest.kt` – `TextPolish.kt`: chunk joiner (pauses inside sentences), slip-up cleanup, spoken punctuation, fuzzy dictionary, loop guard, hallucination filter.
- `SegmenterTest.kt` – `PauseSegmenter.kt` with an energy-based stand-in detector: chunk boundaries, pause lengths, pause-button marker, vetoed chunks, 25 s limit.
- `GlossaryTest.kt` – the real `GlossaryProcessor` (dictionary entries with symbols, `$`, `\`, blanks, umlauts). Compiling it also type-checks `MultiModelRunner.kt`, `PauseSegmenter.kt`, `TextPolish.kt`, `Dictionary.kt` and `ModelManager.kt` against the real shared types; Android classes come from `jvm/stubs/` (extend the stubs when those files start using more of Android).
- `JoinHarness.kt` – reads per-chunk Whisper output (TSV from `sim/sim_chunks.py`) and applies the real joiner/cleanup; used with `sim/score_punct.py`.

## android/ – compile-level check of everything that is not Compose
```
ANDROID_JAR=/path/android-34-or-newer/android.jar COROUTINES=/path/kotlinx-coroutines-core-jvm.jar KOTLINC=/path/kotlinc tools/lynx-tests/android/run_android_typecheck.sh
```
- Type-checks all non-Compose Kotlin of `shared/` and `app/` against the real `android.jar` (androidx/VAD stubs in `stubs/`, `stubs_app/`; `R` classes are generated from `res/` by `gen_r_stub.py`; `trim.py` cuts the Compose parts out of `Util.kt` / `RecognizerView.kt`).
- `check_imports.py` – a repo-internal top-level symbol (incl. extension functions) used from another package without an import (all files, Compose ones too; a few known false-positive names are ignored in the script).
- `check_r.py` – every `R.type.name` in Kotlin exists in that module's resources.
- Cannot see: Compose API misuse, manifest merging, AAPT2 linking, native build.

## sim/ – audio simulation (Python, needs time and downloads)
Work directory layout: `clips/` (generated), `models/` (faster-whisper `base`/`small` CTranslate2 folders as `models/faster-whisper-<name>`, Piper voices under `models/piper/`), `tools/` (these scripts).
```
pip install faster-whisper piper-tts webrtcvad-wheels jiwer soundfile scipy numpy
python3 tools/gen_clean.py                                   # TTS clips with thinking pauses + reference texts
python3 tools/run_matrix.py base base,loopg street_0,babble_6,whisper_public en1,en2,de1,mix1   # model variants scenarios clips
python3 tools/agg.py log.txt                                 # mean WER table
python3 tools/sim_chunks.py small en1,en2,en3,de1 chunks.tsv # per-chunk output + pause gaps
java -cp join.jar JoinHarnessKt chunks.tsv joined.tsv && python3 tools/score_punct.py joined.tsv
```
This is faster-whisper on synthetic audio, **not** the app's engine: use it to compare variants on identical audio, not for absolute accuracy.
