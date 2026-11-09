/* fx-ota ssh: fnmatch() for Dropbear's scp (its `-r` directory walk filters
 * names); the SDK libc ships the header without the function. POSIX
 * fnmatch(3) with the flags scp passes (none): '*', '?', '[...]' with
 * ranges and '!' / '^' negation, backslash escapes. SPDX-License-Identifier: MIT */
#include <fnmatch.h>
#include <stddef.h>

static int match_class(const char **pattern, char c)
{
    const char *p = *pattern + 1; /* after '[' */
    int negate = 0, matched = 0;
    if (*p == '!' || *p == '^') { negate = 1; p++; }
    if (*p == ']') { matched = (c == ']'); p++; }
    while (*p && *p != ']') {
        char lo = *p;
        if (lo == '\\' && p[1]) lo = *++p;
        if (p[1] == '-' && p[2] && p[2] != ']') {
            char hi = p[2];
            if (hi == '\\' && p[3]) hi = p[3], p++;
            if (c >= lo && c <= hi) matched = 1;
            p += 3;
        } else {
            if (c == lo) matched = 1;
            p++;
        }
    }
    if (*p != ']') return -1; /* unterminated: literal '[' */
    *pattern = p;
    return matched != negate;
}

int fnmatch(const char *pattern, const char *string, int flags)
{
    (void)flags;
    while (*pattern) {
        char p = *pattern;
        if (p == '*') {
            while (*pattern == '*') pattern++;
            if (!*pattern) return 0;
            for (const char *s = string; ; s++) {
                if (fnmatch(pattern, s, 0) == 0) return 0;
                if (!*s) return FNM_NOMATCH;
            }
        }
        if (!*string) return FNM_NOMATCH;
        if (p == '?') { pattern++; string++; continue; }
        if (p == '[') {
            const char *at = pattern;
            int r = match_class(&at, *string);
            if (r == 0) return FNM_NOMATCH;
            if (r > 0) { pattern = at + 1; string++; continue; }
            /* r < 0: literal '[' */
        }
        if (p == '\\' && pattern[1]) { pattern++; p = *pattern; }
        if (p != *string) return FNM_NOMATCH;
        pattern++; string++;
    }
    return *string ? FNM_NOMATCH : 0;
}
