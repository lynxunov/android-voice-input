// Lynx Voice Input (1.13.0): read picked model files through their file descriptor.
//
// The engine (transcribe.cpp / ggml) opens a model by *path* (fopen, std::ifstream -> fopen, std::filesystem::status
// -> stat). A file picked with Android's file picker only exists for this app as an open descriptor; its path
// "/proc/self/fd/N" re-opens the file through Android's storage layer (FUSE), which refuses that for non-media files
// unless the app holds "All files access". So the engine could not open it, and a private copy was made instead.
//
// This file is linked into libtranscribe and libggml-base with -Wl,--wrap=fopen -Wl,--wrap=stat (see CMakeLists.txt):
// for a read-only open of "/proc/self/fd/N" it does not re-open anything - it duplicates descriptor N and reads it with
// pread() through a stdio stream of its own (own file position, so several streams on the same file are independent).
// stat() of such a path answers from fstat(N). Every other path, every write mode and every failure falls through
// to the real fopen()/stat() unchanged. No permission is needed: the descriptor was granted by the user's pick.
//
// The functions are hidden so each library has its own copy and nothing outside these libraries can call them.

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define LYNX_HIDDEN __attribute__((visibility("hidden")))

FILE * __real_fopen(const char * path, const char * mode);
int __real_stat(const char * path, struct stat * st);
LYNX_HIDDEN int lynx_fd_from_path(const char * path);
LYNX_HIDDEN FILE * __wrap_fopen(const char * path, const char * mode);
LYNX_HIDDEN int __wrap_stat(const char * path, struct stat * st);

// "/proc/self/fd/<digits>" -> descriptor number, anything else -> -1.
LYNX_HIDDEN int lynx_fd_from_path(const char * path) {
    static const char prefix[] = "/proc/self/fd/";
    const size_t n = sizeof(prefix) - 1;
    if (path == NULL || strncmp(path, prefix, n) != 0) return -1;
    const char * s = path + n;
    if (*s == '\0') return -1;
    long fd = 0;
    for (; *s != '\0'; s++) {
        if (*s < '0' || *s > '9') return -1;
        fd = fd * 10 + (*s - '0');
        if (fd > 1048576) return -1;
    }
    return (int) fd;
}

// Only plain read modes ("r", "rb", "re", "rbe" ...): anything that writes or creates goes to the real fopen.
static int read_only_mode(const char * mode) {
    if (mode == NULL || mode[0] != 'r') return 0;
    for (const char * m = mode + 1; *m != '\0'; m++) {
        if (*m != 'b' && *m != 'e' && *m != 't') return 0;
    }
    return 1;
}

// libc++'s std::filebuf turns stdio buffering off (setbuf(f, 0)) and reads in 4 KiB steps; on Android's FUSE
// storage every pread() is a round trip through the storage daemon. So the stream keeps its own read-ahead buffer.
#define LYNX_READ_AHEAD (2 << 20)

struct lynx_fd_stream {
    int    fd;       // our own duplicate
    off_t  pos;      // our own position (pread does not move the shared one)
    char * buf;      // read-ahead: bytes [buf_off, buf_off + buf_len) of the file
    off_t  buf_off;
    size_t buf_len;
};

static off_t stream_size(int fd) {
    struct stat st;
    return fstat(fd, &st) == 0 ? st.st_size : -1;
}

#if defined(__ANDROID__)
typedef int     lynx_io_len;
typedef fpos64_t lynx_off;
#else
typedef size_t  lynx_io_len;
typedef off64_t lynx_off;
#endif

static ssize_t pread_full(int fd, char * dst, size_t len, off_t at) {
    ssize_t r;
    do {
        r = pread(fd, dst, len, at);
    } while (r < 0 && errno == EINTR);
    return r;
}

static ssize_t do_read(void * cookie, char * buf, size_t len) {
    struct lynx_fd_stream * s = (struct lynx_fd_stream *) cookie;
    if (len == 0) return 0;
    // inside the read-ahead window: copy from it
    if (s->buf_len > 0 && s->pos >= s->buf_off && s->pos < s->buf_off + (off_t) s->buf_len) {
        size_t avail = (size_t) (s->buf_off + (off_t) s->buf_len - s->pos);
        size_t n = len < avail ? len : avail;
        memcpy(buf, s->buf + (s->pos - s->buf_off), n);
        s->pos += (off_t) n;
        return (ssize_t) n;
    }
    // large reads go straight to the caller's memory; small ones refill the window
    if (s->buf == NULL || len >= LYNX_READ_AHEAD / 2) {
        ssize_t r = pread_full(s->fd, buf, len, s->pos);
        if (r > 0) s->pos += r;
        return r;
    }
    ssize_t r = pread_full(s->fd, s->buf, LYNX_READ_AHEAD, s->pos);
    if (r <= 0) { s->buf_len = 0; return r; }
    s->buf_off = s->pos;
    s->buf_len = (size_t) r;
    size_t n = len < (size_t) r ? len : (size_t) r;
    memcpy(buf, s->buf, n);
    s->pos += (off_t) n;
    return (ssize_t) n;
}

static int do_seek(void * cookie, off_t offset, int whence, off_t * out) {
    struct lynx_fd_stream * s = (struct lynx_fd_stream *) cookie;
    off_t base;
    switch (whence) {
        case SEEK_SET: base = 0; break;
        case SEEK_CUR: base = s->pos; break;
        case SEEK_END: base = stream_size(s->fd); if (base < 0) return -1; break;
        default: errno = EINVAL; return -1;
    }
    if (offset > 0 && base > (off_t) (((unsigned long long) 1 << 62) - 1) - offset) { errno = EOVERFLOW; return -1; }
    const off_t target = base + offset;
    if (target < 0) { errno = EINVAL; return -1; }
    s->pos = target;
    *out = target;
    return 0;
}

static int do_close(void * cookie) {
    struct lynx_fd_stream * s = (struct lynx_fd_stream *) cookie;
    int r = close(s->fd);
    free(s->buf);
    free(s);
    return r;
}

#if defined(__ANDROID__)
// bionic: funopen64 (API 24+)
static int an_read(void * c, char * buf, int len) { return (int) do_read(c, buf, len < 0 ? 0 : (size_t) len); }
static fpos64_t an_seek(void * c, fpos64_t off, int whence) {
    off_t out;
    return do_seek(c, (off_t) off, whence, &out) == 0 ? (fpos64_t) out : -1;
}
static FILE * open_stream(struct lynx_fd_stream * s) { return funopen64(s, an_read, NULL, an_seek, do_close); }
#else
// glibc (host tests): fopencookie
static ssize_t gl_read(void * c, char * buf, size_t len) { return do_read(c, buf, len); }
static int gl_seek(void * c, off64_t * off, int whence) {
    off_t out;
    if (do_seek(c, (off_t) *off, whence, &out) != 0) return -1;
    *off = out;
    return 0;
}
static int gl_close(void * c) { return do_close(c); }
static FILE * open_stream(struct lynx_fd_stream * s) {
    cookie_io_functions_t io = { gl_read, NULL, gl_seek, gl_close };
    return fopencookie(s, "r", io);
}
#endif

LYNX_HIDDEN FILE * __wrap_fopen(const char * path, const char * mode) {
    const int fd = lynx_fd_from_path(path);
    if (fd < 0 || !read_only_mode(mode)) return __real_fopen(path, mode);

    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) return __real_fopen(path, mode);

    struct lynx_fd_stream * s = (struct lynx_fd_stream *) malloc(sizeof(*s));
    if (s == NULL) return __real_fopen(path, mode);
    s->fd = fcntl(fd, F_DUPFD_CLOEXEC, 0);
    s->pos = 0;
    s->buf = (char *) malloc(LYNX_READ_AHEAD);   // NULL is fine: every read then goes to pread()
    s->buf_off = 0;
    s->buf_len = 0;
    if (s->fd < 0) { free(s->buf); free(s); return __real_fopen(path, mode); }

    FILE * f = open_stream(s);
    if (f == NULL) { close(s->fd); free(s->buf); free(s); return __real_fopen(path, mode); }
    return f;
}

LYNX_HIDDEN int __wrap_stat(const char * path, struct stat * st) {
    const int fd = lynx_fd_from_path(path);
    if (fd >= 0 && st != NULL && fstat(fd, st) == 0) return 0;
    return __real_stat(path, st);
}
