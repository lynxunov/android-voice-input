import org.futo.voiceinput.shared.whisper.*
private var n = 0; private var bad = 0
private fun t(inp: String, want: String, langs: List<String> = listOf("de", "en")) { n++; val g = SpokenNumbers.apply(inp, langs); if (g != want) { bad++; println("FAIL [$inp]\n  got  [$g]\n  want [$want]") } }
private fun keep(s: String, langs: List<String> = listOf("de", "en")) = t(s, s, langs)
fun main() {
    // every German number 0..9999 written as one word must parse back (generated spelling)
    val u = listOf("", "ein", "zwei", "drei", "vier", "fünf", "sechs", "sieben", "acht", "neun", "zehn", "elf", "zwölf", "dreizehn", "vierzehn", "fünfzehn", "sechzehn", "siebzehn", "achtzehn", "neunzehn")
    val z = listOf("", "", "zwanzig", "dreißig", "vierzig", "fünfzig", "sechzig", "siebzig", "achtzig", "neunzig")
    fun sub(v: Int, last: Boolean): String = when { v == 1 && last -> "eins"; v < 20 -> u[v]; v % 10 == 0 -> z[v / 10]; else -> u[v % 10] + "und" + z[v / 10] }
    fun h(v: Int, last: Boolean): String = (if (v >= 100) u[v / 100] + "hundert" else "") + sub(v % 100, last)
    fun spell(v: Int) = (if (v >= 1000) h(v / 1000, false) + "tausend" else "") + h(v % 1000, true)
    var ok = 0
    for (v in 1..99999) if (SpokenNumbers.german(spell(v)) == v) ok++ else if (v < 200) println("FAIL parse ${spell(v)}")
    n++; if (ok != 99999) { bad++; println("FAIL german numbers: $ok of 99999") }

    // --- times, prices, decimals, dates
    t("Um neunzehn Uhr fünfzehn sollen zweiundzwanzig Euro fünfzig bezahlt werden.", "Um 19:15 Uhr sollen 22,50 € bezahlt werden.")
    t("Um 19 Uhr 15 sollen 22 Euro 50 bezahlt werden.", "Um 19:15 Uhr sollen 22,50 € bezahlt werden.")
    t("Wir treffen uns um acht Uhr.", "Wir treffen uns um 8 Uhr.")
    t("Um ein Uhr nachts.", "Um 1 Uhr nachts.")
    t("um zwölf Uhr fünf", "um 12:05 Uhr")
    t("Um neunzehn Uhr fünfzehn Gäste empfangen.", "Um 19 Uhr 15 Gäste empfangen.")
    t("Das kostet drei Komma fünf Prozent.", "Das kostet 3,5 Prozent.")
    t("Pi ist drei Komma eins vier.", "Pi ist 3,14.")
    t("null Komma fünf Liter", "0,5 Liter")
    t("Am dritten Mai und am zweiundzwanzigsten Dezember", "Am 3. Mai und am 22. Dezember")
    t("zwei Komma fünf Millionen Menschen", "2,5 Millionen Menschen")
    t("It costs twenty-two dollars and fifty cents.", "It costs $22.50.")
    t("It costs twenty-two dollars fifty.", "It costs $22.50.")
    t("Let's meet at five thirty.", "Let's meet at 5:30.")
    t("Let's meet at five thirty pm.", "Let's meet at 5:30 pm.")
    t("The train leaves at seven p.m. sharp", "The train leaves at 7 p.m. sharp")
    t("five o'clock", "5 o'clock")
    t("three point five percent", "3.5 percent")
    t("three point one four", "3.14")
    t("On December twenty-second and May third", "On December 22nd and May 3rd")
    t("On December twenty second", "On December 22nd")
    // --- plain numbers
    t("Es kamen zweihundertfünfzig Leute.", "Es kamen 250 Leute.")
    t("Das war neunzehnhundertneunundachtzig.", "Das war 1989.")
    t("Das war neunzehn hundert neunundachtzig.", "Das war 1989.")
    t("im Jahr zweitausendvierundzwanzig", "im Jahr 2024")
    t("im Jahr zwei tausend vierundzwanzig", "im Jahr 2024")
    t("fünfundzwanzigtausend Euro", "25.000 Euro")
    t("dreizehn, vierzehn und fünfzehn", "13, 14 und 15")
    t("In nineteen eighty-nine and twenty twenty-four", "In 1989 and 2024")
    t("in nineteen oh five", "in 1905")
    t("two thousand and twenty-four", "2024")
    t("one hundred and fifty people", "150 people")
    t("twenty five thousand euros", "25,000 euros")
    t("nineteen hundred", "1900")
    t("Seite fünf und Kapitel eins", "Seite 5 und Kapitel 1")
    t("page five of version two", "page 5 of version 2")
    t("fünf Kilometer und zwei Kilogramm", "5 Kilometer und 2 Kilogramm")
    t("hundertzwanzig", "120"); t("hundert zwanzig", "120")
    // --- codes
    t("Die Nummer ist null eins fünf eins zwei zwei drei vier.", "Die Nummer ist 01512234.")
    t("my pin is four seven one one", "my pin is 4711")
    keep("eins zwei drei vier"); keep("one two three four five"); keep("fünf vier drei zwei eins")
    // --- must stay as they are
    keep("Ich habe ein Auto und eine Frage."); keep("ein Euro"); keep("One of them said one more."); keep("Zwei Freunde und drei Bier.")
    keep("Ich gebe acht auf dich."); keep("The five friends met six others."); keep("one day at a time"); keep("Tausend Dank!"); keep("Hunderte von Leuten")
    keep("hundertprozentig sicher"); keep("in den sechziger Jahren"); keep("I may second that."); keep("The march second to none")
    keep("ten minutes"); keep("zehn Minuten"); keep("Es ist zehn nach acht."); keep("I am one."); keep("zwei, drei"); keep("eins Komma zwei Komma drei")
    keep("Um 19:15 Uhr."); keep("22,50 €"); keep("3.14 und 1.000"); keep("Version 2.0"); keep("a hundred")
    keep("Der Elf spielt."); keep("elf"); keep("Null Bock"); keep("Um 19 Uhr."); keep("20 Euro"); keep("a hundred percent")
    keep("zwanzig Leute", listOf("fr")); keep("twenty people", listOf("de")); keep("dreizehn Leute", listOf("en"))
    t("Zeile eins.\nzwanzig Leute", "Zeile eins.\n20 Leute")
    t("zwanzig\nfünf", "20\nfünf")
    t("one hundred percent", "100 percent")
    // --- repeated digits are not a stutter; the whole order of clean-up steps
    n++; val d = Disfluency.clean("Die Nummer ist null eins null eins fünf.", "de", CleanupLevel.SMART); if (d != "Die Nummer ist null eins null eins fünf.") { bad++; println("FAIL stutter: $d") }
    n++; val e = Disfluency.clean("I want to I want to go", "en", CleanupLevel.SMART); if (e != "I want to go") { bad++; println("FAIL stutter en: $e") }
    n++; if (!NonSpeech.isPassageOf("Wir bauen unsere Häuser.", "Ja. Wir bauen unsere Häuser aus Pflanzen.") || NonSpeech.isPassageOf("Wir bauen", "Wir bauen Häuser") ||
        NonSpeech.isPassageOf("Wir bauen neue Häuser", "Wir bauen unsere Häuser") || NonSpeech.isPassageOf("bauen unsere Haus", "Wir bauen unsere Häuser") || NonSpeech.isPassageOf("a b c", "")) { bad++; println("FAIL passage") }
    println("spoken numbers: ${n - bad} of $n checks ok"); if (bad > 0) System.exit(1)
}
