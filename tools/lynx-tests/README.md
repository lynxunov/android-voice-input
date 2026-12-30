# lynx-tests

Checks that run **without** Gradle / the Android SDK (only `android/` needs a platform `android.jar`). Not part of the Gradle build.

## jvm/ – Kotlin checks (fast)
```
KOTLINC=/path/to/kotlinc COROUTINES=/path/to/kotlinx-coroutines-core-jvm.jar \
XZ_JAR=/path/to/xz-1.10.jar JSON_JAR=/path/to/org.json.jar tools/lynx-tests/jvm/run_jvm_tests.sh
```
(`XZ_JAR` = `org.tukaani:xz:1.10` from Maven Central, `JSON_JAR` = `org.json:json` – Android's built-in `org.json` for the JVM.)
- `TextPolishTest.kt` – `TextPolish.kt`: chunk joiner (pauses inside sentences), slip-up cleanup, spoken punctuation, fuzzy dictionary, loop guard, hallucination filter.
- `SpokenNumbersTest.kt`, `TextLanguageTest.kt` (also `PhraseGroup`/`LanguageGrouper`), `KeptAudioTest.kt` (also `SpeedPlan`) – 1.15.0.
- `SegmenterTest.kt` – `PauseSegmenter.kt` with an energy-based stand-in detector: chunk boundaries, pause lengths, pause-button marker, vetoed chunks, 25 s limit, level gate (8 s minimum, range check).
- `GlossaryTest.kt` – the real `GlossaryProcessor` (dictionary entries with symbols, `$`, `\`, blanks, umlauts). Compiling it also type-checks `MultiModelRunner.kt`, `PauseSegmenter.kt`, `TextPolish.kt`, `Dictionary.kt` and `ModelManager.kt` against the real shared types; Android classes come from `jvm/stubs/` (extend the stubs when those files start using more of Android).
- `VoiceLevelTest.kt` – `VoiceLevel.kt` (recording animation follows the voice, not the total sound): quiet speech, speech over steady music, music/thumps without speech, background flag.
- `CpuThreadsTest.kt` – `CpuThreads.kt` (1.13.0): engine threads from the core clock layout (Exynos 2400, Snapdragon 8 Gen 3, unreadable …).
- `BackupTest.kt` – `backup/` (1.14.0): tar writer/reader (long, pax and Unicode names, empty and large files, damaged
  and cut-off archives, refused `..` paths), xz presets and the memory cap, settings/index/checksum formats, a full
  backup → restore round trip through `BackupArchive` (order, skipped items, missing index, damaged model file, cancel),
  dictionary import (txt, csv, json, jsonl, Gboard v1/v2, LeanType backup zip, merge). The script also checks that GNU
  `tar -xJf` reads our archives and that we read GNU tar's.
- `JoinHarness.kt` – reads per-chunk Whisper output (TSV from `sim/sim_chunks.py`) and applies the real joiner/cleanup; used with `sim/score_punct.py`.

## android/ – compile-level check of everything that is not Compose
```
ANDROID_JAR=/path/android-34-or-newer/android.jar COROUTINES=/path/kotlinx-coroutines-core-jvm.jar KOTLINC=/path/kotlinc XZ_JAR=/path/xz-1.10.jar tools/lynx-tests/android/run_android_typecheck.sh
```
- Type-checks all non-Compose Kotlin of `shared/` and `app/` against the real `android.jar` (androidx/VAD stubs in `stubs/`, `stubs_app/`; `R` classes are generated from `res/` by `gen_r_stub.py`; `trim.py` cuts the Compose parts out of `Util.kt` / `RecognizerView.kt`).
- `check_imports.py` – a repo-internal top-level symbol (incl. extension functions) used from another package without an import (all files, Compose ones too; a few known false-positive names are ignored in the script).
- `check_r.py` – every `R.type.name` in Kotlin exists in that module's resources.
- Cannot see: Compose API misuse, manifest merging, AAPT2 linking, native build.

## native/ – the JNI layer without the NDK
```
TRANSCRIBE_INCLUDE=/path/to/transcribe.cpp/include tools/lynx-tests/native/run_native_tests.sh
```
- Unit test of `ends_in_loop()` (greedy-loop early stop) extracted from `app/src/main/cpp/voiceinput.cpp`.
- With `TRANSCRIBE_INCLUDE`: clang syntax/type check of `voiceinput.cpp` against the real transcribe.cpp headers
  (Android log/sysconf headers are shimmed). Not a substitute for the NDK build.

`gaps_test.cpp` (1.15.0, part of `run_native_tests.sh`): `lynx_gaps.h`, speech without words.

## e2e/ – the app's real recognition path on a PC (1.15.0)
Unchanged Kotlin + unchanged `voiceinput.cpp` + transcribe.cpp + real WebRTC detector + real model files; no Android, no microphone.
Use this (not `sim2/`) to judge accuracy. Needs JDK, kotlinc, cmake, ninja, g++; `webrtcvad-2.0.10` source package from PyPI.
```
BUILD=/tmp/e2e WEBRTC_VAD=…/webrtcvad-2.0.10 KOTLINC=… COROUTINES=…/kotlinx-coroutines-core-jvm.jar JAVA_HOME=… tools/lynx-tests/e2e/build_e2e.sh
java -Dlib=/tmp/e2e -cp /tmp/e2e/e2e.jar:$COROUTINES E2EMainKt parakeet-ultra parakeet-ultra-Q8_0.gguf clips.tsv out.tsv num=1   # options: head of E2EMain.kt
python3 score.py clips.ref out.tsv; python3 diff.py clips.ref out.tsv      # word errors; every difference
```
Data (run in one work folder, FLEURS test files as described in `data_single.py`): `data_single.py N` single sentences, `data_mixed.py`
German/English mixes, background voices and music (`SONGS=folder`), `data_pauses.py` thinking pauses at word boundaries, `data_long.py`
50 s in one language, `data_short.py` (1.16.0) short sentences in English, German and French with pauses: `tri`, `aba`, `one` from piper voices in `tts/v/`
(2–4 per language), `f04`, `f05`, `f10`, `f05n` (1.17.0) brisk sentences in a room, `trireal`, `mono` from MInDS-14 (`tts/m_{en-GB,de-DE,fr-FR}.parquet`). `group=0` = phrase by phrase as before 1.15.0. Add `KT_ONLY=1` to rebuild only the Kotlin part.

## sim2/ – pipeline simulation on real songs, dictation and real speech over music / noise (1.9.0 – 1.12.0)
Faithful Python port of `PauseSegmenter.kt` + the segmented branch of `MultiModelRunner.kt`, with faster-whisper standing
in for transcribe.cpp; the decoding loop re-implements transcribe.cpp's Whisper recipe (temperature tiers, token
compression ratio, avg log-prob, no-speech skip, *last tier wins*), so decoding policies can be compared on identical audio.
```
pip install faster-whisper webrtcvad-wheels jiwer soundfile scipy numpy
# songs: JamendoLyrics MultiLang (Hugging Face dataset jamendolyrics/jamendolyrics, CC-licensed) -> $JAM/{mp3,lines}/, $JAM/JamendoLyrics.csv
JAM=jamendolyrics python3 audio_prep.py                 # 0-120 s, raw + "room" (speaker -> room -> phone mic)
CLIPS=../sim/clips python3 prep_dict.py                 # dictation (TTS clips from ../sim/gen_clean.py) over a song at +5 / 0 dB
SPEECH=speech python3 prep_real.py                      # real read speech (LibriSpeech dummy + MLS German parquet) clean / +5 / 0 dB
FW_MODELS=models python3 exp.py cur,F,Fa <item.kind,...> res.json    # policies are defined in exp.py (POL)
python3 tab.py res.json cur,F,Fa                        # WER table + decoder passes / tokens / encoder seconds
python3 lvl.py                                          # level range (p90 - p10 over 4 s) per recording: the gate's situation check
python3 under.py res.json Fa x                          # song chunks with far fewer words than the lyrics timing implies
python3 replay.py Fx8s3 <items> events.json             # cache-only re-run that logs every LoopGuard change
python3 prep_noise.py                                   # real speech over pink noise at 25 / 15 / 5 dB SNR (audio/rXX.pinkN.wav)
python3 situ.py                                         # situation check (background yes/no) per recording: share correct, switches per item
python3 hyst.py                                         # same with hysteresis on the range threshold (evaluated in 1.12.0, not adopted)
kotlinc voicelevel_main.kt ../../../shared/src/main/java/org/futo/voiceinput/shared/VoiceLevel.kt -include-runtime -d v.jar
VL_JAR=v.jar python3 voicelvl.py                        # recording animation: total loudness vs VoiceLevel against the clean voice track
python3 vltune.py                                       # VoiceLevel parameter sweep (Python model of the Kotlin class)
python3 prep_events.py train-00000-of-00002-*.parquet      # ESC-50 everyday sounds (HF ashraq/esc50) -> audio_ev/
python3 vl3.py -c                                       # 1.13.0 animation: voice-likeness gates vs 1.12.0 (+ per category)
VL_JAR=v.jar python3 vlcheck.py                         # the Kotlin VoiceLevel equals the Python model (vl3_model.py)
```
Policies `C1`, `C1b`, `C2b` (continuous pause length from the level range), `Auto8`, `AutoH` (hysteresis) are the 1.12.0
candidates; see FORK.md 1.12.0 for the table.
`cur` = 1.8.1 behaviour, `F` = 1.9.0 without the level gate, `Fa` = 1.9.0 as shipped, `Auto` = 1.11.0 (`Fx8s3` + 250 ms pause under background sound), `Fx8s3` = 1.10.0 (gate only under
background sound and after 8 s, LoopGuard long units need 3 copies or 2 + a cut-off copy; `lg_long_need=3`).
Numbers in FORK.md (1.9.0, 1.10.0).

## dict/ – dictionary matching on hard names and tech terms (1.11.0)
TTS clips (Piper, see `sim/`) of hard names / tech terms in EN+DE sentences, decoded with faster-whisper (with and
without a glossary prompt), then scored with the real Kotlin `FuzzyDictionary` / `SoundsLike` through `DictHarness.kt`;
false replacements are counted on ordinary transcripts (a `decode_cache.pkl` from `sim2/`).
```
AUDIO=<folder with models/piper> OUT=names python3 names_gen.py && OUT=names FW_MODELS=models python3 names_dec.py
kotlinc DictHarness.kt ../../../shared/src/main/java/org/futo/voiceinput/shared/whisper/TextPolish.kt -include-runtime -d dict.jar
OUT=names HARNESS=dict.jar SIM_CACHE_NEG=../sim2/decode_cache.pkl python3 names_eval.py
AUDIO=... OUT=terms python3 terms_gen.py && OUT=terms python3 terms_dec.py
```

## native/run_fdload_test.sh – model files through their descriptor (1.13.0)
Builds transcribe.cpp on the host like the app (shared libraries, libc++ linked statically, `app/src/main/cpp/lynx_fd_files.cmake`),
then, as root, opens a model, drops to uid 65534 (re-opening "/proc/self/fd/N" is now refused, as on Android without
"All files access") and loads it through the descriptor; also a byte-exact stream check of the wrapper. Needs clang + libc++.
```
MODEL=tiny_en_acft_q8_0.bin AUDIO=speech16k.f32 tools/lynx-tests/native/run_fdload_test.sh
```

## screenshots/ – dev-only screenshot tests (1.12.0)
Renders the settings screens, the Dictionary (list + edit dialog body), the Model Manager cards, the theme cards and the
recording window in several themes with Paparazzi (layoutlib, no device). The app itself does not depend on Paparazzi:
the script copies the repository to `$WORK`, adds the plugin and the tests there, and copies the PNGs back to `out/`.
```
ANDROID_HOME=/path/sdk [USE_LOCAL_JDK=1] WORK=/tmp/shots tools/lynx-tests/screenshots/run_screenshots.sh record   # or: verify
```
`USE_LOCAL_JDK=1` drops the JetBrains toolchain lines in the copy (for machines without access to its download server).
Dialog windows cannot be captured, so dialogs are shown through their body composables. Look at the PNGs after every
UI change. Animations (Paparazzi `gif()`, 1.14.0: the moving progress bar) are saved as animated PNG,
`*.anim.png`, one frame per step – check every frame, not just the first.
`ShotSettings.kt` resets the settings store to a fixed state before every test, so screens that read settings
render the same in every run.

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
