// Byte-exact check of lynx_fd_files.c: reads "/proc/self/fd/N" through std::ifstream (-> wrapped fopen) and plain
// fopen with random seeks and sizes, compares with pread() on the descriptor. Run as root (drops privileges).
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

int main(int argc, char ** argv) {
    if (argc < 2) return 2;
    char dir[] = "/tmp/lynx_fdstream_XXXXXX";
    if (mkdtemp(dir) == nullptr) return 2;
    const std::string priv = std::string(dir) + "/f";
    { std::ifstream in(argv[1], std::ios::binary); std::ofstream out(priv, std::ios::binary); out << in.rdbuf(); }
    chmod(priv.c_str(), 0600); chmod(dir, 0700);
    const int fd = open(priv.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0 || setgid(65534) != 0 || setuid(65534) != 0) return 2;
    const std::string p = "/proc/self/fd/" + std::to_string(fd);
    struct stat st; fstat(fd, &st); const long long size = st.st_size;
    int fails = 0;
    std::error_code ec;
    auto fsz = std::filesystem::file_size(p, ec);
    if (ec || (long long) fsz != size) { std::printf("FAIL filesystem::file_size %lld (want %lld)\n", (long long) fsz, size); fails++; }
    std::mt19937_64 rng(7);
    std::ifstream f(p, std::ios::binary);
    FILE * c = std::fopen(p.c_str(), "rb");
    if (!f || c == nullptr) { std::printf("FAIL open\n"); return 1; }
    std::vector<char> a, b;
    for (int i = 0; i < 3000; i++) {
        const long long at = (long long) (rng() % (unsigned long long) size);
        const size_t n = (i % 10 == 0) ? (size_t) (rng() % (3u << 20)) : (size_t) (rng() % 9000);
        a.assign(n, 0); b.assign(n, 0);
        const ssize_t want = pread(fd, b.data(), n, at);
        // sequential reads after a seek, like the loaders do
        f.clear(); f.seekg(at); f.read(a.data(), (std::streamsize) n);
        if ((ssize_t) f.gcount() != want || memcmp(a.data(), b.data(), (size_t) want) != 0) { std::printf("FAIL ifstream at %lld n %zu\n", at, n); fails++; break; }
        std::fseek(c, (long) at, SEEK_SET);
        const size_t g = std::fread(a.data(), 1, n, c);
        if ((ssize_t) g != want || memcmp(a.data(), b.data(), g) != 0) { std::printf("FAIL fopen at %lld n %zu\n", at, n); fails++; break; }
        if (std::ftell(c) != (long) (at + want)) { std::printf("FAIL ftell\n"); fails++; break; }
    }
    f.seekg(0, std::ios::end);
    if ((long long) f.tellg() != size) { std::printf("FAIL seek end\n"); fails++; }
    std::fclose(c);
    std::printf(fails ? "fd stream FAILS=%d\n" : "fd stream ok (3000 random reads, sizes up to 3 MiB)\n", fails);
    return fails ? 1 : 0;
}
