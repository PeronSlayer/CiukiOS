/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-inst-dxredist: host driver of sdk/win32/ldr/dxredist.c over POSIX files.
 *   dxredist_test install <source-dir> <system-dir> [protected-name]
 *   dxredist_test wanted <name>
 *   dxredist_test inflate <raw-deflate-file> <expected-size> <expected-file>
 *   dxredist_test version <pe-file> */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <w32/dxredist.h>

void *w32_copy(void *d, const void *s, uint32_t n) { return memcpy(d, s, n); }
void *w32_fill(void *d, uint8_t c, uint32_t n) { return memset(d, c, n); }
uint32_t w32_strlen(const char *s) { return (uint32_t)strlen(s); }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
int w32_stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
int w32_copy_string(char *d, uint32_t n, const char *s) {
    if (strlen(s) + 1 > n) return 0;
    strcpy(d, s);
    return 1;
}
uint16_t w32_u16(const void *p) { const uint8_t *b = p; return (uint16_t)(b[0] | b[1] << 8); }
uint32_t w32_u32(const void *p) { const uint8_t *b = p; return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }

static const char *guard;
static void *a(void *c, uint32_t n) { (void)c; return malloc(n ? n : 1); }
static void r(void *c, void *p, uint32_t n) { (void)c; (void)n; free(p); }
static int list(void *c, const char *dir, int (*each)(void *, const char *), void *arg) {
    (void)c;
    DIR *d = opendir(dir);
    if (!d) return 1;
    for (struct dirent *e; (e = readdir(d));) each(arg, e->d_name);
    closedir(d);
    return 0;
}
static int size(void *c, const char *path, uint32_t *n) {
    (void)c;
    struct stat st;
    if (stat(path, &st)) return 1;
    *n = (uint32_t)st.st_size;
    return 0;
}
static int rd(void *c, const char *path, uint32_t off, void *buf, uint32_t n) {
    (void)c;
    FILE *f = fopen(path, "rb");
    if (!f) return 1;
    int bad = fseek(f, off, SEEK_SET) || fread(buf, 1, n, f) != n;
    fclose(f);
    return bad;
}
static int wr(void *c, const char *path, const void *data, uint32_t n) {
    (void)c;
    FILE *f = fopen(path, "wb");
    if (!f) return 1;
    int bad = fwrite(data, 1, n, f) != n;
    return fclose(f) || bad;
}
static int prot(void *c, const char *name) { (void)c; return guard && !strcasecmp(name, guard); }
static void note(void *c, const char *file, const char *status, uint64_t v) {
    (void)c;
    printf("NOTE %s %s %llx\n", file, status, (unsigned long long)v);
}
static uint8_t *slurp(const char *path, uint32_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(len + 1);
    *n = fread(b, 1, len, f) == (size_t)len ? (uint32_t)len : 0;
    fclose(f);
    return b;
}
int main(int argc, char **argv) {
    if (argc >= 4 && !strcmp(argv[1], "install")) {
        guard = argc > 4 ? argv[4] : 0;
        if (!getenv("DXR_NO_LZX"))
            w32_dxredist_lzx = w32_cab_lzx;
        struct w32_dxr_io io = {0, a, r, list, size, rd, wr, prot, note};
        struct w32_dxr_result res;
        int n = w32_dxredist_install(&io, argv[2], argv[3], &res);
        printf("RESULT installed=%d cabinets=%u kept=%u protected=%u failed=%u\n", n, res.cabinets, res.kept,
               res.protected_files, res.failed);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "wanted")) {
        printf("%d\n", w32_dxredist_wanted(argv[2]));
        return 0;
    }
    if (argc == 5 && !strcmp(argv[1], "inflate")) {
        uint32_t n, want = (uint32_t)atoi(argv[3]), m;
        uint8_t *in = slurp(argv[2], &n), *expect = slurp(argv[4], &m), *out = malloc(want + 1);
        uint32_t len = 0;
        int bad = w32_dxredist_inflate(in, n, out, &len, want);
        int same = !bad && len == m && !memcmp(out, expect, m);
        free(in);
        free(expect);
        free(out);
        printf("%s len=%u same=%d\n", bad ? "FAIL" : "OK", len, same);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "version")) {
        uint32_t n;
        uint8_t *f = slurp(argv[2], &n);
        printf("%llx\n", (unsigned long long)w32_dxredist_file_version(f, n));
        free(f);
        return 0;
    }
    return 2;
}
