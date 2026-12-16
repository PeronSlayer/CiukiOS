/* XP NTDLL cdecl exports. Prefix implementation names so other DLLs and
 * host tests keep their own libc. No locale or CRT initialization needed.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/base.h>

uint64_t w32_divmod64(uint64_t, uint64_t, uint32_t);

/* The return values are the Win32 C1 flags. */
int xp_isupper(int c) { return c >= 'A' && c <= 'Z'; }
int xp_islower(int c) { return c >= 'a' && c <= 'z' ? 2 : 0; }
int xp_isdigit(int c) { return c >= '0' && c <= '9' ? 4 : 0; }
int xp_isspace(int c) { return c == ' ' || (c >= 9 && c <= 13) ? 8 : 0; }
int xp_iscntrl(int c) { return (unsigned)c < 32 || c == 127 ? 32 : 0; }
int xp_isalpha(int c) { return xp_islower(c) | xp_isupper(c); }
int xp_isalnum(int c) { return xp_isalpha(c) | xp_isdigit(c); }
int xp_ispunct(int c) { return c > ' ' && c < 127 && !xp_isalnum(c) ? 16 : 0; }
int xp_isgraph(int c) { return xp_isalnum(c) | xp_ispunct(c); }
int xp_isprint(int c) { return c == ' ' ? 64 : xp_isgraph(c); }
int xp_isxdigit(int c) {
    return xp_isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') ? 128 : 0;
}
int xp_isascii(int c) { return (unsigned)c < 128; }
int xp_toascii(int c) { return c & 127; }
int xp_iscsym(int c) { return xp_isalnum(c) || c == '_'; }
int xp_iscsymf(int c) { return xp_isalpha(c) || c == '_'; }
int xp_lower(int c) { return (unsigned)c + 32; }
int xp_upper(int c) { return (unsigned)c - 32; }
int xp_tolower(int c) { return xp_isupper(c) ? c + 32 : c; }
int xp_toupper(int c) { return xp_islower(c) ? c - 32 : c; }
int xp_abs(int n) { return n < 0 ? 0u - (unsigned)n : (unsigned)n; }

#define UNIT char
#define UNSIGNED_UNIT unsigned char
#define PREFIX xp_str
#include "xp_string_ops.h"
#define UNIT WCHAR
#define UNSIGNED_UNIT WCHAR
#define PREFIX xp_wcs
#include "xp_string_ops.h"

int xp_wcscmp(const WCHAR *x, const WCHAR *y) { return xp_wcsncmp(x, y, UINT32_MAX); }
char *xp_strlwr(char *s) {
    for (char *p = s; *p; p++) *p = xp_tolower(*p);
    return s;
}
char *xp_strupr(char *s) {
    for (char *p = s; *p; p++) *p = xp_toupper(*p);
    return s;
}
int xp_strnicmp(const char *x, const char *y, ULONG n) {
    while (n--) {
        int a = xp_tolower((uint8_t)*x++), b = xp_tolower((uint8_t)*y++);
        if (a != b) return a < b ? -1 : 1;
        if (!a) break;
    }
    return 0;
}
int xp_memcmp(const uint8_t *x, const uint8_t *y, ULONG n) {
    for (ULONG i = 0; i < n; i++)
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}
int xp_memicmp(const uint8_t *x, const uint8_t *y, ULONG n) {
    for (ULONG i = 0; i < n; i++) {
        int d = xp_tolower(x[i]) - xp_tolower(y[i]);
        if (d) return d;
    }
    return 0;
}
void *xp_memchr(const uint8_t *s, int c, ULONG n) {
    for (ULONG i = 0; i < n; i++)
        if (s[i] == (uint8_t)c) return (void *)(s + i);
    return 0;
}
void *xp_memccpy(uint8_t *dst, const uint8_t *src, int c, ULONG n) {
    for (ULONG i = 0; i < n; i++)
        if ((dst[i] = src[i]) == (uint8_t)c) return dst + i + 1;
    return 0;
}

LONG xp_atoi(const char *s) { return (LONG)xp_strdecimal(s); }
LONG xp_wtoi(const WCHAR *s) { return (LONG)xp_wcsdecimal(s); }
int64_t xp_atoi64(const char *s) { return xp_strdecimal(s); }
int64_t xp_wtoi64(const WCHAR *s) { return xp_wcsdecimal(s); }

/* Nondecimal signed inputs are formatted as unsigned at the input width. */
static void *digits(uint64_t n, unsigned negative, unsigned radix, char *a, WCHAR *w) {
    if (radix < 2 || radix > 36) return 0;
    char reversed[65];
    unsigned used = 0;
    do {
        uint64_t q = w32_divmod64(n, radix, 2);
        unsigned digit = n - q * radix;
        reversed[used++] = digit < 10 ? '0' + digit : 'a' + digit - 10;
        n = q;
    } while (n);
    if (negative) reversed[used++] = '-';
    for (unsigned i = 0; i <= used; i++) {
        char c = i < used ? reversed[used - 1 - i] : 0;
        if (a) a[i] = c;
        else w[i] = c;
    }
    return a ? (void *)a : (void *)w;
}
char *xp_itoa(LONG n, char *out, unsigned base) {
    int neg = n < 0 && base == 10;
    return digits(neg ? 0u - (ULONG)n : (ULONG)n, neg, base, out, 0);
}
WCHAR *xp_itow(LONG n, WCHAR *out, unsigned base) {
    int neg = n < 0 && base == 10;
    return digits(neg ? 0u - (ULONG)n : (ULONG)n, neg, base, 0, out);
}
char *xp_ultoa(ULONG n, char *out, unsigned base) { return digits(n, 0, base, out, 0); }
WCHAR *xp_ultow(ULONG n, WCHAR *out, unsigned base) { return digits(n, 0, base, 0, out); }
char *xp_i64toa(int64_t n, char *out, unsigned base) {
    int neg = n < 0 && base == 10;
    return digits(neg ? 0 - (uint64_t)n : (uint64_t)n, neg, base, out, 0);
}
WCHAR *xp_i64tow(int64_t n, WCHAR *out, unsigned base) {
    int neg = n < 0 && base == 10;
    return digits(neg ? 0 - (uint64_t)n : (uint64_t)n, neg, base, 0, out);
}
char *xp_ui64toa(uint64_t n, char *out, unsigned base) { return digits(n, 0, base, out, 0); }
WCHAR *xp_ui64tow(uint64_t n, WCHAR *out, unsigned base) { return digits(n, 0, base, 0, out); }

/* 64-bit register results, stdcall on i386. Arithmetic wraps in the
 * unsigned representation, including negation of the minimum value. */
int64_t W32API RtlConvertLongToLargeInteger(LONG a) { return a; }
uint64_t W32API RtlConvertUlongToLargeInteger(ULONG a) { return a; }
int64_t W32API RtlEnlargedIntegerMultiply(LONG a, LONG b) { return (int64_t)a * b; }
uint64_t W32API RtlEnlargedUnsignedMultiply(ULONG a, ULONG b) { return (uint64_t)a * b; }
uint64_t W32API RtlExtendedIntegerMultiply(uint64_t a, LONG b) { return a * (uint64_t)b; }
uint64_t W32API RtlLargeIntegerAdd(uint64_t a, uint64_t b) { return a + b; }
uint64_t W32API RtlLargeIntegerSubtract(uint64_t a, uint64_t b) { return a - b; }
uint64_t W32API RtlLargeIntegerNegate(uint64_t a) { return 0 - a; }
uint64_t W32API RtlLargeIntegerShiftLeft(uint64_t a, ULONG n) { return a << (n & 63); }
uint64_t W32API RtlLargeIntegerShiftRight(uint64_t a, ULONG n) { return a >> (n & 63); }
int64_t W32API RtlLargeIntegerArithmeticShift(int64_t a, ULONG n) { return a >> (n & 63); }
uint64_t W32API RtlLargeIntegerDivide(uint64_t a, uint64_t b, uint64_t *rem) {
    if (!b) __asm__ volatile("divl %0" :: "r"((ULONG)b) : "eax", "edx", "cc");
    uint64_t q = w32_divmod64(a, b, 2);
    if (rem) *rem = a - q * b;
    return q;
}
ULONG W32API RtlEnlargedUnsignedDivide(uint64_t a, ULONG b, ULONG *rem) {
    ULONG q, r;
    __asm__ volatile("divl %4" : "=a"(q), "=d"(r) : "a"((ULONG)a), "d"((ULONG)(a >> 32)), "r"(b) : "cc");
    if (rem) *rem = r;
    return q;
}
int64_t W32API RtlExtendedLargeIntegerDivide(int64_t a, LONG b, LONG *rem) {
    if (!b) __asm__ volatile("divl %0" :: "r"(b) : "eax", "edx", "cc");
    uint64_t q = w32_divmod64(a, b, 0);
    if (rem) *rem = (ULONG)a - (ULONG)q * (ULONG)b;
    return q;
}
uint64_t W32API RtlExtendedMagicDivide(int64_t value, uint64_t factor, ULONG shift) {
    /* High half of a 64 by 64 product via four 32-bit multiplies. */
    uint64_t n = value < 0 ? 0 - (uint64_t)value : (uint64_t)value;
    uint64_t x = (ULONG)n, y = n >> 32, a = (ULONG)factor, b = factor >> 32;
    uint64_t middle = x * b + ((x * a) >> 32);
    uint64_t carry = ((ULONG)middle + y * a) >> 32;
    uint64_t q = (y * b + (middle >> 32) + carry) >> (shift & 63);
    return value < 0 ? 0 - q : q;
}
