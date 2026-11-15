/* SPDX-License-Identifier: MIT
 * fx-accounts2: the account name and password rules, header-only so that the
 * ACCOUNT service (codec.c, crypto.c, protocol.c), LOGON and its UI, the
 * Control Panel, Setup and the SSH service apply one definition. The
 * service stays the authority; the others only pre-check what they send.
 *
 * Passwords (owner decision 2026-11-14, Windows 98 / Windows XP Home):
 * any text the user wants, 0..127 bytes of printable UTF-8 (printable
 * ASCII counts one byte per character, so 127 characters as in the Windows
 * XP logon and change-password dialogs). No minimum length, complexity,
 * history or expiry rule. An empty password is allowed for console logon
 * only (Windows XP "Accounts: Limit local account use of blank passwords
 * to console logon only", enabled by default).
 *
 * Names (MS-SAMR 3.1.1.6 sAMAccountName constraints for user objects): 1..20
 * characters, at most 31 bytes of UTF-8 (the stored field is 32 bytes), no
 * control character, none of " / \ [ ] : | < > + = ; ? , *, not ending with
 * '.', no leading or trailing blank (pages trim them). Spaces and accented
 * letters are allowed. Names compare case-insensitively (simple case folding
 * of ASCII, Latin-1, Latin Extended-A, basic Greek and Cyrillic). Stored
 * records keep the older 1..31-byte rule (acct_rule_name_stored) so a
 * database written before this change still loads; a new or renamed account
 * follows acct_rule_name_new. Profile folders never use the name: they are
 * /Windows/Profiles/u<uid hex> (filesystem-safe whatever the name).
 */
#ifndef CIUKI_ACCOUNT_RULES_H
#define CIUKI_ACCOUNT_RULES_H
#include <stddef.h>
#include <stdint.h>

#define ACCT_RULE_SECRET_BYTES 128u   /* field size: 127 bytes + NUL */
#define ACCT_RULE_PASSWORD_MAX 127u
#define ACCT_RULE_NAME_BYTES 32u      /* field size: 31 bytes + NUL */
#define ACCT_RULE_NAME_CHARS 20u

/* One UTF-8 scalar at s (avail bytes): its length 1..4, or 0 when the bytes
 * are not a complete well-formed scalar (Unicode 16.0 table 3-7). */
static inline unsigned acct_rule_utf8(const unsigned char *s, size_t avail, uint32_t *cp)
{
    if (!avail) return 0;
    uint32_t c = s[0];
    if (c < 0x80) { *cp = c; return 1; }
    unsigned n = c >= 0xc2 && c <= 0xdf ? 2u : c >= 0xe0 && c <= 0xef ? 3u : c >= 0xf0 && c <= 0xf4 ? 4u : 0u;
    if (!n || avail < n) return 0;
    uint32_t lo = 0x80, hi = 0xbf;
    if (c == 0xe0) lo = 0xa0;
    else if (c == 0xed) hi = 0x9f;
    else if (c == 0xf0) lo = 0x90;
    else if (c == 0xf4) hi = 0x8f;
    if (s[1] < lo || s[1] > hi) return 0;
    for (unsigned i = 2; i < n; i++) if ((s[i] & 0xc0) != 0x80) return 0;
    c &= n == 2 ? 0x1fu : n == 3 ? 0x0fu : 0x07u;
    for (unsigned i = 1; i < n; i++) c = c << 6 | (s[i] & 0x3fu);
    *cp = c;
    return n;
}
/* A character a person can type into a name or a password: no C0/C1
 * control, no DEL, no noncharacter. */
static inline int acct_rule_printable(uint32_t c)
{ return c >= 0x20 && c != 0x7f && !(c >= 0x80 && c <= 0x9f) && (c & 0xfffeu) != 0xfffeu && c <= 0x10ffff; }
/* UTF-8 of c into out[4]; 0 for a character the rules refuse. */
static inline unsigned acct_rule_encode(uint32_t c, char out[4])
{
    if (!acct_rule_printable(c) || (c >= 0xd800 && c <= 0xdfff)) return 0;
    if (c < 0x80) { out[0] = (char)c; return 1; }
    if (c < 0x800) { out[0] = (char)(0xc0 | c >> 6); out[1] = (char)(0x80 | (c & 0x3f)); return 2; }
    if (c < 0x10000) {
        out[0] = (char)(0xe0 | c >> 12); out[1] = (char)(0x80 | (c >> 6 & 0x3f)); out[2] = (char)(0x80 | (c & 0x3f));
        return 3;
    }
    out[0] = (char)(0xf0 | c >> 18); out[1] = (char)(0x80 | (c >> 12 & 0x3f));
    out[2] = (char)(0x80 | (c >> 6 & 0x3f)); out[3] = (char)(0x80 | (c & 0x3f));
    return 4;
}
/* Bytes of the last complete scalar of s[0..n) (Backspace removes them). */
static inline size_t acct_rule_last(const char *s, size_t n)
{
    size_t k = n;
    while (k && ((unsigned char)s[k - 1] & 0xc0) == 0x80 && n - k < 3) k--;
    return k ? n - k + 1 : (n ? 1 : 0);
}
/* Printable UTF-8 text, NUL within cap bytes; *bytes and *chars when not NULL. */
static inline int acct_rule_text(const char *s, size_t cap, size_t *bytes, size_t *chars)
{
    if (!s) return 0;
    size_t i = 0, k = 0;
    for (;;) {
        if (i >= cap) return 0;
        if (!s[i]) break;
        uint32_t c = 0;
        unsigned n = acct_rule_utf8((const unsigned char *)s + i, cap - i, &c);
        if (!n || !acct_rule_printable(c)) return 0;
        i += n; k++;
    }
    if (bytes) *bytes = i;
    if (chars) *chars = k;
    return 1;
}
/* A password: 0..127 bytes of printable UTF-8, NUL within the 128-byte field. */
static inline int acct_rule_password(const char *s)
{ return acct_rule_text(s, ACCT_RULE_SECRET_BYTES, (size_t *)0, (size_t *)0); }
static inline int acct_rule_name_char(uint32_t c)
{
    static const char forbidden[] = "\"/\\[]:|<>+=;?,*";
    if (!acct_rule_printable(c)) return 0;
    for (unsigned i = 0; forbidden[i]; i++) if (c == (unsigned char)forbidden[i]) return 0;
    return 1;
}
static inline int acct_rule_name_shape(const char *s, size_t max_chars)
{
    size_t bytes = 0, chars = 0;
    if (!acct_rule_text(s, ACCT_RULE_NAME_BYTES, &bytes, &chars) || !chars || chars > max_chars) return 0;
    for (size_t i = 0; i < bytes;) {
        uint32_t c = 0; unsigned n = acct_rule_utf8((const unsigned char *)s + i, bytes - i, &c);
        if (!acct_rule_name_char(c)) return 0;
        i += n;
    }
    return s[0] != ' ' && s[bytes - 1] != ' ' && s[bytes - 1] != '.';
}
/* A name in a stored record or a lookup: the rule above, up to 31 bytes. */
static inline int acct_rule_name_stored(const char *s) { return acct_rule_name_shape(s, ACCT_RULE_NAME_BYTES - 1); }
/* A new or changed name: also at most 20 characters. */
static inline int acct_rule_name_new(const char *s) { return acct_rule_name_shape(s, ACCT_RULE_NAME_CHARS); }
/* Simple lowercase mapping for the case-insensitive name comparison. */
static inline uint32_t acct_rule_fold(uint32_t c)
{
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c < 0xc0) return c;
    if (c <= 0xde) return c == 0xd7 ? c : c + 32;
    if (c == 0x178) return 0xff;
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14a && c <= 0x177)) return c | 1u;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e)) return (c & 1u) ? c + 1 : c;
    if (c >= 0x391 && c <= 0x3ab && c != 0x3a2) return c + 32;
    if (c >= 0x410 && c <= 0x42f) return c + 32;
    if (c >= 0x400 && c <= 0x40f) return c + 80;
    return c;
}
/* Equal names, case-insensitively, within the 32-byte field. Malformed
 * bytes compare as themselves. */
static inline int acct_rule_name_equal(const char *a, const char *b)
{
    size_t i = 0, j = 0;
    while (i < ACCT_RULE_NAME_BYTES && j < ACCT_RULE_NAME_BYTES) {
        uint32_t x = 0, y = 0;
        unsigned m = acct_rule_utf8((const unsigned char *)a + i, ACCT_RULE_NAME_BYTES - i, &x);
        unsigned n = acct_rule_utf8((const unsigned char *)b + j, ACCT_RULE_NAME_BYTES - j, &y);
        if (!m) { x = (unsigned char)a[i]; m = 1; }
        if (!n) { y = (unsigned char)b[j]; n = 1; }
        if (acct_rule_fold(x) != acct_rule_fold(y)) return 0;
        if (!x) return 1;
        i += m; j += n;
    }
    return 0;
}
#endif
