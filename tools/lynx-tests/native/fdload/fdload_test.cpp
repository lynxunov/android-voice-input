// Loads a model through "/proc/self/fd/N" when re-opening that path is refused (like Android's FUSE layer does for
// a picked file without "All files access"), and checks the transcript equals the one from a normal path load.
// Run as root: the file is opened, then the process drops to uid/gid 65534, so the path can no longer be opened.
#include <transcribe.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

static int failed = 0;
static void check(bool ok, const char * what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failed++;
}

static std::vector<float> read_f32(const char * path) {
    std::ifstream f(path, std::ios::binary);
    std::vector<float> v;
    float x;
    while (f.read(reinterpret_cast<char *>(&x), sizeof x)) v.push_back(x);
    return v;
}

static std::string run(const std::string & model, const std::vector<float> & pcm, transcribe_status * st_out) {
    transcribe_model_load_params mp;
    transcribe_model_load_params_init(&mp);
    mp.backend = TRANSCRIBE_BACKEND_CPU;
    transcribe_session_params sp;
    transcribe_session_params_init(&sp);
    sp.n_threads = 4;
    transcribe_session * s = nullptr;
    *st_out = transcribe_open(model.c_str(), &mp, &sp, &s);
    if (*st_out != TRANSCRIBE_OK || s == nullptr) return "";
    std::string text;
    if (!pcm.empty()) {
        transcribe_run_params rp;
        transcribe_run_params_init(&rp);
        rp.task = TRANSCRIBE_TASK_TRANSCRIBE;
        rp.timestamps = TRANSCRIBE_TIMESTAMPS_NONE;
        rp.language = "en";
        if (transcribe_run(s, pcm.data(), (int) pcm.size(), &rp) == TRANSCRIBE_OK) text = transcribe_full_text(s);
    }
    transcribe_session_free(s);
    return text;
}

int main(int argc, char ** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: %s model [audio.f32 16 kHz mono]\n", argv[0]); return 2; }
    const std::string model = argv[1];
    const std::vector<float> pcm = argc > 2 ? read_f32(argv[2]) : std::vector<float>();

    transcribe_status st;
    const std::string want = run(model, pcm, &st);
    check(st == TRANSCRIBE_OK, "load by normal path");

    // A private copy only root may read, opened before dropping privileges.
    char dir[] = "/tmp/lynx_fdload_XXXXXX";
    if (mkdtemp(dir) == nullptr) return 2;
    const std::string priv = std::string(dir) + "/model";
    {
        std::ifstream in(model, std::ios::binary);
        std::ofstream out(priv, std::ios::binary);
        out << in.rdbuf();
    }
    chmod(priv.c_str(), 0600);
    chmod(dir, 0700);
    const int fd = open(priv.c_str(), O_RDONLY | O_CLOEXEC);
    check(fd >= 0, "open model before dropping privileges");

    if (setgid(65534) != 0 || setuid(65534) != 0) { std::perror("drop privileges"); return 2; }
    const std::string fdpath = "/proc/self/fd/" + std::to_string(fd);

    // Control: the path cannot be re-opened any more (this executable's open() is not wrapped).
    const int again = open(fdpath.c_str(), O_RDONLY);
    check(again < 0, "control: re-opening /proc/self/fd/N is refused");
    if (again >= 0) close(again);

    const std::string got = run(fdpath, pcm, &st);
    check(st == TRANSCRIBE_OK, "load through /proc/self/fd/N (no re-open)");
    if (!pcm.empty()) {
        check(!want.empty() && got == want, "same transcript as the normal load");
        std::printf("     normal: \"%s\"\n     fd:     \"%s\"\n", want.c_str(), got.c_str());
    }

    // The wrapper must not touch writes or other paths.
    check(std::fopen((fdpath + "x").c_str(), "rb") == nullptr, "non-numeric fd path still refused");
    return failed == 0 ? 0 : 1;
}
