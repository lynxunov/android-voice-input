package org.futo.voiceinput.shared.whisper

import android.util.Log
import androidx.collection.LruCache
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.asFlow
import kotlinx.coroutines.flow.emptyFlow
import kotlinx.coroutines.flow.filter
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.flow.receiveAsFlow
import kotlinx.coroutines.flow.toList
import kotlinx.coroutines.joinAll
import kotlinx.coroutines.launch
import org.futo.voiceinput.shared.ggml.BailLanguageException
import org.futo.voiceinput.shared.ggml.InferenceCancelledException
import org.futo.voiceinput.shared.ggml.WhisperGGML
import org.futo.voiceinput.shared.types.InferenceState
import org.futo.voiceinput.shared.types.Language
import org.futo.voiceinput.shared.types.ModelInferenceCallback
import org.futo.voiceinput.shared.types.ModelLoader
import org.futo.voiceinput.shared.types.getLanguageFromWhisperString
import org.futo.voiceinput.shared.types.toWhisperString


data class MultiModelRunConfiguration(
    val primaryModel: ModelLoader,
    val languageSpecificModels: Map<Language, ModelLoader>
)

data class DecodingConfiguration(
    val glossary: List<String>,
    val languages: Set<Language>,
    val suppressSymbols: Boolean,
    val tier: Int,
    /** Fork: split the recording at pauses and detect the language per chunk (mixed-language dictation). */
    val segmentByPauses: Boolean = false,
    /** Fork: in mixed recordings, still switch to per-language models (slower). Default: one multilingual model. */
    val perLanguageModelsInMixed: Boolean = false,
    /** Fork: silence length (ms) that splits chunks. */
    val pauseGapMs: Int = 350,
    /** Fork 1.11.0: automatic pause length - under background sound a pause of this length (if shorter) splits; 0 = off. */
    val pauseGapBackgroundMs: Int = 0,
    /** Fork: single-language recordings: drop long silences before processing. */
    val cutLongPauses: Boolean = false,
    /** Fork: drop chunks that contain no speech (noise) before transcription. */
    val ignoreNonSpeech: Boolean = true,
    /** Fork: give each chunk the text so far as context. */
    val useChunkContext: Boolean = true,
    /** Fork: if two languages are given, mixed-language chunks are detected among these only. */
    val primaryLanguages: Set<Language> = emptySet(),
    /** Fork: dictionary / blocklist entries. */
    val dictionary: List<DictionaryEntry> = emptyList(),
    /** Fork: a pause inside a sentence must not end it with a full stop. */
    val pauseSentenceFix: Boolean = true,
    /** Fork: fillers, stutters and (SMART) explicit self-corrections are removed from the result. */
    val cleanupLevel: CleanupLevel = CleanupLevel.SMART,
    /** Fork: "comma", "new line" … are turned into symbols. */
    val spokenPunctuation: Boolean = false,
    /** Fork 1.13.0: "<keyword> plus" -> "+" (keywords and escape words in [spokenKeywords] / [spokenEscapes]). */
    val spokenSymbols: Boolean = false,
    val spokenKeywords: List<String> = listOf("command"),
    val spokenEscapes: List<String> = SpokenOptions.DEFAULT_ESCAPES,
    /** Fork 1.15.0: number words -> digits (German, English). */
    val spokenNumbers: Boolean = false,
    /** Fork 1.15.0: phrases of one language are recognised together (whole sentences) instead of one by one. */
    val groupPhrases: Boolean = true,
    /** Fork: dictionary terms also fix near-miss spellings. */
    val fuzzyDictionary: Boolean = true,
)

private fun<T> MutableSet<T>.flatMapInPlace(transformator: (T) -> Iterable<T>) {
    val result = flatMap(transformator)
    clear()
    addAll(result)
}

object GlossaryProcessor {
    private val cache = LruCache<String, Glossary>(6)
    class Glossary(val compiledWords: String, private val transformationRules: List<Pair<Regex, String>>) {
        fun processResult(result: String) =
            transformationRules.fold(result) { v, rule -> rule.first.replace(v, Regex.escapeReplacement(rule.second)) }
    }


    // Dictionary entries are user text ("C++", "$HOME", "node.js"): every part is escaped, and the word
    // boundaries are lookarounds so that entries starting/ending with a symbol still match.
    private fun wordToRegex(word: String) =
        ("(?<![\\p{L}\\p{N}])" + word.trim().split(Regex("\\s+")).joinToString("[\\.,\\?!\\s]+") { Regex.escape(it) } + "(?![\\p{L}\\p{N}])")
            .toRegex(RegexOption.IGNORE_CASE)

    fun compileGlossary(model: ModelLoader, languages: Set<Language>, words: List<String>): Glossary {
        val cacheKey = words.joinToString("\n") + model.caps.requiresPersonalDictSpecialCharacterProcessing + languages
        return cache[cacheKey] ?: run {
            val transformationRules = mutableListOf<Pair<Regex, String>>()
            val compiledWords = buildString {
                for (word in words) {
                    val transformedWords = mutableSetOf(word)
                    if (Language.English in languages && model.caps.requiresPersonalDictSpecialCharacterProcessing) {
                        val rules = listOf(
                            "@" to setOf("at", "at the"),
                            ".com" to setOf("dot com", "dotcom"), // asr4all likes dotcom sometimes :)
                            "." to setOf("dot"), // period?
                            "/" to setOf("slash", "or"),
                            "+" to setOf("plus"),
                            "-" to setOf("minus", "dash", ""),
                            ":" to setOf("colon"),

                            "10" to setOf("ten", "one zero"),
                            "11" to setOf("eleven", "one one"),
                            "12" to setOf("twelve", "one two"),
                            "13" to setOf("thirteen", "one three"),
                            "14" to setOf("fourteen", "one four"),
                            "15" to setOf("fifteen", "one five"),
                            "16" to setOf("sixteen", "one six"),
                            "17" to setOf("seventeen", "one seven"),
                            "18" to setOf("eighteen", "one eight"),
                            "19" to setOf("nineteen", "one nine"),

                            "0" to setOf("zero"),
                            "1" to setOf("one"),
                            "2" to setOf("two"),
                            "3" to setOf("three"),
                            "4" to setOf("four"),
                            "5" to setOf("five"),
                            "6" to setOf("six"),
                            "7" to setOf("seven"),
                            "8" to setOf("eight"),
                            "9" to setOf("nine")
                        )

                        rules.forEach { (character, replacements) ->
                            if (transformedWords.any { character in it }) {
                                transformedWords.flatMapInPlace {
                                    replacements.map { substitution ->
                                        it.replace(
                                            character,
                                            " $substitution "
                                        ).replace("  ", " ").trim()
                                    }
                                }
                            }
                        }
                    }

                    transformedWords.forEach {
                        append(it)
                        append('\n')

                        // PCEC may insert punctuation in long stuff like "Adamson one, two, three at Gmail dot com"
                        // so this evil regex is needed to fix it
                        if (it.isNotBlank() && (it != word || it.any(Char::isUpperCase) || it.contains(' ')))
                            transformationRules.add(wordToRegex(it) to word)
                    }
                }

                if ((Language.English in languages || Language.Spanish in languages)  && model.caps.requiresPersonalDictSpecialCharacterProcessing) {
                    for(word in listOf("FUTO Voice Input", "FUTO Keyboard", "FUTO")) {
                        append(word)
                        append('\n')
                        transformationRules.add(wordToRegex(word) to word)
                    }
                }
            }

            val glossary = Glossary(compiledWords, transformationRules)
            cache.put(cacheKey, glossary)

            glossary
        }
    }
}

class MultiModelRunner(
    private val modelManager: ModelManager
) {
    suspend fun preload(runConfiguration: MultiModelRunConfiguration) = coroutineScope {
        val jobs = mutableListOf<Job>()

        jobs.add(launch(Dispatchers.Default) {
            modelManager.obtainModel(runConfiguration.primaryModel)
        })

        if (runConfiguration.languageSpecificModels.count() < 2) {
            runConfiguration.languageSpecificModels.forEach {
                jobs.add(launch(Dispatchers.Default) {
                    modelManager.obtainModel(it.value)
                })
            }
        }

        jobs.joinAll()
    }

    @Throws(InferenceCancelledException::class)
    suspend fun run(
        sampleFlow: Flow<FloatArray>,
        runConfiguration: MultiModelRunConfiguration,
        decodingConfiguration: DecodingConfiguration,
        callback: ModelInferenceCallback
    ): String = coroutineScope {
        callback.updateStatus(InferenceState.LoadingModel)
        val primaryModel = modelManager.obtainModel(runConfiguration.primaryModel)

        val allowedLanguages = decodingConfiguration.languages.map { it.toWhisperString() }.toTypedArray()
        val bailLanguages = runConfiguration.languageSpecificModels.filter { it.value != runConfiguration.primaryModel }.keys.map { it.toWhisperString() }.toTypedArray()

        val languageCodes = allowedLanguages.toList()
        val singleLang = languageCodes.singleOrNull()
        primaryModel.minAudioContext = if (singleLang == null) LanguageCheck.AUDIO_CONTEXT else WhisperGGML.SHORTEST_AUDIO_CONTEXT
        val glossary = GlossaryProcessor.compileGlossary(
            runConfiguration.primaryModel,
            decodingConfiguration.languages,
            (decodingConfiguration.glossary + decodingConfiguration.dictionary.termsFor(DictKind.WORD, languageCodes)).distinct()
        )

        // Result clean-up: spelling from the dictionary, no stray writing systems, then blocklist.
        fun wordTerms(lang: String?) = (decodingConfiguration.glossary +
                decodingConfiguration.dictionary.termsFor(DictKind.WORD, if (lang != null && lang in languageCodes) listOf(lang) else languageCodes)).distinct()
        fun blockTerms(lang: String?) =
            decodingConfiguration.dictionary.termsFor(DictKind.BLOCK, if (lang != null && lang in languageCodes) listOf(lang) else languageCodes)
        fun tidy(text: String, lang: String? = null): String {
            var t = LoopGuard.collapse(text)
            if (decodingConfiguration.suppressSymbols) t = NonSpeech.stripAnnotations(t)
            t = ScriptFilter.apply(glossary.processResult(t), languageCodes)
            // 1.11.0: what the model writes for a dictionary word ("heard as") -> the word; before the fuzzy match
            t = HeardAs.apply(t, decodingConfiguration.dictionary.heardAsFor(
                if (lang != null && lang in languageCodes) listOf(lang, DictionaryEntry.ALL) else languageCodes + DictionaryEntry.ALL))
            if (decodingConfiguration.fuzzyDictionary) {
                t = FuzzyDictionary.apply(t, wordTerms(lang), lang)
                t = SoundsLike.apply(t, wordTerms(lang))   // 1.11.0: names spelled very differently
            }
            return t
        }
        fun clean(text: String, lang: String? = null) = Blocklist.apply(tidy(text, lang), blockTerms(lang))
        // After the last chunk is joined: slip-ups, spoken punctuation, typography.
        fun finish(text: String, lang: String?): String {
            var t = Disfluency.clean(text, lang, decodingConfiguration.cleanupLevel)
            if (decodingConfiguration.spokenNumbers) t = SpokenNumbers.apply(t, if (lang != null) listOf(lang) else languageCodes)
            if (decodingConfiguration.spokenPunctuation || decodingConfiguration.spokenSymbols) t = SpokenPunctuation.apply(t, SpokenOptions(
                punctuation = decodingConfiguration.spokenPunctuation,
                symbols = decodingConfiguration.spokenSymbols,
                keywords = decodingConfiguration.spokenKeywords,
                escapes = decodingConfiguration.spokenEscapes,
            ))
            return Typography.capitalizeSentences(Typography.collapsePunctuation(t))
        }

        // A flow that can be collected only once, like the live audio stream of the classic path.
        fun oneShot(chunk: FloatArray): Flow<FloatArray> {
            val channel = kotlinx.coroutines.channels.Channel<FloatArray>(1)
            channel.trySend(chunk)
            channel.close()
            return channel.receiveAsFlow()
        }

        // Upstream behaviour: one language for the whole recording; bail to a per-language model if needed.
        suspend fun classic(flow: Flow<FloatArray>): String = try {
            callback.updateStatus(InferenceState.Encoding)
            primaryModel.infer(
                sampleFlow = flow,
                prompt = glossary.compiledWords,
                languages = allowedLanguages,
                bailLanguages = bailLanguages,
                partialResultCallback = {
                    callback.partialResult(clean(it, singleLang))
                },
                tier = decodingConfiguration.tier,
            )
        } catch(e: BailLanguageException) {
            callback.updateStatus(InferenceState.SwitchingModel)
            val language = getLanguageFromWhisperString(e.language)

            val specificModelLoader = runConfiguration.languageSpecificModels[language]!!
            val specificModel = modelManager.obtainModel(specificModelLoader)

            val remainder = flow.toList()
            specificModel.infer(
                sampleFlow = (listOf(e.samples) + remainder).asFlow(),
                prompt = glossary.compiledWords,
                languages = arrayOf(e.language),
                bailLanguages = arrayOf(),
                partialResultCallback = {
                    callback.partialResult(clean(it, singleLang))
                },
                tier = 3,//decodingConfiguration.tier,
            )
        }

        val caps = runConfiguration.primaryModel.caps
        val speechFilter: ((FloatArray) -> Boolean)? = if (decodingConfiguration.ignoreNonSpeech) ::chunkContainsSpeech else null
        // Fork 1.15.0: also with one language (cut at pauses, sentences kept together). The engine cuts longer recordings
        // every 30 s, in the middle of a word; and what was said so far is recognised while the user is still talking.
        val segmented = !caps.supportsStreaming && (
                decodingConfiguration.segmentByPauses && allowedLanguages.size > 1 && caps.supportsLanguageDetection ||
                decodingConfiguration.groupPhrases && (allowedLanguages.size == 1 || !caps.reportsLanguage))

        // Fork 1.15.0: Parakeet knows the language but does not report it; the text tells
        fun languageFromText(text: String): String? = TextLanguage.guess(text, languageCodes)
            ?.also { code -> getLanguageFromWhisperString(code)?.let { callback.languageDetected(it) } }

        // Result of the one-language path: language known from the engine (or the only enabled one).
        suspend fun classicFinish(raw: String, known: String? = null): String {
            val lang = singleLang ?: known ?: if (!caps.reportsLanguage) languageFromText(raw)
                else try { primaryModel.detectedLanguage() } catch (e: kotlinx.coroutines.CancellationException) { throw e } catch (_: Exception) { null }
            val text = clean(if (Hallucinations.isHallucination(raw)) "" else raw, lang)
            return if (NonSpeech.isBlank(text)) "" else finish(text, lang)
        }

        val result: String = if (!segmented) {
            if (decodingConfiguration.cutLongPauses && !caps.supportsStreaming) {
                // Silence costs processing time but carries no words: keep only speech with short pauses.
                val parts = sampleFlow.segmentByPauses(decodingConfiguration.pauseGapMs, speechFilter).toList()
                val trimmed = FloatArray(parts.sumOf { it.size })
                var at = 0
                for (part in parts) { part.copyInto(trimmed, at); at += part.size }
                classicFinish(classic(if (trimmed.isEmpty()) emptyFlow() else oneShot(trimmed)))
            } else classicFinish(classic(sampleFlow.filter { it.isNotEmpty() }))
        } else {
            // Fork: pause-segmented, per-chunk language detection.
            // The first chunk is held back until a second one exists: a recording with a single chunk
            // takes the classic path (per-language model if configured), a longer one stays on the
            // multilingual model so no model has to be swapped mid-recording.
            // Optional primary pair: chunks are detected between these two languages only.
            val chunkLanguages = decodingConfiguration.primaryLanguages
                .map { it.toWhisperString() }.filter { it in allowedLanguages }.toTypedArray().let { if (it.size >= 2) it else allowedLanguages }
            val mixedBail = if (decodingConfiguration.perLanguageModelsInMixed) bailLanguages else arrayOf()
            val texts = mutableListOf<ChunkText>()
            val contextTexts = mutableListOf<ChunkText>()   // the subset of texts the model sees as context
            val fix = decodingConfiguration.pauseSentenceFix
            var pending: TimedChunk? = null
            var count = 0

            // Clean-up of one piece of text; adds it to the result unless it is only what models say to noise.
            fun accept(text: String, detected: String?, samples: Int, gapBeforeMs: Int) {
                val lang = detected?.takeIf { it in languageCodes }
                var t = collapseRepeat(text.trim())
                if (Hallucinations.isHallucination(t)) t = ""
                t = clean(t, lang)
                // A lone "you" / "♪" / interjection is what the model says for music or noise; kept, it would also
                // become context for every later chunk and drag them towards the same output. A chunk that only
                // repeats the previous one is the model copying that context.
                if (t.isBlank() || NonSpeech.isBlank(t) || texts.lastOrNull()?.let { NonSpeech.sameWords(it.text, t) } == true) return
                val item = ChunkText(t, lang, gapBeforeMs)
                texts.add(item)
                if (NonSpeech.isGoodContext(t, samples / 16000f)) contextTexts.add(item)
            }

            // Fork 1.15.0, models that follow the language themselves (Parakeet): several phrases in one go, see PhraseGroup.
            suspend fun runGroup(group: PhraseGroup, part: Int, total: Int) {
                callback.updateStatus(InferenceState.Encoding)
                callback.progress(part, total)
                suspend fun decode(audio: FloatArray) = primaryModel.infer(oneShot(audio), glossary.compiledWords, chunkLanguages, arrayOf(), { }, tier = 3)
                fun show() = callback.partialResult(clean(ChunkJoiner.join(texts, fix)))
                // 1.16.0: Parakeet mixes up or leaves out short sentences next to another language ("Dies ist a test."). Written
                // one by one they are right, and show whether the language changed; if not, the whole group reads better.
                val blocks = if (languageCodes.size > 1) group.blocks() else emptyList()
                if (blocks.size > 1) {
                    val each = blocks.map { decode(group.audio(it.first, it.last + 1)) }
                    if (TextLanguage.differ(each, languageCodes)) {
                        for ((b, t) in blocks.zip(each)) accept(t, languageFromText(t), (b.first..b.last).sumOf { group.phrases[it].samples.size }, group.phrases[b.first].gapBeforeMs)
                        return show()
                    }
                }
                val text = decode(group.audio())
                if (group.phrases.size > 1) {
                    val phrases = group.textOfPhrases(primaryModel.lastWords())
                    if (TextLanguage.mixed(phrases, languageCodes)) {
                        for (run in group.languageRuns(phrases, languageCodes)) {
                            val audio = group.audio(run.first, run.last + 1)
                            val t = decode(audio)
                            accept(t, languageFromText(t), audio.size, group.phrases[run.first].gapBeforeMs)
                        }
                        return show()
                    }
                }
                accept(text, languageFromText(text), group.samples, group.gapBeforeMs)
                show()
            }

            val written = java.util.IdentityHashMap<TimedChunk, LanguageCheck.Decision>()   // short phrases as the language check wrote them

            // Fork 1.15.0, Whisper: the language of a phrase before it is written with the others of its language. It mostly
            // happens while the user is still talking. Long phrases: "bail" languages make the engine stop as soon as it knows
            // the language, which costs one encoder pass. 1.16.0: short ones are written straight away, see LanguageCheck.
            suspend fun languageOf(chunk: TimedChunk): LanguageCheck.Decision {
                if (singleLang != null) return LanguageCheck.Decision(singleLang, null, true)
                callback.updateStatus(InferenceState.DecodingLanguage)
                if (chunk.samples.size >= LanguageCheck.SHORT_SAMPLES) return LanguageCheck.Decision(try {
                    primaryModel.infer(oneShot(chunk.samples), "", chunkLanguages, chunkLanguages, { }, tier = 3)
                    primaryModel.detectedLanguage()
                } catch (e: BailLanguageException) { e.language }, null, true)
                suspend fun attempt(languages: Array<String>): LanguageCheck.Attempt {
                    val text = primaryModel.infer(oneShot(chunk.samples), "", languages, arrayOf(), { }, tier = 3)
                    return LanguageCheck.Attempt(languages.singleOrNull() ?: primaryModel.detectedLanguage(), text, primaryModel.lastConfidence())
                }
                val first = attempt(chunkLanguages)
                val decision = if (!LanguageCheck.needsCheck(chunk.samples.size, first.language, chunkLanguages.toList())) LanguageCheck.Decision(first.language, first.text, true)
                    else LanguageCheck.decide(first, attempt(chunkLanguages.filter { it != LanguageCheck.FAVOURED }.toTypedArray()))
                written[chunk] = decision
                return decision
            }

            // Fork 1.15.0, Whisper: phrases of one language in one go.
            suspend fun runSameLanguage(group: PhraseGroup, lang: String?, part: Int, total: Int) {
                callback.updateStatus(InferenceState.Encoding)
                callback.progress(part, total)
                val shown = { partial: String -> callback.partialResult(clean(ChunkJoiner.join(texts + ChunkText(partial, lang, group.gapBeforeMs), fix))) }
                val own = lang?.let { getLanguageFromWhisperString(it) }
                    ?.let { runConfiguration.languageSpecificModels[it] }?.takeIf { it != runConfiguration.primaryModel && decodingConfiguration.perLanguageModelsInMixed }
                // 1.16.0: only what was said in the same language; other languages pull the text towards themselves
                val before = contextTexts.filter { it.lang == null || it.lang == lang }
                val context = if (decodingConfiguration.useChunkContext && before.isNotEmpty()) ChunkJoiner.context(before, fix) else ""
                val prompt = if (context.isNotEmpty()) glossary.compiledWords + "\u0001" + context else glossary.compiledWords
                if (own != null) callback.updateStatus(InferenceState.SwitchingModel)
                val model = if (own != null) modelManager.obtainModel(own) else primaryModel
                suspend fun decode(audio: FloatArray, with: String = prompt) = model.infer(oneShot(audio), with, if (lang != null) arrayOf(lang) else chunkLanguages, arrayOf(), shown, tier = 3)
                // a short phrase on its own, nothing to tell the model beforehand: it is written already
                val ready = group.phrases.singleOrNull()?.let { written[it] }?.takeIf { it.language == lang && own == null && prompt.isEmpty() }?.text
                var text = ready ?: decode(group.audio())
                // Something said before, word for word: really repeated, or copied from the context? Without context it shows.
                if (context.isNotEmpty() && NonSpeech.isPassageOf(text, context)) text = decode(group.audio(), glossary.compiledWords)
                if (group.looksCutShort(text)) {
                    // sentences are missing: phrase by phrase; whichever attempt has clearly more text wins
                    val parts = group.phrases.map { ChunkText(decode(it.samples).trim(), lang, it.gapBeforeMs) }
                    if (parts.sumOf { it.text.length } > text.length * 1.3) {
                        for ((i, p) in parts.withIndex()) accept(p.text, lang, group.phrases[i].samples.size, p.gapBeforeMs)
                        return callback.partialResult(clean(ChunkJoiner.join(texts, fix)))
                    }
                }
                lang?.let { getLanguageFromWhisperString(it) }?.let { callback.languageDetected(it) }
                accept(text, lang, group.samples, group.gapBeforeMs)
                callback.partialResult(clean(ChunkJoiner.join(texts, fix)))
            }

            // 1.16.0: a recording that is one short phrase needs the same care with its language as a phrase of a longer one.
            // A model of its own for that language is used, as in the classic path.
            suspend fun runOnly(chunk: TimedChunk): String {
                if (singleLang != null || !caps.reportsLanguage || chunk.samples.size >= LanguageCheck.SHORT_SAMPLES) return classicFinish(classic(oneShot(chunk.samples)))
                val found = languageOf(chunk)
                val lang = found.language ?: return classicFinish(classic(oneShot(chunk.samples)))
                val own = getLanguageFromWhisperString(lang)?.also { callback.languageDetected(it) }
                    ?.let { runConfiguration.languageSpecificModels[it] }?.takeIf { it != runConfiguration.primaryModel }
                if (own == null && found.text != null && glossary.compiledWords.isEmpty()) return classicFinish(found.text, lang)
                if (own != null) callback.updateStatus(InferenceState.SwitchingModel) else callback.updateStatus(InferenceState.Encoding)
                val model = if (own != null) modelManager.obtainModel(own) else primaryModel
                return classicFinish(model.infer(oneShot(chunk.samples), glossary.compiledWords, arrayOf(lang), arrayOf(), { callback.partialResult(clean(it, lang)) }, tier = 3), lang)
            }

            suspend fun runChunk(chunk: TimedChunk, part: Int, total: Int) {
                val shown = { partial: String ->
                    callback.partialResult(clean(ChunkJoiner.join(texts + ChunkText(partial, null, chunk.gapBeforeMs), fix)))
                }
                // Earlier text (already repaired by the joiner, punctuation kept) gives Whisper context for names,
                // topic and spelling. Wrongly placed stops are fixed after the fact by ChunkJoiner.join.
                val context = if (decodingConfiguration.useChunkContext && contextTexts.isNotEmpty()) ChunkJoiner.context(contextTexts, fix) else ""
                val chunkPrompt = if (context.isNotEmpty()) glossary.compiledWords + "\u0001" + context else glossary.compiledWords
                val known = if (caps.reportsLanguage && mixedBail.isEmpty() && chunk.samples.size < LanguageCheck.SHORT_SAMPLES) languageOf(chunk).language else null
                val text = try {
                    callback.updateStatus(InferenceState.Encoding)
                    callback.progress(part, total)
                    primaryModel.infer(
                        sampleFlow = oneShot(chunk.samples),
                        prompt = chunkPrompt,
                        languages = if (known != null) arrayOf(known) else chunkLanguages,
                        bailLanguages = mixedBail,
                        partialResultCallback = shown,
                        tier = 3,
                    )
                } catch (e: BailLanguageException) {
                    callback.updateStatus(InferenceState.SwitchingModel)
                    val language = getLanguageFromWhisperString(e.language)
                    val loader = runConfiguration.languageSpecificModels[language]
                    if (loader == null) throw e
                    modelManager.obtainModel(loader).infer(
                        sampleFlow = oneShot(e.samples),
                        prompt = chunkPrompt,
                        languages = arrayOf(e.language),
                        bailLanguages = arrayOf(),
                        partialResultCallback = shown,
                        tier = 3,
                    )
                }
                val detected = if (!caps.reportsLanguage) languageFromText(text) else (known ?: primaryModel.detectedLanguage())
                    ?.also { code -> getLanguageFromWhisperString(code)?.let { callback.languageDetected(it) } }
                accept(text, detected, chunk.samples.size, chunk.gapBeforeMs)
            }

            // Producer cuts chunks as audio arrives; consumer transcribes them in order. After the user
            // stops, the producer finishes almost instantly, so the total is known for the progress text.
            val chunks = kotlinx.coroutines.channels.Channel<TimedChunk>(kotlinx.coroutines.channels.Channel.UNLIMITED)
            var produced = 0
            val producer = launch {
                try {
                    // 1.17.0: several languages: cut at every short pause, a change of language may be behind it
                    val byLanguage = singleLang == null && decodingConfiguration.groupPhrases
                    sampleFlow.segmentByPausesTimed(decodingConfiguration.pauseGapMs, speechFilter,
                        backgroundGapMs = decodingConfiguration.pauseGapBackgroundMs,
                        levelGateAfterMs = if (byLanguage) LANGUAGE_GATE_AFTER_MS else LEVEL_GATE_AFTER_MS,
                        shortPhraseGapMs = if (byLanguage) LANGUAGE_GAP_MS else maxOf(decodingConfiguration.pauseGapMs, SHORT_PHRASE_GAP_MS),
                    ).collect { produced++; chunks.send(it) }
                } finally { chunks.close() }
            }
            if (decodingConfiguration.groupPhrases && !caps.reportsLanguage) {
                var group: PhraseGroup? = null
                var groups = 0
                for (chunk in chunks) {
                    count++
                    val g = group
                    if (g == null) group = PhraseGroup(chunk)
                    else if (!g.endsBefore(chunk)) g.add(chunk)
                    else { groups++; group = PhraseGroup(chunk); runGroup(g, groups, groups + 1) }
                }
                group?.let { runGroup(it, groups + 1, groups + 1) }
            } else if (decodingConfiguration.groupPhrases) {
                val grouper = LanguageGrouper()
                var groups = 0
                for (chunk in chunks) {
                    count++
                    if (count == 1) { pending = chunk; continue }   // a recording without a pause takes the classic path below
                    pending?.let { val l = languageOf(it); grouper.add(it, l.language, l.sure); pending = null }
                    val l = languageOf(chunk)
                    for (g in grouper.add(chunk, l.language, l.sure)) { groups++; runSameLanguage(g.first, g.second, groups, groups + 1) }
                }
                val rest = grouper.finish()
                for ((i, g) in rest.withIndex()) runSameLanguage(g.first, g.second, groups + i + 1, groups + rest.size)
            } else for (chunk in chunks) {
                count++
                when (count) {
                    1 -> pending = chunk
                    2 -> { runChunk(pending!!, 1, produced); pending = null; runChunk(chunk, 2, produced) }
                    else -> runChunk(chunk, count, produced)
                }
            }
            producer.join()

            when {
                count == 0 -> classicFinish(classic(emptyFlow()))
                count == 1 && pending != null -> runOnly(pending!!)
                else -> {
                    val langs = texts.mapNotNull { it.lang }.distinct()
                    finish(ChunkJoiner.join(texts, fix), langs.singleOrNull())
                }
            }
        }

        return@coroutineScope result
    }

    fun cancelAll() {
        modelManager.cancelAll()
    }
}

/**
 * Whisper sometimes outputs a short utterance twice ("This is a test. This is a test.") when audio starts
 * abruptly. If a text is exactly one passage repeated twice (>= 3 words each), keep one copy.
 */
internal fun collapseRepeat(text: String): String {
    val words = text.split(Regex("\\s+")).filter { it.isNotEmpty() }
    if (words.size < 6 || words.size % 2 != 0) return text
    val half = words.size / 2
    fun norm(w: String) = w.lowercase().trim { !it.isLetterOrDigit() }
    for (i in 0 until half) if (norm(words[i]) != norm(words[i + half])) return text
    return words.take(half).joinToString(" ")
}
