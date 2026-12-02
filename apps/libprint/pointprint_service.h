/* Point and Print installer service: the request handling of the SYSTEM broker (/System/Services/printbroker).
 * It sits between the CSC1 link (apps/printbroker) and the checked commit sequence of pointprint_broker.h: every
 * privileged effect and every kernel fact (the link's subject, the consent record, liveness) is a callback of
 * struct pps_env, so the same code runs in the service and in the host tests. Nothing here trusts a request field
 * for authority. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_SERVICE_H
#define CIUKI_POINTPRINT_SERVICE_H
#include "pointprint_broker.h"
#include "pointprint_wire.h"

struct pps_peer {
    uint32_t uid, session;
    enum pp_broker_role role;        /* from the kernel-retained credential of the link, never from a request */
};
struct pps_env {
    void *ctx;
    uint64_t (*now)(void *);
    int64_t (*utc)(void *);
    int (*random)(void *, uint8_t nonce[16]);
    /* The link and the subject's session are live and not cancelled: 0, else negative errno. */
    int (*poll)(void *, void *lease);
    /* The kernel's own answer for the link's peer. */
    int (*peer)(void *, void *lease, struct pps_peer *);
    /* CIUKI_SECURITY_PRINT_CONSENT CHECK for the link's peer; on 0 `profile` is the peer's committed profile path. */
    int (*consent)(void *, void *lease, uint64_t ticket, const char *target, const uint8_t digest[32], int consume,
                   char profile[64]);
    int (*signing_policy)(void *, unsigned *policy);
    int (*registry_put)(void *, const struct pp_reg_key *);
    int (*registry_remove)(void *, const char *path);
};
/* Commits whose FINISH is still awaited (a deferred printer): their registration is never reconciled. One per link. */
#define PPS_OPEN_MAX 16u
/* The age after which an abandoned registration is reconciled by the periodic pass: the lifetime of the consent that
 * authorized it (CIUKI_PRINT_CONSENT_TTL_MS, 10 minutes), after which no retry can complete it. */
#define PPS_RECONCILE_AGE_S 600
struct pps {
    uint8_t open[PPS_OPEN_MAX][32];
    unsigned open_count;
    char store_root[PP_PATH];        /* the protected package store (p-<digest> generations) */
    char state_root[PP_PATH];        /* the broker's journal and reference table (outside the store) */
    struct pps_env env;
    const struct pp_trust_root *roots;  /* NULL: the period roots */
    size_t root_count;
};
/* One accepted link's state between a COMMIT that deferred the printer and its FINISH. */
struct pps_link {
    void *lease;
    unsigned has_pending;
    struct pp_broker_result pending;
    struct pps_peer subject;
    char printer_name[64];
    uint8_t manifest[32];
    uint64_t ticket;
    uint8_t consent_digest[32];      /* the candidate manifest the consent covers (the printer may use the kept generation) */
    char target[PPW_TARGET];
};
int pps_init(struct pps *, const char *store_root, const char *state_root, const struct pps_env *);
/* Startup: creates the state directory, discards unpublished store attempts (pp_store_recover). */
int pps_recover(struct pps *, unsigned *removed);
/* One request. Returns 0 when the request was handled (its outcome, including a refusal and the signature verdict,
 * is ppw_reply.status), or a negative errno when the request itself is malformed (the frame then carries the status). */
int pps_handle(struct pps *, struct pps_link *, uint32_t op, const void *body, size_t bytes, void *reply, size_t capacity,
               size_t *used);
/* The link closed: a pending deferred commit is abandoned. The driver key already registered stays: it describes a
 * complete published generation, and the user's printer may or may not exist. */
void pps_link_gone(struct pps *, struct pps_link *);
/* The journal-driven recovery pass (continuation 18). Every journal group whose highest phase is PUBLISHED or
 * DRIVER_REGISTERED (an abandoned or crashed commit: the client vanished between COMMIT and FINISH, the broker stopped
 * between its steps, the printer could not be created) and whose last line is at least `min_age_s` old (0: any age, used
 * at startup, when no link can still be pending), and that no live pending commit holds, is settled:
 *   - a printer already references the generation: the journal is repaired (PRINTER_CREATED), nothing else changes;
 *   - another generation of the same model is referenced: the model's driver key is re-registered from that generation
 *     (an abandoned Replace must not leave the key describing files no printer uses);
 *   - otherwise the model's driver key is removed (nothing uses the driver; the published generation stays in the store,
 *     as no deletion of published generations exists).
 * Each settled group gets a RECONCILED line. A group whose generation cannot be read, or whose registry effect fails, is
 * left open for the next pass and the first error is returned ("repair needed", nothing guessed). *settled is the number
 * of groups settled by this call (may be NULL). Journal lines carry the UTC second of the step (old lines have none and
 * count as old). */
int pps_reconcile(struct pps *, int64_t min_age_s, unsigned *settled);
/* Startup compaction: rewrites the journal without the groups that are closed (PRINTER_CREATED or RECONCILED). 0 or -errno. */
int pps_journal_compact(struct pps *);
/* Printers (of any user) that reference the generation. */
int pps_refs(struct pps *, const uint8_t digest[32]);
/* Journal phases recorded for a manifest (tests and recovery): the highest phase, 0 when none. */
int pps_journal_phase(struct pps *, const uint8_t digest[32]);
/* The staging location rule: `stage` is a direct canonical pp-<32 hex> directory below `profile`. 0 or -EACCES. */
int pps_stage_allowed(const char *profile, const char *stage);
#endif
