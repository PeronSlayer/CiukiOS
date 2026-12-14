/* SPDX-License-Identifier: MIT
 * fx-bc-ux1 (SY-14, SM-1, SM-5): CiukiOS Update, the update centre opened by
 * Start > CiukiOS Update and Start > Settings > CiukiOS Update. Windows 98's
 * Windows Update "scans your system, generates a list of items that can be
 * updated, and then installs the files for the items you choose"; its
 * Restore page uninstalls the last update (Resource Kit, wrkc27_2.htm
 * "Using Windows Update"). CiukiOS maps it to its signed update packages
 * (.cup, docs/design/ciukios-update.md 3): the centre lists the packages in
 * the update folders and on removable disks, tells which one applies to the
 * installed identity, stages it through call 99 CIUKI_RECOVERY_UPDATE
 * (administrators only; the kernel verifies the signature and every hash)
 * and offers the restart that installs it; Restore returns to the previous
 * version. The manifest is only read here, never trusted: the kernel is the
 * authority. Decisions and sources: docs/validation/fx-bc-ux1.md. */
#ifndef CIUKI_ACC_UPDATE_CENTRE_H
#define CIUKI_ACC_UPDATE_CENTRE_H
#include "acc.h"
#include <ciuki/abi.h>
#include <stddef.h>
#include <stdint.h>
#define UPD_W 620
#define UPD_H 540
#define UPD_PACKAGES 32
#define UPD_MANIFEST_MAX 262144u     /* ciuki/update.h CUP_MANIFEST_MAX */
#define UPD_SIGNATURE_MAX 80u
#define UPD_FOLDER "/Documents/Updates"   /* the documented drop folder (ciukios-update.md 8) */
/* What a package is to this installation. */
enum upd_state { UPD_READY, UPD_STAGED, UPD_INSTALLED, UPD_OTHER_BASE, UPD_NEWER_AGENT, UPD_INVALID };
struct upd_package {
    char path[256], version[48], created[32];
    char base_identity[65], target_identity[65];
    unsigned cup, files, patches, removes;
    uint64_t payload;
    enum upd_state state;
};
/* Parse the "CUP1" header and the manifest text (the first 16 + m bytes of
 * the file). 0, or -EINVAL / -EOVERFLOW for a malformed package. */
int upd_parse(const uint8_t *bytes, size_t length, struct upd_package *out);
/* Read and parse one file (at most the header and the manifest). */
int upd_read(const char *path, struct upd_package *out);
/* Classify against the installed status (CIUKI_UPDATE_STATUS output). */
void upd_classify(struct upd_package *, const struct ciuki_update_job *status);
/* Append the *.cup files of folder (not recursive), sorted by version then
 * path, skipping paths already listed. Returns the new count; a missing
 * folder adds nothing. */
unsigned upd_scan(const char *folder, struct upd_package *list, unsigned count, unsigned cap);
const char *upd_state_text(enum upd_state);
/* fx-deskurgent: Available updates lists only what can be installed (Windows
 * Update offers what applies): ready packages and the one already staged.
 * Applied, emptied, foreign and unreadable packages are not offered. */
int upd_listed(enum upd_state);
/* The sentence a Browse of an unlisted package answers with (path for an invalid one). */
const char *upd_unlisted_text(enum upd_state, const char *path, char *out, size_t cap);
/* The headline of the activity panel: the phase, then the package; a phase
 * that already ends a sentence is not followed by a colon, and the version
 * shows without its build metadata (everything from '+'). */
void upd_activity_text(uint32_t phase, const char *phase_name, const char *title, const char *version, char *out, size_t cap);
/* The status line of the installation, translated. */
void upd_status_text(const struct ciuki_update_job *, char *out, size_t cap);
/* The error of a refused action, translated. */
const char *upd_error_text(int error);

struct upd_host {
    void *ctx;
    int (*call)(void *, struct ciuki_update_job *);         /* 0 or -errno; fills the job */
    int (*restart)(void *);                                  /* ask the desktop for an orderly restart */
    du_lister lister;                                        /* the Browse dialog's folder lister */
    unsigned (*removable)(void *, char folders[][32], unsigned cap);   /* removable-disk roots to scan */
    /* fx-bigfolders round 2: the Browse dialog's folder as a stream (deskui.h du_lister_each), preferred to lister
     * when set: a folder of any size, filled progressively when it is du_posix_list_each. */
    du_lister_each list_each;
};
enum { UPD_HEADING = 600, UPD_STATUS, UPD_LIST, UPD_DETAILS, UPD_INSTALL, UPD_BROWSE, UPD_SCAN, UPD_RESTART,
       UPD_CONFIRM, UPD_CANCEL_STAGED, UPD_RESTORE, UPD_CLOSE, UPD_LIST_LABEL,
       UPD_ACTIVITY, UPD_PROGRESS, UPD_RETRY,
       UPD_D_BROWSE = 640, UPD_D_INSTALL, UPD_D_RESTORE, UPD_D_RESTART, UPD_D_INFO };
struct upd_app {
    struct du_ui *ui; const struct upd_host *host;
    struct ciuki_update_job status;
    int status_error, closing;
    /* fx-areafix-life2: a close request arrived while the worker ran; the
     * window closes once the step has ended and its answer was given. */
    int close_after;
    uint32_t prompted_sequence;
    char prompted_target[68];
    struct upd_worker *worker;
    int installed_here;   /* upd13b: this window ran an installation (its bar may stay full when it is done) */
    struct upd_package packages[UPD_PACKAGES];
    unsigned count;
    int selected;
    char status_text[320], details[400];
    char labels[UPD_PACKAGES][96];
    struct du_item items[UPD_PACKAGES];
    int visible[UPD_PACKAGES];   /* package index of each listed row */
    unsigned visible_count;
};
/* The desktop refused the restart request (result is -errno). */
void upd_restart_refused(struct upd_app *, int result);
void upd_attach(struct upd_app *, struct du_ui *, const struct upd_host *);
void upd_event(struct du_ui *, const struct du_event *, void *);
void upd_paint(struct du_ui *, void *);
/* Reread the status and the package folders (removable disks too when asked). */
void upd_refresh(struct upd_app *, int removable);
void upd_poll(struct upd_app *);
void upd_destroy(struct upd_app *);
/* fx-areafix-life2: the window's close request. 1: close now; 0: the
 * worker is running, the user is told that CiukiOS Update closes when the
 * current step ends (upd_close_due then says when). */
int upd_close_request(struct upd_app *);
/* 1 when a deferred close may happen: the worker ended and no question or
 * result (the restart question included) is still on screen. */
int upd_close_due(const struct upd_app *);
/* Stage the selected package; 0 or -errno. */
int upd_install(struct upd_app *);
#endif
