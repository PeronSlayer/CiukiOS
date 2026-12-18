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
#include "../update/ota.h"   /* fx-updatedist: the online client's records (struct ota_check, update_config) */
#include <ciuki/abi.h>
#include <stddef.h>
#include <stdint.h>
#define UPD_W 620
#define UPD_H 540
#define UPD_PACKAGES 32
#define UPD_MANIFEST_MAX 262144u     /* ciuki/update.h CUP_MANIFEST_MAX */
#define UPD_SIGNATURE_MAX 80u
#define UPD_FOLDER "/Documents/Updates"   /* the documented drop folder (ciukios-update.md 8) */
#define UPD_FEED_NOTES_MAX 400u   /* a feed base (160) and a relative notes location (160) joined */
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

/* ---- fx-updatedist: CiukiOS Update online (docs/design/ciukios-update.md 14) ----
 * Check Now reads the signed feed of ciukios.com (ota_check), Download and
 * Install downloads the package into the sealed per-machine cache
 * (ota_download) and stages it as any other package; only an administrator
 * installs (Windows XP Automatic Updates: "Only administrators can add or
 * remove programs, including updates", Server 2003 AU FAQ cc780490;
 * KB 306525). Automatic Updates offers Windows Me's three settings (KB 268331). */
#define UPD_APPLIED "/System/Update/APPLIED.TXT"   /* ciuki/update.h UPDATE_APPLIED: the last applied update */
/* The sentence for a check, download or setting result (every enum ota_status). */
const char *upd_ota_text(enum ota_status);
/* Round 2: the refusal of a download (install 0) or an installation (install 1) for lack of space on drive C:,
 * naming the space needed in MB as Windows counts it (1 MB = 1,048,576 bytes), rounded up. */
void upd_space_text(uint64_t needed, int install, char *out, size_t cap);
/* A size as Windows prints it ("850 KB", "12.3 MB"; ciuki/sizefmt.h, the shared StrFormatByteSize). */
void upd_size_text(uint64_t bytes, char *out, size_t cap);
/* The online result: up to date, the update found (version, size, restart),
 * downloaded and ready (ready 1), for another version, or the error. ready
 * UPD_FOUND_BRIEF gives only the found sentence, which the view follows with
 * the failed download's sentence. */
#define UPD_FOUND_BRIEF 2
void upd_check_text(const struct ota_check *, const struct ota_local *, int ready, char *out, size_t cap);
/* C:\SYSTEM\UPDATE\APPLIED.TXT: identity= and version=, or rolled_back=1. */
struct upd_history { int known, rolled_back; char identity[65], version[48]; };
int upd_history_parse(const char *text, size_t length, struct upd_history *);
void upd_history_text(const struct upd_history *, unsigned generation, int restore, char *out, size_t cap);
/* The Automatic Updates choices, Windows Me's wording (UPDATE_AUTO_* order). */
const char *upd_auto_text(unsigned automatic);

struct upd_host {
    void *ctx;
    int (*call)(void *, struct ciuki_update_job *);         /* 0 or -errno; fills the job */
    int (*restart)(void *);                                  /* ask the desktop for an orderly restart */
    du_lister lister;                                        /* the Browse dialog's folder lister */
    unsigned (*removable)(void *, char folders[][32], unsigned cap);   /* removable-disk roots to scan */
    /* fx-bigfolders round 2: the Browse dialog's folder as a stream (deskui.h du_lister_each), preferred to lister
     * when set: a folder of any size, filled progressively when it is du_posix_list_each. */
    du_lister_each list_each;
    /* fx-updatedist: the online client (apps/update/ota.h, ota_native.h), NULL where it is absent (Check Now and
     * Automatic Updates are then unavailable). check, download and local run on the window's worker thread, never
     * on the UI thread; cancel is polled by every wait and progress sees the download's held/total bytes. */
    void (*config)(void *, struct update_config *);                         /* update.cfg, defaults when absent */
    int (*save_config)(void *, const struct update_config *);               /* call 99 SETTING UPDATES: 0 or -errno */
    int (*admin)(void *);                                                   /* the caller may install (Administrators, SYSTEM) */
    int (*local)(void *, struct ota_local *);                               /* this computer's identity and version */
    enum ota_status (*check)(void *, volatile int *cancel, const struct update_config *, const struct ota_local *,
                             struct ota_check *);
    enum ota_status (*download)(void *, volatile int *cancel, void (*progress)(void *, uint32_t, uint32_t), void *progress_ctx,
                                const struct update_config *, const struct update_feed_record *, struct ciuki_update_cache *,
                                char reason[96]);
    int (*cached)(void *, const struct update_config *, const struct update_feed_record *, struct ciuki_update_cache *);   /* 1: complete */
    /* Round 2: install the download of the record shown (ota_install: free space, then op UPDATE_CACHE STAGE with
     * the record's SHA-256); on the worker thread. OTA_OK, or the refusal with state->error and *needed. */
    enum ota_status (*install)(void *, const struct update_config *, const struct update_feed_record *,
                               struct ciuki_update_cache *, uint64_t *needed);
    int (*url_text)(void *, const struct update_config *, const char *relative, char *out, size_t cap);   /* 0 or -errno */
    int (*open_url)(void *, const char *url);                               /* the browser, through the desktop */
    int (*history)(void *, char *text, size_t cap);                          /* APPLIED.TXT: bytes or -errno */
};
enum { UPD_HEADING = 600, UPD_STATUS, UPD_LIST, UPD_DETAILS, UPD_INSTALL, UPD_BROWSE, UPD_SCAN, UPD_RESTART,
       UPD_CONFIRM, UPD_CANCEL_STAGED, UPD_RESTORE, UPD_CLOSE, UPD_LIST_LABEL,
       UPD_ACTIVITY, UPD_PROGRESS, UPD_RETRY,
       /* fx-updatedist */
       UPD_ONLINE, UPD_CHECK, UPD_DOWNLOAD, UPD_NOTES, UPD_AUTO, UPD_HISTORY,
       UPD_AUTO_DOWNLOAD = 630, UPD_AUTO_NOTIFY, UPD_AUTO_OFF,
       UPD_D_BROWSE = 640, UPD_D_INSTALL, UPD_D_RESTORE, UPD_D_RESTART, UPD_D_INFO,
       UPD_D_AUTO, UPD_D_HISTORY };
/* fx-updatedist: what the online part shows. */
enum upd_online { UPD_ONLINE_IDLE, UPD_ONLINE_CHECKING, UPD_ONLINE_RESULT, UPD_ONLINE_DOWNLOADING };
struct upd_history_read;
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
    /* fx-updatedist: the online part. */
    enum upd_online online;
    struct update_config config;
    struct ota_local local;
    struct ota_check check;          /* the last check (online == UPD_ONLINE_RESULT) */
    int ready;                       /* the cache holds the found package complete and verified */
    int page_install;                /* --page=install: check at once, install from the cache */
    int install_cached;              /* the staging running is the cached download of check.record */
    enum ota_status download;        /* the last download's result (OTA_OK: none failed) */
    uint32_t held, total;            /* the download's progress */
    char online_text[480], notes_url[UPD_FEED_NOTES_MAX];
    /* fx-updatedist round 8 (review r7 finding 2): Update History's read of APPLIED.TXT runs on its own thread
     * (the kernel may wait up to two seconds for a running update operation); NULL when none runs. */
    struct upd_history_read *history_read;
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
/* fx-updatedist: Check Now (on the worker thread); 0, or -EBUSY while a step runs, -ENOSYS without the client. */
int upd_check_now(struct upd_app *);
/* /Programs/update --page=install: check at once and land on the update found or ready to install. */
void upd_open_install(struct upd_app *);
/* /Programs/update <file.cup> (the .cup association): that package selected, ready to install. */
void upd_open_file(struct upd_app *, const char *path);
/* The desktop refused to open the release notes (result is -errno). */
void upd_notes_refused(struct upd_app *, int result);
#endif
