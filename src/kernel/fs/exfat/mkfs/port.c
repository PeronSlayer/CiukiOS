/* SPDX-License-Identifier: GPL-2.0-only
 * fx-usbstick round 4: the run-time under the unmodified exfatprogs 1.4.5
 * mkfs.exfat (third_party/exfatprogs mkfs/mkfs.c, mkfs/upcase.c and the
 * lib/ files of libexfat.a) and the bridge entry exfat_mkfs_run
 * (../exfat_mkfs_bridge.h). The interfaces and their run-time model are
 * listed in libc/ciuki_mkfs_libc.h; the differences from a Linux process are
 * listed in third_party/exfatprogs/README.md. mkfs.c's main() is compiled
 * as exfat_mkfs_main (build.py). */
#include "ciuki_mkfs_libc.h"
#include "exfat_ondisk.h"
#include "libexfat.h"
#include "mkfs.h"
#include "blkid.h"
#include "../exfat_mkfs_bridge.h"

int exfat_mkfs_main(int argc, char *argv[]);

#define DEVICE_PATH "/dev/ciukios-volume"
#define DEVICE_MAJOR 8u
#define PORT_FDS 16
#define LINE_BYTES 256

enum fd_kind { FD_FREE, FD_DEVICE, FD_SYSDIR, FD_ATTR, FD_SLAVES };
struct port_fd { enum fd_kind kind; int flags; unsigned pos; char text[24]; };
struct exfat_mkfs_file { int fd; unsigned len; char line[LINE_BYTES]; };
struct exfat_mkfs_dir { int fd; unsigned next; struct dirent entry; };
struct block { struct block *next, *prev; uint32_t total, user; };

static struct {
    bool active;
    const struct exfat_mkfs_request *req;
    const struct exfat_mkfs_services *svc;
    void *guard[5];             /* __builtin_setjmp buffer */
    struct block *blocks;
    struct port_fd fds[PORT_FDS];
    struct exfat_mkfs_file files[2];
    struct exfat_mkfs_dir dirs[2];
    int io_error;               /* first service error, unchanged */
    bool nomem, stopped;
    uint32_t leaked;
} run;

int exfat_mkfs_errno;
FILE exfat_mkfs_stdin = { 0, 0, "" }, exfat_mkfs_stdout = { 1, 0, "" }, exfat_mkfs_stderr = { 2, 0, "" };
char *exfat_mkfs_optarg;
int exfat_mkfs_optind = 1, exfat_mkfs_opterr = 1, exfat_mkfs_optopt = '?';

/* ---- abandoning a run: exit(), abort(), a failed assert() --------------- */
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
void __asan_handle_no_return(void);
#define PORT_ASAN 1
#endif
#endif
static _Noreturn void stop_run(void)
{
    run.stopped = true;
#ifdef PORT_ASAN
    __asan_handle_no_return(); /* as ASan's longjmp interceptor does */
#endif
    __builtin_longjmp(run.guard, 1);
}
_Noreturn void exfat_mkfs_exit(int status)
{
    exfat_mkfs_fflush(stdout); exfat_mkfs_fflush(stderr);
    (void)status;
    stop_run();
}
_Noreturn void exfat_mkfs_abort(void)
{
    exfat_mkfs_fputs("abort()\n", stderr);
    exfat_mkfs_exit(EXIT_FAILURE);
}
_Noreturn void exfat_mkfs_assert_fail(const char *expr, const char *file, int line)
{
    exfat_mkfs_fprintf(stderr, "%s:%d: assertion \"%s\" failed\n", file, line, expr);
    exfat_mkfs_exit(EXIT_FAILURE);
}

/* ---- memory (every block listed for an abandoned run) -------------------- */
static void *block_alloc(size_t size, size_t align)
{
    if (!align) align = 8;
    size_t head = sizeof(struct block) + sizeof(void *);
    if (size > UINT32_MAX - head - align) { run.nomem = true; errno = ENOMEM; return NULL; }
    uint32_t total = (uint32_t)(head + align - 1 + size);
    struct block *b = run.svc->alloc(run.svc->ctx, total);
    if (!b) { run.nomem = true; errno = ENOMEM; return NULL; }
    b->total = total; b->user = (uint32_t)size;
    b->prev = NULL; b->next = run.blocks;
    if (run.blocks) run.blocks->prev = b;
    run.blocks = b;
    uintptr_t user = ((uintptr_t)b + head + align - 1) & ~(uintptr_t)(align - 1);
    ((struct block **)user)[-1] = b;
    return (void *)user;
}
static struct block *block_of(void *p) { return ((struct block **)p)[-1]; }
static void block_release(struct block *b)
{
    if (b->prev) b->prev->next = b->next; else run.blocks = b->next;
    if (b->next) b->next->prev = b->prev;
    run.svc->free(run.svc->ctx, b, b->total);
}
void *exfat_mkfs_malloc(size_t n) { return block_alloc(n ? n : 1, 0); } /* zeroed by the bridge */
void *exfat_mkfs_calloc(size_t n, size_t s)
{
    if (s && n > SIZE_MAX / s) { run.nomem = true; errno = ENOMEM; return NULL; }
    return block_alloc(n * s ? n * s : 1, 0);
}
void exfat_mkfs_free(void *p) { if (p) block_release(block_of(p)); }
void *exfat_mkfs_realloc(void *p, size_t n)
{
    if (!p) return exfat_mkfs_malloc(n);
    if (!n) { exfat_mkfs_free(p); return NULL; }
    void *q = exfat_mkfs_malloc(n);
    if (!q) return NULL;
    uint32_t old = block_of(p)->user;
    memcpy(q, p, old < n ? old : n);
    exfat_mkfs_free(p);
    return q;
}
int exfat_mkfs_posix_memalign(void **out, size_t align, size_t n)
{
    if (!align || (align & (align - 1)) || align % sizeof(void *) || align > 4096) return EINVAL;
    void *p = block_alloc(n ? n : 1, align);
    if (!p) return ENOMEM;
    *out = p;
    return 0;
}

/* ---- strings and numbers ------------------------------------------------ */
int exfat_mkfs_strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
int exfat_mkfs_strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
    return 0;
}
char *exfat_mkfs_strerror(int e)
{
    switch (e) {
    case 0: return "Success";
    case EPERM: return "Operation not permitted";
    case ENOENT: return "No such file or directory";
    case EIO: return "Input/output error";
    case E2BIG: return "Argument list too long";
    case EBADF: return "Bad file descriptor";
    case ENOMEM: return "Cannot allocate memory";
    case EBUSY: return "Device or resource busy";
    case ENODEV: return "No such device";
    case EINVAL: return "Invalid argument";
    case ENOTTY: return "Inappropriate ioctl for device";
    case EFBIG: return "File too large";
    case ENOSPC: return "No space left on device";
    case EROFS: return "Read-only file system";
    case ERANGE: return "Numerical result out of range";
    case ENAMETOOLONG: return "File name too long";
    case ENOSYS: return "Function not implemented";
    case EOVERFLOW: return "Value too large for defined data type";
    case EILSEQ: return "Invalid or incomplete multibyte or wide character";
    case EOPNOTSUPP: return "Operation not supported";
    case ECANCELED: return "Operation canceled";
    default: return "Unknown error";
    }
}
/* C11 7.22.1.4 strtoul family: leading space, sign, base 0 prefixes. */
static unsigned long long parse_number(const char *s, char **end, int base, unsigned long long max, bool sign_ok,
                                       bool *negative)
{
    const char *p = s;
    *negative = false;
    while (*p == ' ' || (*p >= '\t' && *p <= '\r')) p++;
    if (*p == '+' || *p == '-') { *negative = *p == '-'; p++; }
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') &&
        ((p[2] >= '0' && p[2] <= '9') || (p[2] >= 'a' && p[2] <= 'f') || (p[2] >= 'A' && p[2] <= 'F'))) {
        p += 2; base = 16;
    } else if (base == 0) base = p[0] == '0' ? 8 : 10;
    if (base < 2 || base > 36) { errno = EINVAL; if (end) *end = (char *)s; return 0; }
    unsigned long long v = 0;
    bool any = false, over = false;
    for (;; p++) {
        int d = *p >= '0' && *p <= '9' ? *p - '0' : *p >= 'a' && *p <= 'z' ? *p - 'a' + 10 :
                *p >= 'A' && *p <= 'Z' ? *p - 'A' + 10 : 99;
        if (d >= base) break;
        any = true;
        if (v > (max - (unsigned)d) / (unsigned)base) over = true;
        else v = v * (unsigned)base + (unsigned)d;
    }
    if (end) *end = (char *)(any ? p : s);
    if (!any) return 0;
    if (over || (!sign_ok && *negative && v && false)) { errno = ERANGE; return max; }
    return v;
}
unsigned long long exfat_mkfs_strtoull(const char *s, char **end, int base)
{
    bool neg; unsigned long long v = parse_number(s, end, base, ULLONG_MAX, true, &neg);
    return neg ? 0 - v : v;
}
unsigned long exfat_mkfs_strtoul(const char *s, char **end, int base)
{
    bool neg; unsigned long long v = parse_number(s, end, base, ULONG_MAX, true, &neg);
    return (unsigned long)(neg ? 0 - v : v);
}
long long exfat_mkfs_strtoll(const char *s, char **end, int base)
{
    bool neg; unsigned long long v = parse_number(s, end, base, (unsigned long long)LLONG_MAX + 1, true, &neg);
    if (!neg && v > (unsigned long long)LLONG_MAX) { errno = ERANGE; return LLONG_MAX; }
    return neg ? (long long)(0 - v) : (long long)v;
}
long exfat_mkfs_strtol(const char *s, char **end, int base)
{
    bool neg; unsigned long long v = parse_number(s, end, base, (unsigned long long)LONG_MAX + 1, true, &neg);
    if (!neg && v > (unsigned long long)LONG_MAX) { errno = ERANGE; return LONG_MAX; }
    return neg ? (long)(0 - v) : (long)v;
}
char *exfat_mkfs_getenv(const char *name) { (void)name; return NULL; }

/* ---- UTF-8 locale (setlocale "C.UTF-8") ---------------------------------- */
char *exfat_mkfs_setlocale(int category, const char *locale) { (void)category; (void)locale; return "C.UTF-8"; }
/* One code point from s (RFC 3629): length, 0 for NUL, -1 if invalid. */
static int utf8_decode(const char *s, uint32_t *out)
{
    const unsigned char *p = (const unsigned char *)s;
    if (!p[0]) { *out = 0; return 0; }
    if (p[0] < 0x80) { *out = p[0]; return 1; }
    int n = p[0] >= 0xf0 && p[0] <= 0xf4 ? 4 : p[0] >= 0xe0 ? (p[0] < 0xf0 ? 3 : -1) : p[0] >= 0xc2 ? 2 : -1;
    if (n < 0) return -1;
    uint32_t c = p[0] & (0x7fu >> n);
    for (int i = 1; i < n; i++) {
        if ((p[i] & 0xc0) != 0x80) return -1;
        c = c << 6 | (p[i] & 0x3fu);
    }
    if ((n == 3 && c < 0x800) || (n == 4 && (c < 0x10000 || c > 0x10ffff)) || (c >= 0xd800 && c <= 0xdfff)) return -1;
    *out = c;
    return n;
}
size_t exfat_mkfs_mbstowcs(wchar_t *dst, const char *src, size_t n)
{
    size_t count = 0;
    for (;;) {
        uint32_t c;
        int len = utf8_decode(src, &c);
        if (len < 0) { errno = EILSEQ; return (size_t)-1; }
        if (dst && count >= n) return count;
        if (!len) { if (dst) dst[count] = 0; return count; }
        if (dst) dst[count] = (wchar_t)c;
        count++; src += len;
    }
}
size_t exfat_mkfs_wcrtomb(char *s, wchar_t w, mbstate_t *ps)
{
    (void)ps;
    if (!s) return 1;
    uint32_t c = (uint32_t)w;
    if (c < 0x80) { s[0] = (char)c; return 1; }
    if (c < 0x800) { s[0] = (char)(0xc0 | c >> 6); s[1] = (char)(0x80 | (c & 0x3f)); return 2; }
    if (c >= 0xd800 && c <= 0xdfff) { errno = EILSEQ; return (size_t)-1; }
    if (c < 0x10000) { s[0] = (char)(0xe0 | c >> 12); s[1] = (char)(0x80 | (c >> 6 & 0x3f)); s[2] = (char)(0x80 | (c & 0x3f)); return 3; }
    if (c > 0x10ffff) { errno = EILSEQ; return (size_t)-1; }
    s[0] = (char)(0xf0 | c >> 18); s[1] = (char)(0x80 | (c >> 12 & 0x3f));
    s[2] = (char)(0x80 | (c >> 6 & 0x3f)); s[3] = (char)(0x80 | (c & 0x3f));
    return 4;
}

/* ---- formatted output (C11 7.21.6.1: flags - 0 + space #, width and
 * precision with *, hh h l ll z j t, d i u o x X c s p %) -------------- */
struct sink { char *buf; size_t size, len; };
static void sink_put(struct sink *o, char c) { if (o->len + 1 < o->size) o->buf[o->len] = c; o->len++; }
static void sink_pad(struct sink *o, char c, int n) { while (n-- > 0) sink_put(o, c); }
int exfat_mkfs_vsnprintf(char *buf, size_t size, const char *f, va_list ap)
{
    struct sink o = { buf, size, 0 };
    for (; *f; f++) {
        if (*f != '%') { sink_put(&o, *f); continue; }
        bool left = false, zero = false, plus = false, space = false, alt = false;
        for (;; f++) {
            if (f[1] == '-') left = true; else if (f[1] == '0') zero = true; else if (f[1] == '+') plus = true;
            else if (f[1] == ' ') space = true; else if (f[1] == '#') alt = true; else break;
        }
        f++;
        int width = 0, prec = -1;
        if (*f == '*') { width = va_arg(ap, int); if (width < 0) { left = true; width = -width; } f++; }
        else while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            f++; prec = 0;
            if (*f == '*') { prec = va_arg(ap, int); f++; if (prec < 0) prec = -1; }
            else while (*f >= '0' && *f <= '9') prec = prec * 10 + (*f++ - '0');
        }
        int lng = 0; /* 1 long, 2 long long, 3 size_t, 4 intmax, 5 ptrdiff, -1 short, -2 char */
        if (*f == 'h') { lng = -1; if (f[1] == 'h') { lng = -2; f++; } f++; }
        else if (*f == 'l') { lng = 1; if (f[1] == 'l') { lng = 2; f++; } f++; }
        else if (*f == 'z') { lng = 3; f++; }
        else if (*f == 'j') { lng = 4; f++; }
        else if (*f == 't') { lng = 5; f++; }
        else if (*f == 'L') { lng = 2; f++; }
        char conv = *f;
        if (!conv) break;
        if (conv == '%') { sink_put(&o, '%'); continue; }
        if (conv == 'c') {
            if (!left) sink_pad(&o, ' ', width - 1);
            sink_put(&o, (char)va_arg(ap, int));
            if (left) sink_pad(&o, ' ', width - 1);
            continue;
        }
        if (conv == 's') {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int n = 0;
            while ((prec < 0 || n < prec) && s[n]) n++;
            if (!left) sink_pad(&o, ' ', width - n);
            for (int i = 0; i < n; i++) sink_put(&o, s[i]);
            if (left) sink_pad(&o, ' ', width - n);
            continue;
        }
        unsigned base = conv == 'o' ? 8 : (conv == 'x' || conv == 'X' || conv == 'p') ? 16 : 10;
        bool is_signed = conv == 'd' || conv == 'i', neg = false;
        unsigned long long v;
        if (conv == 'p') { v = (uintptr_t)va_arg(ap, void *); alt = true; }
        else if (is_signed) {
            long long s = lng == 2 ? va_arg(ap, long long) : lng == 1 ? va_arg(ap, long) :
                          lng == 3 || lng == 5 ? (long long)va_arg(ap, ssize_t) : lng == 4 ? va_arg(ap, long long) :
                          lng == -1 ? (short)va_arg(ap, int) : lng == -2 ? (signed char)va_arg(ap, int) : va_arg(ap, int);
            neg = s < 0; v = neg ? 0 - (unsigned long long)s : (unsigned long long)s;
        } else if (conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X') {
            v = lng == 2 ? va_arg(ap, unsigned long long) : lng == 1 ? va_arg(ap, unsigned long) :
                lng == 3 ? va_arg(ap, size_t) : lng == 4 ? va_arg(ap, unsigned long long) :
                lng == 5 ? (unsigned long long)va_arg(ap, ssize_t) :
                lng == -1 ? (unsigned short)va_arg(ap, unsigned) : lng == -2 ? (unsigned char)va_arg(ap, unsigned) :
                va_arg(ap, unsigned);
        } else { sink_put(&o, '%'); sink_put(&o, conv); continue; }
        char digits[32]; int n = 0;
        const char *set = conv == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
        if (v || prec != 0) do { digits[n++] = set[v % base]; v /= base; } while (v && n < (int)sizeof(digits));
        const char *prefix = neg ? "-" : plus && is_signed ? "+" : space && is_signed ? " " : "";
        const char *radix = alt && base == 16 && (n || conv == 'p') ? (conv == 'X' ? "0X" : "0x") : alt && base == 8 ? "0" : "";
        int body = n > prec ? n : prec, len = body + (int)strlen(prefix) + (int)strlen(radix);
        if (!left && !(zero && prec < 0)) sink_pad(&o, ' ', width - len);
        for (const char *p = prefix; *p; p++) sink_put(&o, *p);
        for (const char *p = radix; *p; p++) sink_put(&o, *p);
        if (!left && zero && prec < 0) sink_pad(&o, '0', width - len);
        sink_pad(&o, '0', body - n);
        while (n) sink_put(&o, digits[--n]);
        if (left) sink_pad(&o, ' ', width - len);
    }
    if (size) buf[o.len < size ? o.len : size - 1] = 0;
    return (int)o.len;
}
int exfat_mkfs_snprintf(char *buf, size_t size, const char *f, ...)
{
    va_list ap; va_start(ap, f);
    int n = exfat_mkfs_vsnprintf(buf, size, f, ap);
    va_end(ap);
    return n;
}
static void file_emit(FILE *s)
{
    s->line[s->len < LINE_BYTES ? s->len : LINE_BYTES - 1] = 0;
    if (s->len && run.svc && run.svc->log) run.svc->log(run.svc->ctx, s->line);
    s->len = 0;
}
int exfat_mkfs_fputs(const char *text, FILE *s)
{
    if (s != stdout && s != stderr) { errno = EBADF; return EOF; }
    for (; *text; text++) {
        if (*text == '\n') { file_emit(s); continue; }
        if (s->len < LINE_BYTES - 1) s->line[s->len++] = *text;
    }
    return 0;
}
int exfat_mkfs_vfprintf(FILE *s, const char *f, va_list ap)
{
    static char text[512];
    int n = exfat_mkfs_vsnprintf(text, sizeof(text), f, ap);
    return exfat_mkfs_fputs(text, s) ? -1 : n;
}
int exfat_mkfs_fprintf(FILE *s, const char *f, ...)
{
    va_list ap; va_start(ap, f);
    int n = exfat_mkfs_vfprintf(s, f, ap);
    va_end(ap);
    return n;
}
int exfat_mkfs_printf(const char *f, ...)
{
    va_list ap; va_start(ap, f);
    int n = exfat_mkfs_vfprintf(stdout, f, ap);
    va_end(ap);
    return n;
}
int exfat_mkfs_fflush(FILE *s) { if (s == stdout || s == stderr) file_emit(s); return 0; }

/* ---- the device and its sysfs directory ---------------------------------- */
static struct port_fd *fd_get(int fd)
{
    return fd >= 3 && fd < PORT_FDS && run.fds[fd].kind != FD_FREE ? &run.fds[fd] : NULL;
}
static int fd_new(enum fd_kind kind, int flags)
{
    for (int fd = 3; fd < PORT_FDS; fd++) if (run.fds[fd].kind == FD_FREE) {
        run.fds[fd] = (struct port_fd){ kind, flags, 0, "" };
        return fd;
    }
    errno = EMFILE;
    return -1;
}
static dev_t device_number(void) { return makedev(DEVICE_MAJOR, run.req->partition ? 1u : 0u); }
static bool sysdir_path(const char *path)
{
    char want[40];
    exfat_mkfs_snprintf(want, sizeof(want), "/sys/dev/block/%u:%u", major(device_number()), minor(device_number()));
    size_t n = strlen(want);
    return !exfat_mkfs_strncmp(path, want, n) && (!path[n] || (path[n] == '/' && !path[n + 1]));
}
int exfat_mkfs_open(const char *path, int flags, ...)
{
    if (!exfat_mkfs_strcmp(path, DEVICE_PATH)) return fd_new(FD_DEVICE, flags);
    if (sysdir_path(path) && (flags & O_DIRECTORY)) return fd_new(FD_SYSDIR, flags);
    errno = ENOENT; /* /dev/urandom, /dev/zero and anything else */
    return -1;
}
/* Linux v6.12 block/genhd.c and block/partitions/core.c: a partition's
 * directory has start, partition and alignment_offset, no device link and
 * no slaves; a disk's has removable, alignment_offset, device and slaves. */
int exfat_mkfs_openat(int dirfd, const char *name, int flags, ...)
{
    struct port_fd *dir = fd_get(dirfd);
    if (!dir || dir->kind != FD_SYSDIR) { errno = dir ? ENOTDIR : EBADF; return -1; }
    const struct exfat_mkfs_request *r = run.req;
    char text[24];
    if (!exfat_mkfs_strcmp(name, "slaves") && !r->partition) {
        if (!(flags & O_DIRECTORY)) { errno = EISDIR; return -1; }
        return fd_new(FD_SLAVES, flags);
    }
    if (r->partition && !exfat_mkfs_strcmp(name, "start"))
        exfat_mkfs_snprintf(text, sizeof(text), "%llu\n", (unsigned long long)(r->start_bytes / 512));
    else if (r->partition && !exfat_mkfs_strcmp(name, "partition")) exfat_mkfs_snprintf(text, sizeof(text), "1\n");
    else if (!r->partition && !exfat_mkfs_strcmp(name, "removable"))
        exfat_mkfs_snprintf(text, sizeof(text), "%u\n", r->removable ? 1u : 0u);
    else if (!exfat_mkfs_strcmp(name, "alignment_offset")) exfat_mkfs_snprintf(text, sizeof(text), "0\n");
    else { errno = ENOENT; return -1; }
    if (flags & O_DIRECTORY) { errno = ENOTDIR; return -1; }
    int fd = fd_new(FD_ATTR, flags);
    if (fd >= 0) memcpy(run.fds[fd].text, text, sizeof(text));
    return fd;
}
int exfat_mkfs_fstatat(int dirfd, const char *name, struct stat *st, int flags)
{
    (void)flags;
    struct port_fd *dir = fd_get(dirfd);
    if (!dir || dir->kind != FD_SYSDIR) { errno = EBADF; return -1; }
    memset(st, 0, sizeof(*st));
    if (!run.req->partition && !exfat_mkfs_strcmp(name, "device")) { st->st_mode = S_IFLNK | 0777; return 0; }
    if (!run.req->partition && !exfat_mkfs_strcmp(name, "slaves")) { st->st_mode = S_IFDIR | 0755; return 0; }
    errno = ENOENT;
    return -1;
}
int exfat_mkfs_close(int fd)
{
    struct port_fd *f = fd_get(fd);
    if (!f) { errno = EBADF; return -1; }
    f->kind = FD_FREE;
    return 0;
}
static bool device_range(struct port_fd *f, size_t n, off_t offset)
{
    if (!f || f->kind != FD_DEVICE) { errno = EBADF; return false; }
    if (offset < 0) { errno = EINVAL; return false; }
    if ((uint64_t)offset > run.req->bytes || n > run.req->bytes - (uint64_t)offset) { errno = ENOSPC; return false; }
    return true;
}
static int service_failed(int e)
{
    if (!run.io_error) run.io_error = e;
    errno = EIO;
    return -1;
}
ssize_t exfat_mkfs_pread(int fd, void *buf, size_t n, off_t offset)
{
    if (!device_range(fd_get(fd), n, offset)) return -1;
    for (size_t done = 0; done < n;) {
        uint32_t step = n - done > (1u << 30) ? 1u << 30 : (uint32_t)(n - done);
        int e = run.svc->read(run.svc->ctx, (uint64_t)offset + done, (char *)buf + done, step);
        if (e) return service_failed(e);
        done += step;
    }
    return (ssize_t)n;
}
ssize_t exfat_mkfs_pwrite(int fd, const void *buf, size_t n, off_t offset)
{
    if (!device_range(fd_get(fd), n, offset)) return -1;
    for (size_t done = 0; done < n;) {
        uint32_t step = n - done > (1u << 30) ? 1u << 30 : (uint32_t)(n - done);
        int e = run.svc->write(run.svc->ctx, (uint64_t)offset + done, (const char *)buf + done, step);
        if (e) return service_failed(e);
        done += step;
    }
    return (ssize_t)n;
}
ssize_t exfat_mkfs_read(int fd, void *buf, size_t n)
{
    struct port_fd *f = fd_get(fd);
    if (!f || f->kind != FD_ATTR) { errno = f ? EINVAL : EBADF; return -1; }
    size_t have = strlen(f->text) - f->pos, k = n < have ? n : have;
    memcpy(buf, f->text + f->pos, k);
    f->pos += (unsigned)k;
    return (ssize_t)k;
}
ssize_t exfat_mkfs_write(int fd, const void *buf, size_t n)
{
    (void)buf; (void)n;
    errno = fd_get(fd) ? ESPIPE : EBADF; /* every device write of mkfs.exfat has an offset */
    return -1;
}
off_t exfat_mkfs_lseek(int fd, off_t offset, int whence)
{
    struct port_fd *f = fd_get(fd);
    if (!f || f->kind != FD_DEVICE) { errno = f ? ESPIPE : EBADF; return -1; }
    off_t base = whence == SEEK_END ? (off_t)run.req->bytes : whence == SEEK_SET ? 0 : -1;
    if (base < 0 || base + offset < 0) { errno = EINVAL; return -1; }
    return base + offset;
}
int exfat_mkfs_fsync(int fd)
{
    struct port_fd *f = fd_get(fd);
    if (!f || f->kind != FD_DEVICE) { errno = f ? EINVAL : EBADF; return -1; }
    int e = run.svc->flush(run.svc->ctx);
    return e ? service_failed(e) : 0;
}
int exfat_mkfs_fstat(int fd, struct stat *st)
{
    struct port_fd *f = fd_get(fd);
    if (!f) { errno = EBADF; return -1; }
    memset(st, 0, sizeof(*st));
    if (f->kind == FD_DEVICE) { st->st_mode = S_IFBLK | 0660; st->st_rdev = device_number(); }
    else st->st_mode = f->kind == FD_ATTR ? S_IFREG | 0444 : S_IFDIR | 0755;
    return 0;
}
int exfat_mkfs_ioctl(int fd, unsigned long request, ...)
{
    struct port_fd *f = fd_get(fd);
    if (!f || f->kind != FD_DEVICE) { errno = f ? ENOTTY : EBADF; return -1; }
    va_list ap; va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    switch (request) {
    case BLKSSZGET: *(int *)arg = (int)run.req->sector_size; return 0;
    case BLKGETSIZE64: *(uint64_t *)arg = run.req->bytes; return 0;
    case BLKDISCARD: case BLKSECDISCARD: case BLKZEROOUT: errno = EOPNOTSUPP; return -1;
    default: errno = ENOTTY; return -1;
    }
}
int exfat_mkfs_fcntl(int fd, int cmd, ...)
{
    struct port_fd *f = fd_get(fd);
    if (!f) { errno = EBADF; return -1; }
    if (cmd == F_GETFL) return f->flags;
    if (cmd == F_SETFL) {
        va_list ap; va_start(ap, cmd);
        f->flags = va_arg(ap, int);
        va_end(ap);
        return 0;
    }
    errno = EINVAL;
    return -1;
}
int exfat_mkfs_isatty(int fd) { errno = fd >= 0 && fd < 3 ? ENOTTY : EBADF; return 0; }
pid_t exfat_mkfs_getpid(void) { return 1; }
pid_t exfat_mkfs_getpgrp(void) { return 1; }
FILE *exfat_mkfs_fdopen(int fd, const char *mode)
{
    (void)mode;
    struct port_fd *f = fd_get(fd);
    if (!f || f->kind != FD_ATTR) { errno = f ? EINVAL : EBADF; return NULL; }
    for (unsigned i = 0; i < 2; i++) if (!run.files[i].fd) { run.files[i] = (FILE){ fd, 0, "" }; return &run.files[i]; }
    errno = EMFILE;
    return NULL;
}
int exfat_mkfs_fclose(FILE *s)
{
    if (s < run.files || s >= run.files + 2 || !s->fd) { errno = EBADF; return EOF; }
    int r = exfat_mkfs_close(s->fd);
    s->fd = 0;
    return r ? EOF : 0;
}
/* The one conversion mkfs.exfat scans (exfat_read_textfile_ull): "%llu". */
int exfat_mkfs_fscanf(FILE *s, const char *f, ...)
{
    if (s < run.files || s >= run.files + 2 || !s->fd || exfat_mkfs_strcmp(f, "%llu")) { errno = EINVAL; return EOF; }
    struct port_fd *pf = fd_get(s->fd);
    if (!pf) { errno = EBADF; return EOF; }
    const char *text = pf->text + pf->pos;
    char *end;
    int saved = errno;
    errno = 0;
    unsigned long long v = exfat_mkfs_strtoull(text, &end, 10);
    if (end == text) { errno = saved; return *text ? 0 : EOF; }
    if (errno) return 0;
    errno = saved;
    pf->pos += (unsigned)(end - text);
    va_list ap; va_start(ap, f);
    *va_arg(ap, unsigned long long *) = v;
    va_end(ap);
    return 1;
}
DIR *exfat_mkfs_fdopendir(int fd)
{
    struct port_fd *f = fd_get(fd);
    if (!f || (f->kind != FD_SYSDIR && f->kind != FD_SLAVES)) { errno = f ? ENOTDIR : EBADF; return NULL; }
    for (unsigned i = 0; i < 2; i++) if (!run.dirs[i].fd) { run.dirs[i] = (DIR){ fd, 0, { 0, "" } }; return &run.dirs[i]; }
    errno = EMFILE;
    return NULL;
}
/* An empty directory ("slaves" of a disk that is no holder's): . and .. */
struct dirent *exfat_mkfs_readdir(DIR *d)
{
    if (!d || !d->fd || d->next >= 2) return NULL;
    memcpy(d->entry.d_name, d->next ? ".." : ".", d->next ? 3 : 2);
    d->entry.d_ino = ++d->next;
    return &d->entry;
}
int exfat_mkfs_closedir(DIR *d)
{
    if (d < run.dirs || d >= run.dirs + 2 || !d->fd) { errno = EBADF; return -1; }
    int r = exfat_mkfs_close(d->fd);
    d->fd = 0;
    return r;
}

/* ---- libblkid probe: nothing detected (blkid.h) -------------------------- */
static int probe_object;
blkid_probe exfat_mkfs_blkid_new_probe_from_filename(const char *name)
{ return exfat_mkfs_strcmp(name, DEVICE_PATH) ? NULL : (blkid_probe)(void *)&probe_object; }
int exfat_mkfs_blkid_probe_enable_superblocks(blkid_probe p, int on) { (void)p; (void)on; return 0; }
int exfat_mkfs_blkid_probe_set_superblocks_flags(blkid_probe p, int flags) { (void)p; (void)flags; return 0; }
int exfat_mkfs_blkid_probe_enable_partitions(blkid_probe p, int on) { (void)p; (void)on; return 0; }
int exfat_mkfs_blkid_do_safeprobe(blkid_probe p) { (void)p; return 1; }
int exfat_mkfs_blkid_probe_lookup_value(blkid_probe p, const char *name, const char **data, size_t *len)
{ (void)p; (void)name; (void)data; (void)len; return -1; }
void exfat_mkfs_blkid_free_probe(blkid_probe p) { (void)p; }

/* ---- time and system ------------------------------------------------------- */
int exfat_mkfs_clock_gettime(clockid_t id, struct timespec *ts)
{
    if (id != CLOCK_REALTIME && id != CLOCK_MONOTONIC) { errno = EINVAL; return -1; }
    uint64_t ns = run.svc->clock_ns(run.svc->ctx, id == CLOCK_MONOTONIC);
    ts->tv_sec = (time_t)(ns / 1000000000u);
    ts->tv_nsec = (long)(ns % 1000000000u);
    return 0;
}
time_t exfat_mkfs_time(time_t *t)
{
    struct timespec ts;
    exfat_mkfs_clock_gettime(CLOCK_REALTIME, &ts);
    if (t) *t = ts.tv_sec;
    return ts.tv_sec;
}
/* Civil date from days since 1970-01-01 (proleptic Gregorian, UTC). */
struct tm *exfat_mkfs_gmtime_r(const time_t *t, struct tm *tm)
{
    long long s = *t, days = s / 86400, rem = s % 86400;
    if (rem < 0) { rem += 86400; days--; }
    tm->tm_hour = (int)(rem / 3600); tm->tm_min = (int)(rem % 3600 / 60); tm->tm_sec = (int)(rem % 60);
    tm->tm_wday = (int)((days % 7 + 11) % 7); /* 1970-01-01 was a Thursday */
    long long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    long long doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = yoe + era * 400, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    long long d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    tm->tm_year = (int)(y - 1900); tm->tm_mon = (int)(m - 1); tm->tm_mday = (int)d;
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    static const short before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    tm->tm_yday = before[m - 1] + (int)d - 1 + (leap && m > 2);
    tm->tm_isdst = 0;
    return tm;
}
int exfat_mkfs_uname(struct utsname *u)
{
    memset(u, 0, sizeof(*u));
    memcpy(u->sysname, "Linux", 6);
    memcpy(u->nodename, "ciukios", 8);
    memcpy(u->release, "6.12.0", 7);
    memcpy(u->version, "CiukiOS", 8);
    memcpy(u->machine, "i686", 5);
    return 0;
}

/* ---- getopt_long (glibc posix/getopt.c behaviour for the bridge's argv:
 * options first, the operand last, so no permutation is needed) --------- */
static int getopt_next; /* position inside a cluster of short options */
int exfat_mkfs_getopt_long(int argc, char *const *argv, const char *shortopts, const struct option *longopts, int *index)
{
    exfat_mkfs_optarg = NULL;
    if (shortopts[0] == '+' || shortopts[0] == '-') shortopts++;
    bool colon = shortopts[0] == ':';
    if (!getopt_next) {
        if (exfat_mkfs_optind >= argc || !argv[exfat_mkfs_optind]) return -1;
        const char *a = argv[exfat_mkfs_optind];
        if (a[0] != '-' || !a[1]) return -1;
        if (a[1] == '-' && !a[2]) { exfat_mkfs_optind++; return -1; }
        if (a[1] == '-') {
            const char *name = a + 2, *eq = name;
            while (*eq && *eq != '=') eq++;
            size_t len = (size_t)(eq - name);
            const struct option *hit = NULL;
            int hits = 0, at = 0;
            for (int i = 0; longopts && longopts[i].name; i++) {
                if (exfat_mkfs_strncmp(longopts[i].name, name, len)) continue;
                if (strlen(longopts[i].name) == len) { hit = &longopts[i]; at = i; hits = 1; break; }
                if (!hit) { hit = &longopts[i]; at = i; }
                hits++;
            }
            exfat_mkfs_optind++;
            if (!hit || hits > 1) { exfat_mkfs_optopt = 0; return '?'; }
            if (*eq) {
                if (hit->has_arg == no_argument) { exfat_mkfs_optopt = hit->val; return '?'; }
                exfat_mkfs_optarg = (char *)eq + 1;
            } else if (hit->has_arg == required_argument) {
                if (exfat_mkfs_optind >= argc) { exfat_mkfs_optopt = hit->val; return colon ? ':' : '?'; }
                exfat_mkfs_optarg = argv[exfat_mkfs_optind++];
            }
            if (index) *index = at;
            if (hit->flag) { *hit->flag = hit->val; return 0; }
            return hit->val;
        }
        getopt_next = 1;
    }
    const char *a = argv[exfat_mkfs_optind];
    char c = a[getopt_next++];
    const char *spec = shortopts;
    while (*spec && *spec != c) spec++;
    bool last = !a[getopt_next];
    if (!*spec || c == ':') {
        exfat_mkfs_optopt = c;
        if (last) { exfat_mkfs_optind++; getopt_next = 0; }
        return '?';
    }
    if (spec[1] == ':') {
        if (!last) exfat_mkfs_optarg = (char *)a + getopt_next;
        else if (spec[2] != ':') {
            if (exfat_mkfs_optind + 1 >= argc) {
                exfat_mkfs_optind++; getopt_next = 0; exfat_mkfs_optopt = c;
                return colon ? ':' : '?';
            }
            exfat_mkfs_optarg = argv[++exfat_mkfs_optind];
        }
        exfat_mkfs_optind++; getopt_next = 0;
        return c;
    }
    if (last) { exfat_mkfs_optind++; getopt_next = 0; }
    return c;
}

/* ---- the bridge ----------------------------------------------------------- */
uint32_t exfat_mkfs_leaked_blocks(void) { return run.leaked; }
int exfat_mkfs_run(const struct exfat_mkfs_request *req, const struct exfat_mkfs_services *svc)
{
    if (!req || !svc || !svc->alloc || !svc->free || !svc->read || !svc->write || !svc->flush || !svc->clock_ns)
        return -EINVAL;
    unsigned bps = req->sector_size;
    if (bps < 512 || bps > 4096 || (bps & (bps - 1)) || !req->bytes || req->bytes % bps || req->start_bytes % 512 ||
        (req->label && strlen(req->label) > EXFAT_MKFS_LABEL_MAX))
        return -EINVAL;
    if (run.active) return -EBUSY;
    memset(&run, 0, sizeof(run));
    run.active = true; run.req = req; run.svc = svc;
    /* A new process: the program's statics at their initial values. */
    memset(&finfo, 0, sizeof(finfo));
    print_level = EXFAT_INFO;
    exfat_mkfs_optind = 1; exfat_mkfs_opterr = 1; exfat_mkfs_optopt = '?'; exfat_mkfs_optarg = NULL;
    getopt_next = 0; errno = 0;
    exfat_mkfs_stdout.len = exfat_mkfs_stderr.len = 0;

    static char serial[16], label[EXFAT_MKFS_LABEL_MAX + 1], device[] = DEVICE_PATH;
    static char a0[] = "mkfs.exfat", a1[] = "-q", a2[] = "-F", a3[] = "-P", a4[] = "none", a5[] = "-i", a6[] = "-L";
    exfat_mkfs_snprintf(serial, sizeof(serial), "%u", req->serial);
    char *argv[12];
    int argc = 0;
    argv[argc++] = a0; argv[argc++] = a1; argv[argc++] = a2; argv[argc++] = a3; argv[argc++] = a4;
    argv[argc++] = a5; argv[argc++] = serial;
    if (req->label && req->label[0]) {
        memcpy(label, req->label, strlen(req->label) + 1);
        argv[argc++] = a6; argv[argc++] = label;
    }
    argv[argc++] = device;
    argv[argc] = NULL;

    int status = EXIT_FAILURE;
    if (!__builtin_setjmp(run.guard)) status = exfat_mkfs_main(argc, argv);
    exfat_mkfs_fflush(stdout); exfat_mkfs_fflush(stderr);
    uint32_t leaked = 0;
    while (run.blocks) { leaked++; block_release(run.blocks); }
    int result = status == EXIT_SUCCESS && !run.stopped ? 0 : run.io_error ? run.io_error : run.nomem ? -ENOMEM :
                 run.stopped ? -EIO : -EINVAL;
    memset(&run, 0, sizeof(run));
    run.leaked = leaked;
    return result;
}
