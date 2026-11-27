/* ziptool.c -- host test driver for sdk/libzip (ciukizip).  Driven by test_zip.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "ciukizip.h"

static ciukizip_limits lim;
static size_t bufcap = (size_t)1 << 20;
static const char *password;
static int use_cb, stream_output;
static uint64_t sink_bytes;
static int sink_fail;
static int sink_write(void *ctx, const void *buf, size_t len)
{
    (void)ctx; (void)buf;
    if (sink_fail) return -1;
    sink_bytes += len; return 0;
}
static long fail_after = -1;
static const char *outdir;

typedef struct { FILE *f; long reads; } filectx;

static int cb_read(void *ctx, uint64_t off, void *buf, size_t len)
{
    filectx *c = (filectx *)ctx;
    if (fail_after >= 0 && c->reads++ >= fail_after)
        return 1;
    if (fseek(c->f, (long)off, SEEK_SET) != 0)
        return 1;
    return fread(buf, 1, len, c->f) == len ? 0 : 1;
}

static unsigned char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *p;
    long sz;
    if (!f) { perror(path); exit(2); }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    p = (unsigned char *)malloc(sz ? (size_t)sz : 1);
    if (fread(p, 1, (size_t)sz, f) != (size_t)sz) { perror("read"); exit(2); }
    fclose(f);
    *n = (size_t)sz;
    return p;
}

static void hexprint(const char *s)
{
    if (!*s) { printf("-"); return; }
    for (; *s; s++)
        printf("%02x", (unsigned char)*s);
}

static int dump(const char *path)
{
    size_t n;
    unsigned char *data = NULL;
    ciukizip *z;
    ciukizip_entry e;
    filectx fc;
    unsigned char *buf = (unsigned char *)malloc(bufcap ? bufcap : 1);
    int rc, idx = 0;
    uint64_t cnt = 0;
    char cm[300];
    size_t cl = 0;

    if (use_cb) {
        ciukizip_source s;
        fc.f = fopen(path, "rb");
        fc.reads = 0;
        if (!fc.f) { perror(path); return 2; }
        fseek(fc.f, 0, SEEK_END);
        s.size = (uint64_t)ftell(fc.f);
        s.read = cb_read;
        s.ctx = &fc;
        rc = ciukizip_open(&z, &s, &lim);
    } else {
        data = slurp(path, &n);
        rc = ciukizip_open_mem(&z, data, n, &lim);
    }
    printf("OPEN %d\n", rc);
    if (rc != CIUKIZIP_OK) {
        if (use_cb)
            fclose(fc.f);
        free(buf);
        free(data);
        return 0;
    }
    ciukizip_entry_count(z, &cnt);
    printf("COUNT %llu\n", (unsigned long long)cnt);
    rc = ciukizip_comment(z, cm, sizeof(cm), &cl);
    printf("COMMENT %d %zu ", rc, cl);
    hexprint(cm);
    printf("\n");

    rc = ciukizip_first(z, &e);
    while (rc != CIUKIZIP_E_END) {
        size_t len = 0;
        int xr;
        if (rc != CIUKIZIP_OK && rc != CIUKIZIP_E_UNSAFE_NAME && rc != CIUKIZIP_E_LIMIT) {
            printf("STEP %d\n", rc);
            break;
        }
        printf("ENT %d %d ", idx, rc);
        hexprint(e.name);
        printf(" %u %u %llu %llu %08x %d %d %d %d-%d-%d %d:%d:%d %08x\n", e.method, e.flags,
               (unsigned long long)e.compressed_size, (unsigned long long)e.uncompressed_size,
               e.crc32, e.is_dir, e.name_safe, e.encrypted, e.year, e.mon, e.mday, e.hour,
               e.min, e.sec, e.external_attr);
        if (rc != CIUKIZIP_E_LIMIT) {
            if (stream_output) {
                uint64_t got = 0; sink_bytes = 0;
                xr = ciukizip_extract_stream(z, password, sink_write, NULL, &got);
                if (xr == CIUKIZIP_OK && got != sink_bytes) abort();
                len = (size_t)got;
            } else xr = ciukizip_extract(z, password, buf, bufcap, &len);
            printf("EXT %d %d %zu\n", idx, xr, len);
            if (xr == CIUKIZIP_OK && outdir && !stream_output) {
                char p[1024];
                FILE *o;
                snprintf(p, sizeof(p), "%s/%d.bin", outdir, idx);
                o = fopen(p, "wb");
                if (o) { fwrite(buf, 1, len, o); fclose(o); }
            }
        }
        idx++;
        rc = ciukizip_next(z, &e);
    }
    ciukizip_close(z);
    if (use_cb)
        fclose(fc.f);
    free(buf);
    free(data);
    return 0;
}

static int locate_cmd(const char *path, const char *name, int cs)
{
    size_t n, len = 0;
    unsigned char *data = slurp(path, &n);
    ciukizip *z;
    ciukizip_entry e;
    unsigned char *buf = (unsigned char *)malloc(bufcap);
    int rc = ciukizip_open_mem(&z, data, n, &lim);
    if (rc != CIUKIZIP_OK) {
        printf("OPEN %d\n", rc);
        free(buf);
        free(data);
        return 0;
    }
    rc = ciukizip_locate(z, name, cs, &e);
    printf("LOCATE %d ", rc);
    hexprint(e.name);
    printf("\n");
    if (rc == CIUKIZIP_OK) {
        rc = ciukizip_extract(z, password, buf, bufcap, &len);
        printf("EXT %d %zu\n", rc, len);
    }
    /* a failed locate leaves the previous current entry in place */
    rc = ciukizip_locate(z, "no/such/entry", 1, &e);
    printf("MISS %d\n", rc);
    ciukizip_close(z);
    free(buf);
    free(data);
    return 0;
}

/* Exercise the library on a possibly damaged buffer.  Must not crash or hang. */
static int fuzz_one(const unsigned char *d, size_t n, unsigned char *buf, size_t cap)
{
    ciukizip *z;
    ciukizip_entry e;
    int rc, steps = 0, opened = 0;
    uint64_t cnt = 0;
    char cm[64];
    size_t cl;
    size_t out;
    ciukizip_limits fl;

    memset(&fl, 0, sizeof(fl));
    fl.max_entries = 1000;
    if (ciukizip_open_mem(&z, d, n, &fl) != CIUKIZIP_OK)
        return 0;
    opened = 1;
    ciukizip_entry_count(z, &cnt);
    ciukizip_comment(z, cm, sizeof(cm), &cl);
    rc = ciukizip_first(z, &e);
    while (rc != CIUKIZIP_E_END && steps < 2000) {
        if (rc == CIUKIZIP_OK || rc == CIUKIZIP_E_UNSAFE_NAME || rc == CIUKIZIP_E_LIMIT) {
            (void)ciukizip_extract(z, "pw", buf, cap, &out);
            (void)ciukizip_extract(z, NULL, buf, cap, &out);
        } else {
            break;
        }
        steps++;
        rc = ciukizip_next(z, &e);
    }
    (void)ciukizip_locate(z, "a.txt", 0, &e);
    ciukizip_close(z);
    return opened;
}

static int fuzz_cmd(const char *path)
{
    size_t n, i, cap = (size_t)1 << 20;
    unsigned char *data = slurp(path, &n);
    unsigned char *buf = (unsigned char *)malloc(cap);
    unsigned char *tmp = (unsigned char *)malloc(n + 1);
    long opened_prefix = 0, opened_flip = 0, flips = 0;
    int x;
    static const unsigned char masks[] = { 0xff, 0x01, 0x80 };

    for (i = 0; i <= n; i++) {
        memcpy(tmp, data, i);
        opened_prefix += fuzz_one(tmp, i, buf, cap);
    }
    for (x = 0; x < 3; x++)
        for (i = 0; i < n; i++) {
            memcpy(tmp, data, n);
            tmp[i] ^= masks[x];
            opened_flip += fuzz_one(tmp, n, buf, cap);
            flips++;
        }
    printf("FUZZ size=%zu prefixes=%zu opened_prefix=%ld flips=%ld opened_flip=%ld\n", n, n + 1,
           opened_prefix, flips, opened_flip);
    free(tmp);
    free(buf);
    free(data);
    return 0;
}

int main(int argc, char **argv)
{
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1]) {
        char o = argv[i][1];
        if (o == 'S') { stream_output = 1; i++; continue; }
        if (o == 'W') { stream_output = 1; sink_fail = 1; i++; continue; }
        if (o == 'u') { lim.allow_unsafe_names = 1; i++; continue; }
        if (o == 'c') { use_cb = 1; i++; continue; }
        if (i + 1 >= argc) break;
        switch (o) {
        case 'e': lim.max_entries = (uint32_t)strtoul(argv[i + 1], 0, 10); break;
        case 's': lim.max_entry_size = strtoull(argv[i + 1], 0, 10); break;
        case 't': lim.max_total_size = strtoull(argv[i + 1], 0, 10); break;
        case 'r': lim.max_ratio = (uint32_t)strtoul(argv[i + 1], 0, 10); break;
        case 'b': bufcap = (size_t)strtoull(argv[i + 1], 0, 10); break;
        case 'p': password = argv[i + 1]; break;
        case 'f': fail_after = atol(argv[i + 1]); break;
        case 'o': outdir = argv[i + 1]; break;
        default: fprintf(stderr, "bad option %s\n", argv[i]); return 2;
        }
        i += 2;
    }
    if (i >= argc) { fprintf(stderr, "usage\n"); return 2; }
    if (!strcmp(argv[i], "dump") && i + 1 < argc) return dump(argv[i + 1]);
    if (!strcmp(argv[i], "fuzz") && i + 1 < argc) return fuzz_cmd(argv[i + 1]);
    if (!strcmp(argv[i], "locate") && i + 3 < argc)
        return locate_cmd(argv[i + 1], argv[i + 2], atoi(argv[i + 3]));
    if (!strcmp(argv[i], "safe") && i + 1 < argc) {
        printf("%d\n", ciukizip_safe_name(argv[i + 1]));
        return 0;
    }
    fprintf(stderr, "usage\n");
    return 2;
}
