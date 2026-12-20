import org.futo.voiceinput.backup.BackupArchive
import org.futo.voiceinput.backup.BackupFormat
import org.futo.voiceinput.backup.BackupItem
import org.futo.voiceinput.backup.DictionaryImport
import org.futo.voiceinput.backup.TarReader
import org.futo.voiceinput.backup.TarWriter
import org.futo.voiceinput.shared.whisper.DictKind
import org.futo.voiceinput.shared.whisper.DictionaryEntry
import org.futo.voiceinput.shared.whisper.DictionaryJson
import org.tukaani.xz.LZMA2Options
import org.tukaani.xz.XZInputStream
import org.tukaani.xz.XZOutputStream
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import kotlin.random.Random

// 1.13.0: backup archive (tar.xz), settings/index files, dictionary import.
// Optional args: <dir> -> writes interop.tar.xz there and checks <dir>/gnu.tar.xz (made by GNU tar) if present.
private var fails = 0; private var total = 0
private fun ok(name: String, c: Boolean, info: String = "") { total++; if (!c) { fails++; println("FAIL $name $info") } }

private fun tarXz(files: List<Pair<String, ByteArray>>, preset: Int = 6): ByteArray {
    val bo = ByteArrayOutputStream()
    XZOutputStream(bo, LZMA2Options(preset)).use { xz ->
        val t = TarWriter(xz)
        files.forEach { (n, d) ->
            // big files in pieces, like the app
            t.putFile(n, d.size.toLong(), 1766150000L)
            var off = 0
            while (off < d.size) { val n2 = minOf(70000, d.size - off); t.write(d, off, n2); off += n2 }
            t.closeEntry()
        }
        t.finish()
    }
    return bo.toByteArray()
}

private fun untarXz(data: ByteArray): List<Pair<String, ByteArray>> {
    val r = TarReader(XZInputStream(ByteArrayInputStream(data)))
    val out = ArrayList<Pair<String, ByteArray>>()
    while (true) { val e = r.next() ?: break; out.add(e.name to r.stream().readBytes()) }
    r.drain()   // to the end of the xz stream: its checksums are only checked there
    return out
}

fun main(args: Array<String>) {
    // ---------- tar round trip
    val rnd = Random(3)
    val files = listOf(
        "index.json" to "{\"a\":1}".toByteArray(),
        "settings/empty.json" to ByteArray(0),
        "models/exactly-one-block.bin" to ByteArray(512) { it.toByte() },
        "models/" + "long-name-".repeat(14) + ".bin" to ByteArray(1000) { 7 },                           // > 100 chars: ustar prefix
        "models/" + "x".repeat(180) + ".gguf" to ByteArray(3) { 1 },                                     // no split possible: pax path
        "models/Größe ünïcödé – model.bin" to ByteArray(777) { 9 },                                       // non-ASCII: pax path
        "models/random.bin" to ByteArray(1_234_567).also { rnd.nextBytes(it) },
    )
    val back = untarXz(tarXz(files))
    ok("tar: same number of entries", back.size == files.size, "${back.map { it.first }}")
    files.zip(back).forEach { (a, b) ->
        ok("tar name ${a.first.take(40)}", a.first == b.first, b.first)
        ok("tar data ${a.first.take(40)}", a.second.contentEquals(b.second), "${a.second.size} vs ${b.second.size}")
    }
    // skipping unread data
    val r = TarReader(XZInputStream(ByteArrayInputStream(tarXz(files))))
    val names = generateSequence { r.next()?.name }.toList()
    ok("tar: skip without reading", names == files.map { it.first }, "$names")
    // reading part of an entry, then the next
    val r2 = TarReader(XZInputStream(ByteArrayInputStream(tarXz(files))))
    r2.next(); r2.next(); r2.next(); val part = ByteArray(100); r2.stream().read(part)
    ok("tar: partial read then next", r2.next()?.name == files[3].first)
    ok("tar: '..' refused", runCatching { TarWriter(ByteArrayOutputStream()).putFile("../x", 1, 0) }.isFailure)
    ok("tar: short entry refused", runCatching { val t = TarWriter(ByteArrayOutputStream()); t.putFile("a", 10, 0); t.write(ByteArray(5)); t.closeEntry() }.isFailure)
    ok("tar: long entry refused", runCatching { val t = TarWriter(ByteArrayOutputStream()); t.putFile("a", 2, 0); t.write(ByteArray(5)) }.isFailure)
    ok("pax record length", TarWriter.paxRecord("path", "a").let { it.length == it.substringBefore(' ').toInt() }, TarWriter.paxRecord("path", "a"))
    ok("pax record length 99/100 edge", (90..110).all { n -> TarWriter.paxRecord("path", "y".repeat(n)).let { it.toByteArray().size == it.substringBefore(' ').toInt() } })
    ok("damaged xz detected", runCatching { val d = tarXz(files); d[d.size / 2] = (d[d.size / 2] + 1).toByte(); untarXz(d) }.isFailure)
    // presets: all readable
    for (p in listOf(0, 1, 6)) ok("preset $p round trip", untarXz(tarXz(files.take(3), p)).size == 3)

    // interop with GNU tar (the shell script extracts our archive and makes one for us)
    if (args.isNotEmpty()) {
        val dir = File(args[0])
        File(dir, "interop.tar.xz").writeBytes(tarXz(files))
        val gnu = File(dir, "gnu.tar.xz")
        if (gnu.exists()) {
            val g = untarXz(gnu.readBytes()).toMap()
            ok("reads GNU tar: long name", g.keys.any { it.endsWith(".bin") && it.length > 150 }, "${g.keys}")
            ok("reads GNU tar: unicode", g.keys.any { it.contains("ünï") }, "${g.keys}")
            ok("reads GNU tar: data", g.values.any { it.size == 100_000 })
        }
    }

    // ---------- settings files
    val values = mapOf<String, Any>(
        "enable_sounds" to true, "lynx_pause_gap_ms" to 350, "big" to 5_000_000_000L, "f" to 0.25f, "d" to 1.5,
        "activeThemeOption" to "AMOLEDDarkPurple", "enabled_languages" to setOf("en", "de"), "empty" to "",
    )
    val back2 = BackupFormat.parseSettings(BackupFormat.settingsJson(BackupItem.GENERAL, values))
    ok("settings round trip", back2 == values, "$back2")
    ok("settings types kept", back2["big"] is Long && back2["f"] is Float && back2["d"] is Double && back2["lynx_pause_gap_ms"] is Int)
    ok("settings: unknown type skipped", BackupFormat.parseSettings("""{"values":{"a":{"type":"weird","value":1},"b":{"type":"int","value":2}}}""") == mapOf("b" to 2))
    ok("settings: broken value skipped", BackupFormat.parseSettings("""{"values":{"a":{"type":"int","value":"x"}}}""").isEmpty())

    // ---------- categories
    ok("item: model options", BackupFormat.itemOf("model_options_v2.5") == BackupItem.MODELS)
    ok("item: model uri", BackupFormat.itemOf("model_uri_abc") == BackupItem.MODELS)
    ok("item: theme", BackupFormat.itemOf("activeThemeOption") == BackupItem.THEMES)
    ok("item: languages", BackupFormat.itemOf("enabled_languages") == BackupItem.LANGUAGES && BackupFormat.itemOf("lynx_primary_languages") == BackupItem.LANGUAGES)
    ok("item: dictionary", BackupFormat.itemOf("lynx_dictionary_v2") == BackupItem.DICTIONARY && BackupFormat.itemOf("personal_dict") == BackupItem.DICTIONARY)
    ok("item: general", BackupFormat.itemOf("lynx_cpu_threads") == BackupItem.GENERAL && BackupFormat.itemOf("enable_sounds") == BackupItem.GENERAL)

    // ---------- index
    val idx = BackupFormat.Index("2026-12-19T14:03:22+01:00", "1.14.0-lynx", 50, 6,
        setOf(BackupItem.MODELS, BackupItem.MODEL_FILES, BackupItem.DICTIONARY),
        listOf(BackupFormat.ModelFile("id1", "small_en_acft_q8_0.bin", "models/small_en_acft_q8_0.bin", 264_000_000L)),
        mapOf(BackupItem.DICTIONARY to 12))
    val idx2 = BackupFormat.parseIndex(BackupFormat.indexJson(idx))
    ok("index round trip", idx2 == idx, "$idx2")
    ok("index: foreign json refused", BackupFormat.parseIndex("""{"format":"other"}""") == null && BackupFormat.parseIndex("not json") == null)
    ok("items from paths", BackupFormat.itemsFromPaths(listOf("settings/general.json", "dictionary/personal_dictionary.txt", "models/a.bin", "models/SHA256SUMS"))
        == setOf(BackupItem.GENERAL, BackupItem.DICTIONARY, BackupItem.MODEL_FILES))
    ok("items from paths: checksums only", BackupFormat.itemsFromPaths(listOf("models/SHA256SUMS")).isEmpty())
    ok("model map round trip", BackupFormat.parseModelMap(BackupFormat.modelMapJson(idx.modelFiles)) == idx.modelFiles)
    val sums = mapOf("models/a b.bin" to "a".repeat(64), "models/c.gguf" to "0123456789abcdef".repeat(4))
    ok("checksums round trip (sha256sum format)", BackupFormat.parseChecksums(BackupFormat.checksumsText(sums)) == sums, BackupFormat.checksumsText(sums))
    ok("archive name: kept", BackupFormat.archiveName("small_en_acft_q8_0.bin", emptySet()) == "models/small_en_acft_q8_0.bin")
    ok("archive name: unique", BackupFormat.archiveName("a.bin", setOf("models/a.bin")) == "models/a-2.bin")
    ok("archive name: unsafe chars", BackupFormat.archiveName("../x:y?.bin", emptySet()) == "models/x_y_.bin", BackupFormat.archiveName("../x:y?.bin", emptySet()))
    ok("archive name: empty", BackupFormat.archiveName("", emptySet()) == "models/model.bin")
    ok("file name", BackupFormat.fileName(2026, 12, 19, 9, 3, 7) == "Lynx-Voice-Input_2026-12-19_09-03-07.tar.xz")
    ok("max preset: 512 MiB heap -> 7", BackupFormat.maxPreset(512L shl 20) == 7, "${BackupFormat.maxPreset(512L shl 20)}")
    ok("max preset: 256 MiB heap -> 6", BackupFormat.maxPreset(256L shl 20) == 6)
    ok("max preset: 2 GiB heap -> 9", BackupFormat.maxPreset(2048L shl 20) == 9)
    ok("max preset: tiny heap -> 0", BackupFormat.maxPreset(1L shl 20) == 0)
    ok("encoder table = xz-java", (0..9).all { BackupFormat.ENCODER_KIB[it] == LZMA2Options(it).encoderMemoryUsage })

    // ---------- whole archive (BackupArchive: what the app writes and reads)
    val modelA = ByteArray(300_001).also { Random(5).nextBytes(it) }
    val modelB = ByteArray(70_000) { (it % 251).toByte() }
    val mfiles = listOf(
        BackupFormat.ModelFile("en_small", "small_en_acft_q8_0.bin", "models/small_en_acft_q8_0.bin", modelA.size.toLong()),
        BackupFormat.ModelFile("multi_small", "small_en_acft_q8_0.bin", "models/small_en_acft_q8_0.bin", modelA.size.toLong()),
        BackupFormat.ModelFile("de", "asr4all.gguf", "models/asr4all.gguf", modelB.size.toLong()),
    )
    val dictEntries = listOf(DictionaryEntry(DictKind.WORD, mapOf(DictionaryEntry.ALL to "LeanType"), heardAs = listOf("Lean type")))
    val small = linkedMapOf(
        BackupItem.MODELS.file!! to BackupFormat.settingsJson(BackupItem.MODELS, mapOf("model_options_v2.5" to setOf("a", "b"), "model_uri_x" to "content://x")).toByteArray(),
        BackupItem.THEMES.file!! to BackupFormat.settingsJson(BackupItem.THEMES, mapOf("activeThemeOption" to "AMOLEDDarkPurple")).toByteArray(),
        BackupItem.GENERAL.file!! to BackupFormat.settingsJson(BackupItem.GENERAL, mapOf("lynx_cpu_threads" to 6, "enable_sounds" to false)).toByteArray(),
        BackupItem.DICTIONARY.file!! to DictionaryJson.toJson(dictEntries).toByteArray(),
        BackupFormat.LEGACY_DICTIONARY to "old\nwords".toByteArray(),
    )
    val archIndex = BackupFormat.Index("2026-12-19T14:03:22.000+01:00", "1.14.0-lynx", 50, 1,
        setOf(BackupItem.MODELS, BackupItem.THEMES, BackupItem.GENERAL, BackupItem.DICTIONARY, BackupItem.MODEL_FILES), mfiles, mapOf(BackupItem.DICTIONARY to 1))
    val progressSeen = ArrayList<Long>()
    val archive = ByteArrayOutputStream().also { bo ->
        val n = BackupArchive.write(bo, 1, BackupFormat.indexJson(archIndex), small, BackupFormat.modelMapJson(mfiles),
            listOf(BackupArchive.ModelInput("models/small_en_acft_q8_0.bin", modelA.size.toLong()) { ByteArrayInputStream(modelA) },
                BackupArchive.ModelInput("models/asr4all.gguf", modelB.size.toLong()) { ByteArrayInputStream(modelB) }),
            1766150000L, onModelBytes = { _, d -> progressSeen.add(d) })
        ok("archive: bytes counted", n > 0)
    }.toByteArray()
    ok("archive: progress reaches the total", progressSeen.last() == (modelA.size + modelB.size).toLong(), "${progressSeen.lastOrNull()}")
    ok("archive: index read fast", BackupArchive.readIndex(ByteArrayInputStream(archive)) == archIndex)
    val outs = HashMap<String, ByteArrayOutputStream>()
    val content = BackupArchive.read(ByteArrayInputStream(archive), modelTarget = { p, _ -> ByteArrayOutputStream().also { outs[p] = it } })
    ok("archive: settings", content.settings[BackupItem.THEMES] == mapOf("activeThemeOption" to "AMOLEDDarkPurple") &&
        content.settings[BackupItem.GENERAL] == mapOf("lynx_cpu_threads" to 6, "enable_sounds" to false) &&
        content.settings[BackupItem.MODELS]?.get("model_options_v2.5") == setOf("a", "b"), "${content.settings}")
    ok("archive: dictionary", DictionaryJson.parse(content.dictionaryJson ?: "") == dictEntries && content.legacyDictionary == "old\nwords")
    ok("archive: model files written", outs["models/small_en_acft_q8_0.bin"]?.toByteArray()?.contentEquals(modelA) == true &&
        outs["models/asr4all.gguf"]?.toByteArray()?.contentEquals(modelB) == true)
    ok("archive: checksums match", content.checksums.size == 2 && content.damagedModels().isEmpty() && content.modelHashes == content.checksums, "${content.checksums} ${content.modelHashes}")
    ok("archive: model map", content.modelMap == mfiles && content.modelFiles == mfiles)
    ok("archive: items", content.items == archIndex.items)
    ok("archive: order index first, checksums last", content.paths.first() == "index.json" && content.paths.last() == "models/SHA256SUMS", "${content.paths}")
    val skipped = BackupArchive.read(ByteArrayInputStream(archive))
    ok("archive: models skipped when not wanted", skipped.modelHashes.isEmpty() && skipped.settings.size == 3)
    // settings-only archive (no models section)
    val small2 = ByteArrayOutputStream().also { BackupArchive.write(it, 6, BackupFormat.indexJson(archIndex.copy(items = setOf(BackupItem.THEMES), modelFiles = emptyList())), mapOf(BackupItem.THEMES.file!! to small[BackupItem.THEMES.file!!]!!), null, emptyList(), 0) }.toByteArray()
    ok("archive: settings only", BackupArchive.read(ByteArrayInputStream(small2)).let { it.paths == listOf("index.json", "settings/themes.json") && it.items == setOf(BackupItem.THEMES) })
    // wrong checksum file -> damaged model reported
    val bad = ByteArrayOutputStream().also { bo ->
        XZOutputStream(bo, LZMA2Options(0)).use { xz ->
            val t = TarWriter(xz)
            t.putBytes("models/a.bin", byteArrayOf(1, 2, 3), 0)
            t.putBytes("models/SHA256SUMS", ("0".repeat(64) + "  a.bin\n").toByteArray(), 0)
            t.finish()
        }
    }.toByteArray()
    val badRead = BackupArchive.read(ByteArrayInputStream(bad), modelTarget = { _, _ -> ByteArrayOutputStream() })
    ok("archive: damaged model detected", badRead.damagedModels() == listOf("models/a.bin"))
    ok("archive: no index -> items from names", badRead.index == null && badRead.items == setOf(BackupItem.MODEL_FILES))
    ok("archive: no index -> readIndex null", BackupArchive.readIndex(ByteArrayInputStream(bad)) == null)
    ok("archive: not xz", runCatching { BackupArchive.read(ByteArrayInputStream("hello".toByteArray())) }.isFailure)
    ok("archive: cut off", runCatching { BackupArchive.read(ByteArrayInputStream(archive.copyOf(archive.size - 40))) }.isFailure)
    var cancelled = false
    ok("archive: cancel stops writing", runCatching {
        BackupArchive.write(ByteArrayOutputStream(), 0, "{}", emptyMap(), null,
            listOf(BackupArchive.ModelInput("models/a.bin", modelA.size.toLong()) { ByteArrayInputStream(modelA) }), 0,
            checkCancel = { if (cancelled) throw InterruptedException("cancel") else cancelled = true })
    }.exceptionOrNull() is InterruptedException)

    // ---------- dictionary import
    val txt = DictionaryImport.parse("words.txt", "# my words\nLeanType\n\n  Siobhán   Ní Bhriain \nLeanType\n${"x".repeat(150)}\n".toByteArray())
    ok("txt: words", txt.words.map { it.text } == listOf("LeanType", "Siobhán Ní Bhriain"), "${txt.words}")
    ok("txt: too long skipped", txt.skipped == 2, "${txt.skipped}")   // duplicate + too long
    val lst = DictionaryImport.parse("a.lst", "eins\r\nzwei\r\n".toByteArray())
    ok("lst + CRLF", lst.words.map { it.text } == listOf("eins", "zwei"), "${lst.words}")
    val utf16 = DictionaryImport.parse("w.txt", byteArrayOf(0xFF.toByte(), 0xFE.toByte()) + "Wörter\n".toByteArray(Charsets.UTF_16LE))
    ok("txt: UTF-16 with BOM", utf16.words.map { it.text } == listOf("Wörter"), "${utf16.words}")

    val csv = DictionaryImport.parse("d.csv", "word,language,heard_as,kind\nVenlafaxin,de,Wenlafaxin|Venla faxin,word\n\"Smith, John\",en-US,,\nSubtitles by,,,block\n".toByteArray())
    ok("csv: 3 rows", csv.words.size == 3, "${csv.words}")
    ok("csv: language", csv.words[0].lang == "de" && csv.words[1].lang == "en")
    ok("csv: heard as", csv.words[0].heardAs == listOf("Wenlafaxin", "Venla faxin"))
    ok("csv: quoted comma", csv.words[1].text == "Smith, John")
    ok("csv: kind", csv.words[2].kind == DictKind.BLOCK && csv.words[0].kind == DictKind.WORD)
    val csv2 = DictionaryImport.parse("d.csv", "Wort;Sprache\nKaffee;de\nTee;123\n".toByteArray())
    ok("csv: German header, semicolons", csv2.words.map { it.text to it.lang } == listOf("Kaffee" to "de", "Tee" to null), "${csv2.words}")
    val csv3 = DictionaryImport.parse("d.csv", "alpha\nbeta,en\n".toByteArray())
    ok("csv: no header", csv3.words.map { it.text to it.lang } == listOf("alpha" to null, "beta" to "en"), "${csv3.words}")

    val json1 = DictionaryImport.parse("w.json", """["a", "b", 3, {"word":"Zürich","lang":"de","heardAs":["Zurich"]}, {"word":"spam","kind":"block"}]""".toByteArray())
    ok("json: list", json1.words.map { it.text } == listOf("a", "b", "Zürich", "spam") && json1.skipped == 1, "${json1.words} ${json1.skipped}")
    ok("json: object fields", json1.words[2].lang == "de" && json1.words[2].heardAs == listOf("Zurich") && json1.words[3].kind == DictKind.BLOCK)
    val json2 = DictionaryImport.parse("w.json", """{"words":[{"term":"Brexit","blocked":true}]}""".toByteArray())
    ok("json: words + blocked flag", json2.words.single().let { it.text == "Brexit" && it.kind == DictKind.BLOCK })
    val own = listOf(DictionaryEntry(DictKind.WORD, mapOf("de" to "Venlafaxin", "en" to "venlafaxine"), heardAs = listOf("x")))
    val json3 = DictionaryImport.parse("dictionary.json", DictionaryJson.toJson(own).toByteArray())
    ok("json: own format kept as entries", json3.entries == own && json3.words.isEmpty(), "$json3")
    ok("json: broken", DictionaryImport.parse("w.json", "{oops".toByteArray()).words.isEmpty())
    val jsonl = DictionaryImport.parse("w.jsonl", "\"one\"\n{\"word\":\"two\",\"language\":\"fr-CA\"}\nnot json\n".toByteArray())
    ok("jsonl", jsonl.words.map { it.text to it.lang } == listOf("one" to null, "two" to "fr") && jsonl.skipped == 1, "${jsonl.words}")
    val sniffed = DictionaryImport.parse("noext", "[\"q\"]".toByteArray())
    ok("no extension: JSON sniffed", sniffed.words.map { it.text } == listOf("q"))

    val gboard1 = "# Gboard Dictionary version:1\nbtw\tby the way\ten-US\n\tLeanType\t\n\tKaffee\tde-DE\n"
    val g1 = DictionaryImport.parse("dictionary.txt", gboard1.toByteArray())
    ok("gboard v1", g1.source == DictionaryImport.Source.GBOARD && g1.words.map { it.text to it.lang } == listOf("by the way" to "en", "LeanType" to null, "Kaffee" to "de"), "${g1.words}")
    val gboard2 = "# Gboard Dictionary version:2\n# Gboard Dictionary format:shortcut\tword\tlanguage_tag\tpos_tag\n\tSiobhán\tga\tnoun\n"
    ok("gboard v2 with format line", DictionaryImport.parse("dictionary.txt", gboard2.toByteArray()).words.single().let { it.text == "Siobhán" && it.lang == "ga" })
    val gboard3 = "# Gboard Dictionary version:2\n# Gboard Dictionary format:word\tlanguage_tag\tshortcut\nKubernetes\ten\tk8s\n"
    ok("gboard: other column order", DictionaryImport.parse("dictionary.txt", gboard3.toByteArray()).words.single().let { it.text == "Kubernetes" && it.lang == "en" })
    fun zip(vararg f: Pair<String, String>): ByteArray {
        val bo = ByteArrayOutputStream(); ZipOutputStream(bo).use { z -> f.forEach { (n, t) -> z.putNextEntry(ZipEntry(n)); z.write(t.toByteArray()); z.closeEntry() } }; return bo.toByteArray()
    }
    val gz = DictionaryImport.parse("PersonalDictionary.zip", zip("dictionary.txt" to gboard1))
    ok("gboard zip", gz.source == DictionaryImport.Source.GBOARD && gz.words.size == 3)
    val lt = DictionaryImport.parse("LeanType_backup_2026-12-19.zip", zip("prefs.json" to "{}", "unprotected/blacklists/de.txt" to "scheiße\nmist\n", "unprotected/blacklists/en-US.txt" to "darn\n"))
    ok("leantype backup: blocked words", lt.source == DictionaryImport.Source.LEANTYPE_BACKUP && lt.words.all { it.kind == DictKind.BLOCK } && lt.words.map { it.text to it.lang }.toSet() == setOf("scheiße" to "de", "mist" to "de", "darn" to "en"), "${lt.words}")
    ok("zip without words", DictionaryImport.parse("x.zip", zip("a.json" to "{}")).words.isEmpty())
    val pd = DictionaryImport.fromPersonalDictionary(listOf("LeanType" to "en_US", "Kaffee" to null, null to "de", "  " to "de"))
    ok("android personal dictionary", pd.words.map { it.text to it.lang } == listOf("LeanType" to "en", "Kaffee" to null) && pd.skipped == 2, "${pd.words}")
    ok("normLang", DictionaryImport.normLang("de_DE") == "de" && DictionaryImport.normLang("") == null && DictionaryImport.normLang("zz") == null && DictionaryImport.normLang("123") == null)

    // merge
    val existing = listOf(
        DictionaryEntry(DictKind.WORD, mapOf(DictionaryEntry.ALL to "LeanType")),
        DictionaryEntry(DictKind.WORD, mapOf("de" to "Venlafaxin")),
    )
    val m = DictionaryImport.merge(existing, listOf(
        DictionaryImport.Word("leantype"), DictionaryImport.Word("Venlafaxin", "de", heardAs = listOf("Wenlafaxin")),
        DictionaryImport.Word("Kaffee", "de"), DictionaryImport.Word("spam", kind = DictKind.BLOCK),
    ), useLanguages = true)
    ok("merge counts", m.added == 2 && m.updated == 1 && m.unchanged == 1, "$m")
    ok("merge: heard as added", m.entries[1].heardAs == listOf("Wenlafaxin"))
    ok("merge: language kept", m.entries.any { it.variants == mapOf("de" to "Kaffee") })
    val m2 = DictionaryImport.merge(existing, listOf(DictionaryImport.Word("Kaffee", "de")), useLanguages = false)
    ok("merge: all languages", m2.entries.last().variants == mapOf(DictionaryEntry.ALL to "Kaffee"))
    val m3 = DictionaryImport.merge(existing, listOf(DictionaryImport.Word("Kaffee")), useLanguages = false, kindOverride = DictKind.BLOCK)
    ok("merge: kind override", m3.entries.last().kind == DictKind.BLOCK)
    val m4 = DictionaryImport.mergeEntries(existing, own + existing.take(1))
    ok("merge own entries", m4.added == 1 && m4.unchanged == 1, "$m4")

    println(if (fails == 0) "backup ok ($total checks)" else "backup FAILS=$fails of $total")
    if (fails > 0) kotlin.system.exitProcess(1)
}
