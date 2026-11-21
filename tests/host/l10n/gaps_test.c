/* fx-l10n-gaps: prints the translated texts of the three runtime paths the lanes left in English:
 * ciuki_dstrerror(), the ScanDisk report text and the hardware report body.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <sys/types.h>
#include <stdio.h>
#include <string.h>
#include "../../../sdk/libciuki/intl_runtime.h"
#define SCANDISK_TEXT_VFORMAT vsnprintf
#include <ciuki/scandisk_text.h>
#include "../../../apps/hwreport/report.h"
#include "../../../apps/files/transfer_ui.h"

static const char *translate(const char *english) { return ciuki_dgettext("sysrecovery", english); }

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    if (!strcmp(argv[1],"files-errors")) {
        const int errors[]={EACCES,EROFS,ENOSPC,EEXIST,EINVAL,ENAMETOOLONG,EILSEQ,EPIPE,EMFILE};
        for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++)printf("%d=%s\n",errors[i],fm_error_reason(-errors[i]));
        printf("folder=%s\n",ciuki_dgettext("files","New Folder"));return 0;
    }
    if (!strcmp(argv[1], "strerror")) {
        printf("ENOENT=%s\n", ciuki_dstrerror("sysrecovery", ENOENT));
        printf("EACCES=%s\n", ciuki_dstrerror("sysrecovery", EACCES));
        printf("ENOSPC=%s\n", ciuki_dstrerror("sysrecovery", ENOSPC));
        printf("ETIMEDOUT=%s\n", ciuki_dstrerror("sysrecovery", ETIMEDOUT));
        printf("EAGAIN=%s\n", ciuki_dstrerror("sysrecovery", EAGAIN));
        printf("UNKNOWN=%s\n", ciuki_dstrerror("sysrecovery", 9999));
        printf("ZERO=%s\n", ciuki_dstrerror("sysrecovery", 0));
        return 0;
    }
    if (!strcmp(argv[1], "scandisk")) {
        struct ciuki_scandisk r; char out[2048];
        memset(&r, 0, sizeof(r));
        r.drive = 2; r.flags = CIUKI_SCANDISK_RAN | CIUKI_SCANDISK_ERRORS | CIUKI_SCANDISK_FIX | CIUKI_SCANDISK_FIXED;
        r.cluster_bytes = 4096; r.clusters = 130000; r.free_clusters = 100000; r.files = 1234; r.directories = 56;
        r.lost_chains = 2; r.lost_clusters = 7; r.salvaged_files = 2; strcpy(r.found, "FOUND.000");
        scandisk_report_text_tr(&r, out, sizeof(out), translate);
        fputs(out, stdout);
        puts("---- english log");
        scandisk_report_text(&r, out, sizeof(out));
        fputs(out, stdout);
        return 0;
    }
    if (!strcmp(argv[1], "hwreport")) {
        struct hr_source s; static char out[HR_TEXT_MAX]; size_t length = 0;
        memset(&s, 0, sizeof(s));
        if (hr_format(&s, out, sizeof(out), &length)) return 1;
        fputs(out, stdout);
        return 0;
    }
    return 2;
}
