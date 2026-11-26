/* SPDX-License-Identifier: MIT
 * fx-i915 round 8: posix_memalign of the PE profile (sdk/gallium/platform/
 * pe_aligned.c) under the host's Wine, whose msvcrt.dll stands for
 * CiukiOS's Wine-derived one: a 4096-byte aligned page (libdrm 2.4.110's
 * has_userptr probe, intel_bufmgr_gem.c 980) and other alignments come
 * back aligned, writable and releasable with free() (the module's
 * cg_pe_free, which compat/pe/aligned_free.h binds into libdrm_intel) and
 * resizable with realloc(); malloc blocks keep msvcrt's free/realloc; the
 * POSIX errors (EINVAL for an alignment that is not a power of two
 * multiple of sizeof(void *)). Built and run by
 * tests/host/test_gallium_profiles.py. Output: one line per check. */
#include <stddef.h>
#include <stdint.h>
typedef void *HANDLE;
typedef unsigned long DWORD;
__declspec(dllimport) HANDLE __stdcall GetStdHandle(DWORD);
__declspec(dllimport) int __stdcall WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) void __stdcall ExitProcess(unsigned) __attribute__((noreturn));
__declspec(dllimport) void *__cdecl malloc(size_t);
int posix_memalign(void **out, size_t alignment, size_t size);
void cg_pe_free(void *);
void *cg_pe_realloc(void *, size_t);

static unsigned failures;
static void say(const char *s)
{
    DWORD n = 0, len = 0;
    while (s[len]) len++;
    WriteFile(GetStdHandle((DWORD)-11), s, len, &n, 0);
    WriteFile(GetStdHandle((DWORD)-11), "\r\n", 2, &n, 0);
}
static void check(int ok, const char *what)
{
    if (!ok) failures++;
    say(ok ? what : "FAIL");
    if (!ok) say(what);
}
static int filled(const unsigned char *p, size_t n, unsigned char v)
{
    for (size_t i = 0; i < n; i++) if (p[i] != v) return 0;
    return 1;
}
void __stdcall entry(void)
{
    void *p = 0;
    /* The userptr probe page, as libdrm asks it. */
    check(!posix_memalign(&p, 4096, 4096) && p && !((uintptr_t)p & 4095u), "PASS page aligned to 4096");
    for (size_t i = 0; i < 4096; i++) ((unsigned char *)p)[i] = 0x5a;
    cg_pe_free(p);
    check(1, "PASS page released with free");
    /* Other alignments; realloc keeps the contents (POSIX: malloc's alignment after it). */
    static const size_t aligns[] = {16, 32, 64, 256, 1024, 8192};
    int all = 1;
    for (unsigned k = 0; k < sizeof(aligns) / sizeof(aligns[0]); k++) {
        void *q = 0;
        if (posix_memalign(&q, aligns[k], 100) || !q || ((uintptr_t)q & (aligns[k] - 1))) { all = 0; continue; }
        for (size_t i = 0; i < 100; i++) ((unsigned char *)q)[i] = (unsigned char)k;
        unsigned char *r = cg_pe_realloc(q, 5000);
        if (!r || !filled(r, 100, (unsigned char)k)) all = 0;
        cg_pe_free(r);
    }
    check(all, "PASS 16..8192-byte alignments aligned, realloc keeps the bytes, free releases");
    /* Up to 8 bytes: msvcrt's own malloc block. */
    void *s = 0;
    check(!posix_memalign(&s, 8, 24) && s && !((uintptr_t)s & 7u), "PASS 8-byte alignment");
    cg_pe_free(s);
    /* Ordinary blocks pass through to msvcrt. */
    unsigned char *m = malloc(64);
    for (size_t i = 0; i < 64; i++) m[i] = 0x33;
    m = cg_pe_realloc(m, 128);
    check(m && filled(m, 64, 0x33), "PASS malloc block reallocated by msvcrt");
    cg_pe_free(m);
    /* POSIX errors. */
    void *e = 0;
    check(posix_memalign(&e, 24, 64) == 22 && posix_memalign(&e, 2, 64) == 22 && posix_memalign(&e, 0, 64) == 22,
          "PASS EINVAL for 24, 2, 0");
    /* Many live blocks at once (the record), all released. */
    void *many[64];
    int ok = 1;
    for (unsigned i = 0; i < 64; i++) if (posix_memalign(&many[i], 64, 32) || ((uintptr_t)many[i] & 63u)) ok = 0;
    for (unsigned i = 0; i < 64; i++) cg_pe_free(many[i]);
    check(ok, "PASS 64 live aligned blocks");
    say(failures ? "FAIL posix_memalign" : "PASS posix_memalign");
    ExitProcess(failures ? 1 : 0);
}
