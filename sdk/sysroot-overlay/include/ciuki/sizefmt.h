/* fx-winunits: sizes as Windows prints them. One shared formatter for every
 * user-visible size in CiukiOS (apps, Setup, Disk Management, Properties,
 * Control Panel, terminal tools).
 *
 * Windows 98/ME/XP label sizes bytes / KB / MB / GB / TB on a binary base
 * (1 KB = 1024 bytes) and format them with Shell StrFormatByteSize and
 * StrFormatKBSize: the largest unit that keeps the integer part below 1000
 * (below 1024 for bytes), three significant digits, the locale's decimal
 * separator ("1,25 MB" in Italian Windows). Never KiB/MiB/GiB/TiB.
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

/* StrFormatByteSize: "512 bytes", "1,00 KB", "12,3 MB", "123 GB".
 * bytes_format is the translated "%llu bytes" format (NULL: English). */
static inline void ciuki_format_size_as(char *out, size_t n, uint64_t bytes, const char *bytes_format)
{
    static const char *const units[] = {"KB", "MB", "GB", "TB"};
    const char *point = localeconv()->decimal_point;
    uint64_t scaled = bytes, hundredths;
    unsigned unit = 0;
    if (!out || !n) return;
    if (bytes < 1024) {
        snprintf(out, n, bytes_format ? bytes_format : "%llu bytes", (unsigned long long)bytes);
        return;
    }
    while (scaled >= 1024ull * 1024ull && unit < 3) { scaled /= 1024; unit++; }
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
