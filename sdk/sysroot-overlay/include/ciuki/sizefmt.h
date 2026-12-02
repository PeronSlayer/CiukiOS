/* fx-winunits: sizes as Windows prints them. One shared formatter for every
 * user-visible size in CiukiOS (apps, Setup, Disk Management, Properties,
 * Control Panel, terminal tools).
 *
 * Windows 98/ME/XP label sizes bytes / KB / MB / GB / TB on a binary base
 * (1 KB = 1024 bytes) and format them with Shell StrFormatByteSize and
 * StrFormatKBSize: the largest unit that keeps the integer part below 1000
 * (below 1024 for bytes), three significant digits, the user's Regional
 * Settings decimal separator ("1,25 MB" in Italian Windows), also in programs
 * that keep the C locale. Never KiB/MiB/GiB/TiB.
 * docs/validation/fx-winunits.md.
 *
 * Header-only (static inline) so that host tests and SDK programs need no
 * extra object. SPDX-License-Identifier: MIT */
#ifndef CIUKI_SIZEFMT_H
#define CIUKI_SIZEFMT_H

#include <locale.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* The decimal separator: the user's Regional Settings, as StrFormatByteSize uses them whatever the program's C
 * library locale (libciuki, fx-winunits2). Programs built on CiukiOS's C library (newlib with libciuki) take it
 * from libciuki; host builds (glibc, where ciuki/abi.h also defines __CIUKIOS__) use the C library's locale. */
/* CIUKI_USER_METRIC: 1 when the Regional Settings measurement system is metric (iMeasure 0): a new page is A4,
 * as Windows takes the default paper from the country (LOCALE_IPAPERSIZE); 0 (U.S.): Letter. Host builds: 0. */
#if defined(__CIUKIOS__) && defined(__NEWLIB_H__)   /* <newlib.h>, included by <stdio.h> above */
const char *__ciuki_user_decimal_point(void);
int __ciuki_user_metric(void);
#define CIUKI_SIZEFMT_DECIMAL() __ciuki_user_decimal_point()
#define CIUKI_USER_METRIC() __ciuki_user_metric()
#else
#define CIUKI_SIZEFMT_DECIMAL() (localeconv()->decimal_point)
#define CIUKI_USER_METRIC() 0
#endif

/* StrFormatByteSize: "512 bytes", "1,00 KB", "12,3 MB", "123 GB".
 * bytes_format is the translated "%llu bytes" format (NULL: English). */
static inline void ciuki_format_size_as(char *out, size_t n, uint64_t bytes, const char *bytes_format)
{
    static const char *const units[] = {"KB", "MB", "GB", "TB"};
    const char *point = CIUKI_SIZEFMT_DECIMAL();
    uint64_t scaled = bytes, hundredths;
    unsigned unit = 0;
    if (!out || !n) return;
    if (bytes < 1024) {
        snprintf(out, n, bytes_format ? bytes_format : "%llu bytes", (unsigned long long)bytes);
        return;
    }
    /* fx-winunits2: the next unit from 1000 of the current one, as shlwapi's table (Wine 10.0 dlls/shlwapi/string.c
     * StrFormatByteSizeW: KB below 1,024,000 bytes, then MB): 1000 KB is "0.97 MB", never "1000 KB". */
    while (scaled >= 1000ull * 1024ull && unit < 3) { scaled /= 1024; unit++; }
    hundredths = scaled * 100 / 1024;
    if (hundredths < 1000)
        snprintf(out, n, "%llu%s%02llu %s", (unsigned long long)(hundredths / 100), point, (unsigned long long)(hundredths % 100), units[unit]);
    else if (hundredths < 10000)
        snprintf(out, n, "%llu%s%llu %s", (unsigned long long)(hundredths / 100), point, (unsigned long long)(hundredths % 100 / 10), units[unit]);
    else
        snprintf(out, n, "%llu %s", (unsigned long long)(hundredths / 100), units[unit]);
}

static inline void ciuki_format_size(char *out, size_t n, uint64_t bytes) { ciuki_format_size_as(out, n, bytes, NULL); }

/* StrFormatKBSize companion for values the system reports in KB: "128 MB". */
static inline void ciuki_format_size_kb(char *out, size_t n, uint64_t kb) { ciuki_format_size_as(out, n, kb * 1024ull, NULL); }

#endif
