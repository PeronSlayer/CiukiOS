/* fx-instacc round 2: the REGISTRY service's restart engine over the owned
 * schema-2 journals (restart.h). Admission of a session's restart work,
 * the boot-time machine file maintenance and the replay of program jobs to
 * the initiating user's desktop. Private SYSTEM broker interface.
 * Design: docs/validation/fx-instacc.md "Round 2 plan".
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_REGISTRY_RESTART_WORK_H
#define CIUKI_REGISTRY_RESTART_WORK_H
#include "restart_store.h"
/* FILE job masks (one WININIT.INI line each, RETIRE last). */
enum { RW_RENAME=1u, RW_DELETE=2u, RW_RMDIR=4u, RW_RETIRE=8u };
/* PROGRAM job masks: LAUNCH hands a command line; CONSUME counts a value
 * that names no process (a RunOnceEx "dll|function" entry, a non-string). */
enum { RW_LAUNCH=1u, RW_CONSUME=2u };
/* Phases, in the Windows 9x order (wineboot.c): WININIT, RunServicesOnce,
 * HKLM RunOnce, RunOnceEx (KB 232509), HKCU RunOnce (personal journal). */
enum { RW_PHASE_WININIT=1u, RW_PHASE_SERVICES, RW_PHASE_RUNONCE, RW_PHASE_RUNONCEEX, RW_PHASE_USER };
/* Proof flags (proof bytes 40..43). fx-instacc round 4: BOUND = proof bytes
 * 44..75 hold the identity digest of the job's objects (finding 5);
 * TARGET_PRODUCED = an earlier line of the same WININIT.INI produces or
 * removes the target (its identity is the earlier line's result). */
enum { RW_PROOF_HASHED=1u, RW_PROOF_ABSENT=2u, RW_PROOF_UNRESOLVED=4u, RW_PROOF_PRODUCED=8u,
       RW_PROOF_BOUND=16u, RW_PROOF_TARGET_PRODUCED=32u, RW_PROOF_PINNED=64u };
#define RW_PROOF_DIGEST 44u
/* fx-instacc round 5 (D2): proof bytes 76..79, the boot in which the job's
 * objects were last pinned (RW_PROOF_PINNED file jobs). */
#define RW_PROOF_PIN_BOOT 76u
#define RW_WININIT_LIMIT 65536u   /* Windows profile files are at most 64 KiB */
#define RW_WININIT_LINES 512u
#define RW_HASH_LIMIT (64ull*1024u*1024u)
#define RW_COMMAND 1024u
/* fx-instacc round 4 (finding 1): the kernel's resolved access check of a
 * path as an account (call 101 CIUKI_SECURITY_PATH_CHECK; abi.h), the
 * authority for every path the broker touches on a user's behalf. Access
 * bits are the kernel's (CIUKI_PATH_ACCESS_*). */
enum { RW_ACCESS_READ=1u, RW_ACCESS_EXEC=2u, RW_ACCESS_TRAVERSE=4u, RW_ACCESS_WRITE=8u, RW_ACCESS_ADD=16u,
       RW_ACCESS_REMOVE=32u, RW_ACCESS_RENAME=64u };
#define RW_CHECK_MISSING 1u      /* a missing leaf is answered (kind 0); its parent must exist */
/* fx-instacc round 5 (D2): pin the granted object / its parent directory
 * (CIUKI_SECURITY_PATH_CHECK_PIN, _PIN_PARENT); a missing object is not pinned. */
#define RW_CHECK_PIN 2u
#define RW_CHECK_PIN_PARENT 4u
enum { RW_STATE_OBJECT_PINNED=1u, RW_STATE_PARENT_PINNED=2u, RW_STATE_OBJECT_TOUCHED=4u, RW_STATE_PARENT_TOUCHED=8u };
#define RW_UID_NONE 0xffffffffu
#define RW_PHYSICAL 268u
struct rw_check {
    int kind;                    /* 0 absent, 1 file, 2 directory */
    int result;                  /* 0 granted, or the -errno the account would get */
    uint32_t profile_uid;        /* the private profile holding it, RW_UID_NONE for none */
    uint8_t object[32], parent[32];   /* kernel identities (zero when absent) */
    /* fx-instacc round 5: only when result is 0 (D4). state: RW_STATE_*
     * (D2); physical: the native path the kernel walked as the account,
     * verified to name the same object for the REGISTRY service (D1). */
    uint32_t state;
    char physical[RW_PHYSICAL];
};
/* The file system as the SYSTEM service sees it (production: POSIX; host
 * tests: a directory standing for C:). Paths are canonical native paths. */
struct rw_fs {
    void *context;
    int (*read)(void *,const char *,uint8_t **,size_t *,size_t limit); /* malloc; -ENOENT, -EFBIG */
    int (*hash)(void *,const char *,uint8_t digest[32],uint64_t *size); /* regular file; -ENOENT, -EISDIR, -EFBIG */
    int (*kind)(void *,const char *);                                   /* 0 absent, 1 file, 2 directory, -errno */
    int (*rename)(void *,const char *,const char *);                    /* replaces a file target */
    int (*unlink)(void *,const char *);
    int (*rmdir)(void *,const char *);
    int (*sync)(void *,const char *);                                   /* the file's directory metadata */
    /* fx-instacc round 4: 0 when answered (out filled), -errno when the check
     * could not be made. NULL (rw_posix_fs alone) refuses every file and
     * launch job: production binds the kernel call (restart_kernel.c). */
    int (*check)(void *,const char *,const struct rb_identity *,unsigned access,unsigned parent_access,unsigned flags,
                 struct rw_check *);
    /* fx-instacc round 5 (D2): the pins' marking generation (call 101
     * CIUKI_SECURITY_PATH_PINS): action 1 BEGIN, 2 COMMIT; NULL refuses
     * every file job (fail closed). */
    int (*pins)(void *,unsigned action,unsigned *count);
};
struct rw_posix { char root[192]; };
int rw_posix_fs(struct rw_posix *,const char *root,struct rw_fs *);
/* The production rw_fs.check (restart_kernel.c, CiukiOS builds only). */
int rw_kernel_check(void *,const char *,const struct rb_identity *,unsigned access,unsigned parent_access,unsigned flags,
                    struct rw_check *);
int rw_kernel_pins(void *,unsigned action,unsigned *count);
struct rb_broker;
struct rb_link;
struct wr_key;
/* Broker seams (broker.c): the caller's own hive branch HKU\<SID> (mounted
 * when needed, NULL when it cannot be), and the removal of moved queue
 * values with the cache fence and a durable commit. */
struct wr_key *rb_user_branch(struct rb_broker *,const struct rb_identity *);
int rb_remove_values(struct rb_broker *,struct wr_key *const *,const char *const *,unsigned,int maintenance);
/* fx-instacc round 5 (D3): fn changes the hives all-or-none in memory, then
 * one durable commit (broker.c). */
struct wr_server;
int rb_registry_step(struct rb_broker *,int (*fn)(void *,struct wr_server *),void *ctx,int maintenance);
/* fx-instacc round 4 (finding 3): the one hand-off a DESKTOP link holds
 * until it acknowledges it (RB_RESTART_DONE): the link's lease, job, scope. */
/* fx-instacc round 5 (D5): with the personal journal's owner and the
 * link's generation (rb_link.id: never reused, unlike a lease). */
struct rw_outstanding { uintptr_t retained; uint64_t id; unsigned scope; uint32_t uid; uint32_t result; uint32_t link; };
struct rw_engine {
    struct rb_broker *broker;
    struct rw_fs fs;
    int (*account)(void *,uint32_t,struct rb_identity *,int *enabled); /* full record with groups */
    void *account_context;
    void (*log)(void *,const char *);
    void *log_context;
    char machine_dir[128];
    char journal_root[128];   /* prefix of profile paths: "" in the service, a test directory on the host */
    struct rj_posix machine_posix;
    struct rj_store machine_store, personal_store;
    struct rj_queue machine;
    int open, ready;
    uint32_t sid[3];
    uint64_t volume;
    /* admission in progress: one proof per job, in batch order */
    const uint8_t *staged;
    unsigned staged_count, staged_at;
    /* the replay in progress: the command handed (empty: consumed) */
    char handoff[RW_COMMAND];
    int handed_command;
    unsigned handed[RB_LINK_MAX];   /* per broker link: values handed since BEGIN */
    /* fx-instacc round 4 */
    uint32_t boot;                  /* the kernel boot counter of this start; 0 unknown (finding 8) */
    char handoff_image[260];        /* the bound executable, Win32 spelling (finding 4) */
    uint64_t handoff_id;
    struct rw_outstanding outstanding[RB_LINK_MAX];
    /* fx-instacc round 5 (D6): per link, the last acknowledgement committed
     * (a repeat of it answers 0) */
    struct rw_outstanding acknowledged[RB_LINK_MAX];
    /* fx-instacc round 5 (D1): the physical paths the last file-job
     * revalidation bound (b_authorize), used by its b_apply */
    uint64_t apply_job;
    char apply_source[RW_PHYSICAL], apply_target[RW_PHYSICAL];
};
/* boot: the kernel's boot counter (ciuki_recovery_status.boots), 0 when
 * unknown (then nothing held for a later boot is applied or handed). */
int rw_init(struct rw_engine *,struct rb_broker *,const struct rw_fs *,const char *machine_dir,const char *journal_root,
            int (*account)(void *,uint32_t,struct rb_identity *,int *),void *account_context,
            void (*log)(void *,const char *),void *log_context,uint32_t boot);
/* The boot step, before any session is served: open machine.v2 (a malformed
 * journal closes the queue with an error, never falls back to WININIT.INI),
 * delete queue values that a pending job already holds (an admission cut
 * between its seal and its registry commit), then rj_maintain. 0 when ready;
 * otherwise retried by the caller. */
int rw_boot(struct rw_engine *,const uint32_t sid[3],uint64_t volume);
void rw_destroy(struct rw_engine *);
/* RB_RESTART_* (registry_protocol.h) for link l with the caller identity c
 * checked by rb_exchange; only the DESKTOP role is served. */
int rw_exchange(struct rw_engine *,struct rb_link *,unsigned slot,const struct rb_identity *,unsigned op,
                const uint8_t *in,size_t n,uint8_t *out,size_t cap,size_t *used);
/* Host-testable pieces. Win32 path -> canonical native path (C: only); 0 or
 * a Win32 error (123 invalid name, 15 other drive, 206 too long). */
uint32_t rw_native(const char *win32,char *out,size_t cap);
/* 1 when the broker's own narrowing does not exclude this path (devices,
 * restart inputs, sealed roots, fixed shell folders). fx-instacc round 4:
 * never the authority — every admitted path also passes the kernel check
 * as the initiating account (rw_fs.check). */
int rw_allowed(const char *native,unsigned mask);
/* fx-instacc round 4 (finding 4): the image a RunOnce command line starts,
 * as CreateProcessA in the launcher (/System/Win32/runonce.exe, current
 * directory cwd, PATH=/Programs) would find it, through the shared resolver
 * (src/shared/w32_image_search.h). 1 found (native path in exe), 0 none,
 * -errno for a candidate that ends the search. kind(): the fs's kind.
 * fx-instacc round 5 (D1): this host-testable form resolves in the fs's own
 * (SYSTEM) namespace; admission resolves every candidate as the initiating
 * account through the kernel check and binds its physical path instead. */
int rw_resolve_image(const struct rw_fs *,const char *command,const char *cwd_win32,char *exe,size_t cap);
/* The Win32 spelling (C:\...) of a canonical native path; 0 or -E2BIG. */
int rw_win32(const char *native,char *out,size_t cap);
#endif
