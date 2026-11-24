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
enum { RJ_PREPARED=1,RJ_APPLY_REQUIRED,RJ_APPLIED,RJ_HANDED,RJ_COMPLETE,RJ_CANCELLED };
struct rj_spec {
    unsigned kind,mask,phase;
    uint64_t registry_generation;
    uint8_t registry_identity[32];
    const char *source,*target,*executable,*arguments,*cwd;
};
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
     * HANDED is durable before this callback. Failure is uncertain and held. */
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
};
int rj_open(struct rj_queue *,const struct rb_authority *,const struct rj_backend *,
            unsigned scope,uint32_t uid,const uint32_t sid[3],uint64_t volume);
void rj_close(struct rj_queue *);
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
struct rj_maintenance { unsigned applied, held, cancelled, failed, deferred, programs, uncertain; int error; };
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
unsigned rj_count(const struct rj_queue *);
const uint8_t *rj_job(const struct rj_queue *,unsigned index);
const char *rj_string(const uint8_t *job,unsigned index); /* 0 source,1 target,2 executable,3 arguments,4 cwd */
int rj_replay(struct rj_queue *,uintptr_t,uint64_t id);
/* An uncertain HANDED job of the caller: completed 0 cancels, 1 marks it
 * COMPLETE, 2 re-queues it as a new PREPARED job (fx-instacc round 3). */
int rj_reconcile(struct rj_queue *,uintptr_t,uint64_t id,int completed);
int rj_cancel_deleted(struct rj_queue *); /* broker maintenance, retains retired evidence */
int rj_reapprove(struct rj_queue *,uintptr_t,uint64_t old_id,uint64_t *new_id);
int rj_quarantine(struct rj_queue *);
#endif
