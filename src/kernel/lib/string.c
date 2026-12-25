/* Freestanding string routines (clang may emit calls to these).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stddef.h>
#include <stdint.h>

#if defined(__i386__)
/* fx-q3io round 2: the kernel's copies and fills move dwords with the
 * string instructions (P6 fast strings), as Linux i386 __memcpy/__memset
 * (arch/x86/include/asm/string_32.h) do, instead of one byte per five
 * instructions: from STRING_REP bytes the destination is first aligned to
 * 4 bytes with movsb or stosb, then movsl/stosl, then a byte tail; shorter
 * ones use an ascending dword loop. Integer instructions only (no
 * MMX/SSE/x87). Every path that runs a string instruction starts with cld;
 * nothing here ever sets DF, so a copy interrupted at any point leaves the
 * C ABI's DF=0 for the interrupt and for the caller. Results are identical
 * to the byte loops they replace for every input, overlapping ones
 * included: an ascending copy whose destination lies below its source reads
 * every source byte before any store can reach it, and memcpy keeps the
 * byte loop for the one case where it differs (destination inside the
 * source, which only memmove defines). */
typedef uint32_t __attribute__((may_alias, aligned(1))) unaligned_word;
/* Below STRING_REP bytes the string instructions' start-up costs more than
 * the copy (measured on the host: 16 bytes took 9.5 ns with rep against 4 ns
 * with a loop); an ascending dword loop serves those sizes. */
#define STRING_REP 32u
static inline __attribute__((always_inline)) void copy_up(unsigned char *d, const unsigned char *s, size_t n)
{
    if (n < STRING_REP) {
        for (; n >= 4; n -= 4, d += 4, s += 4)
            *(unaligned_word *)d = *(const unaligned_word *)s;
        while (n--)
            *d++ = *s++;
        return;
    }
    size_t head = (0u - (uintptr_t)d) & 3u, words;
    n -= head;
    words = n >> 2;
    n &= 3u;
    /* fx-q3dm17: a string instruction whose count is zero is skipped. Linux
     * __memcpy runs its byte tail only when n & 3 is not zero ("andl $3,%ecx;
     * jz 1f; rep movsb"); a REP with ECX = 0 still pays the instruction's
     * microcode start. Most kernel copies are dword aligned and dword sized
     * (the Savage verifier's DMA_COPY of every 40-byte vertex, the staged
     * BCI buffers, page copies): they now run one rep movsl instead of
     * three string instructions. Same bytes, same order, DF clear. */
    if (head) __asm__ volatile("cld\n\trep movsb" : "+D"(d), "+S"(s), "+c"(head) : : "memory", "cc");
    __asm__ volatile("cld\n\trep movsl" : "+D"(d), "+S"(s), "+c"(words) : : "memory", "cc");
    if (n) __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory", "cc");
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *dp = d;
    const unsigned char *sp = s;
    if (dp > sp && dp < sp + n) {
        /* Undefined for memcpy; keep the former ascending byte result. */
        while (n--)
            *dp++ = *sp++;
        return d;
    }
    copy_up(dp, sp, n);
    return d;
}

void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *dp = d;
    const unsigned char *sp = s;
    if (dp == sp || n == 0)
        return d;
    if (dp < sp || dp >= sp + n) {
        copy_up(dp, sp, n);
        return d;
    }
    /* Destination above an overlapping source: descending, with DF clear.
     * The bytes above the last whole dword first, then dwords downward;
     * every source dword is read before a store can reach it. */
    size_t i = n;
    while (i & 3u) {
        i--;
        dp[i] = sp[i];
    }
    while (i) {
        i -= 4;
        *(unaligned_word *)(dp + i) = *(const unaligned_word *)(sp + i);
    }
    return d;
}

void *memset(void *d, int c, size_t n)
{
    unsigned char *dp = d;
    uint32_t value = (unsigned char)c * 0x01010101u;
    if (n < STRING_REP) {
        for (; n >= 4; n -= 4, dp += 4)
            *(unaligned_word *)dp = value;
        while (n--)
            *dp++ = (unsigned char)value;
        return d;
    }
    size_t head = (0u - (uintptr_t)dp) & 3u, words;
    n -= head;
    words = n >> 2;
    n &= 3u;
    /* fx-q3dm17: zero-count string instructions skipped, as in copy_up. */
    if (head) __asm__ volatile("cld\n\trep stosb" : "+D"(dp), "+c"(head) : "a"(value) : "memory", "cc");
    __asm__ volatile("cld\n\trep stosl" : "+D"(dp), "+c"(words) : "a"(value) : "memory", "cc");
    if (n) __asm__ volatile("rep stosb" : "+D"(dp), "+c"(n) : "a"(value) : "memory", "cc");
    return d;
}
#else
/* Host builds of kernel units (tests that include this file) keep the
 * portable byte loops; only the i686 kernel uses the string instructions. */
void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *dp = d;
    const unsigned char *sp = s;
    while (n--)
        *dp++ = *sp++;
    return d;
}

void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *dp = d;
    const unsigned char *sp = s;
    if (dp == sp || n == 0)
        return d;
    if (dp < sp) {
        while (n--)
            *dp++ = *sp++;
    } else {
        dp += n;
        sp += n;
        while (n--)
            *--dp = *--sp;
    }
    return d;
}

void *memset(void *d, int c, size_t n)
{
    unsigned char *dp = d;
    while (n--)
        *dp++ = (unsigned char)c;
    return d;
}
#endif

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x < *y ? -1 : 1;
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

/* strcmp: C17 7.24.4.2, for the Linux units of the shared DRM layer (firmware loader), which declare it in their
 * own compat headers; not declared in ciuki/kernel.h because some kernel files keep a static strcmp of their own. */
int strcmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        if (*a != *b)
            return (unsigned char)*a < (unsigned char)*b ? -1 : 1;
        if (!*a)
            return 0;
    }
}

int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b)
            return (unsigned char)*a < (unsigned char)*b ? -1 : 1;
        if (!*a)
            return 0;
    }
    return 0;
}

uint32_t fnv1a32(const void *data, size_t len, uint32_t seed)
{
    const unsigned char *p = data;
    uint32_t h = seed ? seed : 2166136261u;
    while (len--) {
        h ^= *p++;
        h *= 16777619u;
    }
    return h;
}
