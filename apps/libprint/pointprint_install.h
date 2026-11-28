/* Point and Print installation sequencing (P4): installed-driver detection, Keep/Replace, printer name / default /
 * DOS capture applied only at commit, optional test page, and one attempt per printer across windows. This module
 * has no authority of its own: the privileged publication and registration are the commit callback (the broker);
 * nothing here writes the protected store, the registry or the queue. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_INSTALL_H
#define CIUKI_POINTPRINT_INSTALL_H
#include "pointprint_store.h"

/* The canonical \\server\queue grammar of a target: 0 or -EINVAL. The broker applies the same rule. Continuation 21: PP_LOCAL_TARGET is the one other
 * target, "the installation media of this computer" (the Add Printer Wizard's Have Disk and AddPrinterDriver, no server): the kernel consent record, the broker
 * and the wizard key such an installation on it. Its grammar (\\.\LOCAL) is a valid consent target (a Windows local-device prefix, never a server name) and
 * cannot be a network printer, so it can never name a Point and Print connection. */
int pp_install_target_valid(const char *target);
int pp_install_target_local(const char *target);   /* 1 for PP_LOCAL_TARGET */
enum pp_existing { PP_EXISTING_NONE = 0, PP_EXISTING_SAME, PP_EXISTING_DIFFERENT };
/* The user's answer for a different installed driver ("Keep existing driver (recommended)" / "Replace existing
 * driver"). Replacing a driver whose revision is lower than the installed one is a downgrade and needs its own
 * explicit answer; an in-use driver is never replaced. */
enum pp_answer { PP_ANSWER_NONE = 0, PP_ANSWER_KEEP, PP_ANSWER_REPLACE, PP_ANSWER_REPLACE_DOWNGRADE };

struct pp_install_request {
    char target[PP_PATH];       /* the canonical \\server\queue the user selected */
    uint64_t consent_ticket;    /* the controller's consent for this metadata generation */
    uint8_t manifest_digest[32];/* the candidate package (the store directory name once published) */
    uint8_t binding[32];
    unsigned bound;
    char model[128];
    enum pp_existing existing;  /* what detection found */
    enum pp_answer answer;      /* NONE unless existing==DIFFERENT */
    uint8_t existing_digest[32];
    char printer_name[64];
    unsigned make_default;      /* 0 or 1 */
    unsigned capture;           /* 0: none, 1..3: LPT1..LPT3 */
    /* Continuation 21. driver_only: install the driver (files, store, Environments\Windows 4.0\Drivers key) and create no printer: AddPrinterDriver, and the
     * driver half of the wizard's Have Disk. Only for PP_LOCAL_TARGET and only an administrator may (Windows XP: installing a driver without Point and Print
     * from a server is an administrator's act). port: the local printer's port or output file when the printer is created by the user's process after the
     * commit (empty: the target, as for a network connection); it never crosses to the broker. */
    unsigned driver_only;
    char port[PP_PATH];
};
struct pp_install_result {
    unsigned printer_index;     /* the new printer's slot */
    unsigned replaced;          /* the previous generation was replaced */
};
struct pp_install_ops {
    void *ctx;
    uint64_t (*now)(void *);
    int (*poll)(void *);        /* initiating session still live, not cancelled: 0, else negative errno */
    /* How many printers use the driver generation `digest`: >= 0, or negative errno (fail closed). */
    int (*in_use)(void *, const uint8_t digest[32]);
    /* The checked privileged publication, registration and printer creation. 0 or negative errno. After 0 the
     * printer exists: later failures are never reported as an installation rollback. -ENOSYS: no broker. */
    int (*commit)(void *, const struct pp_install_request *, struct pp_install_result *);
    /* A test page through the installed driver and the spooler. */
    int (*test_page)(void *, unsigned printer_index);
};
enum pp_install_state { PP_INSTALL_OPEN, PP_INSTALL_DETECTED, PP_INSTALL_READY, PP_INSTALL_COMMITTED, PP_INSTALL_CANCELLED,
                        PP_INSTALL_FAILED };
struct pp_install_view {
    enum pp_install_state state;
    enum pp_existing existing;
    uint8_t existing_digest[32];
    uint32_t existing_revision, candidate_revision;
    unsigned existing_in_use;   /* printers using the installed generation, learned at detection */
    unsigned generations;       /* published generations of this model */
    unsigned printer_index;     /* after commit */
};
struct pp_install;
/* Chooses which published generation of a model counts as "installed": a generation with the candidate's own manifest
 * digest (SAME) wherever it is in the list, else the highest revision (DIFFERENT); none: NONE. Shared by the wizard's
 * detection and the broker's independent re-detection. */
int pp_install_select(const struct pp_store_entry *found, unsigned count, const uint8_t candidate[32],
                      enum pp_existing *existing, uint8_t digest[32], uint32_t *revision);
/* Pins the metadata, manifest, binding, consent ticket and callbacks by value. store_root is the verified protected
 * store (only read here). */
int pp_install_open(const char *store_root, const struct pp_metadata *, const struct pp_manifest *,
                    const uint8_t binding[32], const char *target, uint64_t consent_ticket,
                    const struct pp_install_ops *, struct pp_install **);
void pp_install_close(struct pp_install *);
int pp_install_view(const struct pp_install *, struct pp_install_view *);
/* Finds published generations of the model. Moves OPEN -> DETECTED. Fail closed on an unreadable store. */
int pp_install_detect(struct pp_install *);
/* DIFFERENT only. KEEP uses the installed generation (the candidate is not published). REPLACE needs the installed
 * generation unused (-EBUSY otherwise: the visible busy result), and a candidate revision not below the installed
 * one unless REPLACE_DOWNGRADE (-ESTALE otherwise). Moves DETECTED -> READY for SAME/NONE/answered DIFFERENT. */
int pp_install_answer(struct pp_install *, enum pp_answer);
/* SAME and NONE need no answer; calling answer() for them is -EINVAL. This moves to READY without an answer. */
int pp_install_ready(struct pp_install *);
/* Applies the name, default flag and DOS capture, all at once and only here: validates them, rechecks the session,
 * runs the commit callback. Success -> COMMITTED. Failure before the callback returns, or the callback's error, ->
 * FAILED with nothing applied (the callback owns its own rollback). The callback's -EAGAIN (the signature warning
 * needs the user's Continue; nothing was applied) leaves the installation READY and is returned. */
int pp_install_commit(struct pp_install *, const char *printer_name, unsigned make_default, unsigned capture,
                      struct pp_install_result *);
/* Before commit, for a PP_LOCAL_TARGET installation only (-EINVAL otherwise, or after commit): a driver-only installation (printer name, default flag and
 * capture are then ignored by commit; the name may be NULL) or the local port of the printer the user's process creates. */
int pp_install_set_driver_only(struct pp_install *);
int pp_install_set_port(struct pp_install *, const char *port);
/* After COMMITTED: a test page. Its failure never undoes the installation. */
int pp_install_test_page(struct pp_install *);
/* Cancel: before the callback runs nothing was applied (state CANCELLED). After COMMITTED -> -EALREADY (use Remove). */
int pp_install_cancel(struct pp_install *);

/* One Point and Print attempt per printer for a user session across windows: an exclusive lock directory below
 * lock_root named from the canonical target, owned by this process and stolen only from a dead owner. -EBUSY when
 * another live window already runs the attempt (its window should be raised instead). */
int pp_install_lock(const char *lock_root, const char *target, char token[PP_PATH]);
void pp_install_unlock(const char *token);
#endif
