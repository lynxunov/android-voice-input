import org.futo.voiceinput.shared.whisper.*

var fails = 0
var total = 0
fun eq(name: String, got: String, want: String) {
    total++
    if (got != want) { fails++; println("FAIL $name\n   got : [$got]\n   want: [$want]") }
}
fun ok(name: String, cond: Boolean) { total++; if (!cond) { fails++; println("FAIL $name") } }

fun main() {
    // ---------- ChunkJoiner
    fun ct(t: String, l: String = "en", g: Int = 500) = ChunkText(t, l, g)
    eq("dangling about", ChunkJoiner.join(listOf(ct("The plugin should show a molecule when the user asks about."), ct("Amphetamine or pregabalin."))),
        "The plugin should show a molecule when the user asks about Amphetamine or pregabalin.")
    eq("lowercase continuation", ChunkJoiner.join(listOf(ct("Please make the history menu."), ct("easier to clear on mobile."))),
        "Please make the history menu easier to clear on mobile.")
    eq("real sentence break kept", ChunkJoiner.join(listOf(ct("Add a section about Markdown."), ct("The plugin should show molecules."))),
        "Add a section about Markdown. The plugin should show molecules.")
    eq("question kept", ChunkJoiner.join(listOf(ct("Is this the one?"), ct("and the other?"))), "Is this the one? and the other?")
    eq("clause starter", ChunkJoiner.join(listOf(ct("I stayed home."), ct("Because it was raining.", g = 800))), "I stayed home because it was raining.")
    eq("clause starter long gap", ChunkJoiner.join(listOf(ct("I stayed home."), ct("Because it was raining.", g = 2500))), "I stayed home. Because it was raining.")
    eq("german dangling", ChunkJoiner.join(listOf(ct("Das Plugin soll Tabellen und.", "de"), ct("Diagramme darstellen.", "de"))),
        "Das Plugin soll Tabellen und Diagramme darstellen.")
    eq("german noun start is a break", ChunkJoiner.join(listOf(ct("Das Menü braucht Abstand.", "de"), ct("Haus und Garten sind schön.", "de"))),
        "Das Menü braucht Abstand. Haus und Garten sind schön.")
    eq("I stays", ChunkJoiner.join(listOf(ct("I want to go to."), ct("I think the park."))), "I want to go to I think the park.")
    eq("iPhone not lowercase evidence", ChunkJoiner.join(listOf(ct("I bought a phone."), ct("iPhone is good."))), "I bought a phone. iPhone is good.")
    eq("disabled", ChunkJoiner.join(listOf(ct("a b about."), ct("c d.")), false), "a b about. c d.")
    eq("context keeps punctuation", ChunkJoiner.context(listOf(ct("One thing."), ct("Another thing."))), "One thing. Another thing.")
    eq("context repaired join", ChunkJoiner.context(listOf(ct("Show a molecule when asked about."), ct("Amphetamine or pregabalin."))), "Show a molecule when asked about Amphetamine or pregabalin.")
    eq("context cut at word", ChunkJoiner.context(listOf(ct("alpha beta gamma delta epsilon.")), true, 20), "delta epsilon.")
    ok("context short", ChunkJoiner.context(listOf(ct("Hi there."))) == "Hi there.")
    eq("empty chunk skipped", ChunkJoiner.join(listOf(ct("Hello there."), ct("  "), ct("My friend."))), "Hello there. My friend.")

    // ---------- Disfluency
    fun d(t: String, l: String? = "en", lv: CleanupLevel = CleanupLevel.SMART) = Disfluency.clean(t, l, lv)
    eq("filler comma", d("So, um, I think it works."), "So, I think it works.")
    eq("filler start", d("Um, I think it works."), "I think it works.")
    eq("filler end", d("I think so, uh."), "I think so.")
    eq("de filler", d("Das ist, äh, ganz gut.", "de"), "Das ist, ganz gut.")
    eq("de um stays", d("Wir treffen uns um fünf Uhr.", "de"), "Wir treffen uns um fünf Uhr.")
    eq("de er stays", d("Er sagt, dass es geht.", "de"), "Er sagt, dass es geht.")
    eq("en er filler", d("It is, er, fine.", "en"), "It is, fine.")
    eq("stutter word", d("I want to to go home."), "I want to go home.")
    eq("stutter the", d("the the model answers"), "the model answers")
    eq("stutter hyphen", d("I- I want a coffee."), "I want a coffee.")
    eq("stutter partial", d("Please th- the file."), "Please the file.")
    eq("phrase repeat", d("I want to I want to go home."), "I want to go home.")
    eq("legit repeat kept", d("He said that that was fine."), "He said that that was fine.")
    eq("sentence repeat kept", d("Yes. Yes. Okay."), "Yes. Yes. Okay.")
    eq("had had", d("She had had enough."), "She had had enough.")
    eq("correction en", d("We meet at five, sorry, I mean six."), "We meet at six.")
    eq("correction multi", d("We meet at five o'clock, no I mean six o'clock."), "We meet at six o'clock.")
    eq("correction de", d("Wir treffen uns um fünf Uhr, nein ich meine sechs Uhr.", "de"), "Wir treffen uns um sechs Uhr.")
    eq("unknown lang keeps German um", d("Wir treffen uns um fünf Uhr.", null), "Wir treffen uns um fünf Uhr.")
    eq("correction de lang", d("Wir treffen uns um fünf Uhr, nein, ich meine sechs Uhr.", "de"), "Wir treffen uns um sechs Uhr.")
    eq("correction at start untouched", d("No, I mean it works."), "No, I mean it works.")
    eq("i mean alone untouched", d("I mean, that is what I think."), "I mean, that is what I think.")
    eq("scratch that", d("Buy milk and eggs. Scratch that. Buy bread."), "Buy bread.")
    eq("scratch same sentence", d("Buy milk and eggs scratch that buy bread."), "buy bread.")
    eq("or rather", d("It costs ten euros, or rather twelve euros."), "It costs twelve euros.")
    eq("light does not correct", d("We meet at five, sorry, I mean six.", "en", CleanupLevel.LIGHT), "We meet at five, sorry, I mean six.")
    eq("off", d("Um, so, the the thing.", "en", CleanupLevel.OFF), "Um, so, the the thing.")
    eq("correction in middle", d("The meeting is on Monday, sorry I mean Tuesday, in the main room."), "The meeting is on Tuesday, in the main room.")

    // ---------- SpokenPunctuation
    eq("comma", SpokenPunctuation.apply("Add milk comma eggs comma and flour"), "Add milk, eggs, and flour")
    eq("comma with model commas", SpokenPunctuation.apply("Add milk, comma, eggs."), "Add milk, eggs.")
    eq("new line", SpokenPunctuation.apply("First item new line second item"), "First item\nSecond item")
    eq("paragraph", SpokenPunctuation.apply("End of text new paragraph next text"), "End of text\n\nNext text")
    eq("parens", SpokenPunctuation.apply("This open parenthesis really close parenthesis works"), "This (really) works")
    eq("question mark", SpokenPunctuation.apply("Is it ready question mark Yes"), "Is it ready? Yes")
    eq("de", SpokenPunctuation.apply("Hallo Komma wie geht es dir Fragezeichen"), "Hallo Komma wie geht es dir?")
    eq("de komma is not touched", SpokenPunctuation.apply("drei Komma fünf Prozent"), "drei Komma fünf Prozent")
    eq("underscore", SpokenPunctuation.apply("snake underscore case"), "snake_case")
    eq("at sign", SpokenPunctuation.apply("mail at sign example"), "mail@example")
    eq("plain text unchanged", SpokenPunctuation.apply("In this period of time we meet at this point."), "In this period of time we meet at this point.")

    // ---------- Fuzzy dictionary
    val terms = listOf("cannabidiol", "Oxybutynin", "JSON", "Qwen", "Pramipexole", "Gantt chart", "MathJax", "Lisdexamfetamine")
    eq("fuzzy canobidiol", FuzzyDictionary.apply("add canobidiol to the list", terms), "add cannabidiol to the list")
    eq("fuzzy oxybutanine", FuzzyDictionary.apply("sixth oxybutanine", terms), "sixth Oxybutynin")
    eq("fuzzy jason", FuzzyDictionary.apply("it answers with a Jason object", terms), "it answers with a JSON object")
    eq("fuzzy quen", FuzzyDictionary.apply("quen 3.5 answers", terms), "Qwen 3.5 answers")
    eq("fuzzy pramipexol", FuzzyDictionary.apply("pramipexol and more", terms), "Pramipexole and more")
    eq("fuzzy multiword", FuzzyDictionary.apply("show a gantt charts", terms), "show a Gantt chart")
    eq("fuzzy joined mathjax", FuzzyDictionary.apply("support math jax too", terms), "support MathJax too")
    eq("exact case fixed", FuzzyDictionary.apply("use json here", terms), "use JSON here")
    eq("exact unchanged", FuzzyDictionary.apply("use JSON here", terms), "use JSON here")
    eq("everyday word safe", FuzzyDictionary.apply("when the user comes", terms), "when the user comes")
    eq("short words safe", FuzzyDictionary.apply("the men went on", terms), "the men went on")
    eq("no terms", FuzzyDictionary.apply("hello world", emptyList()), "hello world")
    eq("lisdex", FuzzyDictionary.apply("first lisdexamphetamine", terms), "first Lisdexamfetamine")

    // ---------- Hallucinations
    ok("hall amara", Hallucinations.isHallucination("Untertitel der Amara.org-Community"))
    ok("hall zdf", Hallucinations.isHallucination("Untertitel im Auftrag des ZDF für funk, 2017"))
    ok("hall thanks", Hallucinations.isHallucination("Thanks for watching!"))
    ok("not hall", !Hallucinations.isHallucination("Thank you for the update on the subtitles file."))
    ok("not hall 2", !Hallucinations.isHallucination("Open the settings page."))


    // ---------- LoopGuard
    eq("loop 4-gram", LoopGuard.collapse("und in den Norden und in den Norden und in den Norden und in den Norden und in den Sticheln"), "und in den Norden und in den Sticheln")
    eq("loop sentence", LoopGuard.collapse("Please remember to print the documents. Please remember to print the documents. Please remember to print the documents. Please remember to print the documents."), "Please remember to print the documents.")
    eq("loop keeps end", LoopGuard.collapse("we should go home and rest we should go home and rest we should go home and rest."), "we should go home and rest.")
    eq("two repeats kept", LoopGuard.collapse("I really really want to go there now please"), "I really really want to go there now please")
    eq("three-gram twice kept", LoopGuard.collapse("to be or not to be to be or not to be that is it"), "to be or not to be to be or not to be that is it")
    eq("unigram x4 kept", LoopGuard.collapse("it was very very very very good indeed yes"), "it was very very very very good indeed yes")
    eq("unigram x6 cut (via 2-gram)", LoopGuard.collapse("he laughed ha ha ha ha ha ha and left the room"), "he laughed ha ha and left the room")
    eq("short untouched", LoopGuard.collapse("no no no no no"), "no no no no no")
    eq("normal text untouched", LoopGuard.collapse("The quick brown fox jumps over the lazy dog and then the dog runs away."), "The quick brown fox jumps over the lazy dog and then the dog runs away.")
    eq("loop with newline keeps text when unchanged", LoopGuard.collapse("line one\nline two is here and there"), "line one\nline two is here and there")
    eq("number loop", LoopGuard.collapse("the code is 1 2 1 2 1 2 1 2 and done"), "the code is 1 2 and done")

    println("$total checks, $fails failed")
    if (fails > 0) kotlin.system.exitProcess(1)
}
