/* C locale string operations shared by the x86 char and 16-bit WCHAR
 * exports. Included twice with different types by xp_crt.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define JOIN2(a,b) a##b
#define JOIN(a,b) JOIN2(a,b)
#define FN(suffix) JOIN(PREFIX,suffix)
ULONG FN(len)(const UNIT *s) {
    ULONG n = 0;
    while (s[n]) n++;
    return n;
}
UNIT *FN(cpy)(UNIT *dst, const UNIT *src) {
    UNIT *end = dst;
    do { *end++ = *src; } while (*src++);
    return dst;
}
UNIT *FN(ncpy)(UNIT *dst, const UNIT *src, ULONG n) {
    for (ULONG i = 0; i < n; i++) {
        dst[i] = *src;
        if (*src) src++;
    }
    return dst;
}
UNIT *FN(cat)(UNIT *dst, const UNIT *src) {
    FN(cpy)(dst + FN(len)(dst), src);
    return dst;
}
UNIT *FN(ncat)(UNIT *dst, const UNIT *src, ULONG n) {
    UNIT *end = dst + FN(len)(dst);
    while (n-- && *src) *end++ = *src++;
    *end = 0;
    return dst;
}
int FN(ncmp)(const UNIT *x, const UNIT *y, ULONG n) {
    while (n--) {
        unsigned a = (UNSIGNED_UNIT)*x++, b = (UNSIGNED_UNIT)*y++;
        if (a != b) return a < b ? -1 : 1;
        if (!a) break;
    }
    return 0;
}
UNIT *FN(chr)(const UNIT *s, int c) {
    do {
        if (*s == (UNIT)c) return (UNIT *)s;
    } while (*s++);
    return 0;
}
UNIT *FN(rchr)(const UNIT *s, int c) {
    UNIT *found = 0;
    do {
        if (*s == (UNIT)c) found = (UNIT *)s;
    } while (*s++);
    return found;
}
ULONG FN(spn)(const UNIT *s, const UNIT *accept) {
    ULONG i = 0;
    while (s[i] && FN(chr)(accept, s[i])) i++;
    return i;
}
ULONG FN(cspn)(const UNIT *s, const UNIT *reject) {
    ULONG i = 0;
    while (s[i] && !FN(chr)(reject, s[i])) i++;
    return i;
}
UNIT *FN(pbrk)(const UNIT *s, const UNIT *accept) {
    s += FN(cspn)(s, accept);
    return *s ? (UNIT *)s : 0;
}
UNIT *FN(str)(const UNIT *s, const UNIT *part) {
    if (!*part) return (UNIT *)s;
    for (; *s; s++) {
        ULONG i = 0;
        while (part[i] && s[i] == part[i]) i++;
        if (!part[i]) return (UNIT *)s;
    }
    return 0;
}
static uint64_t FN(decimal)(const UNIT *s) {
    while (xp_isspace(*s)) s++;
    int negative = *s == '-';
    if (negative || *s == '+') s++;
    uint64_t value = 0;
    while (xp_isdigit(*s)) value = 10 * value + (*s++ - '0');
    return negative ? 0 - value : value;
}
#undef FN
#undef JOIN
#undef JOIN2
#undef PREFIX
#undef UNIT
#undef UNSIGNED_UNIT
