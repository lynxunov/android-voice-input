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
removed the download, payment, billing and update-checking components; application class is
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
- `settings/pages/Models.kt`: taken from upstream as-is (its per-language model pickers), plus one added
  row linking to the Model Manager. The "Model" subtitle on the Home screen (same-named function in this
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
- `shared/.../whisper/PauseSegmenter.kt` (+ `WebRtcSpeechDetector.kt`): VAD-based chunking; `segmentByPausesTimed` also reports the pause before each chunk; the detector is pluggable (JVM tests).
- `shared/.../whisper/TextPolish.kt`: pure-Kotlin text rules – `ChunkJoiner` (pause-sentence repair), `Disfluency` (fillers, stutters, explicit corrections), `SpokenPunctuation`, `FuzzyDictionary`, `LoopGuard`, `Hallucinations`. No Android dependencies; JVM-tested (`tools/lynx-tests`).
- `shared/.../whisper/MultiModelRunner.kt`: `DecodingConfiguration` has fork fields (segmenting, dictionary, polish options); the segmented branch of `run()` is fork code; `GlossaryProcessor.wordToRegex` escapes dictionary entries.
- `shared/.../whisper/{Dictionary,SpeechCheck,BlankResult}.kt`, `ScriptFilter`, `Blocklist`: dictionary/blocklist model and result filters.
- `shared/.../ggml/WhisperGGML.kt`, `whisper/ModelManager.kt`, `RecognizerView.kt`, `AudioRecognizer.kt`: ports of upstream commits (see 1.8.0 notes) on top of fork changes (pause/resume marker, stop grace, `ModelManager.startUse/finishUse`).
- `shared/.../MicPermissionActivity` (+ `themes.xml`, manifest entry): upstream's mic-permission trampoline, not exported.
- `app/.../settings/*`: fork settings keys (`lynx_*`), Dictionary page, Advanced page options, `PREFER_BT_MIC` / `REQUEST_AUDIO_FOCUS` (upstream's `2424b6b`).
- `tools/lynx-tests/`: JVM checks for the pure-Kotlin parts (also a type-check of the runner against stubs) and the audio simulation scripts; not part of the Gradle build.
- `app/src/main/cpp/voiceinput.cpp`: JNI fixes (no leaks, no VLA, null checks), `detectedLanguage`, engine log filtered to errors.

## Known upstream issues (not fixed here)
- Some themes (e.g. "AMOLED Dark Purple") do not apply correctly – also present in FUTO's own release.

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
