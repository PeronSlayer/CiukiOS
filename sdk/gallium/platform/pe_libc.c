/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: the pure C library functions the module
 * supplies (no Windows import): strtok_r, strndup, qsort_r (POSIX.1-2008 and
 * the GNU qsort_r signature Mesa's util/u_qsort.h calls under HAVE_QSORT_R)
 * and the 64-bit division helpers of the GNU i386 target (libgcc's
 * __udivmoddi4 family). Host-tested against glibc and the compiler's own
 * 64-bit division (tests/host/gallium_pe_libc_test.c). */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

char *strtok_r(char *s, const char *delimiters, char **state) {
    if (!s)
        s = *state;
    if (!s)
        return NULL;
    s += strspn(s, delimiters);
    if (!*s) {
        *state = NULL;
        return NULL;
    }
    char *end = s + strcspn(s, delimiters);
    if (*end)
        *end++ = 0;
    else
        end = NULL;
    *state = end;
    return s;
}
char *strndup(const char *s, size_t n) {
    size_t length = strnlen(s, n);
    char *copy = malloc(length + 1);
    if (!copy)
        return NULL;
    memcpy(copy, s, length);
    copy[length] = 0;
    return copy;
}
/* ---- qsort_r (GNU signature): a heap sort, O(n log n), no recursion ---- */
static void swap_bytes(unsigned char *a, unsigned char *b, size_t size) {
    while (size--) {
        unsigned char t = *a;
        *a++ = *b;
        *b++ = t;
    }
}
static void sift(unsigned char *base, size_t root, size_t n, size_t size,
                 int (*compare)(const void *, const void *, void *), void *arg) {
    for (;;) {
        size_t child = 2 * root + 1;
        if (child >= n)
            return;
        if (child + 1 < n && compare(base + child * size, base + (child + 1) * size, arg) < 0)
            child++;
        if (compare(base + root * size, base + child * size, arg) >= 0)
            return;
        swap_bytes(base + root * size, base + child * size, size);
        root = child;
    }
}
void qsort_r(void *array, size_t n, size_t size, int (*compare)(const void *, const void *, void *), void *arg) {
    unsigned char *base = array;
    if (n < 2 || !size)
        return;
    for (size_t i = n / 2; i-- > 0;)
        sift(base, i, n, size, compare, arg);
    for (size_t end = n - 1; end > 0; end--) {
        swap_bytes(base, base + end * size, size);
        sift(base, 0, end, size, compare, arg);
    }
}

/* ---- 64-bit integer division (the GNU target's libgcc helpers) ----------
 * i386 has no 64-bit divide; clang calls these for 64-bit / and %. A
 * divisor below 2^32 takes two 32-bit `divl` steps (the high step first, so
 * each quotient fits); otherwise the remainder is found by restoring
 * shift-subtract division, one quotient bit per step. */
static uint32_t div32(uint32_t high, uint32_t low, uint32_t divisor, uint32_t *remainder) {
    uint32_t q, r;
    __asm__("divl %4" : "=a"(q), "=d"(r) : "a"(low), "d"(high), "rm"(divisor) : "cc");
    *remainder = r;
    return q;
}
uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t *rem) {
    if (!d)
        __builtin_trap();
    if (!(d >> 32)) {
        uint32_t r, hi = (uint32_t)(n >> 32);
        uint32_t qh = div32(0, hi, (uint32_t)d, &r);
        uint32_t ql = div32(r, (uint32_t)n, (uint32_t)d, &r);
        if (rem)
            *rem = r;
        return (uint64_t)qh << 32 | ql;
    }
    if (n < d) {
        if (rem)
            *rem = n;
        return 0;
    }
    uint64_t q = 0, r = 0;
    for (int bit = 63; bit >= 0; bit--) {
        r = r << 1 | ((n >> bit) & 1);
        if (r >= d) {
            r -= d;
            q |= 1ull << bit;
        }
    }
    if (rem)
        *rem = r;
    return q;
}
uint64_t __udivdi3(uint64_t n, uint64_t d) { return __udivmoddi4(n, d, NULL); }
uint64_t __umoddi3(uint64_t n, uint64_t d) {
    uint64_t r;
    __udivmoddi4(n, d, &r);
    return r;
}
int64_t __divdi3(int64_t n, int64_t d) {
    uint64_t un = n < 0 ? -(uint64_t)n : (uint64_t)n, ud = d < 0 ? -(uint64_t)d : (uint64_t)d;
    uint64_t q = __udivmoddi4(un, ud, NULL);
    /* Negated as unsigned: INT64_MIN / 1 has q = 2^63, whose signed
     * negation would overflow (C11 6.5p5); the conversion back is two's
     * complement on every CiukiOS target. */
    return (int64_t)((n < 0) != (d < 0) ? 0 - q : q);
}
int64_t __moddi3(int64_t n, int64_t d) {
    uint64_t un = n < 0 ? -(uint64_t)n : (uint64_t)n, ud = d < 0 ? -(uint64_t)d : (uint64_t)d, r;
    __udivmoddi4(un, ud, &r);
    return (int64_t)(n < 0 ? 0 - r : r);
}

