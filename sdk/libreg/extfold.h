/* SPDX-License-Identifier: MIT
 * fx-f9update round 5 (review r4 finding 1): one rule for every check that
 * compares a file name's extension with a fixed ASCII extension to decide
 * whether the file is a program, a script or a shortcut, so the check and
 * the HKCR lookup that later resolves the same name can never disagree.
 *
 * fx-regcase (owner decision 2026-12-18): the registry compares names as
 * Windows does, one UTF-16 unit at a time after the Windows XP uppercase
 * table (sdk/libreg/upcase.h ciuki_reg_name_same, used by apps/w32srv
 * wr_equal and sdk/libreg reg_name_equal). That table maps ASCII a-z to A-Z
 * and maps no unit at or above U+0080 below it, so against an ASCII name the
 * registry comparison is exactly ASCII case-insensitive: an ASCII byte
 * matches its ASCII letter in either case, and any non-ASCII character (or
 * ill-formed UTF-8) makes the names differ. HKCR\.j<U+017F> is not HKCR\.js
 * and x.ln<U+212A> is not a shortcut, as on Windows XP. These helpers are
 * that reduction; tests/host/test_registry_names.py proves the table
 * property and tests/host/test_extension_fold.py checks every helper against
 * the registry's own wr_equal and reg_name_equal for every scalar. (Round 5
 * derived eleven extra scalars from Unicode full case folding; fx-regcase
 * retired that folding.)
 *
 * Callers keep using these helpers for the program, script and shortcut
 * decisions (the source guard in test_extension_fold.py lists the rest), so
 * a future change of the registry comparison has one place to follow. */
#ifndef CIUKI_LIBREG_EXTFOLD_H
#define CIUKI_LIBREG_EXTFOLD_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline unsigned char ciuki_reg_ascii_lower(unsigned char c) { return c >= 'A' && c <= 'Z' ? (unsigned char)(c + 32) : c; }
/* 1 when the UTF-8 text name[0..bytes) (or up to its NUL) and the ASCII text
 * ascii are the same registry name (wr_equal); ascii must be ASCII. */
static inline int ciuki_reg_name_is_n(const char *name, size_t bytes, const char *ascii)
{
    const unsigned char *s = (const unsigned char *)name, *end = s + bytes, *t = (const unsigned char *)ascii;
    for (; s < end && *s; s++, t++)
        if (*s >= 0x80 || !*t || ciuki_reg_ascii_lower(*s) != ciuki_reg_ascii_lower(*t)) return 0;
    return !*t;
}
static inline int ciuki_reg_name_is(const char *name, const char *ascii)
{
    return name && ascii && ciuki_reg_name_is_n(name, strlen(name), ascii);
}
/* The same for a NUL-terminated UTF-16 name (Win32 WCHAR text). */
static inline int ciuki_reg_name_is_u16(const uint16_t *name, const char *ascii)
{
    const unsigned char *t = (const unsigned char *)ascii;
    if (!name || !ascii) return 0;
    for (; *name; name++, t++)
        if (*name >= 0x80 || !*t || ciuki_reg_ascii_lower((unsigned char)*name) != ciuki_reg_ascii_lower(*t)) return 0;
    return !*t;
}
/* The extension of a file name or path: the text after the last '.' of its
 * last component ('/' or '\\' separated), NULL when there is none. */
static inline const char *ciuki_reg_extension(const char *name)
{
    const char *dot = NULL;
    for (const char *p = name; p && *p; p++) { if (*p == '/' || *p == '\\') dot = NULL; else if (*p == '.') dot = p; }
    return dot ? dot + 1 : NULL;
}
/* The dot that starts dotted_ext (ASCII, such as the shortcut extension) at
 * the end of name under the registry's folding, or NULL: the replacement for
 * strcasecmp(name + n - 4, dotted_ext). dotted_ext holds one dot, at its
 * start. */
static inline const char *ciuki_reg_suffix(const char *name, const char *dotted_ext)
{
    const char *ext = ciuki_reg_extension(name);
    return ext && dotted_ext && dotted_ext[0] == '.' && ciuki_reg_name_is(ext, dotted_ext + 1) ? ext - 1 : NULL;
}
/* 1 when the extension text ext (without its dot) is one of the ASCII
 * extensions of the NULL-terminated list, by the registry's folding. */
static inline int ciuki_reg_extension_in(const char *ext, const char *const *list)
{
    for (; ext && list && *list; list++) if (ciuki_reg_name_is(ext, *list)) return 1;
    return 0;
}
#endif
