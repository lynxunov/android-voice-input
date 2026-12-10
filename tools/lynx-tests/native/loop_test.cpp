#include <string>
#include <vector>
#include <cstring>
#include <cctype>
#include <cstdio>
#include LOOP_INC
int fails = 0;
void check(const char *t, bool want) { bool got = ends_in_loop(t); if (got != want) { printf("FAIL %d %s\n", got, t); fails++; } }
int main() {
    check("Ooh, ooh, ooh, ooh, ooh, ooh, ooh, ooh, ooh", true);
    check("I want to go, I want to go, I want to go, I want to go", true);
    check("1,2,3,4,3,4,5,6,7,8,9,8,9,8,9,9,9,9,9,9,9,9,9,9,9,9,9,9", true);
    check("lalalalalalalalalalalalalala", true);
    check("no no no no", false);
    check("The price is 1000000000000000000000000000", false);
    check("This is a perfectly normal sentence that should not trigger anything at all.", false);
    check("Yes. Yes. Yes.", false);
    check("", false);
    check("ha ha ha ha ha ha ha ha", true);
    check("Der Termin ist am Montag, am Dienstag und am Mittwoch.", false);
    check("-----------------------------", true);
    check("über über über über über über über über", true);
    check("Bitte, bitte, bitte, bitte", false);
    check("1,000,000,000,000,000,000,000,000", false);
    check("9,9,9,9,9,9,9,9,9,9,9,9,9", true);
    check("You are not going to see the light. You are not going to see the light. You are not going to see the light.", true);
    check("You are not going to see the light. You are not going to see the light.", false);
    check("Please call me back as soon as possible, please call me back as soon as possible, please call me back", false);
    // loop_poll (1.11.0): transcribe.cpp polls once with the PREVIOUS run's text before clearing it
    {
        const char *old = "You are not going to see the light. You are not going to see the light. You are not going to see the light.";
        LoopWatch w;
        bool stopped = loop_poll(w, old);                       // stale text from the previous chunk: ignored
        if (stopped) { printf("FAIL stale text stopped the run\n"); fails++; }
        if (loop_poll(w, "")) { printf("FAIL empty text\n"); fails++; }       // run cleared its result: armed
        if (loop_poll(w, "Hello")) { printf("FAIL normal text\n"); fails++; }
        if (loop_poll(w, "Hello")) { printf("FAIL same length\n"); fails++; }
        if (!loop_poll(w, "ha ha ha ha ha ha ha ha")) { printf("FAIL own loop not stopped\n"); fails++; }
        LoopWatch w2;                                            // nullptr (no result yet) also arms
        if (loop_poll(w2, nullptr) || !w2.armed) { printf("FAIL nullptr\n"); fails++; }
        LoopWatch w3;                                            // a stale loop is never checked, even repeatedly
        for (int k = 0; k < 3; k++) if (loop_poll(w3, old)) { printf("FAIL stale repeated\n"); fails++; }
    }
    printf("%s (%d fails)\n", fails ? "FAILED" : "ok", fails);
    return fails;
}
