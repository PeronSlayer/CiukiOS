/* SPDX-License-Identifier: MIT
 * G14 /Programs/scandisk: ScanDisk (docs/design/startup-recovery.md 2.4;
 * Windows 98 Resource Kit "Using ScanDisk"). */
#ifndef CIUKI_ACCESSORIES_SCANDISK_H
#define CIUKI_ACCESSORIES_SCANDISK_H
#include "acc.h"
#include <ciuki/abi.h>
#define SD_W 420
#define SD_H 318
enum { SD_DRIVES = 1, SD_LABEL, SD_TYPE, SD_STANDARD, SD_THOROUGH, SD_AUTOFIX, SD_SAVE_LOST, SD_COPY_CROSS,
       SD_START, SD_CLOSE, SD_STATUS, SD_PROGRESS, SD_RESULT, SD_TIMER, SD_M_ABOUT, SD_M_EXIT };
struct scandisk_app {
    struct du_ui *ui;
    struct du_item items[26]; char labels[26][24]; unsigned drives[26], count;
    unsigned pending;                      /* drives still to check, as a bit mask */
    struct ciuki_scandisk last;
    char report[DU_DIALOG_TEXT];
    struct du_menu_item file_items[1], help_items[1]; struct du_menu menus[2];
    int checking, test, stopping, close_pending, preview;
    unsigned completed, selected_count;
    struct scandisk_worker *worker;
    void (*quit)(void *); void *host;      /* closes the window (main) */
    /* fx-win16beta round 3: Windows 98's "scandskw [drive:] [/N] [/P]" (Resource Kit ch. 10, ScanDisk command syntax).
     * noninteractive (/N): the check starts and the window closes by themselves; a drive with errors still stops for
     * its report. requested: the drives named on the command line (bit 0 = A:); missing: those ScanDisk cannot list. */
    int noninteractive, auto_quit;
    uint32_t requested, missing;
    /* The last check's outcome, for scandisk_exit_code (Table 10.7) */
    unsigned checked, unchecked, unfixed, fixed;
    int cancelled, failed, short_memory;
};
/* fx-win16beta round 3: [--channel-fd=N] [--test=scandisk] [--preview] [--noninteractive] [drive ...], a drive being a
 * root ("/", "/mnt/d") or "D:"; 0, or 2 for a usage error. */
struct scandisk_options { int channel, test, preview, noninteractive; uint32_t drives; };
int scandisk_arguments(int argc, char **argv, struct scandisk_options *);
/* drive: the drive to select first (0 = A:), or -1 for C:; a->requested, when set before, selects those drives. */
void scandisk_attach(struct scandisk_app *, struct du_ui *, int drive);
/* The Windows 98 ScanDisk exit code of the last check (Resource Kit, Table 10.7 "Exit codes after ScanDisk has
 * finished"): 0 no errors, 1 errors found and all fixed, FBh insufficient memory, FCh errors not all fixed, FDh a drive
 * could not be checked, FEh the check was cancelled (or never started), FFh terminated because of an error. */
int scandisk_exit_code(const struct scandisk_app *);
void scandisk_event(struct du_ui *, const struct du_event *, void *);
/* Drive letter index of an absolute path ("/" C:, "/mnt/d/..." D:), or -1. */
int scandisk_drive_of(const char *path);
/* Safe stop/close boundary is a completed drive, not an interrupted repair. */
int scandisk_close_request(struct scandisk_app *);
void scandisk_destroy(struct scandisk_app *);
#endif
