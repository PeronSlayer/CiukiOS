/* Point and Print installer-broker core (the checks and the commit sequence of the SYSTEM broker).
 * This is the portable, host-tested part of the broker of docs/design/user-security-kernel.md ("Point and Print broker
 * exception"): it decides and sequences, and every privileged effect (consent lookup, session liveness, machine
 * registry, printer creation, journal) is a callback the real SYSTEM service supplies from its kernel-authenticated
 * channel. It runs no driver code and opens no client path: the package is the broker's own immutable snapshot.
 * The kernel channel that delivers a request and the subject is not part of this file: see the design document,
 * "Continuation 16: the broker channel". SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_BROKER_H
#define CIUKI_POINTPRINT_BROKER_H
#include "pointprint_install.h"
#include "pointprint_registry.h"
#include "pointprint_trust.h"

/* The role of the authenticated subject, from the kernel (never from the request). */
enum pp_broker_role { PP_ROLE_GUEST = 0, PP_ROLE_STANDARD = 1, PP_ROLE_ADMIN = 2 };
struct pp_broker_subject {
    uint32_t uid;
    uint32_t session;
    enum pp_broker_role role;
};
/* Journal phases written (durably) before the next effect starts, so a crash is recoverable from the journal. */
/* PP_PHASE_RECONCILED (continuation 18): written by the service's recovery pass (pointprint_service.h pps_reconcile) once an
 * abandoned registration (PUBLISHED or DRIVER_REGISTERED without a printer) has been settled. */
/* PP_PHASE_DRIVER_INSTALLED (continuation 21): the end of a driver-only installation (no printer exists or is to be created); recovery treats it as complete. */
enum pp_broker_phase { PP_PHASE_PUBLISHED = 1, PP_PHASE_DRIVER_REGISTERED = 2, PP_PHASE_PRINTER_CREATED = 3, PP_PHASE_RECONCILED = 4,
                       PP_PHASE_DRIVER_INSTALLED = 5 };
struct pp_broker_ops {
    void *ctx;
    uint64_t (*now)(void *);                 /* monotonic milliseconds */
    int (*poll)(void *);                     /* the retained subject's session is live and not cancelled: 0, else errno */
    int64_t (*utc)(void *);                  /* UTC seconds, for certificate validity */
    int (*random)(void *, uint8_t nonce[16]);/* nonce of the store attempt */
    /* The consent the kernel recorded for exactly this subject, target and manifest generation (ticket from the
     * request). 0 only when it matches; anything else refuses the install. */
    int (*consent)(void *, const struct pp_broker_subject *, uint64_t ticket, const char *target,
                   const uint8_t manifest[32]);
    /* HKLM\Software\Microsoft\Driver Signing Policy: 0, 1 or 2 (Windows 98 default 0). Failure refuses. */
    int (*signing_policy)(void *, unsigned *policy);
    /* Printers using the installed generation (>= 0) or negative errno (fail closed). */
    int (*in_use)(void *, const uint8_t digest[32]);
    /* Machine registry broker: create or overwrite one key with exactly these values / remove one key. */
    int (*registry_put)(void *, const struct pp_reg_key *);
    int (*registry_remove)(void *, const char *path);
    /* The initiating profile's printer: the association, the default flag and the DOS capture. Returns the printer
     * index. The record is the Printers key content projection. */
    int (*printer_create)(void *, const struct pp_broker_subject *, const struct pp_reg_key *printer,
                          unsigned make_default, unsigned capture, unsigned *index);
    int (*fence)(void *, enum pp_broker_phase, const uint8_t manifest[32]);
};
struct pp_broker_request {
    struct pp_install_request install;   /* as the client built it: only a proposal, every field is rechecked */
    unsigned acknowledged;               /* the user pressed Continue on the signature warning of policy 1 */
    /* 1: the broker does not create the printer: the initiating user's own process does, in its own profile, and
     * answers with pp_broker_finish (continuation 17: the SYSTEM service never writes a user's profile). */
    unsigned defer_printer;
    /* Continuation 21: the request's own driver_only and local target decide (struct pp_install_request); an administrator only. A driver-only commit registers the
     * driver and ends: no printer is created or deferred (result.pending stays 0), the journal ends at PP_PHASE_DRIVER_INSTALLED. */
};
struct pp_broker_result {
    struct pp_install_result install;
    enum pp_signature signature;         /* verdict of the verifier for the candidate (also on a refusal) */
    enum pp_trust_reason reason;
    enum pp_trust_action action;         /* ALLOW / WARN / BLOCK under the policy */
    unsigned policy;
    unsigned reused;                     /* the generation was already published */
    unsigned published;                  /* 1 once the package generation is visible in the store */
    /* defer_printer: 1 after the driver is registered and the printer is still to be created; what the finish needs. */
    unsigned pending;
    unsigned pending_driver_new;         /* this call wrote the driver key (a failed finish removes it again) */
    char pending_driver_path[PP_PATH];
    uint8_t pending_manifest[32];        /* the generation the printer will use: the installed one under KEEP */
};
/* One commit. `package` is the broker's own reopened snapshot of the candidate generation (never a client path).
 * Order and refusals, first failing wins, nothing is changed before the fence of step 6:
 *   1. arguments, Guest refused (-EACCES), target grammar, session live;
 *   2. the request's manifest digest and model equal the snapshot's (-ESTALE), metadata structurally valid;
 *   3. consent matches (callback error);
 *   4. existing driver: NONE/SAME need no answer; DIFFERENT needs KEEP/REPLACE (-EINVAL), REPLACE of an in-use driver
 *      is -EBUSY, a downgrade needs REPLACE_DOWNGRADE (-ESTALE) and REPLACE_DOWNGRADE of a non-downgrade is -EINVAL;
 *   5. signature policy on the candidate unless KEEP: BLOCK -> -EPERM, WARN without `acknowledged` -> -EAGAIN
 *      (result tells the verdict so the UI can show the warning), verifier failure is an UNVERIFIED verdict;
 *   6. session live again, then the store publication (immutable, content addressed; never rolled back), journal
 *      PUBLISHED, driver key registered (journal DRIVER_REGISTERED), session live, printer created (journal
 *      PRINTER_CREATED). A failure after the printer exists is never reported as a rollback.
 * KEEP publishes nothing and re-registers the installed generation's driver key (idempotent), then creates the
 * printer. If printer creation fails after a first-time driver registration, the driver key written by this call is
 * removed again; a replaced or kept driver key is left (it describes a complete published generation).
 * roots/root_count NULL/0: the period roots of pp_trust_default_roots(). */
int pp_broker_commit(const char *store_root, const struct pp_broker_subject *, const struct pp_package *candidate,
                     const struct pp_broker_request *, const struct pp_trust_root *roots, size_t root_count,
                     const struct pp_broker_ops *, struct pp_broker_result *);
/* The second half of a deferred commit. printer_error 0: the printer exists, PRINTER_CREATED is journalled (a journal
 * failure is the recovery's, never a rollback). Nonzero: the driver key this call wrote is removed again (a replaced
 * or kept key stays) and the error is returned unchanged. `result` is cleared of its pending state. */
int pp_broker_finish(const struct pp_broker_ops *, struct pp_broker_result *result, int printer_error);
#endif
