// Host test of app/src/main/cpp/lynx_gaps.h: c++ -std=c++17 -O2 gaps_test.cpp -o /tmp/gaps && /tmp/gaps
#include "../../../app/src/main/cpp/lynx_gaps.h"
#include <cstdio>
#include <random>
static int n = 0, bad = 0;
static void ok(const char *name, bool c) { n++; if (!c) { bad++; printf("FAIL %s\n", name); } }
static std::vector<float> audio(double s) { std::mt19937 g(1); std::normal_distribution<float> d(0, 0.0003f); std::vector<float> x((size_t)(s * 16000)); for (auto &v : x) v = d(g); return x; }
static void speech(std::vector<float> &x, double a, double b, float amp = 0.2f) {   // "syllables": 120 ms on, 40 ms softer
    for (size_t i = (size_t)(a * 16000); i < (size_t)(b * 16000) && i < x.size(); i++) x[i] += (i / 640 % 4 == 3 ? 0.2f : 1.f) * amp * std::sin((float)i * 0.08f);
}
static std::vector<lynx::Word> talk(double a, double b) { std::vector<lynx::Word> w; for (double t = a; t + .3 <= b; t += .4) w.push_back({"w", (int64_t)(t * 1000), (int64_t)(t * 1000 + 300)}); return w; }
static std::vector<lynx::Word> plus(std::vector<lynx::Word> a, const std::vector<lynx::Word> &b) { a.insert(a.end(), b.begin(), b.end()); return a; }
int main() {
    using namespace lynx;
    { auto x = audio(10); speech(x, .5, 9.5); auto w = talk(.5, 9.5); ok("everything has words", find_gaps(w, x.data(), (int)x.size()).empty()); }
    { auto x = audio(12); speech(x, .5, 4); speech(x, 8, 11.5); auto w = plus(talk(.5, 4), talk(8, 11.5)); ok("a silent pause is not a gap", find_gaps(w, x.data(), (int)x.size()).empty()); }
    { auto x = audio(12); speech(x, .5, 4); speech(x, 4.2, 8); speech(x, 8.2, 11.5); auto a = talk(.5, 4); auto w = plus(a, talk(8.2, 11.5)); auto g = find_gaps(w, x.data(), (int)x.size());
      ok("skipped sentence in the middle", g.size() == 1 && g[0].at == a.size() && std::abs(g[0].from / 16000. - 4.1) < .15 && std::abs(g[0].to / 16000. - 8.1) < .15); }
    { auto x = audio(10); speech(x, .5, 4); speech(x, 4.2, 9.5); auto w = talk(.5, 4); auto g = find_gaps(w, x.data(), (int)x.size()); ok("skipped end", g.size() == 1 && g[0].at == w.size() && g[0].to == (int)x.size()); }
    { auto x = audio(10); speech(x, .5, 9.5); auto w = talk(5, 9.5); auto g = find_gaps(w, x.data(), (int)x.size()); ok("skipped start", g.size() == 1 && g[0].at == 0 && g[0].from == 0); }
    { auto x = audio(6); speech(x, .5, 5.5); auto g = find_gaps({}, x.data(), (int)x.size()); ok("no words at all: the whole recording", g.size() == 1 && g[0].from == 0 && g[0].to == (int)x.size()); }
    { auto x = audio(6); ok("silence without words", find_gaps({}, x.data(), (int)x.size()).empty()); }
    { auto x = audio(10); speech(x, .5, 4); speech(x, 5, 5.4); speech(x, 7, 9.5); auto w = plus(talk(.5, 4), talk(7, 9.5)); ok("a cough (0.4 s) is not a gap", find_gaps(w, x.data(), (int)x.size()).empty()); }
    { auto x = audio(10); speech(x, .5, 4); speech(x, 4.2, 7, 0.01f); speech(x, 7.2, 9.5); auto w = plus(talk(.5, 4), talk(7.2, 9.5)); ok("a distant voice (-26 dB) is not a gap", find_gaps(w, x.data(), (int)x.size()).empty()); }
    { std::vector<float> x(100); ok("very short", find_gaps({}, x.data(), 100).empty()); ok("empty", find_gaps({}, x.data(), 0).empty()); }
    ok("unk pair", strip_unk("Wahlkommission <unk>CEP<unk> mit") == "Wahlkommission CEP mit"); ok("unk before stop", strip_unk("so <unk>x<unk>.") == "so x.");
    ok("unk only", strip_unk("<unk>").empty()); ok("plain", strip_unk("Größe, 1.5 m.") == "Größe, 1.5 m.");
    printf("speech gaps: %d of %d checks ok\n", n - bad, n); return bad ? 1 : 0;
}
