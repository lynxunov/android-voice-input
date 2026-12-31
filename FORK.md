# Fork notes – Lynx Voice Input (lynxunov/android-voice-input)

Based on [futo-org/voice-input](https://github.com/futo-org/voice-input). This file lists every
intentional difference so that syncing with upstream stays mechanical:
`git fetch upstream && git merge upstream/master` — conflicts can only be in the places below.

> **Maintenance rule (requested by the maintainer): every change to this fork must update this file in the
> same commit – the differences list below and the change log at the end. Whoever (or whatever) changes
> the code is responsible for it.**

## License
Same terms as upstream: [FUTO Source First License 1.1](LICENSE.md) – non-commercial use only, no removal of
the Licensor's notices, and a prominent notice that this copy is modified (this file, the README banner and the
in-app *Credits* screen). The app name is **Lynx Voice Input**; it deliberately does not use FUTO's name.
This is a personal-use fork.

## Goals
Private, offline, on-device. Single flavor (`fDroid`). No telemetry, no in-app billing, no update checker,
no network permission, no Google Play integration, no model downloader. The only payment-related thing kept is
a *link* to FUTO's payment page that opens in the external browser (the license forbids removing payment
functionality from distributed copies).

## Differences from upstream

**Build**
- `app/build.gradle`: `applicationId com.lynxunov.voiceinput`, fixed `versionCode`/`versionName`,
  only the `fDroid` flavor (no per-flavor source sets), no OkHttp / ACRA / Play Billing dependencies,
  no crash-report properties.
- `shared/build.gradle`: the `downloadModel` task (fetches a model from the network at build time and
  bundles it in the APK) and its checksum helpers are removed. No model is bundled.

**Manifest**: removed `INTERNET`, `ACCESS_NETWORK_STATE`, `POST_NOTIFICATIONS`, `RECEIVE_BOOT_COMPLETED`;
no storage permission at all (1.12.0 added the optional `MANAGE_EXTERNAL_STORAGE`; 1.13.0 removed it again – picked
model files are read through their descriptor, see 1.13.0);
removed the download, payment, billing and update-checking components; `<queries>` for the `user_dictionary`
provider (1.14.0, dictionary import – package visibility on Android 11+); application class is
`LynxVoiceInputApplication`; added `models.ModelPickerActivity`.

**Removed directories/files**: `app/src/{dev,nonDev,withUpdateChecking,withoutUpdateChecking,playStoreBilling,payPalBilling}`,
`payments/`, `downloader/`, `settings/Payment*.kt`, `settings/pages/Payment.kt`, `CrashLoggingApplication.kt`.
All call sites (unpaid notices, update checks, billing, dev settings, "what's new") were removed from
`RecognizeActivity`, `VoiceInputMethodService`, `SettingsActivity`, `SettingsUtils`, `Settings`, `Home`,
`Advanced`, `InputTest`, `Credits`, `Help`.

**Added**
- `LynxVoiceInputApplication.kt`: replaces upstream's `CrashLoggingApplication` minus crash reporting.
  It must keep doing the three useful things that class did: load `libvoiceinput.so`, own the shared
  `ModelManager`, and call `DataStoreHelper.init()` (without it every blocking `getSetting()` silently
  returns its default).
- `models/`: Model Manager. The user picks each model file with the system file picker (persisted SAF
  permission). `SafBackedModel` wraps upstream's `ModelLoader`s, so all upstream screens and the recognizer
  work unchanged. Hook point: `loadRecognizerSettings()` in `Util.kt` (`withSafStorage`).
  Loading: the engine opens models by *path*, so the picked file is handed over as `/proc/self/fd/N`
  (zero-copy) after probing that Android lets the app re-open it that way. If not (scoped storage / some
  providers), a private copy is made **once** in `filesDir/selected-models`, reused afterwards, shown in the
  Model Manager and deletable there. Every load attempt records a diagnostic (shown in the Model Manager).
  Model Manager extras: per-model download link, SHA-256 verification (automatic once after choosing a file,
  plus a manual button; informational only), "Test load" button, file-name mismatch warning.
- `settings/pages/PaymentLink.kt`: "Support FUTO" screen (Home > About) with a button that opens FUTO's payment
  page in the browser. Replaces upstream's billing screens/notices.
- `strings-lynx.xml`: strings for the Model Manager (separate file to keep `strings.xml` merge-clean).
- `backup/` (1.14.0): `Tar.kt` (streaming ustar/pax writer + reader), `BackupFormat.kt` (items, keys → item, JSON
  formats, index, names), `BackupArchive.kt` (archive order, checks), `DictionaryImport.kt` (import parsers + merge) – pure
  Kotlin, JVM-tested; `BackupManager.kt` (Android side: DataStore, SAF, progress). Dependency `org.tukaani:xz:1.10` (0BSD,
  listed in `license-list.html`).
- `speed/SpeedPlan.kt`, `speed/SpeedTest.kt`, `settings/pages/SpeedTest.kt`, `assets/speedtest_{de,en}.pcm` (1.15.0): speed test.
- `shared/.../KeptAudio.kt`, `whisper/{PhraseGroup,TextLanguage,SpokenNumbers}.kt`, `app/src/main/cpp/lynx_gaps.h` (1.15.0): pure logic, tested.
- `settings/pages/Backup.kt` (Home → Backup & restore), `settings/pages/DictionaryImportUi.kt` (Dictionary → Import words),
  `res/drawable/archive.xml` (Feather "archive" icon, MIT like the other Feather icons).

**Small edits to upstream files**
- `Util.kt`: `startModelDownloadActivity` opens the Model Manager instead of upstream's downloader;
  `loadRecognizerSettings()` resolves every model through `withSafStorage` right after upstream's own
  `MODEL_OPTIONS` resolution, so every screen, the recognizer and the IME see the same SAF-backed models; `withSafStorage` in
  `loadRecognizerSettings`; removed the legacy-model migration helper.
- `shared/.../Models.kt`: asr4all-m is a `ModelDownloadable` with our checksum instead of a
  `ModelBuiltInAsset` (no model is bundled in this fork). Everything else (`ALL_MODELS`, `MODELS_BY_ID`,
  `lookupModel`, the per-language `MODEL_OPTIONS` system) is upstream's.
- `shared/.../AudioRecognizer.kt`: `openPermissionSettings` opens this app instead of an activity
  that only exists inside FUTO Keyboard.
- `settings/pages/Models.kt`: taken from upstream (its per-language model pickers), plus one added
  row linking to the Model Manager and a "No file chosen yet" line under models without a file (1.12.0). The "Model" subtitle on the Home screen (same-named function in this
  file) only lists models that actually have a file.
- `models/ModelPickerActivity.kt`: `selectIfCurrentIsMissing` rewritten against upstream's `MODEL_OPTIONS`
  string-set format (`"lang:modelId"` / `"multi:modelId"`) instead of the old fixed-index lists; model
  groupings for the picker UI now come from `ALL_MODELS` (upstream removed the old `ENGLISH_MODELS` /
  `MULTILINGUAL_MODELS` lists).
- `strings.xml` (English): app name and in-text product name -> "Lynx Voice Input", streaming tier "mid (default)",
  "Model file required" (was "download required"), feedback text points to this fork. `shared/.../strings-voiceinput.xml`:
  "(Default)" removed from the asr4all M-56 name (it only meant "bundled").
- `Home.kt` / `Help.kt`: the e-mail feedback button (FUTO's support address) is removed; the issue-tracker link
  points to this fork. `Credits.kt`: modification notice at the top.

**Fork-only code areas (keep when merging upstream)**
- `shared/.../whisper/PauseSegmenter.kt` (+ `WebRtcSpeechDetector.kt`): VAD-based chunking; `segmentByPausesTimed` also reports the pause before each chunk; the detector is pluggable (JVM tests); level gate for pauses hidden by background sound (1.9.0), only while background sound fills the pauses and only in chunks > 8 s (1.10.0); automatic pause length (250 ms under background sound, 1.11.0).
- `shared/.../whisper/TextPolish.kt`: pure-Kotlin text rules – `ChunkJoiner` (pause-sentence repair), `Disfluency` (fillers, stutters, explicit corrections), `SpokenPunctuation`, `FuzzyDictionary`, `LoopGuard`, `Hallucinations`, `NonSpeech` (blank chunks, sound annotations, context hygiene), `Typography`, `SoundsLike` (1.11.0). No Android dependencies; JVM-tested (`tools/lynx-tests`).
- `shared/.../whisper/MultiModelRunner.kt`: `DecodingConfiguration` has fork fields (segmenting, dictionary, polish options); the segmented branch of `run()` is fork code; `GlossaryProcessor.wordToRegex` escapes dictionary entries.
- `shared/.../whisper/{Dictionary,SpeechCheck,BlankResult}.kt`, `ScriptFilter`, `Blocklist`, `HeardAs` (1.11.0): dictionary/blocklist model (incl. "heard as" per word) and result filters.
- `shared/.../ggml/WhisperGGML.kt`, `whisper/ModelManager.kt`, `RecognizerView.kt`, `AudioRecognizer.kt`: ports of upstream commits (see 1.8.0 notes) on top of fork changes (pause/resume marker, stop grace, `ModelManager.startUse/finishUse`).
- `shared/.../MicPermissionActivity` (+ `themes.xml`, manifest entry): upstream's mic-permission trampoline, not exported.
- `app/.../settings/*`: fork settings keys (`lynx_*`), Dictionary page, Advanced page options, `PREFER_BT_MIC` / `REQUEST_AUDIO_FOCUS` (upstream's `2424b6b`).
- `tools/lynx-tests/`: JVM checks for the pure-Kotlin parts (also a type-check of the runner against stubs), Android type-check, native checks, and the audio simulation scripts (`sim/`, `sim2/`); not part of the Gradle build.
- `app/src/main/cpp/voiceinput.cpp`: JNI fixes (no leaks, no VLA, null checks), `detectedLanguage`, engine log filtered to errors; Whisper decoding policy (greedy, no temperature fallback; loop early-stop for 1–16-word groups + one retry at T=0.2; the loop watch ignores the previous run's text, 1.11.0) – keep when merging upstream, upstream uses transcribe.cpp's defaults (1.9.0, 1.10.0).
- `app/.../VoiceInputMethodService.kt`: close button row drawn above the recording animation (`zIndex`, 1.10.0); the window body is `RecognizerWindowBody` so the screenshot tests can draw it (1.12.0). `shared/.../ui/RecognizeViews.kt`: pause button (fork) in the Bluetooth button's row (1.10.0); toast background inside its animation (1.12.0).
- `shared/.../VoiceLevel.kt` (1.12.0, 1.13.0): recording-animation level = voice above the background floor, voiced speech frames only (periodicity, low band, no held tones); used by `AudioRecognizer.kt`. `RecognizeViews.kt` `AnimatedRecognizeCircle`: continuous attack/release display (1.13.0).
- `app/src/main/cpp/lynx_fd_files.c` + `lynx_fd_files.cmake` (1.13.0, included from `CMakeLists.txt` after `add_subdirectory(transcribe.cpp)`): `--wrap=fopen/stat` for libtranscribe, libggml-base, libggml so "/proc/self/fd/N" is read through the descriptor. Keep when merging upstream; if transcribe.cpp renames those targets the include stops the build with a message.
- `shared/.../CpuThreads.kt` (1.13.0): engine threads = performance cores; `WhisperGGML.openNative(path, threads)` (JNI signature `(Ljava/lang/String;I)J` in `voiceinput.cpp`), `ModelManager` reloads a model when the count changed.
- `shared/.../whisper/TextPolish.kt` `SpokenPunctuation` + `SpokenOptions` (1.13.0): keyword symbols and escape words.
- `shared/.../types/ModelData.kt` (1.15.0): `ModelCapabilities.reportsLanguage`, `ModelDownloadable.downloadUrl`; `Models.kt`: `parakeet-ultra`, `canary-180m-flash`; (1.18.0/1.19.0) `whisper-en-medium`, `whisper-multi-medium`, each also `-q4`; `RETIRED_MODELS` + `Context.retireModels()` (`ModelUriStore.kt`, called by `LynxVoiceInputApplication`).
- `voiceinput.cpp` (1.15.0): word times and gap filling for `parakeet`, `lastWordsNative`; `MultiModelRunner.kt`: grouped branches (`groupPhrases`).
- `AudioRecognizer.kt`/`RecognizerView.kt` (1.15.0): `noResult`/`retry`, view `NoResult`; `ModelManager.releaseAll`.
- `voiceinput.cpp` (1.16.0): `setMinAudioContextNative` (Whisper `audio_ctx` at least 500 with several languages, upstream 160), `lastConfidenceNative`; `whisper/LanguageCheck.kt`: language of short phrases (pure logic, tested); `MultiModelRunner.kt`: `languageOf`, `runOnly`, context of the same language only.
- `VoiceLevel.kt` (1.16.0): `backgroundNotice` (what the window shows) apart from `background` (what the level uses).
- `models/ModelUriStore.kt` (1.14.0): `hasPersistedReadAccess` also accepts a document inside a folder the app holds a
  persisted permission for (`isInsideTree`) – restored model files live in such a folder.
- `app/.../theme/Theme.kt`: `withThemeSurfaces()` fills Material 3's surface-container roles for the fixed themes (1.12.0, fixes upstream's theme bug).
- UI (1.12.0): section headers in the accent colour aligned with the titles, subtitles in `onSurfaceVariant`, Dictionary on the home screen, model card on Home, Advanced page in sections, theme cards with outline + check mark (the "+" custom-theme tile removed), Dictionary list/edit split into stateless composables.

## Known upstream issues
- Fixed in 1.12.0: some themes (e.g. "AMOLED Dark Purple") did not apply correctly – also present in FUTO's own release
  (cards and dialogs used Material 3's default purple-grey surface-container colours; see 1.12.0).

## Syncing with upstream
```
git fetch upstream
git merge upstream/master
git submodule update --init --recursive
```

## Change log
- **1.4.2-lynx (36)** – Model loading rewritten: path-reopen probe, private-copy fallback, per-model diagnostics
  ("Test load", last failure shown). Automatic one-time checksum verification after choosing a file.
  Payment link restored ("Support FUTO"). `FORK.md` maintenance rule added.
- **1.4.1-lynx (35)** – Fix: `DataStoreHelper.init()` was missing, so blocking settings reads returned defaults
  (picked file never seen). Renamed to *Lynx Voice Input*; modification notice (README, Credits); feedback
  points to this fork; subtitle under "Model" only lists models with a file; merged upstream v2.0.1.
- **1.4.0-lynx (34)** – Merged upstream v2 (new `transcribe.cpp` engine, `shared/` module, streaming, new models,
  AGP 9 / Gradle 9 toolchain) and re-applied the fork patchset on top.
- **1.3.7-lynx (32)** – First fork build: single flavor, new application id, no `INTERNET`, payments/updater/ACRA/
  downloader removed, file-picker Model Manager.

- **unreleased** – Merged upstream's model-options rewrite (per-language model selection replacing fixed
  English/multilingual indices; `MODEL_OPTIONS`, `ALL_MODELS`, `lookupModel`, migration from the old
  settings). Re-applied on top: SAF model resolution, the Model Manager nav entry and its model groupings,
  `startModelDownloadActivity`. No behavior change intended beyond upstream's own new per-language picker UI.


## 1.4.3-lynx (unreleased) – build fix + review fixes
- Fix: `SafBackedModel` implements upstream's new abstract `id`/`legacyId` (build error).
- Fix: `Util.loadRecognizerSettings` – removed same-scope `modelOptions` redeclaration; empty relevant-model list no longer crashes (falls back to first known model → "pick a file").
- Fix: `AudioRecognizer` recreates stop signal + audio channel per recording (reused recognizer ended 2nd session immediately).
- Fix: IME resets composing/pending text per input session, calls `super.onFinishInputView`, recovery check `>= 0`.
- Fix: Model Manager auto-assign no longer overwrites intentional empty (`lang:`) slots; English-only models no longer fill the multi slot.
- Fix: `settings/pages/Models.kt` had a stray `import` above `package` (syntax error → cascading unresolved `ModelsScreen`/`modelsSubtitle`); `Home.kt` dropped unused `ENABLE_MULTILINGUAL` (removed upstream in v2).
- Fix: Model Manager auto-select now also fills the English slot when an English-only model is picked (empty `en:` = "use multilingual" is replaced; multilingual picks still never overwrite empty overrides).

## 1.5.0-lynx – mixed-language dictation, phase 1
- New: `shared/.../whisper/PauseSegmenter.kt` – energy-based pause detector (350 ms gap, ≥0.8 s speech per chunk, 25 s max; adaptive level).
- New: `MultiModelRunner` segmented path: each chunk is language-detected (among enabled languages) and transcribed on the multilingual model; no whole-recording re-run, no model swap. Short chunks also make the encoder cheaper (engine scales audio context with length). A recording with only one chunk uses the classic path (per-language model if configured).
- Only for non-streaming models with language detection (Whisper); streaming models keep upstream behaviour.
- Advanced Settings: "Multiple languages in one recording" (default on), "Per-language models in mixed recordings" (default off).
- Limits: a single foreign word without pauses around it stays in the surrounding chunk's language. Not yet done: primary language pair, show detected languages (needs native change), dictionaries, pause/resume, spoken punctuation.

## 1.5.1-lynx – speed (native Release), import fixes, pause options, progress
- Perf (likely main cause of 20–50x slowness vs. upstream, unconfirmed until measured): `CMakeLists.txt` forces `CMAKE_BUILD_TYPE=Release` so the native engine (ggml) is optimised in debug APKs too (was -O0). First build after this change recompiles the native part (slow once).
- Fix: importing a file that is already assigned to another model is refused; a file that is the official file of a *different* model is refused before anything is stored (hash checked first, reused for verify).
- Fix: Remove / Replace / Delete copy only release the Android file permission when no other model uses the same file (removing a wrongly imported model no longer breaks the correct one).
- Fix: "Delete copy" now also unassigns the model (same as Remove).
- New: Input → "Cut long pauses" (default on; inactive while Auto-stop on silence is on): single-language recordings with non-streaming models are stripped of long silences before processing.
- New: Advanced → pause length slider (200–1500 ms, default 350; inactive while Auto-stop is on). Mixed-language chunking uses it too.
- New: "Processing part k of n" progress for chunked recordings (producer/consumer, total known right after stop).
- Not yet: separate language-ID model, merging same-language chunks, parallel chunk transcription, show detected languages.

## 1.5.2-lynx – readiness, UI glitches, noise
- Fix: models are loaded *before* the microphone opens and the start sound plays (first recording after app start no longer records/beeps during loading).
- Fix: "Processing…" no longer covers the recording screen while chunks are processed in the background (status/progress are only shown after recording stopped).
- Fix: progress text ("Processing part k of n…") was overwritten by "Processing…" immediately; now set after the status.
- Fix: the model summary under "Model" on the main settings page refreshes after imports/removals and selection changes.
- Fix: chunks that are only background noise (loudest moment < 20 % of the loudest speech so far) are dropped, which prevents Whisper hallucinating sentences after speech (e.g. paper rustling).
- Open: first chunk sometimes duplicated / detected in the wrong language (not reproducible yet; short first chunks are the prime suspect).

## 1.5.3-lynx – sorting, speech check, context, thread safety
- Fix: Model Manager groups models by family (Whisper, asr4all, …), then by size.
- Replace the loudness-based noise filter by a speech check (WebRTC VAD, share of speech frames; `SpeechCheck.kt`). Loud surroundings no longer suppress speech. If every chunk of a recording is rejected, the longest is still transcribed. Setting: Advanced → "Ignore sounds that are not speech" (default on).
- New: each chunk is transcribed with the previous text (last 200 chars) as context. Setting: Advanced → "Use earlier text as context" (default on).
- New: exact "A. A." duplicate output of one chunk is collapsed to one copy (Whisper artefact when audio starts abruptly).
- Perf/robustness: `ModelManager` is thread-safe; recorder setup runs off the UI thread (first-start freeze under investigation).
- Design notes: true same-language merging needs a detection-only pass per chunk (the engine does not report the detected language), i.e. ~2x encoder work and delayed transcription of the last run; context carry-over was chosen first as it gives most of the accuracy gain at no latency cost.

## 1.6.0-lynx – pause/resume, primary pair, detected languages, native fixes
- New: pause/resume button on the recording screen (bottom left). Pausing turns the microphone off, closes the current chunk and keeps processing everything said so far in the background; resuming reuses the open recorder (no start-up delay). Pause marker = empty sample array, understood by `PauseSegmenter`; filtered out for the classic and streaming paths.
- New: Advanced → "Primary language pair" (exactly two of the enabled languages): mixed-language chunks are detected between these two only; other enabled languages still work for single-language recordings.
- New: Advanced → "Show detected languages": after each chunk the engine's detected language is shown (JNI `detectedLanguageNative` → `transcribe_detected_language`). Depends on the engine reporting a language after a normal run; shows nothing otherwise.
- New: spinner on the loading screen is driven by frame time (works with system animation scale 0 / power saving), theme-coloured.
- Native (`voiceinput.cpp`), from the private Devin audit (verified in code): `GetFloatArrayElements` was never released in `infer` and `feedStream` (leak per chunk) → RAII guard; `prompt_str` out-of-bounds read; VLA in `jstring2string` → heap; null-check in `cancel`; local references released in `string2jstring`.
- Native: prompt may carry earlier text after `\x01`; it is appended as plain context after the glossary instead of being formatted as glossary words.
- Fix: `RecognizeActivity.onDestroy` null-safe; `visibleToInstantApps` removed from `RecognizeActivity`.
- Reviewed, not changed: `DummyService` returns a null binder (harmless); fd kept open per loaded SAF model (bounded, needed while the engine may read lazily); `is_ahead` and thread-count logic are upstream.
- Decided against (for now): separate language-ID model – a second inference runtime + download, and Whisper would still need to transcribe each chunk; language-batched transcription needs pre-detection per chunk.

## 1.7.0-lynx – VAD splitting, dictionaries/blocklist, layout, stop grace
- Fix: duplicate sentence on single-language recordings – the classic path replayed a cold `flowOf` after a bail; chunks now go through a collect-once flow.
- Fix/accuracy: pause splitting is decided by WebRTC speech detection instead of loudness; quiet/fast speech is no longer dropped as "silence". Chunks need ≥0.8 s of speech, otherwise merge forward.
- Fix: output in writing systems of no enabled language (e.g. CJK on noise) is removed (`ScriptFilter`).
- Fix: first launch no longer shows a model when none is imported ("No model selected"); banner says to open Model Manager and lists names only if some model exists.
- Layout: Advanced spacing, descriptions keep distance to toggles, slider aligned with item text, streaming-tier options compact and aligned.
- New: pause length slider 50–1000 ms (step 25) + tap value to type 10–1500 ms; off-grid values move to the neighbouring grid step.
- New: primary language set may hold 2…(enabled−1) languages; "Select none" button.
- New: pause button moved up/right; side setting (default right, steps aside for the Bluetooth button).
- New: double-back-to-exit on the settings overview (toggle).
- New: Max stop delay (0–3000 ms, default 600): after Stop, recording continues while speech is still detected, up to the max; "Stopping…" shown.
- New: Dictionary page (Models → Dictionary): words per language / all languages with per-language exclusions, linked spellings across languages, and blocklist (words/phrases, case-insensitive, whole-word). Old plain-text dictionary is imported once. Stored as JSON in `lynx_dictionary_v2`.
- Workaround: compose view invalidated when recording starts (first keyboard open looked frozen until touched; cause unconfirmed).
- Not yet: language-ID model, same-language merging, spoken punctuation.

## 1.19.0-lynx – Whisper medium for all languages

- **Whisper 769** and **Whisper 769 (Q4)** are now also in the multilingual list. They use the same files as Whisper EN-769 (Q4): a file chosen for one is
  there for the other, too, and is loaded only once if both are in use.
- **Q5 removed**: on the maintainer's phone much slower than Q8 and Q4. Whoever had chosen it for English gets Whisper EN-769 (Q8); the app gives back
  its permission for the Q5 file and deletes a private copy, if there is one (the file itself stays).

**Is the model good enough in other languages?** It was trained further on English recordings only (FLEURS `en_us`, FUTO's notebook), so this was measured
first. Word errors in % (Japanese: character errors), one language given, FLEURS sentences of 4–14 s, in the app's own recognition path with the
short audio window of the app:
| Language (recordings) | Whisper 244 | **Whisper 769** (this model, Q8) | original whisper-medium (Q8) | Whisper 769 (Q4) |
|---|---|---|---|---|
| English (12) | 11.9 | **10.4** | 11.6 | 10.7 |
| German (20) | 8.1 | **6.6** | 14.0 | 6.1 |
| French (12) | 14.3 | **6.6** | 8.1 | 5.9 |
| Spanish (12) | 6.6 | **3.6** | 4.4 | 4.0 |
| Italian (12) | 3.6 | **2.6** | 4.1 | 3.1 |
| Dutch (12) | 19.9 | **9.5** | 8.2 | 9.5 |
| Polish (12) | 20.2 | **9.9** | 12.3 | 10.8 |
| Turkish (12) | 23.5 | **15.0** | 13.1 | 15.7 |
| Japanese (12), characters | 9.4 | **3.2** | 156.6 | 3.8 |
| all but Japanese (104) | 12.6 | **7.7** | 9.7 | 7.8 |
Answer: yes, better than Whisper 244 in every language tested, and the training on English did not harm the others: with the short window it is
better on average than the original (not in Dutch and Turkish), which then sometimes repeats itself (156.6 %). Few recordings per language: a point or two is chance.
Not tested: the other languages of Whisper.
Three languages in one recording, Whisper 244 → 769: short sentences 17.4 → 13.7, real callers 19.7 → 12.8 (Parakeet Ultra: 16.9, 9.7; 20 recordings each).
Speed on the test PC (2 threads): 1.7 s of speech per second with Q8, 1.9 with Q4, 5.2 with Whisper 244. So 769 needs three times as long.

Version 1.19.0-lynx (versionCode 55). Checks: JVM, Android type-check, native checks, fd-load host test, full Gradle `assembleFDroidDebug` + lint, screenshot
tests. Not tested here: taking over a chosen Q5 on a real phone.

## 1.18.0-lynx – Whisper medium (English)

**New model: Whisper medium, English** (Model Manager → English; nothing is bundled, "Download link" opens the browser). Trained by the maintainer with
[FUTO's ACFT recipe](https://github.com/futo-org/whisper-acft), published at
[lyz-on-fire-v2/acft-whisper-medium.en](https://huggingface.co/lyz-on-fire-v2/acft-whisper-medium.en) (Apache-2.0). Treated like the other English
Whisper models (personal dictionary yes, no live text). One entry per file, so they can be compared in the speed test:
- *Whisper EN-769*: `medium_acft_q8_0.bin`, 823 MB (Q8_0 like the other Whisper models)
- *Whisper EN-769 (Q5)*: `medium_acft_q5_0.bin`, 539 MB (removed in 1.19.0)
- *Whisper EN-769 (Q4)*: `medium_acft_q4_0.bin`, 444 MB

Note: the published files are a fine-tuned *multilingual* `openai/whisper-medium`, not `whisper-medium.en`: vocabulary 51865 (`.en`: 51864), same
token list as the multilingual models, first layer 0.99999 correlated with `whisper-medium` and 0.007 with `whisper-medium.en`. The app always asks
them for English, which works with either kind. All languages: see 1.19.0.
The unquantised `ggml-model.bin` (1.5 GB) has no entry. Checksums: `SHA256SUMS.txt` of that repository, the same as the hashes Hugging Face stores.
No engine change: transcribe.cpp knows the 24-layer model and the three number formats (read in its loader).

Version 1.18.0-lynx (versionCode 54). Checks: JVM, Android type-check, native checks, fd-load host test, full Gradle `assembleFDroidDebug` + lint, screenshot
tests. **Not tested, as asked: the medium files themselves** (loading, accuracy, speed, memory).

## 1.17.0-lynx – changing the language after half a second

**With 0.5–1.5 s between the sentences the languages still got mixed up.** Cause: a phrase needed 0.8 s of speech to stand on its own, or a pause
of 0.7 s behind it (1.16.0). "Dies ist ein Test." spoken briskly takes 0.7 s, so at pauses under 0.7 s it was glued to the next sentence and both
were written in one language. The 1.16.0 test recordings were spoken too slowly to show it. New recordings: brisk sentences
(median 0.7 s) in a room with echo, breaths and noise; in 12 of 40 at 0.5–0.7 s two sentences came out as one phrase, now in none.
- Several languages enabled: every phrase of 0.3 s or more stands on its own after a pause of 0.3 s (`LANGUAGE_GAP_MS`), whatever pause length is
  set. Phrases of one language are put together again as before, so thinking pauses do no harm. Pauses filled with background sound count after 3 s
  instead of 8 s. One enabled language, or "Recognise whole sentences" off: as before.
- Parakeet: the check for a change of language now looks at pauses of 0.3 s (was 0.7 s).
- A full stop between two languages is kept from 0.45 s on (was 0.7 s).

Word errors in % (lower is better), 1.16.0 → 1.17.0:
| Test (recordings) | Whisper 74 | Whisper 244 | Parakeet Ultra |
|---|---|---|---|
| 3 languages, brisk, pauses 0.5–0.7 s (40) | 28.2 → 24.9 (7 → 7) | 22.0 → **17.6** (9 → 12) | 17.6 → **6.4** (8 → **17**) |
| 3 languages, brisk, pauses 0.5–1.5 s (40) | 28.2 → 25.6 (7 → 7) | 16.7 → 16.0 (12 → 12) | 9.8 → **5.7** (16 → 18) |
| 3 languages, real callers (30) | 34.0 → 35.6 | 18.9 → 19.3 | 9.3 → 9.9 |
| German/English mixed, longer sentences (20) | 17.2 → 17.6 | 8.6 → 8.6 | 5.4 → 5.5 |
| one sentence with two thinking pauses (28) | – | – | 8.3 → 8.7 |
| background voices / music (40) | – | 23.7 → 25.0 | 10.1 → 10.9 |
The price: about half a point to one and a half on longer sentences, because more pauses are looked at.
In brackets: "This is a test. Dies ist ein Test. Je m'appelle" right word for word, of 20.
Whisper is close to its limit on brisk speech: cut out perfectly and with the right language given, "74" still has 21 %, "244" 14 % errors on these
sentences. Tried without gain: slower playback, silence around the phrase, an audio window of 30 s.
Data: `f04`, `f05`, `f10`, `f05n` in `tools/lynx-tests/e2e/data_short.py`. Pauses under 0.3 s are often not found.

Version 1.17.0-lynx (versionCode 53). Checks: JVM (204 text, 84 numbers, 49 language/groups, 23 kept audio + speed plan, 48 segmenter, 22 voice level,
11 CPU threads, 31 glossary, 105 backup), Android type-check, native checks, fd-load host test, full Gradle `assembleFDroidDebug` + lint (0 errors),
screenshot tests, end-to-end runs above. Not verifiable here: your voice, microphone and phone speed.

## 1.16.0-lynx – several languages in one recording, background notice only for real background sound

**"This is a test. … Dies ist ein Test. … Je m'appelle …" came out wrong almost every time.** Reproduced with 12 synthetic recordings
of exactly this: the first two sentences and "Je m'appelle" were right in 2 of 12 (Whisper 74), 8 of 12 (Whisper 244), 5 of 12 (Ultra).
Causes, in the order of their weight:
1. *Whisper leans towards English.* Practically every misjudged phrase was taken for English, hardly ever the other way round
   ("Dies ist ein Test." → English → "These are scientists."). `LanguageCheck.kt`: German, French, … is believed; "English" for a phrase
   under 4 s is checked by also writing it in the most likely other language; the version the engine is more certain of wins
   (`lastConfidence`, mean log probability). If the other version is English all the same, it was English.
2. *Too short an audio window.* The encoder got only the length of the phrase, 3.2 s at least. With 10 s at least, it reads and
   recognises short phrases better (`audio_ctx` 500 instead of 160). Audio longer than 9 s: no change. One enabled language: no
   change either (measured: no gain there, only slower).
3. *Text in another language as context* pulled the next phrase towards that language (translated or invented words). Only text of the
   same language is passed on now.
4. *A short sentence in another language was overruled* if the sentences around it were in one language. Not any more when it is certain.
5. *Short phrases stuck together*: a chunk needed 0.8 s of speech, so "Bis morgen." and the next phrase became one, in one language.
   After a pause of 0.7 s, 0.3 s of speech are enough (if the speech check agrees).
6. *Parakeet* mixed or left out short sentences next to another language ("Dies ist a test"). With several languages enabled, sentences
   separated by 0.7 s are now also written one by one; if the languages differ, those texts count, else the whole group as before.
Also: a recording of one short phrase gets the same check (before: engine's guess); no missing full stop between two languages.

Word errors in % (lower is better), same path and models as in 1.15.0, before → now:
| Test (recordings) | Whisper 74 | Whisper 244 | Parakeet Ultra |
|---|---|---|---|
| three languages, short sentences (33) | 27.8 → **12.4** | 11.5 → **7.9** | 11.0 → **5.9** |
| the same with a strong accent (11) | 72.5 → **55.0** | 45.8 → 47.5 | 50.0 → **42.5** |
| two languages taking turns, short sentences (30) | 21.7 → **9.1** | 21.1 → **6.0** | 4.3 → 3.1 |
| three languages, real callers (30) | 48.6 → **34.0** | 20.0 → 18.9 | 12.2 → **9.3** |
| one short sentence, language not known (48) | 14.0 → **9.9** | 9.4 → **3.5** | – |
| German/English mixed, longer sentences (20) | 22.5 → **17.2** | 10.6 → **8.6** | 5.2 → 5.4 |
| one sentence with two thinking pauses (28) | 19.9 → 19.4 | 11.6 → 12.2 | 8.3 → 8.3 |
| background voices / music (40) | – | 22.0 → 23.7 | – |
| one enabled language | unchanged | unchanged | unchanged |
Differences of about one point are chance. Background: a scrap of a background voice after the sentence now sometimes becomes a sentence of its own
(leaving out what the engine is unsure of was tried and dropped: it also swallowed real, strongly accented speech). Whisper 43 (tiny), three languages with and without accent (44): 33.4 → 27.1.
"Three languages" = short everyday sentences, pauses of 1–3 s, synthetic voices; "strong accent" = the German voice reading English and
French, partly unintelligible. "Real callers" = MInDS-14 telephone recordings strung together. All languages of the three-language
recordings right: Whisper 74 16 → 31 of 33, Whisper 244 27 → 31 of 33. Names keep being spelled as the model likes (Lukas/Lucas): put them
in the dictionary. Data: `tools/lynx-tests/e2e/data_short.py`.
Cost: a short phrase takes one or two encoder passes of 10 s instead of 3 s; most of it happens while you are still talking.

**"Background sound detected" in a silent room.** The notice used the check of the pause logic, which only asks whether the level varies;
when nobody speaks it never does. Now the sound must be audible: above -46 dBFS, less than 20 dB below the voice (before anybody
has spoken: above -38 dBFS), for 1.5 s; it also takes 1.5 s to go away. Share of the time the notice was shown, before → now: silent room (noise up to -40 dBFS)
90 → 0 %; speech in a quiet room 21–43 → 0 %; speech over music 75–83 → 54–66 %; songs 79 → 61 %. The pause logic is unchanged.

**Release or debug APK?** The release APK lacks `androidx.activity.ComponentActivity` and `androidx.compose.ui.tooling.PreviewActivity`. That is
right: both come from `debugImplementation` libraries (Compose preview, test manifest), the app never opens them, and a debug
APK is also `debuggable`. Prefer the release APK. Without a `keystore.properties` it is signed with the local Android debug key.

Version 1.16.0-lynx (versionCode 52). Checks: JVM (203 text, 84 numbers, 49 language/groups, 23 kept audio + speed plan, 41 segmenter, 22 voice level,
11 CPU threads, 31 glossary, 105 backup), Android type-check, native checks, fd-load host test, full Gradle `assembleFDroidDebug` + lint (0 errors),
screenshot tests, end-to-end runs above. Not verifiable here: your voice, microphone and phone speed.

## 1.15.0-lynx – Parakeet Ultra, whole sentences, quiet speech, retry, speed test, numbers

**How it was measured (new).** `tools/lynx-tests/e2e/` runs the app's own recognition path on a PC: the unchanged Kotlin code
(MultiModelRunner, PauseSegmenter, TextPolish), the unchanged `voiceinput.cpp`, transcribe.cpp at the submodule's commit, the real
WebRTC detector and the real model files. Earlier versions were tuned with a stand-in (faster-whisper + Python port).
Speech: FLEURS test set (read sentences, German + English); numbers are word error rates in %, lower is better.
| Test (recordings) | Whisper 244 before | Whisper 244 now | Whisper 74 before → now | Parakeet Ultra now |
|---|---|---|---|---|
| single sentences, German (40) | 10.9 | 11.1 | – | **5.5** |
| single sentences, English (40) | 9.6 | 9.6 | – | **6.9** |
| one sentence with two thinking pauses (28) | 17.8 | **11.6** | 26.6 → **19.9** | **8.3** |
| ~50 s in one language (6) | 16.8 | **7.5** | 46.6 → **15.6** | **4.2** |
| German/English mixed, pauses between (20) | 9.6 | 10.6 | 22.0 → 22.5 | **5.2** |
| German/English mixed, no pause between (16) | – | – | – | **6.1** (11.8 without gap filling) |
| background voices / music, 5 and 10 dB (40) | 25.5 | **22.0** | – | **10.1** |

Mixed with Whisper 244: the difference is one phrase of one recording whose language is now misjudged; no real change either way.
Mixed at -40 dBFS peak (8 recordings, Ultra): 68.2 before the quiet-speech fix, 6.0 after. Canary: 7.2 on the 50 s recordings, 9.3 with
thinking pauses. English models for comparison: asr4all M-56 16.3 on the 40 English sentences (it spells numbers out, which counts
as errors). Small samples: differences of about one point are chance. Read speech, not dictation; your own numbers will differ.
Speed on the test PC (2 threads, 5 sentences), seconds per 10 s of speech: Canary 1.4, Ultra Q8_0 2.0, Ultra Q4_K_M 2.8, Whisper 244 2.9.
A phone behaves differently – that is what the speed test is for.

**Accuracy**
- *Whole sentences* (`PhraseGroup.kt`, Advanced → "Recognise whole sentences", on). With several languages every phrase between two
  pauses was recognised on its own; a thinking pause in the middle of a sentence cost its context. Now phrases of the same language
  go to the engine together, up to 25 s; a group ends at a change of language, a break of 3 s, or a pause of 0.7 s after 12 s.
  Whisper: the language of each phrase is found first (one encoder pass, mostly while you still talk; "bail languages" of the
  engine); a phrase under 2 s that differs from both neighbours goes along with them. Price: text appears in larger steps.
- *Long recordings in one language* now use the same path. Before, the engine cut them every 30 s, mid-word, and Whisper lost whole
  sentences at the seams. If a group comes back with far too little text for its length (< 9 letters per second), its phrases are
  recognised one by one and the longer result is kept.
- *Copied context*: Whisper can repeat an earlier sentence when a part holds hardly any speech. A text that is word for word a passage of
  the context is decoded again without context, so real repetitions stay.
- *Quiet speech was thrown away.* The speech detector has a fixed idea of loudness: phrases peaking at -30 dBFS were judged "no
  speech" in 23 % of the cases, at -40 dBFS always, and with "Ignore non-speech" on they were dropped. Quiet audio is now raised
  for the detector (not for the engine) to -20 dBFS, by at most 30 dB (`detectorGain`). Quiet noises pass more often than before
  (52 % instead of 14 % at -30 dBFS; loud ones 81 % as before) – the engine then mostly writes nothing for them.
- *Parakeet falls silent after a change of language without a pause* – whole sentences missing, no error. `lynx_gaps.h` finds
  stretches with speech but without words (word times from the engine) and decodes them again on their own. "<unk>" (Parakeet's
  brackets) is removed.
- *Repeated digits* ("null eins null eins") were taken for a stutter and shortened; fixed in `Disfluency`.

**New models** (Model Manager; nothing is bundled, "Download" opens the browser). Both run on the engine as it is.
- *Parakeet Ultra-627*: `parakeet-ultra-Q8_0.gguf`, 740 MB, 25 languages, finds the language itself, CC-BY-4.0. No live text. The smaller
  Q4_K_M file (486 MB) also works in this slot (the checksum note will say it is a different file); same errors on German here.
  Personal dictionary: only the corrections afterwards ("heard as", near misses), no hints to the model. The language is read
  from the text (`TextLanguage.kt`). An English/Spanish model of its own is not loaded beside it, it would never be used.
- *Canary Flash-182*: `canary-180m-flash-Q8_0.gguf`, 218 MB, English, German, Spanish, French, CC-BY-4.0. Has to be told the language: with
  several enabled languages the app asks before each recording.

**Recording kept for another try** (`KeptAudio.kt`, `AudioRecognizer.retry`). If the engine fails, or finds no words although speech was
heard, the window stays: Try again / another model with a file / Discard. Before, an engine failure closed the window without
a word. In memory only (16-bit, up to 20 minutes), overwritten and freed after success, on Discard, on closing, or after 3 minutes.
A retry releases all loaded models first; after "no words" it runs without the speech filter and without splitting.

**Speed test** (Advanced → Speed test; `speed/`). Recognises a bundled sentence (FLEURS, CC-BY-4.0, two clips of 9–10 s) with each
ticked model and 2/4/6/8 threads, twice each; shows seconds per 10 s of speech, memory, loading time, the text, and offers the best
thread count (the fewest within 5 % of the fastest).

**Numbers as digits** (`SpokenNumbers.kt`, Advanced, on; German and English). Times (19:15 Uhr, 5:30 pm), prices (22,50 €, $22.50), decimals, dates (3. Mai,
May 3rd), years, 13 and above, 1–12 before units and after "Seite", "page", …; four or more single digits become a code. "ein"/"one"
never; counting stays. 697 real sentences: 11 changed, all correctly. All numbers 1–99 999 written as one German word are covered by a test.

**Removed**: the "Use beam search" switch – nothing reads it, neither here nor upstream.

**Not done / open**: Cohere Transcribe 2 Nano (does not load with this engine version); the submodule bump to 2763a3e is now optional
in every case (its fix concerns single runs over 30 s, which no longer happen); streaming models (asr4all, Nemotron) are unchanged.

Version 1.15.0-lynx (versionCode 51). Checks: JVM (200 text, 84 numbers, 31 language/groups, 23 kept audio + speed plan, 36 segmenter, 13 voice level, 11
CPU threads, 31 glossary, 105 backup), Android type-check, native checks (+ 15 for speech gaps), fd-load host test, full Gradle
`assembleFDroidDebug` + lint (0 errors), screenshot tests record + verify (new: retry window, speed test page), end-to-end runs above.
Not verifiable here: speed, memory and heat on the phone; the microphone path of the retry window.

## 1.14.0-lynx – backup & restore, dictionary import

**Backup & restore** (Home → Backup & restore). Tick what to include, optionally set the compression level, then
**Backup** (bottom right; the system "save as" picker opens with the file name already filled in – you choose the
folder) or **Restore** (bottom left; the system file picker, any `.tar.xz`). Nothing goes over the network; no storage
permission is needed (both pickers grant access to just that one file/folder).

| Item | Default | File in the archive |
|---|---|---|
| Models (which model is selected per language) | on | `settings/models.json` |
| Theme | on | `settings/themes.json` |
| Languages (enabled languages, primary pair) | on | `settings/languages.json` |
| Personal dictionary (words, per-language spellings, "heard as", blocked words) | on | `dictionary/dictionary.json` (+ `dictionary/personal_dictionary.txt`, the legacy list) |
| General settings (every other setting) | on | `settings/general.json` |
| Model files (the imported model files themselves) | off | `models/<file name>`, `models/models.json` (model id → file), `models/SHA256SUMS` |

- Archive: `Lynx-Voice-Input_YYYY-MM-DD_HH-MM-SS.tar.xz` (local time), a plain POSIX tar (ustar, pax headers only for
  long/non-ASCII names) in one xz stream – opens with `tar -xJf`, Ark, 7-Zip, ZArchiver; `sha256sum -c SHA256SUMS`
  works inside `models/`. First member `index.json`: format, version, creation time, app version, compression level,
  items, model files with sizes, counts. Restore does not depend on it: a missing/damaged index or a listed-but-missing
  file only means that item counts as "not in this backup" (items are recognised by the files actually present).
- Formats: settings as JSON with explicit types (`{"key":{"type":"int","value":3}}`; long/float/double as strings so no
  precision is lost) – exact round trip of the DataStore; JSON rather than TOML because Android/Kotlin has a JSON parser
  built in (no extra dependency) and TOML cannot express string sets cleanly. Dictionary as one readable JSON document
  (`"format":"lynx-dictionary"`, each entry with kind, per-language spellings, "heard as") – also importable via
  Dictionary → Import words; SQLite/CSV were not used (CSV cannot hold several spellings + "heard as" per entry without
  an ad-hoc sub-format; SQLite is binary and not diffable).
- Compression: the field shows the default ("6 (default)") as placeholder; leave empty or type 0–N. N is capped by the
  app's memory (xz encoder needs ~94 MiB at 6, ~185 MiB at 7, ~369 MiB at 8; at most half the heap is used – 7 on a
  typical 512 MB large heap). Model files hardly compress (quantised weights): with model files 0–1 is much faster and
  the file barely grows – the hint says so.
- Restore: shows first what the file contains and what will be restored (ticked + in the backup), and that those parts
  replace the current ones. The archive is read completely and every check passes (xz CRC, tar checksums, SHA-256 of
  model files) **before** any setting changes; on any error nothing is changed and files already written are deleted.
  Per item, the item's keys are cleared and the backup's values set (so restoring is exact, not merged). Model choices
  (`model_uri_*`) from the backup are only kept if the app still has access to that file; with model files, the files
  are written into a folder you pick (system folder picker, persisted read access) and selected in place.
- Progress: a dialog appears if the work takes longer than ~0.35 s: step (getting ready, settings and dictionary,
  model file name, checking, finishing), progress bar (moving bar while the size is unknown), bytes/percent, time left
  once it can be estimated, Cancel. Cancelling a backup deletes the unfinished file.

**Dictionary → Import words** – three sources, then a preview (how many found, new vs. already there, skipped, a few
examples), choice "keep languages from the source" and "add as" (words to recognise / blocked words / as marked in the
file), then **Add N**. Duplicates are merged (new "heard as" spellings are added to existing words), nothing is removed.
Limits: 20 000 words, 100 characters per word, 32 MB per file.
- File: `.txt`/`.lst` (one word per line, `#` comments), `.csv`/`.tsv` (`,` `;` or tab detected; optional header
  `word,language,heard_as,kind` – also `wort`/`sprache`; several "heard as" separated by `|`), `.json` (this app's
  dictionary/backup format, a plain array of words or objects, or `{"words": …}`), `.jsonl` (one string or object per
  line); UTF-8 or UTF-16 (BOM).
- Gboard: Gboard → Settings → Dictionary → Personal dictionary → (language) → ⋮ → Export gives `PersonalDictionary.zip`
  with `dictionary.txt` (tab-separated, header `# Gboard Dictionary version:1`; version 2 adds a
  `# Gboard Dictionary format:` line naming the columns – both handled). The zip or the txt can be chosen. Gboard's
  "shortcut" column (typed abbreviations) is not imported – it is a typing feature, not something said.
- LeanType: LeanType (a HeliBoard fork) stores the words you add in Android's personal dictionary
  (`UserDictionary.Words`); it has no export of its own. The button reads that dictionary directly. Android only answers
  that query for an enabled keyboard or spell checker (`UserDictionaryProvider.canCallerAccessUserDictionary`) – this
  app is an input method, so it works once Lynx Voice Input is enabled as a keyboard; otherwise the list comes back empty
  and the dialog says so. Blocked words: a LeanType/HeliBoard settings backup `.zip` can be chosen as a file – its
  `blacklists/<locale>.txt` lists are imported as blocked words.

Version 1.14.0-lynx (versionCode 50). Checks: JVM (200 text, 33 segmenter, 13 voice level, 11 CPU threads, 31 glossary,
105 backup/import incl. GNU tar interoperability both ways), Android type-check + import/resource checks, native checks,
fd-load host test, full Gradle `assembleFDroidDebug` + lint (0 errors), screenshot tests record + verify (new: Backup page
in 3 themes + states, progress dialog in every step, moving bar as a 7-frame animation, restore confirmation, results,
import source/preview, Dictionary import row; 53 images + 1 animation, verify run twice). Screenshot tests now seed
the same settings before every test (`ShotSettings.kt`): the Models screen had been caught half-loaded in some runs
(first frame from the blocking settings snapshot, then the DataStore value) – its reference image now shows the seeded
selection. Not verifiable here: the system pickers and the Android personal
dictionary on a real device.

## 1.13.0-lynx – no storage permission, animation reacts to voice only, symbols by keyword, faster engine threads

**Model files are read where they are stored – without any storage permission** (`app/src/main/cpp/lynx_fd_files.c`).
Question from 1.12.0: "read-only storage permission instead of All files access?" – not possible: on Android 13+
`READ_EXTERNAL_STORAGE` has no effect at all, and on 11–12 it only covers media files (images, audio, video), not
.bin/.gguf files in Download. But no permission is needed: the file picker already grants an open descriptor; only the
engine's habit of opening by path made Android refuse. Now the engine's `fopen()`/`stat()` (linked with `--wrap` into
libtranscribe, libggml-base and libggml – libggml carries the libc++ that `std::ifstream`/`std::filesystem` use) read
"/proc/self/fd/N" with `pread()` on a duplicate of that descriptor (own position, 2 MiB read-ahead because libc++ reads
in 4 KiB steps), everything else falls through unchanged. So:
- `MANAGE_EXTERNAL_STORAGE` and `READ_EXTERNAL_STORAGE` are removed from the manifest (the app now has only
  RECORD_AUDIO); "All files access" disappears with the update. `StorageAccess.kt` and the access card are gone.
- Private copies are no longer made; an existing copy is deleted automatically after the model was loaded in place once
  (the Model Manager also shows their size with a delete button). "Always keep a private copy" (Advanced) still works.
- Checked: why a RAM copy was not used instead – Android's SELinux policy gives apps no `open` on their own memfd files,
  so a memfd could not be reopened by path either (sepolicy `app_domain`: `appdomain_tmpfs:file { execute getattr map
  read write ioctl }`).
- Tests (`native/run_fdload_test.sh`, host build of transcribe.cpp like the app: shared libs, static libc++): the
  process drops the right to reopen the file (control: reopening /proc/self/fd/N fails), then loads FUTO's
  `tiny_en_acft_q8_0.bin` (whisper .bin loader) and `asr4all-s-gptq-Q8_0.gguf` (gguf loader) plus ggml-tiny.bin through
  the descriptor: all load, transcripts identical to normal loading; byte-exact stream check with 3000 random
  seeks/reads up to 3 MiB through `std::ifstream` and `fopen`. Android build: `llvm-objdump` shows libggml's
  `basic_filebuf::open` calling `__wrap_fopen` and `filesystem::__status` calling `__wrap_stat` (arm64, armv7, x86_64).

**Recording animation: reacts to voice only, moves smoothly.** 1.12.0 still trusted WebRTC's speech detector, which
also fires on clicks, knocks, water, engines … New per-frame voice weight in `VoiceLevel`: periodic with a pitch of
70–400 Hz (normalised autocorrelation of the 70–900 Hz band at 8 kHz), most energy below ~1 kHz, and not voiced for
750 ms without a break (sirens, horns, bells, held tones); +3 dB so speech keeps its size. Display: upstream eased every
100 ms step from the previous *target* (stop-and-go, jumps when a value came early/late) – now a continuous follower
(50 ms up, 180 ms down); mean frame-to-frame jitter 0.028 → 0.017. Measured (`sim2/vl3.py`, the Kotlin class checked
equal to the Python model by `sim2/vlcheck.py`, max difference 0.005) with ESC-50 everyday sounds (25 non-voice
categories, 4 clips each, at speech level and 10 dB louder; HF `ashraq/esc50`, CC BY-NC – only used for testing):

| set | 1.12.0 | 1.13.0 |
|---|---|---|
| everyday sounds alone: mean circle size (0..1) / share of time > 0.25 | 0.53 / 64 % | **0.09 / 12 %** |
| coughs, laughs, sneezes, breathing, snoring, baby crying alone | 0.40 / 52 % | 0.12 / 17 % |
| speech with such sounds in between: correlation with the true voice / size without voice | 0.59 / 0.27 | **0.73 / 0.06** |
| clean speech: correlation / size while speaking | 0.79 / 0.70 | 0.76 / 0.69 |
| speech over music: size without voice / with voice | 0.50 / 0.84 | 0.26 / 0.68 |

Still visible: church bells (0.44), sirens (0.29), washing machine (0.23), clock ticking (0.20) – periodic sounds in the
voice range that change like speech. A neural detector (Silero VAD) would separate those better but needs ONNX Runtime
plus a bundled model file (size, "no built-in model") – not done.

**Symbols after a keyword + escape words** (Advanced → Text output; `SpokenPunctuation` with `SpokenOptions`).
- "Symbols after a keyword" (off by default): "<keyword> <name>" → symbol, e.g. "she command plus me" → "she + me",
  "command hashtag lynx" → "#lynx", "fifty command percent" → "fifty%", "example command dot com" → "example.com".
  Names (EN/DE, some FR/ES): plus, minus, equals/gleich, star/times/mal, divided by, less/greater than, and/und, pipe,
  arrow, tilde, hash/hashtag/raute, at, dollar, euro, pound, section/paragraf, percent/prozent, degree/grad, caret,
  backtick, apostrophe, dot, period/punkt, komma, ellipsis, quote, (square/curly) brackets – plus every spoken-punctuation
  word, which then also works with "spoken punctuation" off. Spacing per symbol: + − = * / < > & | → € with spaces,
  # @ ~ $ £ § ( [ { attach to the next word, % ° ) ] } … to the previous, . _ ^ ` ' between. If the model already wrote
  the sign ("command +"), the keyword is dropped. Keywords are editable (comma-separated, several words allowed, e.g.
  "command, Befehl"); without the keyword the words stay words.
- Escape words (editable; default escape, escaped, backslash, back slash, back-slash, written, wörtlich, ausgeschrieben):
  "escape comma" → "comma", "wörtlich Fragezeichen" → "Fragezeichen", "escape command hashtag" → "command hashtag".
  An escape word only acts when something convertible follows ("we escape the room" stays). "backslash" alone is still
  the symbol `\`; "command backslash" too.
- JVM tests: 39 new checks incl. the full finishing pipeline (200 text checks in total).

**Engine threads = the phone's fast cores** (`CpuThreads.kt`, Advanced → Other → "CPU threads"). Upstream: half the
cores, at most 4. On the S24+ (Exynos 2400: 1 X4 + 5 A720 + 4 A520) that left 2 fast cores idle. "Auto" (default) uses
every core outside the slowest group – the rule of whisper.cpp's own Android example (cores whose highest clock is above
the lowest one, from `/sys/.../cpuinfo_max_freq`) – clamped to 2–8: 6 on the S24+ (Exynos or Snapdragon 8 Gen 3).
Unreadable clocks → upstream's default. Choices 2/4/6/8 (4 = the old behaviour); a change reloads the model on next
use. Expected faster encoding; not measured on a device here – if Auto is slower on yours, choose 4.

**Deep check – other ideas, decided against or open:** Android noise suppression/AGC: the recorder already uses the
`VOICE_RECOGNITION` source (unprocessed, what Whisper-type models expect) – adding NS tends to hurt recognition. Silero
VAD for chunking/animation: see above. GPU (Vulkan) backend: unreliable on mobile drivers, not enabled. Quantised KV
cache: small gain, accuracy risk. transcribe.cpp 2763a3e (language kept in the second 30 s window): still a submodule
bump for you (MANIFEST). Learning from corrections: an IME plugin never sees later edits – not possible.

Version 1.13.0-lynx (versionCode 49). Checks: JVM (200 text, 33 segmenter, 13 voice level, 11 CPU threads, 31
glossary), Android type-check + import/resource checks, native checks, fd-load host test (3 models + stream check),
full Gradle `assembleFDroidDebug` + lint (0 errors), `nm`/`objdump` check of the wrapped libraries, screenshot tests
record + verify (29 images; new: CPU threads, copies card, Advanced text options). Not verifiable here: the real device
(reading speed through the provider's descriptor, the threads speed-up).

## 1.12.0-lynx – animation follows the voice, several "heard as" per word, model files in place, theme fix, UI overhaul

**Recording animation reacts to the voice, not to the total sound** (`shared/.../VoiceLevel.kt`, used by
`AudioRecognizer.kt`). Per 30 ms VAD frame: power above a background floor (10th percentile of the last 4 s; under
steady background – level range p90 − p10 < 20 dB, the 1.10.0 situation check – the median instead), and only for frames
the speech detector (WebRTC VAD, always created now; automatic stop still follows the setting) marks as speech; non-speech
frames count 0. Same magnitude curve as upstream (1 − 0.1^(24·rms)). Measured against the clean voice track
(`sim2/voicelvl.py`, the real Kotlin class): real speech over music – correlation with the voice 0.43 → 0.50, circle size
without voice 0.96 → 0.39, with voice 0.99 → 0.74; dictation over a song 0.42 → 0.54, 0.95 → 0.40, 0.99 → 0.82; songs
mean size 0.90–0.94 → 0.50–0.61; clean speech about the same (0.73 → 0.71). A loud voice still makes it large; a loud
song, a door or a cough no longer do. JVM test `VoiceLevelTest.kt` (6 checks).

**Pause length "truly dynamic" (evaluated, not adopted) + situation detection.** Candidates (`sim2/exp.py`): `C1` maps
the level range continuously to 250–350 ms (14…26 dB), `C1b` the same over 8 s windows, `C2b` 225–350 ms (12…24 dB,
8 s), `Auto8` the 1.11.0 step over 8 s windows, `AutoH` the step with 3 dB hysteresis (background below 20 dB, ends
above 23 dB). Real read speech (LibriSpeech / MLS German, EN/DE/mixed) clean, over pink noise and over a song; mean WER
per recording (lower is better):

| set | fixed 350 ms (1.10.0) | **Auto (1.11.0)** | C1 | C1b | C2b | Auto8 | AutoH |
|---|---|---|---|---|---|---|---|
| 9 clean | 0.103 | **0.103** | 0.103 | 0.103 | 0.103 | 0.103 | 0.103 |
| 9 pink noise 25 dB | 0.105 | **0.105** | 0.105 | 0.105 | 0.105 | 0.105 | 0.105 |
| 9 pink noise 15 dB | 0.135 | **0.136** | 0.136 | 0.144 | 0.144 | 0.140 | 0.142 |
| 9 pink noise 5 dB | 0.353 | **0.325** | 0.337 | 0.337 | 0.337 | 0.325 | 0.325 |
| 9 over music, +5 dB | 0.412 | **0.348** | 0.357 | 0.362 | 0.362 | 0.348 | 0.348 |
| 9 over music, 0 dB | **0.577** | 0.612 | 0.617 | 0.617 | 0.617 | 0.612 | 0.612 |
| 12 dictation over a song | 0.377 | **0.361** | – | 0.375 | 0.375 | 0.361 | 0.361 |
| 6 songs | 0.462 | **0.446** | – | – | – | – | 0.446 |

No continuous mapping beat the two-step choice anywhere; lengths in between only lost accuracy where the step was
already right. Kept: Auto (350 ms quiet / 250 ms under background sound). One weak spot stays: with the voice as loud as
the music (0 dB) the long pause is better, and neither the step nor any mapping can tell 0 dB from +5 dB by the level
range alone. Situation check (`sim2/situ.py`): clear situations (quiet, music, noise ≤ 5 dB SNR) are classified 97–100 %
correctly; steady noise around 15 dB SNR is truly borderline (both lengths give about the same WER there) and flips
often (15.8 switches per recording); hysteresis cut that to 1.9 but cost accuracy (0.136 → 0.142), so it was not
adopted. New instead: the recording window says **"Background sound detected"** while the background mode is active, so
you can see which mode is used.

**Several "heard as" spellings per word, per language.** Dictionary → edit a word: one line per spelling, each with a
language (All / one of your languages) and a remove button, "Add another". A language-bound line only applies when that
language was recognised (JSON field `heardLang`: language → spellings, next to `heard`). List rows show all of them
("Heard as: Shavon Iberian, Shivaun Neebrian · DE: Schiwon Nibrian"). Old entries load unchanged. JVM tests: per-language
selection, JSON round trip (`GlossaryTest`, 31 checks).

**Storage permission: model files read in place instead of private copies.** Root cause: the engine opens models by path;
a picked file is handed over as `/proc/self/fd/N`, and Android 11+ (FUSE) refuses re-opening that path for a non-media
file (a .bin/.gguf in Download) unless the app has **All files access** (`MANAGE_EXTERNAL_STORAGE`). SAF/"read storage"
permissions do not cover it, so the private-copy fallback was always used. Now:
- Manifest: `MANAGE_EXTERNAL_STORAGE` (optional, granted in Android's settings) + `READ_EXTERNAL_STORAGE` ≤ API 29.
- Model Manager: as soon as a file is chosen (or a copy exists) and access is missing, a card explains it and opens the
  system "All files access" page; once granted, a second card frees the private copies (size shown).
- Loading: with access, the `/proc/self/fd` path works; if not, the file's real path (device storage
  `primary:` / SD card `XXXX-XXXX:` ids, Downloads `raw:` ids; same size required) is opened directly; the copy stays the
  last resort. The diagnostic names the missing permission. "Always keep a private copy" (Advanced) still forces copies.
- The app still has no INTERNET permission, so the broader access cannot send anything anywhere; it can be revoked at
  any time. Test: `android/StorageAccessTest.kt` (13 path cases incl. `..` escapes).

**Theme bug (also upstream) fixed.** Material 3 1.2 added surface-container colour roles; the fixed themes never set them,
so every card, dialog and menu used the library's default purple-grey (worst on AMOLED Dark Purple: grey-purple cards on
black). `ColorScheme.withThemeSurfaces(dark)` derives all of them (lowest…highest, bright/dim, variant) from each theme's
own surface, slightly tinted with its primary colour; applied to Lynx VI, AOSP Material Dark/Light and AMOLED Dark Purple
(dynamic themes already get them from Android). The keyboard window now also uses the theme wrapper.

**UI overhaul** (every screen rendered and checked, see `tools/lynx-tests/screenshots/`):
- Home: version under the title; a missing model is a card with an "Open Model Manager" button instead of a bare row;
  Dictionary moved here from Model Options (it is not a model option); subtitles for Dictionary and Input.
- Section headers in the theme's accent colour, aligned with the item titles; subtitles in `onSurfaceVariant` (were the
  faint `outline` colour); a little more room in radio lists so two-line options do not touch; tips with the same 16 dp
  margins as cards.
- Advanced: grouped into Recognition, Several languages, Accuracy, Text output, Pauses and stopping, Other.
- Model Options: Model Manager row with icon and arrow; "No file chosen yet" under each model without a file.
- Dictionary: add/edit icons, empty-state text, section headers, the new "heard as" editor; touch targets of the radio
  buttons and checkboxes cover the whole row.
- Theme: every card has an outline (Lynx VI's card was invisible on its own background), the selected one a thick accent
  border and a check mark; the mic icon is drawn; the "+" tile that only said "coming eventually" is gone.
- Recording window: the Bluetooth/microphone toast's background now fades with it (before, the pill appeared before its
  text and a 32 dp blob stayed behind after it faded – upstream bug).

**Dev-only screenshot tests** (`tools/lynx-tests/screenshots/`, Paparazzi 2.0.0-alpha05.1, not part of the app build):
the script copies the repo, adds the plugin and the tests there and writes PNGs to `out/` – Home (3 themes), Advanced
(2), Input, Languages, Models (3), Dictionary (empty, list ×2, edit body ×3), Model Manager (2), file-access cards (2),
theme cards, Theme page, recording window (5 themes + pause left). Fixes found by rendering: `useDefaultIME` crashed on
a null default input method, `Models.kt`/`Languages.kt` crashed when no multilingual model option was stored
(`multilingualModelOrDefault()`).

**Still open**: submodule bump `transcribe.cpp` 26d7593 → 2763a3e (see MANIFEST; the language token survives into the
second 30 s window); separate language-ID model; Android `NoiseSuppressor`/AGC; real-device tests.

Version 1.12.0-lynx (versionCode 48). Checks: JVM (162 text rules, 33 segmenter, 6 voice level, 31 glossary), Android
type-check + StorageAccess test + import/resource checks, native checks, full Gradle `assembleFDroidDebug`, lint (0
errors), screenshot tests. Not verifiable here: the real device (All files access flow, FUSE behaviour, the engine).

## 1.11.0-lynx – songs no longer collapse to 1–3 words, names in the dictionary, automatic pause length

**Bug: lyrics from music often came out as 1–3 words (root cause found, fixed in `voiceinput.cpp`).**
transcribe.cpp polls the abort callback once at the very start of `transcribe_run`, *before* it clears the previous
result (`whisper/model.cpp`, commit 26d7593: `poll_abort()` → `clear_result()` → per token `commit_result()` +
`poll_abort()`). The greedy-loop watch (1.9.0) read `transcribe_full_text()` at that first poll, i.e. the text of the
*previous chunk*. Once one chunk ended in a repetition (songs: a chorus line 3×, "oh oh oh oh"), every following chunk was
stopped before decoding, retried, stopped again and returned that same old text – which the runner then dropped as a
repeat of the previous chunk. Everything after the first repeating line was lost. 1.10.0 made it more frequent (7–16-word
lines 3× also count as a loop). Fix: `loop_poll()` arms the watch only after the run has replaced the old text (empty
text or no result); earlier text is ignored. Native unit test with the poll sequence (stale loop text → not stopped, own
loop → stopped). The simulation could not show it: faster-whisper has no shared session text.

**Dictionary words with a hard pronunciation (names)**
Options checked: (1) prompt only (what the app did: "(Glossary: …)" before every chunk); (2) decoder-level biasing (boost
the word's tokens while decoding – the strongest method, but transcribe.cpp has no logits/bias hook, so it would mean
patching the engine); (3) spelling-based correction (the fuzzy dictionary, 1.8.0); (4) sound-based correction; (5) a
user-taught "heard as" spelling. Measured on 230 TTS clips (23 hard names, EN/DE carrier sentences, 5 voices, Whisper
small/small.en; `tools/lynx-tests/dict/`): no dictionary 2 %, prompt 67 %, + fuzzy 78 %, **+ sounds-like 87 %**, + "heard
as" learned from one other sentence of the same voice 88 %. False replacements on 1,256 ordinary transcripts with the 23
names plus 24 other dictionary words: 0 (one candidate rule – "weiß mir" → "Whisper", "split I" → "SQLite" – was found
this way and blocked). Implemented:
- `SoundsLike` (TextPolish): a run of 1…(words + 2) transcribed words replaces a dictionary word when their rough sound keys
  (sibilants, k/g/c/q, f/v/w/ph, b/p, d/t, m/n, l, r, vowel runs; h dropped) are within 1–2 symbols, the first sound
  matches, no everyday word is in the run, the spellings are at least loosely alike (≥ 0.45, ≥ 0.6 for one word or for
  more words than the term), and the run is not already another dictionary word. Words right before the run that already
  are the term's first words are absorbed ("Aoife Ó Okut Súilleabháin" → "Aoife Ó Súilleabháin", not "Aoife Aoife …").
  Runs with the fuzzy dictionary (same setting).
- "Heard as" per dictionary word (Dictionary page, optional, comma-separated; JSON field `heard`): what Lynx writes
  instead of the word is replaced by it – whole words, case-insensitive, up to 3 separators between the words
  ("Shavon Iberian", "Shavon-Iberian", "ShavonIberian"); text that already is the word is left alone. Always active.
- Prompt observation (not changed): many names in the glossary prompt make Whisper insert *other* listed names
  ("Tadhg Oluwaseun Murchú"); the sounds-like step cannot undo that. Keep the dictionary to words you actually need.

**Automatic pause length** (Advanced → "Adjust pause length automatically", default on): under background sound (the
1.10.0 situation check: level range < 20 dB) a pause of 250 ms already splits; in quiet surroundings the slider value
applies (default 350 ms). Fixed lengths measured for comparison:

| set (WER / deletions) | 350 ms (1.10.0) | 250 ms fixed | 500 ms | **auto 350/250** | auto 350/200 |
|---|---|---|---|---|---|
| 9 real speech, clean | 0.099 | 0.106 | 0.116 | **0.099** | 0.099 |
| 18 real speech over a song | 0.485 / 0.126 | 0.469 | 0.479 | **0.469 / 0.104** | 0.473 |
| 12 dictation sets over a song | 0.341 | 0.326 | 0.367 | **0.326** | 0.346 |
| 6 songs | 0.464 / 0.087 | 0.451 | – | **0.451 / 0.072** | – |

700 ms: clean 0.220. Auto keeps the best clean value and takes the best music value; fewer words lost on songs.

**Built-in dictionary of common terms (idea, evaluated, not added).** 40 tech terms (JSON, PyTorch, SQLite, MathJax, …) in
120 TTS clips: correct without dictionary EN 58/80, DE 12/40; with the 40 terms as a built-in dictionary EN 67/80, DE
24/40 – but on 1,256 ordinary transcripts 9 false replacements ("later"/"late" → LaTeX ×8, "wife" → Wi-Fi). A word that
is also an ordinary word cannot be safely corrected without knowing what you meant, so terms stay in your own dictionary
(where "heard as" now covers the hard ones).

**Still open from earlier plans**: submodule bump `transcribe.cpp` 26d7593 → 2763a3e (upstream, one change: the language
token survives into the second 30 s window – fixes multilingual auto-detect on single runs > 30 s; not reachable via a
file archive, see MANIFEST); separate language-ID model; same-language merging (measured, no gain, 1.7.x); Android
`NoiseSuppressor`/AGC (untestable here); real-device tests.

Version 1.11.0-lynx (versionCode 47). Not verifiable here: the real engine (the fix is verified against transcribe.cpp's
source and a unit test, not on a device), Compose rendering of the two new settings.

## 1.10.0-lynx – close button on top, pause button aligned, sentence loops, level gate only under background sound

User report (1.9.0, same 120 s song test, now 100/200/275/350 ms): WER against the published lyrics (best of three
sources) 0.851/0.743/0.819/0.795 (1.8.1: 0.822/0.805/–/1.000). Left over: a 15-word line ×6 (100 ms), single lines
doubled (200/350 ms), ~100 of ~320 words missing at 275/350 ms, the close button hidden behind the recording animation,
the pause button off the Bluetooth button's line.

**UI**
- `VoiceInputMethodService`: the close (X) row has `zIndex(1f)`. Root cause: the recording circle is drawn unclipped and
  grows with the voice level; it is a later sibling in the same `Column`, so it was painted over the button.
- `RecognizeViews` pause button: same row and size as the Bluetooth button (both 48 dp, 16 dp from the bottom edge, so
  vertically centred on one line). Right: directly left of the Bluetooth button, 4 dp apart (was 22 dp further left and
  8 dp higher); in the Bluetooth button's place when that is not shown. Left: mirrored, 16 dp from the left edge.

**Accuracy / efficiency**
- `LoopGuard`: units up to 40 words (was 12, so the 15-word line ×6 passed). A sentence (≥ 7 words) repeated 3+ times,
  or twice plus a cut-off copy that ends the text, is collapsed to one copy (sentence end kept). Exactly two copies followed by other text stay: a
  repeated chorus line or deliberate repetition (collapsing those too: songs 0.434 vs 0.422). On the 42 dictation
  recordings the guard never fired.
- `voiceinput.cpp`: the greedy-loop early stop also checks 7–16-word groups (3 copies; was 1–6 words), so a sentence
  loop is stopped and retried once at T = 0.2 instead of running to the 256-token limit.
- `PauseSegmenter` level gate (1.9.0), two disadvantages reduced:
  1. *Situation check:* the gate acts only while background sound fills the pauses, i.e. while the level range of the
     last 4 s (90th − 10th percentile) is < 20 dB (`LEVEL_GATE_MAX_RANGE_DB`). Measured range (median per recording):
     songs, music, speech over music 7–16 dB; real clean speech 31–46 dB. In quiet surroundings the speech detector alone
     decides again; there the gate only cut phrases at soft syllables (real clean speech 0.111 → 0.099, = no gate).
  2. A gated cut needs a chunk of ≥ 8 s (was 5 s): fewer short chunks with little context (dictation over music
     0.337 → 0.321; real speech and songs unchanged within noise).
- Pause length default stays 350 ms (see below).

**Measured** (simulation as in 1.9.0, plus a new set of *real* read speech: LibriSpeech / Multilingual LibriSpeech
German, natural pauses, 9 recordings × clean / song at +5 dB / song at 0 dB, en / de / mixed; `tools/lynx-tests/sim2/prep_real.py`)

| set | 1.9.0 gate (`Fa3`) | 1.10.0 (`Fx8s3`) | no gate (`F3`) |
|---|---|---|---|
| 27 real speech recordings | 0.370 | 0.364 | **0.346** |
| – of which clean | 0.111 | **0.099** | **0.099** |
| 15 dictation sets (TTS; mixed language over music is where the gate helps) | 0.334 | **0.321** | 0.378 |
| 6 songs, room | 0.438 | 0.461 | **0.422** |
| decoder passes real / dictation / songs | 114 / 65 / 57 | 83 / 62 / 48 | 75 / 51 / 40 |

11 recordings better, 8 worse than 1.9.0: overall a tie in accuracy, with ~25 % fewer decoder passes on real speech and
clean speech handled as without the gate. Songs 0.023 worse, of which 0.021 is one song whose quiet intro is no longer
split and is then "counted" (1,2,3,…19). The gate costs on single-language songs/speech over music (more, shorter
chunks: substitutions 0.25 → 0.30) and pays off for mixed-language dictation over music (0.744 → 0.356 etc., 1.9.0);
on songs it also removes deletions (0.116 → 0.087). It only runs in the segmented (multiple languages) mode.

**Pause length** (real speech, 1.9.0 gate): 350 ms clean 0.111 / +5 dB 0.407 / 0 dB 0.567; 275 ms 0.110 / 0.368 / 0.608;
200 ms 0.133 / 0.383 / 0.618; with the 1.10.0 gate 350 ms 0.099 vs 200 ms 0.110 on clean speech. No length is better
everywhere; 350 ms is best on clean speech, so the default stays. Your song at 200 ms (0.743) remains a reasonable
choice for music-heavy use.

**Evaluated, not done**
- *Voice/music source separation before recognition.* Published results with Whisper: separating sung vocals
  (Demucs) barely changed lyrics WER on Jam-ALT (23.0 → 22.9 %; larger gains only on songs the separator was trained
  on); the gain came from better segment boundaries derived from the separated vocals, and separation artifacts
  triggered hallucinations (Syed et al. 2025, arXiv 2506.15514).
  Speech enhancement/separation before Whisper increased WER in every tested configuration (SAM-Audio: arXiv
  2603.04710; MetricGAN+: arXiv 2512.17562). Upper bound here (perfect separation = the clean recording, no gate): real
  speech 0.099 clean vs 0.344/0.566 at +5/0 dB. On a phone it would need a second neural model plus runtime on every chunk
  (battery, latency; not bundled per this fork's rules). The cheap part of the idea – cutting at vocal pauses – is what
  the level gate does.
- Cut at the quietest frame of the last 2 s instead of exactly 25 s (`Fs`/`Fxs`): real 0.348 vs 0.346, songs equal.
- 200 ms pause with the 1.10.0 gate (`Fx200`): dictation 0.334 (vs 0.337), real 0.377 (vs 0.365), songs equal – worse overall.

Version 1.10.0-lynx (versionCode 46). Not verifiable here: Compose rendering (only imports/resources are checked), the
real engine (simulation compares policies on identical audio).

## 1.9.0-lynx – songs / loud music: no more lost recordings or word salad; faster decoding

User report (1.8.1, 120 s of a pop song played into the phone, three pause lengths): 350 ms (default) → 2 words for
the whole song, 200 ms → text that turns into random word salad ("copNHijah hypoc3y", "################"), 100 ms → most
text. Reproduced and measured with a faithful simulation of the app's pipeline on real songs (`tools/lynx-tests/sim2`,
JamendoLyrics, "room" = speaker → room → phone mic) and on dictation over music; numbers below.

**Root causes (all confirmed in the simulation)**
1. *Context poisoning.* The instrumental intro is transcribed as a lone "you" (Whisper's classic answer to music/noise);
   that text was kept and became the context of every later chunk, which then also answered "you". One song: WER 0.95 →
   0.40 by this fix alone. Same mechanism with a hallucinated "The End", "Oh, oh," or a counted intro "1,2,3,4,…9,9,9".
2. *Temperature fallback of transcribe.cpp (upstream default, inherited).* `transcribe_whisper_run_ext_init()` re-decodes
   up to 5 more times at T = 0.2 … 1.0 whenever the average log-probability is < -1 (normal for music, noise, mumbling)
   and keeps the **last, hottest** result: that is the word salad. FUTO's old whisper.cpp integration had
   `temperature_inc = 0`; the transcribe.cpp port dropped it. Cost: up to 6 decoder passes per chunk.
3. *Greedy loops* ("Ooh, ooh, ooh, …" ×38, "9,9,9,9,…") run to the 256-token limit (seconds of decoder time) and, kept as
   context, poison the following chunks.

**Changes**
- `voiceinput.cpp`: greedy decoding only (`temperature_inc = 0`, fixed `seed`); no-speech gate kept (simulation: no
  difference). Greedy-loop early stop: the abort callback (polled after every token) checks the partial text for a
  repeated 1–6-word group (4×; one word 8×) or a repeated short character unit ("9,9,9,…"); the run is stopped and
  decoded **once** more at T = 0.2 (seed 1); if that loops too, the greedy text is returned (collapsed in Kotlin). Only
  for runs that fit one 30 s window. Removed a `memset` over `WhisperModelState` (undefined behaviour now that it holds a
  `std::string`).
- `MultiModelRunner` / `TextPolish.NonSpeech`: chunks that are only "you", "♪", "(music)", "The End", or only
  interjections ("Yeah, yeah, yeah") are dropped (also in the one-chunk/classic path); a chunk that only repeats the
  previous chunk is dropped (context copying); the model's context only gets chunks that are not sparse
  (< 0.5 words/s over ≥ 4 s) and not mostly numbers – such text stays in the result.
- `PauseSegmenter`: music keeps the WebRTC detector at "speech", so pauses were only found at the 25 s limit and a chunk
  held two languages (transcribed in one of them). Once a chunk is > 5 s, a pause is also accepted where the level stays
  ≥ 9 dB below the recent speech level (90th percentile, 4 s) for the pause length; such a cut drops no audio.
- `LoopGuard`: also collapses loops without spaces ("9,9,9,9,9", "lalalala"); numbers and thousands groups are kept.
- "Suppress non-speech annotations" setting now does something again (it was passed nowhere since upstream's switch to
  transcribe.cpp): `[Music]`, `(laughs)`, `*applause*`, ♪ are removed from the text (bracketed text that is not a sound
  description is kept).
- `Typography` (final text): "!!"/"??" collapsed, "####" runs removed, a lower-case word after a sentence end is
  capitalised (not after abbreviations, single letters, numbers, dotted forms like "e.g.").
- `AudioRecognizer`: PCM→float without boxing (was 1600 boxed floats ten times a second); level meter uses only the
  samples of the current read; leftover `println` removed.

**Measured** (faster-whisper small/small.en int8 standing in for the engine; WER, lower is better; decoder passes/tokens
summed over the set; same audio for every column)

| set | 1.8.1 (`cur`) | 1.9.0 without level gate (`F`) | 1.9.0 (`Fa`) |
|---|---|---|---|
| 6 songs, 0–120 s, room (en/de) | 0.510 (one song 1.000) | 0.420 | 0.437 |
| 15 dictation sets (clean; en/de/mixed over a song at +5/0 dB) | 0.406 | 0.378 | **0.334** |
| decoder passes / tokens, songs | 76 / 4951 | 42 / 2762 | 57 / 2358 |
| decoder passes / tokens, dictation | 82 / 2435 | 51 / 1628 | 65 / 1961 |

Mixed-language dictation over music (the level gate's target): 0.744 → 0.356, 0.944 → 0.411, 0.689 → 0.522. It costs
on two single-language-over-music sets (0.385 → 0.481, 0.346 → 0.519) and slightly on songs; clean dictation equal or better.

**Tried and rejected (measured)**: shorter maximum chunk length (10/7/5 s, cut at the quietest frame) – worse on songs
(0.40 → 0.42/0.55/0.56 and 0.30 → 0.47/0.62); the level gate always on (it dropped 3.8 s of audio the speech detector
kept in a 37 s clean recording) or at 6 dB (dictation 0.408); cutting at the longest level-gated pause only when a chunk reaches 25 s (songs 0.50); context only from
confident chunks (no effect); excluding repetitive text from the context (real lyrics as context helped more than a
repeated chorus hurt); full temperature fallback (`Afb`: songs 0.446 vs 0.416, 1.4× the decoder passes).
Pause length on songs with these fixes: 200 ms 0.40, 350 ms 0.43, 100 ms 0.53 (one song's counted intro); dictation
results were the same for 200 and 350 ms, so the default stays 350 ms (200 ms is a reasonable choice for music-heavy use).

**Not verifiable here**: the real engine (transcribe.cpp with FUTO's ACFT models and reduced `audio_ctx`) – the
simulation compares policies on identical audio, not absolute accuracy; no NDK/Gradle build (headers type-checked with
clang against transcribe.cpp at the submodule's commit). Version 1.9.0-lynx (versionCode 45).

## 1.8.1-lynx – build fix (1.8.0 did not compile) + Gradle 9 deprecations + Android type-check

- **Build failure of 1.8.0 (`assembleFDroidDebug`) – root cause:** `shared/.../Models.kt` called `toWhisperString()` in the new `DefaultModelOption` without importing `org.futo.voiceinput.shared.types.toWhisperString` → `Models.kt:236: Unresolved reference 'toWhisperString'` in `:shared:compileDebugKotlin` (reproduced with kotlinc against the real `android.jar`; error disappears with the import). `problems-report.json` only lists warnings, never compile errors, so the report itself could not show it.
- **Gradle 9.4.1 deprecation warnings (all 16 in the report) fixed**, behaviour unchanged: `prop value` → `prop = value` (`namespace`, `useSupportLibrary`, `signingConfig`, `compose`, `viewBinding`, `mlModelBinding`, `buildConfig`, `kotlinCompilerExtensionVersion`, `ndkVersion`, cmake `version`) in `app/build.gradle` and `shared/build.gradle`; `implementation(name:'vad-release', ext:'aar')` → `implementation ':vad-release@aar'` (flatDir `libs/`, as Gradle suggests).
- **Why it was missed in 1.8.0:** the JVM suite only compiled the pure-Kotlin files; `Models.kt` was not in it. New `tools/lynx-tests/android/run_android_typecheck.sh` compiles **all non-Compose code** of `shared/` and `app/` (AudioRecognizer, Models, types, whisper, util, ggml, Settings, SafBackedModel, ModelUriStore, Util without its Compose part) against a real `android.jar` with small androidx/VAD stubs, plus `check_imports.py` (repo-internal symbol used from another package without import, all files incl. Compose) and `check_r.py` (every `R.x.y` exists in the module's `res/`). Still **not** covered: Compose-specific API usage and manifest merging/AAPT2 – only a Gradle build proves those.
- No behaviour change otherwise. Version 1.8.1-lynx (versionCode 44).

## 1.8.0-lynx – upstream sync (15 commits), text polish, loop guard, bug fixes

### Upstream review (`futo-org/voice-input` master, 15 commits since the last sync; merge-base is old because earlier syncs were file copies, so no `git merge`)
| Upstream commit | Decision |
|---|---|
| `c0bbb05` refactor model options + asr4all Spanish | **Ported**: `DefaultModelsByLanguage` (`null` → multilingual base, English, Spanish), `DefaultModelOption`; `performMigrationsIfNecessary()` returns the options; empty/unknown option entries fall back to defaults (also `cfdd409`). |
| `74fe3eb` don't throw on empty samples | **Ported** (`WhisperGGML.offlineInfer` returns "" for no samples). |
| `6dbd5bf` batch inference cancellation | **Ported**: `InferenceCancelledException`, `CANCELLED` result handling, runner treats cancel as empty result; other engine failures are logged (no text) and yield "" instead of crashing. |
| `f21f80e` `MicPermissionActivity` | **Ported**, `exported=false`; launched by explicit class name (the activity is in `shared`, whose package differs from the application id). |
| `5d64434` missing model on language picker | **Ported** (`recognizer?.let`). |
| `0f49cb6` no cleanup while recognizer in use | **Ported** (`ModelManager.users`, `startUse/finishUse` from `RecognizerView`). Debug stack traces (`89d30dc`) not carried over. |
| `65eed42` avoid logging full prompt | **Ported**; additionally the engine's non-error log lines are dropped in `voiceinput.cpp` (a verbose engine could echo dictated text). |
| `dba0374` move `lang_token` out of loop | Submodule bump `transcribe.cpp` → `2763a3e`. **Not done here** (gitlab.futo.org unreachable from the build sandbox, diff unreviewable). To do: `cd app/src/main/cpp/transcribe.cpp && git fetch && git checkout 2763a3e && cd - && git add app/src/main/cpp/transcribe.cpp`, then build + "Test load". |
| `c235ee8` rethrow `InvalidModelException` in `preloadModels` | **Skipped**: it makes a bad model file crash the recognizer (dead code after `throw`); the fork shows the failure in the UI and the Model Manager diagnostics. |
| `fb66c08` default to manual language selection | **Skipped**: contradicts mixed-language dictation (automatic detection per chunk). Existing setting values are unchanged. |
| `2424b6b` Bluetooth / audio-focus options, remember BT | **Ported** (`PREFER_BT_MIC`, `REQUEST_AUDIO_FOCUS`, Input page toggles). |
| `25f1450` remove unused activity | Not applicable (billing already removed). |
| `afd4b50` news entry, `4fd23c3`/CI/README/credits | Not applicable (news/updater/CI removed or irrelevant). |

### New / changed
- **Pauses inside a sentence no longer end it** (`ChunkJoiner`, setting *No full stop after thinking pauses*, default on): each chunk is still transcribed alone, so the model often ends it with a full stop. When the previous chunk ends on a word a sentence cannot end on ("about", "und", "the"), or the next chunk starts lower-case / with a clause word ("because", "weil") after a short pause, the stop is removed and the continuation is lower-cased. Keeps the model's own stop otherwise; "I", names and German nouns are never lowered. The text so far is given to the next chunk as context **with** its punctuation (measured: a context without its final stop makes Whisper leave the stop off every following chunk).
- **Slip-ups** (*Clean up slip-ups*: Off / Fillers and stutters / Smart – default Smart): fillers ("um", "äh" – language aware: German "um" is a real word), stutters ("I- I want", "the the"), repeated phrases ("I want to I want to"), and explicit self-corrections ("five, sorry, I mean six" → "six"; "nein, ich meine …"; "scratch that"). Legit repeats ("had had", "that that") and sentence-level repeats are kept. Smart is the only level that removes words you said as a correction.
- **Spoken punctuation** (off by default): "comma", "new line", "question mark", "open parenthesis", "at sign" … ("Komma/Fragezeichen/neue Zeile" in German; German "Komma" between digits is kept).
- **Fuzzy dictionary**: dictionary words (≥4 letters) also replace near-miss mis-hearings ("canobidiol" → cannabidiol, "Jason object" → JSON, "quen" → Qwen, "math jax" → MathJax). Everyday words are never touched; the first sound has to match.
- **Loop guard**: a phrase repeated ≥3× in a row (a single word ≥5×) is cut back to one copy. Whisper-style decoders loop in noise.
- **Hallucination filter** per chunk / result: subtitle-credit and "subscribe" lines the model invents on non-speech ("Untertitel … Amara.org", "Thanks for watching", "Vielen Dank fürs Zuschauen").
- Dictionary entries are escaped (`C++`, `$HOME`, `node.js`, entries with `\`/`$` crashed or mis-matched before) and use letter/digit look-arounds instead of `\b`.
- *Always keep a private copy of models* (Advanced; default off): skips the zero-copy path and copies each model once into private storage.
- Fix: descriptor kept for a direct-loaded model is closed when its file is replaced/removed, and when loading fails with an unexpected exception.
- Fix: model picker remembers which row it was opened for across rotation (`rememberSaveable`).
- Hygiene: `println` → `Log.d` in the IME service; `runBlocking` around a non-suspend read removed from `Theme.kt`.
- `PauseSegmenter`: leading silence is trimmed while waiting for speech (buffer no longer grows during long silences); detector is injectable.

### Difficult-audio evaluation (what was measured, what was not)
Method (`tools/lynx-tests`): TTS test clips (Piper; EN, DE, mixed; with thinking pauses), synthetic degradations (street, construction, 1–3 babbling talkers, others talking in turns, music, music + vocals, whisper-like speech, whisper in public), a port of the VAD chunking, **faster-whisper base/small** (int8, CPU). Not the app's engine (FUTO ACFT models) and synthetic audio – absolute numbers do not transfer, only differences between variants on identical degraded audio are used (4 clips per scenario, so small differences are noise).
- Baseline WER (base model, no front-end): clean 0.08, street 0 dB SNR 0.08, music 0.11–0.15, whisper-like 0.13–0.17, whisper in public 0.24–0.33, **construction 0 dB 0.32–0.45**, **music with vocals 0.84–0.89** (the singer is transcribed), **background talkers**: others in turns 6 dB below 0.42, 3 dB below 0.93; constant babble 0.6–2.3 (loops).
- Every audio front-end variant was neutral or worse on average: high-pass + AGC (street 0.09 → 0.17), relative-level gate (babble 6 dB 1.85 → 0.66, but babble 0 dB 1.37 → 5.2 = repetition loops, also after the loop guard 1.37 → 2.2), SNR gate, VAD-side gate, chunk-level "dominant speaker" veto (no effect). Published results agree that denoising before Whisper raises WER (SAM-Audio + Whisper, arXiv 2603.04710; "Too Good to Be True", arXiv 2605.12107). **No audio processing was added.**
- What does go wrong in noise is repetition loops (e.g. 40 × "und in den Norden") and background/lyric speech being transcribed. **Loop guard**: babble 6 dB mean WER 1.85 → 0.64. There is no speaker separation in this stack: a voice that is not clearly quieter than yours (≈ >6 dB) is transcribed; hold the phone closer. Construction noise and sung lyrics stay hard.
- Thinking pauses (4 pauses inside sentences in EN/DE clips, base + small): without the repair 4 of 4 were wrongly ended with a full stop in both models, with it 3 (the "about." / dangling-word case is fixed; "…JSON object. Instead of…", "…Daten. Als Diagramm…", "…molecule. And then…" are complete-looking sentences – undecidable from text and pause length). Re-reading same-language neighbours as one audio (the "same-language chunk merging" idea) was simulated: Whisper small still puts the full stop at the pause (3 false stops either way, WER 0.052 → 0.046), so it is **not implemented**. A context without its final stop was tried and rejected: the model copies that style and drops the stop on every following chunk.
- **Not verified on a device**: nothing here ran on Android (no SDK/NDK/Gradle in the sandbox). Verified instead: Kotlin type-check of the runner against the real shared types (stubs for Android classes), JVM tests for the text rules (84 checks), segmenter timing (17), the real `GlossaryProcessor` incl. regex escaping (11), plus the simulations above (`tools/lynx-tests/jvm/run_jvm_tests.sh`).
- Not done: same-language merging (see above), separate language-ID model, Android `NoiseSuppressor`/`AutomaticGainControl` effects (evidence above, untestable here), speaker separation, real-device tests of whisper / music / street.
