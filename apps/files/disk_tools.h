/* SPDX-License-Identifier: MIT -- private Files/shell entry points. */
#ifndef CIUKI_FILES_DISK_TOOLS_H
#define CIUKI_FILES_DISK_TOOLS_H
#include "model.h"
#include "../../sdk/sysroot-overlay/include/ciuki/intl.h"   /* N_() */
enum { FM_TOOL_NONE, FM_TOOL_DEFRAG, FM_TOOL_CLEANUP, FM_TOOL_CONVERT, FM_TOOL_BACKUP };
struct fm_disk_tool { const char *name, *label, *argument; };
static const struct fm_disk_tool fm_disk_tools[] = {
    {"defrag", N_("Disk Defragmenter"), "--disk-tool=defrag"},
    {"cleanup", N_("Disk Cleanup"), "--disk-tool=cleanup"},
    {"convert", N_("Drive Converter (FAT32)"), "--disk-tool=convert"},
    {"backup", N_("Backup"), "--disk-tool=backup"},
};
#define FM_DISK_TOOL_COUNT (sizeof(fm_disk_tools) / sizeof(*fm_disk_tools))
/* Missing settings use CHECK; corrupt records never publish partial flags. */
int fm_defrag_settings_load(const struct fm_vfs *, unsigned *flags);
int fm_defrag_settings_save(const struct fm_vfs *, unsigned flags);
/* Parse one --disk-tool=<name>[:C] argument. drive=-1 requests the chooser. */
int fm_disk_tool_parse(const char *, int *tool, int *drive);
/* fx-win16beta round 3: --format=X:[,full][,sysonly] opens the Format dialog of drive X alone, for a caller that waits
 * for the outcome (the Win16 SHELL.400 SHFormatDrive, sdk/win16/ui/win98api.c). full and sysonly are SHFormatDrive's
 * SHFMT_OPT_FULL (1: a full format, not Quick) and SHFMT_OPT_SYSONLY (2: the system files are copied, a startup disk)
 * (Microsoft Learn, SHFormatDrive). The process ends with the low byte of SHFormatDrive's answer: FM_FORMAT_DONE when
 * the format completed (the format ID 0, the medium's own capacity), else SHFMT_NOFORMAT FFFFFFFDh (the drive cannot
 * be formatted), SHFMT_CANCEL FFFFFFFEh (the format was cancelled) or SHFMT_ERROR FFFFFFFFh (Windows SDK shlobj.h). */
enum { FM_FORMAT_DONE=0, FM_FORMAT_NOFORMAT=0xfd, FM_FORMAT_CANCEL=0xfe, FM_FORMAT_ERROR=0xff };
#define FM_FORMAT_FULL 1u
#define FM_FORMAT_SYSONLY 2u
int fm_format_parse(const char *, int *drive, unsigned *options);
#endif
