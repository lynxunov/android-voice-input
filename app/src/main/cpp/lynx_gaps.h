// Fork 1.15.0: finds stretches of a recording that hold speech but got no words.
//
// Parakeet (multilingual) settles on a language while it decodes; when the speaker changes the language without a pause
// it can fall silent for the rest of the recording - whole sentences are missing, with no error. The word times give it
// away: seconds of speech without a single word. voiceinput.cpp decodes just those stretches again, on their own.
// Pure C++ (no engine, no JNI); tested by tools/lynx-tests/native/gaps_test.cpp.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace lynx {

struct Word { std::string text; int64_t t0_ms = 0; int64_t t1_ms = 0; };

/** A stretch without words: it goes before words[at] (at == words.size(): the end). Samples [from, to). */
struct Gap { size_t at; int from; int to; };

constexpr int kRate = 16000;
constexpr int kFrame = kRate / 50;             // 20 ms
constexpr int kMinGapMs = 1000;                // shorter ones are ordinary pauses between words
constexpr int kMinSpeechMs = 600;              // speech needed inside the gap
constexpr float kSpeechBelowPeakDb = 20.0f;    // speech = within 20 dB of the loud frames ...
constexpr float kSpeechAboveFloorDb = 10.0f;   // ... and clearly above the quiet ones

constexpr float kSilenceDb = -55.0f;           // never speech

inline std::vector<float> frame_levels(const float *x, int n) {
    std::vector<float> db((size_t)std::max(0, n / kFrame));
    for (size_t i = 0; i < db.size(); i++) {
        double s = 0;
        for (int k = 0; k < kFrame; k++) { const double v = x[i * kFrame + k]; s += v * v; }
        db[i] = (float)(10.0 * std::log10(s / kFrame + 1e-10));
    }
    return db;
}

/** Quietest 60 ms between frames a and b (inclusive), as a frame index. */
inline int quietest(const std::vector<float> &db, int a, int b) {
    const int last = (int)db.size() - 1;
    a = std::min(std::max(a, 0), std::max(last, 0)); b = std::min(std::max(b, a), std::max(last, 0));
    int best = a; float low = 1e9f;
    for (int i = a; i <= b; i++) {
        float s = 0; int c = 0;
        for (int k = std::max(0, i - 1); k <= std::min(last, i + 1); k++) { s += db[(size_t)k]; c++; }
        if (c > 0 && s / (float)c < low) { low = s / (float)c; best = i; }
    }
    return best;
}

inline std::vector<Gap> find_gaps(const std::vector<Word> &words, const float *x, int n) {
    std::vector<Gap> out;
    const std::vector<float> db = frame_levels(x, n);
    if ((int)db.size() * 20 < kMinGapMs) return out;
    std::vector<float> sorted = db;
    std::sort(sorted.begin(), sorted.end());
    const float peak = sorted[(sorted.size() - 1) * 9 / 10], floor_db = sorted[(sorted.size() - 1) / 10];
    // steady loudness (no pauses at all, e.g. continuous talk): the floor says nothing then
    const float need = std::max({peak - kSpeechBelowPeakDb, std::min(floor_db + kSpeechAboveFloorDb, peak - 6.0f), kSilenceDb});
    const int total = (int)db.size();
    for (size_t w = 0; w <= words.size(); w++) {
        // the engine's word ends are early (duration of the last piece): the word itself may ring on for ~0.2 s
        const int a = w == 0 ? 0 : (int)(words[w - 1].t1_ms / 20);
        const int b = w == words.size() ? total : std::min(total, (int)(words[w].t0_ms / 20));
        if ((b - a) * 20 < kMinGapMs) continue;
        int speech = 0;
        for (int i = std::max(0, a + (w == 0 ? 0 : 10)); i < b - (w == words.size() ? 0 : 5); i++) if (db[(size_t)i] > need) speech++;
        if (speech * 20 < kMinSpeechMs) continue;
        const int from = w == 0 ? 0 : quietest(db, a, a + 20);
        const int to = w == words.size() ? n : quietest(db, b - 15, b - 1) * kFrame + kFrame / 2;
        if (to - from * kFrame >= kRate / 2) out.push_back({w, from * kFrame, to});
    }
    return out;
}

inline std::string join_words(const std::vector<Word> &words) {
    std::string s;
    for (const auto &w : words) {
        const size_t a = w.text.find_first_not_of(' ');
        if (a == std::string::npos) continue;
        if (!s.empty() && s.back() != ' ') s.push_back(' ');
        s.append(w.text, a, std::string::npos);
    }
    return s;
}

/** The engine writes "<unk>" for characters outside its alphabet (brackets, mostly). */
inline std::string strip_unk(std::string s) {
    for (size_t p; (p = s.find("<unk>")) != std::string::npos;) s.replace(p, 5, " ");
    std::string o;
    for (const char c : s) {
        if (c == ' ' && (o.empty() || o.back() == ' ')) continue;
        if (!o.empty() && o.back() == ' ' && (c == '.' || c == ',' || c == '!' || c == '?' || c == ':' || c == ';')) o.pop_back();
        o.push_back(c);
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}

}  // namespace lynx
