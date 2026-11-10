/* SPDX-License-Identifier: MIT
 * G14 ScanDisk report text (docs/design/startup-recovery.md 2.4): the
 * summary and statistics of Windows 98's "ScanDisk Results" window, the
 * details of what was found, and SCANDISK.LOG. */
#define _POSIX_C_SOURCE 200809L
/* System headers first: abi.h then leaves the C library's macros alone. */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "recovery.h"
#include "l10n.h"

/* sec-sysvc2: the text is shared with the kernel's startup-report job
 * (ciuki/scandisk_text.h), so both write the same SCANDISK.LOG entries. */
#define SCANDISK_TEXT_VFORMAT vsnprintf
#include "../../src/kernel/include/ciuki/scandisk_text.h"
/* fx-l10n-gaps: the text the user reads (the ScanDisk window, the desktop notice, the recovery tools) is
 * translated; scandisk_log() and the kernel's startup report stay English, so SCANDISK.LOG reads the same
 * whatever the UI language. Every literal of scandisk_report_text_tr() is listed here for the extractor
 * (tests/host/l10n/test_gaps.py keeps the list and the header equal). */
static const char *const scandisk_messages[] = {
    N_("ScanDisk has not checked drive %c: at this start.\n"),
    N_("ScanDisk could not check drive %c: (error %d).\n"),
    N_("ScanDisk checked drive %c: because CiukiOS was not shut down properly.\n"),
    N_("ScanDisk did not find any errors on this drive.\n"),
    N_("ScanDisk found errors on this drive and fixed them all.\n"),
    N_("ScanDisk found errors on this drive. They will be fixed the next time CiukiOS starts.\n"),
    N_("ScanDisk found errors on this drive. Some of them could not be fixed.\n"),
    N_("ScanDisk found errors on this drive.\n"),
    N_("  %u lost file fragments (%u allocation units)%s\n"),
    N_(" saved in"),
    N_(" freed"),
    N_("    %u files in \\%s\n"),
    N_("  %u cross-linked files, %u copied\n"),
    N_("  %u invalid allocation chains ended\n"),
    N_("  %u file sizes corrected\n"),
    N_("  %u invalid directory entries corrected\n"),
    N_("  %u sectors of the file allocation table copies did not match\n"),
    N_("  %u bad sectors: %u free units marked bad, %u units moved\n"),
    N_("  %u unreadable sectors in the system area\n"),
    N_("  First damaged entry: %s\n"),
    N_("\n%14s bytes total disk space\n"),
    N_("%14s bytes in bad sectors\n"),
    N_("%14s bytes in %s folders\n"),
    N_("%14s bytes in %s user files\n"),
    N_("%14s bytes available on disk\n"),
    N_("%14s bytes in each allocation unit\n"),
    N_("%14s total allocation units on disk\n"),
    N_("%14s available allocation units\n"),
    N_("%14s sectors read by the surface scan\n")
};
static const char *scandisk_translate(const char *english) { return ciuki_dgettext(CIUKI_TEXT_DOMAIN, english); }
size_t scandisk_text(const struct ciuki_scandisk *r, char *out, size_t cap)
{ (void)scandisk_messages; return scandisk_report_text_tr(r, out, cap, scandisk_translate); }
int scandisk_log(const char *root, const struct ciuki_scandisk *r, int64_t now)
{
    time_t t = (time_t)now; struct tm tm; char when[32];
    if (localtime_r(&t, &tm)) strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &tm); else snprintf(when, sizeof(when), "?");
    enum { TEXT = 2048, ENTRY = 2304 };
    char *text = malloc(TEXT + ENTRY);
    if (!text) return -ENOMEM;
    char *entry = text + TEXT;
    size_t n = scandisk_log_entry(r, when, text, TEXT, entry, ENTRY);
    /* sec-sysvc: a system log, appended through the SYSTEM log service. */
    int e = sr_log_append(root, "SCANDISK.LOG", entry, n);
    free(text);
    return e;
}
