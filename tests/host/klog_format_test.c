/* fx-q3kernel: the kernel formatter (src/kernel/lib/fmt.c) against the C
 * library's snprintf for every conversion the kernel uses, with flags,
 * widths and precisions, literal and '*'. A string precision never reads
 * past its count (ASan watches a name buffer without a terminator), and the
 * argument after a precision conversion is the one printed (before
 * fx-q3kernel "%.15s" printed itself and left its argument unconsumed).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int ksnprintf(char *buf, size_t size, const char *fmt, ...);

static unsigned checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAIL klog format line %d: %s\n", __LINE__, #x); } } while (0)

/* The same format and arguments through both formatters. */
#define SAME(...) do { \
    char k[512], c[512]; \
    int kn = ksnprintf(k, sizeof(k), __VA_ARGS__), cn = snprintf(c, sizeof(c), __VA_ARGS__); \
    checks++; \
    if (kn != cn || strcmp(k, c)) { failures++; \
        printf("FAIL klog format line %d: kernel \"%s\" (%d) libc \"%s\" (%d)\n", __LINE__, k, kn, c, cn); } \
} while (0)

static void expect(const char *want, const char *fmt, ...)
{
    char out[256];
    va_list ap;
    va_start(ap, fmt);
    int n = kvsnprintf(out, sizeof(out), fmt, ap);
    va_end(ap);
    checks++;
    if (strcmp(out, want) || n != (int)strlen(want)) {
        failures++;
        printf("FAIL klog format \"%s\": got \"%s\" want \"%s\"\n", fmt, out, want);
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    /* The beta-img14 record: a 16-byte process name, here unterminated. */
    char *name = malloc(16);
    memcpy(name, "Q3ADemo.exe-long", 16);
    expect("peer=6:Q3ADemo.exe-lon tail=9", "peer=%u:%.15s tail=%u", 6u, name, 9u);
    expect("[Q3A]", "[%.*s]", 3, name);
    expect("[Q3ADemo.exe-long]", "[%.*s]", 16, name);
    expect("[]", "[%.0s]", name);
    expect("[]", "[%.*s]", 0, name);
    free(name);
    expect("registry", "%.15s", "registry");
    expect("(null)", "%.15s", (const char *)0);
    /* A negative '*' precision is as if omitted; a negative width is '-'. */
    expect("[abc]", "[%.*s]", -1, "abc");
    expect("[abc  ]", "[%*s]", -5, "abc");
    /* Arguments after a precision or '*' line up. */
    expect("a=1 b=xy c=3 d=4", "a=%u b=%.2s c=%u d=%u", 1u, "xyz", 3u, 4u);
    expect("  7|8", "%*u|%u", 3, 7u, 8u);
    /* An unknown conversion prints itself, consumes nothing. */
    expect("%q 5", "%q %u", 5u);
    expect("%-5q 5", "%-5q %u", 5u);
    expect("100%", "100%%");

    static const char *const strings[] = {"", "a", "registry", "Quake_3_Arena_Demo_Setup"};
    static const char *const sfmt[] = {"%s", "%5s", "%-5s", "%.3s", "%.0s", "%8.3s", "%-8.3s", "%.15s",
                                       "%30s", "%-30s|"};
    for (unsigned i = 0; i < sizeof(strings) / sizeof(strings[0]); i++)
        for (unsigned f = 0; f < sizeof(sfmt) / sizeof(sfmt[0]); f++)
            SAME(sfmt[f], strings[i]);
    for (unsigned i = 0; i < sizeof(strings) / sizeof(strings[0]); i++)
        for (int w = -6; w <= 6; w += 3)
            for (int p = -1; p <= 4; p++)
                SAME("[%*.*s]", w, p, strings[i]);

    static const int ints[] = {0, 1, -1, 42, -42, 2147483647, -2147483647 - 1};
    static const char *const ifmt[] = {"%d", "%i", "%5d", "%-5d|", "%05d", "%.3d", "%8.3d", "%-8.3d|", "%.0d",
                                       "%3i"};
    for (unsigned i = 0; i < sizeof(ints) / sizeof(ints[0]); i++)
        for (unsigned f = 0; f < sizeof(ifmt) / sizeof(ifmt[0]); f++)
            SAME(ifmt[f], ints[i]);
    static const unsigned uints[] = {0, 1, 9, 10, 255, 4096, 0xdeadbeefu, 4294967295u};
    static const char *const ufmt[] = {"%u", "%6u", "%06u", "%-6u|", "%.4u", "%x", "%X", "%08x", "%8x",
                                       "%-8x|", "%.2x", "%02X", "%.0u", "%.0x",
                                       /* '#' (fx-audioemu10k1's emuproc "Lock status %#x"): 0x on nonzero only */
                                       "%#x", "%#X", "%#10x", "%#-10x|", "%#010x", "%#.4x", "%#.0x", "%#08X",
                                       "%#3x", "%-#6x|", "%#010.3x"};
    for (unsigned i = 0; i < sizeof(uints) / sizeof(uints[0]); i++)
        for (unsigned f = 0; f < sizeof(ufmt) / sizeof(ufmt[0]); f++)
            SAME(ufmt[f], uints[i]);
    static const unsigned long long wides[] = {0, 1, 4294967296ull, 18446744073709551615ull, 123456789012345ull};
    for (unsigned i = 0; i < sizeof(wides) / sizeof(wides[0]); i++) {
        SAME("%llu", wides[i]); SAME("%llx", wides[i]); SAME("%016llx", wides[i]);
        SAME("%20llu|", wides[i]); SAME("%-20llu|", wides[i]);
        SAME("%lld", (long long)wides[i]);
        SAME("%#llx", wides[i]); SAME("%#020llX|", wides[i]);
    }
    SAME("%c|%3c|%-3c|", 'x', 'y', 'z');
    /* The kernel's long is 32-bit: %ld/%lx take an int-sized argument. */
    expect("-5 ff", "%ld %lx", -5, 255u);
    /* emuproc.c's two records: both arguments consumed, in order. */
    expect("Lock status 1: 0x10\n", "Lock status 1: %#x\n", 0x10u);
    expect("Lock status 1: 0\n", "Lock status 1: %#x\n", 0u);
    expect("Lock status 2: 0x1 0 next=7", "Lock status 2: %#x %#x next=%u", 1u, 0u, 7u);

    /* Truncation: always terminated, the full length returned. */
    char small[6];
    CHECK(ksnprintf(small, sizeof(small), "%.15s", "abcdefghij") == 10 && !strcmp(small, "abcde"));
    CHECK(ksnprintf(small, 0, "%s", "abc") == 3);
    /* Bounded work for a hostile '*': the output is capped, not 2^31 long. */
    char big[8];
    CHECK(ksnprintf(big, sizeof(big), "%*u", 2147483647, 1u) == 65535);

    printf("klog format: %u checks, %u failures\n", checks, failures);
    if (failures)
        return 1;
    puts("PASS fx-q3kernel klog formatter: flags, width, precision and '*' match C11 for the kernel's conversions");
    return 0;
}
