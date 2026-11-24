/* Owned schema-2 restart queues. Private SYSTEM broker interface.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_REGISTRY_RESTART_H
#define CIUKI_REGISTRY_RESTART_H
#include "broker.h"
#define RJ_JOBS 64u
#define RJ_RECORD 1024u
#define RJ_HEADER 128u
#define RJ_BYTES (RJ_HEADER+RJ_JOBS*RJ_RECORD)
enum { RJ_PERSONAL=1,RJ_MACHINE=2 };
enum { RJ_FILE=1,RJ_PROGRAM=2 };
/* fx-instacc round 5 (D11): a machine-journal record naming an account
 * whose personal journal holds non-final work: uid, and string 0 = the
 * profile path recorded from the authenticated caller (the retired profile
 * binding once the account is deleted). PREPARED while active. */
enum { RJ_INDEX=3 };
enum { RJ_PREPARED=1,RJ_APPLY_REQUIRED,RJ_APPLIED,RJ_HANDED,RJ_COMPLETE,RJ_CANCELLED };
struct rj_spec {
    unsigned kind,mask,phase;
    uint64_t registry_generation;
    uint8_t registry_identity[32];
    const char *source,*target,*executable,*arguments,*cwd;
    /* fx-instacc round 4 (record bytes 100..111): the job is not eligible in
     * boot hold_boot (machine) or in logon session (hold_boot, hold_session)
     * (personal); 0/0 = no hold. flags: RJ_FLAG_*. */
    uint32_t hold_boot, hold_session, flags;
};
/* fx-instacc round 4: CONSUMING = its registry input was not yet durably
 * removed (finding 7): never replayed while set. */
enum { RJ_FLAG_CONSUMING=1u };
/* fx-instacc round 5 (D10): RUN_AGAIN = re-queued by its initiator's
 * explicit "run it again" (rj_reconcile): eligible without a hold; MIGRATED
 * = a rounds 2-3 record without admission epochs, held conservatively by
 * rj_migrate (evidence). A PREPARED record with hold 0/0 and neither flag is
 * legacy: never eligible until migrated. */
enum { RJ_FLAG_RUN_AGAIN=2u, RJ_FLAG_MIGRATED=4u };
#define RJ_FLAGS_KNOWN 7u
struct rj_backend {
    void *context;
    /* Read/write fixed broker-owned scope/uid journals and intents/backups.
     * write acknowledges only after recoverable replacement and metadata flush.
     * Callbacks return 0 or -errno; read returns -ENOENT only if truly absent. */
    int (*read)(void *,unsigned,uint32_t,uint8_t **,size_t *);
    int (*write)(void *,unsigned,uint32_t,const void *,size_t);
    int (*account)(void *,uint32_t,struct rb_identity *,int *enabled);
    /* resolve/admit/revalidate checks paths, mount/object proofs, executable
     * hash and the exact registry entry/generation. No devices, sealed files,
     * security stores or foreign profiles. Writes only stable proof/hash bytes
     * (wire offsets 112..191); phase/state/strings cannot be rewritten. */
    int (*authorize)(void *,uintptr_t,const struct rb_identity *,unsigned,uint8_t *,int replay);
    /* File mutation is idempotent against stored identities and operation
     * receipt. It never resolves replacement pathname objects. */
    int (*apply)(void *,uintptr_t,const uint8_t *);
    /* Current user's credential only, never the broker's SYSTEM credential.
     * HANDED is durable before this callback. Failure is uncertain and held.
     * fx-instacc round 4 (finding 3): 0 = a process is to be started: the job
     * stays HANDED until rj_acknowledge; 1 = nothing is started (a consumed
     * value): COMPLETE at once. */
    int (*launch)(void *,uintptr_t,const uint8_t *);
    /* Idempotently preserve original v1/WININIT/.DEFAULT bytes in protected
     * evidence and durably mark consumed. No next-user assignment or replay. */
    int (*quarantine)(void *);
};
struct rj_queue {
    struct rb_authority authority;
    struct rj_backend backend;
    uint8_t *wire;
    int faulted,busy;
    /* fx-instacc round 4 (finding 8): the kernel's boot counter of this start
     * (ciuki_recovery_status.boots), set by the owner after rj_open; 0 =
     * unknown: nothing held is eligible. */
    uint32_t boot;
};
int rj_open(struct rj_queue *,const struct rb_authority *,const struct rj_backend *,
            unsigned scope,uint32_t uid,const uint32_t sid[3],uint64_t volume);
void rj_close(struct rj_queue *);
/* fx-instacc round 6 (third review, item 6): after a failed seal (faulted)
 * the durable journal is read again (the store's recovery decides whether
 * the failed write took effect) and replaces the in-memory one; 0 clears
 * faulted. Broker maintenance (REGISTRY role). */
int rj_reload(struct rj_queue *);
int rj_admit(struct rj_queue *,uintptr_t,const struct rj_spec *,uint64_t *id);
/* fx-instacc round 2: n jobs with one identity/authorization pass and one
 * seal (all or none; ENOSPC before any persistence); ids gets n ids. */
int rj_admit_batch(struct rj_queue *,uintptr_t,const struct rj_spec *,unsigned n,uint64_t *ids);
/* fx-instacc round 2: broker-only machine FILE maintenance without a client
 * lease (boot, before any session is served): authorize/apply get lease 0.
 * A job whose initiator is no longer an enabled administrator is held
 * (stays PREPARED for rj_reapprove); a deleted initiator or a replaced or
 * refused target cancels it; another apply error leaves the job (and the
 * later jobs of the same input) for the next start: failed/error.
 * programs/uncertain count PREPARED/HANDED program jobs left for their
 * initiators' sessions. Returns an account lookup or journal error. */
struct rj_maintenance { unsigned applied, held, cancelled, failed, deferred, programs, uncertain, waiting; int error; };
int rj_maintain(struct rj_queue *,struct rj_maintenance *);
/* Broker maintenance: cancel one PREPARED/APPLY_REQUIRED job whose
 * revalidation failed (a replaced program); HANDED is never cancelled. */
int rj_cancel(struct rj_queue *,uint64_t id);
/* Broker maintenance: COMPLETE records leave; CANCELLED ones (evidence)
 * only when `need` free records are wanted, oldest first. Ids never reused. */
int rj_compact(struct rj_queue *,unsigned need);
/* Read-only views of sealed records (layout: restart.c). */
#define RJ_JOB_STATE 8u
#define RJ_JOB_KIND 12u
#define RJ_JOB_MASK 16u
#define RJ_JOB_PHASE 20u
#define RJ_JOB_UID 24u
#define RJ_JOB_GENERATION 40u
#define RJ_JOB_IDENTITY 48u
#define RJ_JOB_PROOF 112u
#define RJ_PROOF_BYTES 80u
#define RJ_JOB_HOLD_BOOT 100u
#define RJ_JOB_HOLD_SESSION 104u
#define RJ_JOB_FLAGS 108u
/* fx-instacc round 4 (finding 8): whether a job may run now. Machine: the
 * current boot is known and differs from hold_boot. Personal: the current
 * boot is known and (boot, session) differs from (hold_boot, hold_session).
 * fx-instacc round 5 (D10): an unknown boot (0) is checked first (nothing
 * is eligible); hold 0/0 is eligible only with RJ_FLAG_RUN_AGAIN. */
int rj_eligible(const uint8_t *job,unsigned scope,uint32_t boot,uint32_t session);
/* fx-instacc round 5 (D10): broker maintenance; every PREPARED record with
 * hold 0/0 and no RUN_AGAIN/MIGRATED flag (a rounds 2-3 record) gets hold
 * (boot, session) and RJ_FLAG_MIGRATED in one seal: machine work then waits
 * for the next start, personal work for another logon session. boot 0: no
 * change (-EAGAIN). *migrated: the records changed. */
int rj_migrate(struct rj_queue *,uint32_t boot,uint32_t session,unsigned *migrated);
/* fx-instacc round 5 (D11): broker maintenance on the machine journal. put:
 * the active index record of uid (created, or its profile updated) in one
 * seal; done: the record COMPLETE. */
int rj_index_put(struct rj_queue *,uint32_t uid,const char *profile);
int rj_index_done(struct rj_queue *,uint64_t id);
/* fx-instacc round 5 (D2): broker maintenance, rewrites n proof bytes at
 * `offset` (offset+n <= RJ_PROOF_BYTES) of a non-final job in one seal. */
int rj_set_proof(struct rj_queue *,uint64_t id,unsigned offset,const void *bytes,unsigned n);
unsigned rj_count(const struct rj_queue *);
const uint8_t *rj_job(const struct rj_queue *,unsigned index);
const char *rj_string(const uint8_t *job,unsigned index); /* 0 source,1 target,2 executable,3 arguments,4 cwd */
int rj_replay(struct rj_queue *,uintptr_t,uint64_t id);
/* An uncertain HANDED job of the caller: completed 0 cancels, 1 marks it
 * COMPLETE, 2 re-queues it as a new PREPARED job (fx-instacc round 3). */
int rj_reconcile(struct rj_queue *,uintptr_t,uint64_t id,int completed);
/* Broker maintenance: every non-final job (file or program, HANDED too) of
 * a deleted account (ACCOUNTS -ESRCH) is cancelled; the record keeps the
 * retired uid as evidence. Disabled/demoted accounts are not deleted. */
int rj_cancel_deleted(struct rj_queue *);
/* fx-instacc round 4 (finding 3): the job-specific acknowledgement of a
 * hand-off by its initiator: completed 1 seals HANDED -> COMPLETE, 0 ->
 * CANCELLED (the launch failed; the input was consumed before it). */
int rj_acknowledge(struct rj_queue *,uintptr_t,uint64_t id,int completed);
/* fx-instacc round 4 (finding 7): broker maintenance, clears `flags` on the
 * n listed jobs in one seal. */
int rj_clear_flags(struct rj_queue *,const uint64_t *ids,unsigned n,uint32_t flags);
/* fx-instacc round 4 (finding 2): personal journal header bytes 68..75, the
 * logon session whose logon admission ran last (0/0: none). */
int rj_logon_get(const struct rj_queue *,uint32_t *boot,uint32_t *session);
int rj_logon_set(struct rj_queue *,uint32_t boot,uint32_t session);
int rj_reapprove(struct rj_queue *,uintptr_t,uint64_t old_id,uint64_t *new_id);
int rj_quarantine(struct rj_queue *);
#endif
