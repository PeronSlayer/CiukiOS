/* fx-inst-msi: ConvertSidToStringSidA/W, the string form of a SID that the
 * sec-user-05 identity facade (identity.c) hands out: S-1-5-21-A-B-C-uid for
 * local accounts, S-1-5-18, S-1-5-32-544... Format of Microsoft's
 * "ConvertSidToStringSidW" and "SID Components" pages
 * (https://learn.microsoft.com/en-us/windows/win32/api/sddl/nf-sddl-convertsidtostringsidw,
 * https://learn.microsoft.com/en-us/windows/win32/secauthz/sid-components):
 * "S-" revision "-" authority, the authority in decimal unless one of its two
 * high bytes is set (then 0x and twelve hexadecimal digits), then "-" and
 * each subauthority in decimal; the buffer comes from LocalAlloc and the
 * caller releases it with LocalFree. Wine 10.0's MSI keys its per-user
 * registration (UserData\<SID>) and the UserSID property on this string.
 * Pure text over the caller's SID bytes: no right is granted or checked.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include "internal.h"
#ifdef W32_HOST_MODEL
#define IMPORT
#else
#define IMPORT __declspec(dllimport)
#endif
IMPORT void *W32API LocalAlloc(uint32_t, uint32_t);

/* Longest text: "S-255-0x" + 12 hex + 15 * "-4294967295" + NUL. */
#define SID_TEXT_MAX (8u + 12u + 15u * 11u + 1u)

static uint32_t append_decimal(char *out, uint32_t at, uint64_t value)
{
    char digits[20];
    uint32_t n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (n)
        out[at++] = digits[--n];
    return at;
}

/* 0 or the Win32 error; TEXT receives the NUL-terminated string. */
static uint32_t sid_text(const void *sid, char text[SID_TEXT_MAX])
{
    const uint8_t *s = sid;
    if (!s)
        return 87;
    if (s[0] != 1 || s[1] > 15)
        return 1337; /* ERROR_INVALID_SID */
    uint32_t at = 0;
    text[at++] = 'S';
    text[at++] = '-';
    at = append_decimal(text, at, s[0]);
    text[at++] = '-';
    if (s[2] || s[3]) {
        static const char hex[] = "0123456789ABCDEF";
        text[at++] = '0';
        text[at++] = 'x';
        for (unsigned k = 2; k < 8; k++) {
            text[at++] = hex[s[k] >> 4];
            text[at++] = hex[s[k] & 15];
        }
    } else {
        uint32_t authority = (uint32_t)s[4] << 24 | (uint32_t)s[5] << 16 | (uint32_t)s[6] << 8 | s[7];
        at = append_decimal(text, at, authority);
    }
    for (unsigned k = 0; k < s[1]; k++) {
        const uint8_t *p = s + 8 + 4 * k;
        text[at++] = '-';
        at = append_decimal(text, at, p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
    }
    text[at] = 0;
    return 0;
}

static int convert(const void *sid, void **out, int wide)
{
    char text[SID_TEXT_MAX];
    if (!out) {
        w32r_last_error(87);
        return 0;
    }
    uint32_t e = sid_text(sid, text);
    if (e) {
        w32r_last_error(e);
        return 0;
    }
    uint32_t n = 0;
    while (text[n])
        n++;
    uint8_t *buffer = LocalAlloc(0 /* LMEM_FIXED */, (n + 1) * (wide ? 2u : 1u));
    if (!buffer) {
        w32r_last_error(8);
        return 0;
    }
    for (uint32_t k = 0; k <= n; k++) {
        if (wide)
            ((WCHAR *)(void *)buffer)[k] = (uint8_t)text[k];
        else
            buffer[k] = (uint8_t)text[k];
    }
    *out = buffer;
    return 1;
}

int W32API ConvertSidToStringSidA(const void *sid, char **text) { return convert(sid, (void **)text, 0); }
int W32API ConvertSidToStringSidW(const void *sid, WCHAR **text) { return convert(sid, (void **)text, 1); }
