/* SPDX-License-Identifier: MIT
 * fx-regcase (owner decision 2026-12-18): registry key and value names
 * compare as Windows compares them. One implementation for every registry
 * name comparison: apps/w32srv/registry.c wr_equal (the Win32 registry, its
 * atoms and hive file names), sdk/libreg/registry.c reg_name_equal (native
 * libreg, REGEDIT, the desktop's private master instance) and
 * apps/libdeskui/clipstore.c (registered clipboard format names, which are
 * atoms). docs/design/registry-contract.md records the research.
 *
 * Windows NT compares registry names one UTF-16 code unit at a time after
 * RtlUpcaseUnicodeChar, with no locale, no expansion and no normalization:
 * the configuration manager's CmpCompareCompressedName and CmpFindNameInList
 * use RtlUpcaseUnicodeChar and RtlCompareUnicodeString(..., TRUE) (ReactOS
 * sdk/lib/cmlib/cmname.c, master 57f246028d7c), and Wine 10.0 does the same
 * with its own NLS case table (dlls/ntdll/locale.c RtlCompareUnicodeStrings,
 * server/registry.c find_subkey through server/unicode.c memicmp_strW).
 *
 * The table is the Windows XP uppercase table, the NLS table XP's format
 * writes as an NTFS volume's $UpCase file: reproduced by ntfs-3g
 * libntfs-3g/unistr.c ntfs_upcase_table_build ("This is the table as defined
 * by Windows XP", edge 54f904ce9ac2, without its Vista/Windows 7
 * newuppercase[] rows). The 65,536 little-endian units this function returns
 * have the MD5 ntfs-3g records for the XP $UpCase file,
 * 6fa3db2468275286210751e869d36373; tests/host/test_registry_names.py checks
 * that and re-renders the rows below from the expanded table.
 *
 * Licence and provenance of the mapping data: Windows XP's
 * RtlUpcaseUnicodeChar table, treated as non-copyrightable fact. It was
 * obtained by expanding ntfs-3g libntfs-3g/unistr.c ntfs_upcase_table_build
 * (GPL-2.0-or-later, edge 54f904ce9ac2) and re-encoded independently; no
 * ntfs-3g code or table layout is copied. The same 636 mappings follow from
 * UnicodeData-2.1.9.txt (Unicode License): the BMP simple uppercase mappings
 * whose target lowercases back to the source, minus U+0280 and the 27 Greek
 * letters with iota subscript (U+1F80-1F87, U+1F90-1F97, U+1FA0-1FA7, U+1FB3,
 * U+1FC3, U+1FF3), plus U+03C2 -> U+03A3 (checked 2026-12-18, fx-regcase
 * review r1: identical table, MD5 above). The code below is MIT.
 *
 * Properties the callers rely on, all checked by that test:
 *  - ASCII maps a-z to A-Z and nothing else;
 *  - no unit at or above U+0080 maps below it, so a non-ASCII character never
 *    equals an ASCII letter (U+017F, U+0131, U+212A, U+00DF, U+FB00-FB06 map
 *    to themselves): against an ASCII name the comparison is exactly ASCII
 *    case-insensitive (sdk/libreg/extfold.h);
 *  - a mapping never changes a character's UTF-8 length;
 *  - surrogate units map to themselves, so a supplementary character (two
 *    units) equals only itself. */
#ifndef CIUKI_LIBREG_UPCASE_H
#define CIUKI_LIBREG_UPCASE_H
#include <stddef.h>
#include <stdint.h>

/* RtlUpcaseUnicodeChar of Windows XP for the BMP unit c; any other value
 * (a supplementary scalar) is returned unchanged. */
static inline uint32_t ciuki_reg_upcase(uint32_t c)
{
    static const struct { uint16_t first, last; uint8_t step; int16_t delta; } runs[] = {   /* first, last, step, delta */
        {0x0061, 0x007a, 1, -32}, {0x00e0, 0x00f6, 1, -32}, {0x00f8, 0x00fe, 1, -32}, {0x00ff, 0x00ff, 1, 121},
        {0x0101, 0x012f, 2, -1}, {0x0133, 0x0137, 2, -1}, {0x013a, 0x0148, 2, -1}, {0x014b, 0x0177, 2, -1},
        {0x017a, 0x017e, 2, -1}, {0x0183, 0x0185, 2, -1}, {0x0188, 0x0188, 1, -1}, {0x018c, 0x018c, 1, -1},
        {0x0192, 0x0192, 1, -1}, {0x0199, 0x0199, 1, -1}, {0x01a1, 0x01a5, 2, -1}, {0x01a8, 0x01a8, 1, -1},
        {0x01ad, 0x01ad, 1, -1}, {0x01b0, 0x01b0, 1, -1}, {0x01b4, 0x01b6, 2, -1}, {0x01b9, 0x01b9, 1, -1},
        {0x01bd, 0x01bd, 1, -1}, {0x01c6, 0x01c6, 1, -2}, {0x01c9, 0x01c9, 1, -2}, {0x01cc, 0x01cc, 1, -2},
        {0x01ce, 0x01dc, 2, -1}, {0x01dd, 0x01dd, 1, -79}, {0x01df, 0x01ef, 2, -1}, {0x01f3, 0x01f3, 1, -2},
        {0x01f5, 0x01f5, 1, -1}, {0x01fb, 0x0217, 2, -1}, {0x0253, 0x0253, 1, -210}, {0x0254, 0x0254, 1, -206},
        {0x0256, 0x0257, 1, -205}, {0x0259, 0x0259, 1, -202}, {0x025b, 0x025b, 1, -203}, {0x0260, 0x0260, 1, -205},
        {0x0263, 0x0263, 1, -207}, {0x0268, 0x0268, 1, -209}, {0x0269, 0x0269, 1, -211}, {0x026f, 0x026f, 1, -211},
        {0x0272, 0x0272, 1, -213}, {0x0275, 0x0275, 1, -214}, {0x0283, 0x0283, 1, -218}, {0x0288, 0x0288, 1, -218},
        {0x028a, 0x028b, 1, -217}, {0x0292, 0x0292, 1, -219}, {0x03ac, 0x03ac, 1, -38}, {0x03ad, 0x03af, 1, -37},
        {0x03b1, 0x03c1, 1, -32}, {0x03c2, 0x03c2, 1, -31}, {0x03c3, 0x03cb, 1, -32}, {0x03cc, 0x03cc, 1, -64},
        {0x03cd, 0x03ce, 1, -63}, {0x03e3, 0x03ef, 2, -1}, {0x0430, 0x044f, 1, -32}, {0x0451, 0x045c, 1, -80},
        {0x045e, 0x045f, 1, -80}, {0x0461, 0x0481, 2, -1}, {0x0491, 0x04bf, 2, -1}, {0x04c2, 0x04c4, 2, -1},
        {0x04c8, 0x04c8, 1, -1}, {0x04cc, 0x04cc, 1, -1}, {0x04d1, 0x04eb, 2, -1}, {0x04ef, 0x04f5, 2, -1},
        {0x04f9, 0x04f9, 1, -1}, {0x0561, 0x0586, 1, -48}, {0x1e01, 0x1e95, 2, -1}, {0x1ea1, 0x1ef9, 2, -1},
        {0x1f00, 0x1f07, 1, 8}, {0x1f10, 0x1f15, 1, 8}, {0x1f20, 0x1f27, 1, 8}, {0x1f30, 0x1f37, 1, 8},
        {0x1f40, 0x1f45, 1, 8}, {0x1f51, 0x1f57, 2, 8}, {0x1f60, 0x1f67, 1, 8}, {0x1f70, 0x1f71, 1, 74},
        {0x1f72, 0x1f75, 1, 86}, {0x1f76, 0x1f77, 1, 100}, {0x1f78, 0x1f79, 1, 128}, {0x1f7a, 0x1f7b, 1, 112},
        {0x1f7c, 0x1f7d, 1, 126}, {0x1fb0, 0x1fb1, 1, 8}, {0x1fd0, 0x1fd1, 1, 8}, {0x1fe0, 0x1fe1, 1, 8},
        {0x1fe5, 0x1fe5, 1, 7}, {0x2170, 0x217f, 1, -16}, {0x24d0, 0x24e9, 1, -26}, {0xff41, 0xff5a, 1, -32},
    };
    if (c < 0x80) return c >= 'a' && c <= 'z' ? c - 32 : c;
    size_t lo = 0, hi = sizeof(runs) / sizeof(runs[0]);
    while (lo < hi) { size_t m = lo + (hi - lo) / 2; if (runs[m].last < c) lo = m + 1; else hi = m; }
    if (lo < sizeof(runs) / sizeof(runs[0]) && runs[lo].first <= c && (c - runs[lo].first) % runs[lo].step == 0)
        return (uint32_t)((int32_t)c + runs[lo].delta);
    return c;
}
/* The scalar UTF-8 encoded at *p, advancing *p past it, or UINT32_MAX for an
 * ill-formed, overlong, surrogate or out-of-range sequence (*p unchanged). */
static inline uint32_t ciuki_reg_utf8_next(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p;
    uint32_t c = *s++, min; unsigned n;
    if (c < 0x80) { *p = (const char *)s; return c; }
    if (c >= 0xc2 && c <= 0xdf) { c &= 31; n = 1; min = 0x80; }
    else if (c >= 0xe0 && c <= 0xef) { c &= 15; n = 2; min = 0x800; }
    else if (c >= 0xf0 && c <= 0xf4) { c &= 7; n = 3; min = 0x10000; }
    else return UINT32_MAX;
    while (n--) { if ((*s & 0xc0) != 0x80) return UINT32_MAX; c = (c << 6) | (*s++ & 63); }
    if (c < min || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return UINT32_MAX;
    *p = (const char *)s; return c;
}
/* 1 when the UTF-8 names a and b are the same registry name: the same number
 * of characters, each pair equal after ciuki_reg_upcase. Ill-formed UTF-8
 * (and NULL) never matches, not even itself. */
static inline int ciuki_reg_name_same(const char *a, const char *b)
{
    if (!a || !b) return 0;
    for (;;) {
        if (!*a || !*b) return !*a && !*b;
        uint32_t c = ciuki_reg_utf8_next(&a), d = ciuki_reg_utf8_next(&b);
        if (c == UINT32_MAX || d == UINT32_MAX || ciuki_reg_upcase(c) != ciuki_reg_upcase(d)) return 0;
    }
}
#endif
