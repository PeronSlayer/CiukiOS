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
/* Proof flags (proof bytes 40..43). */
enum { RW_PROOF_HASHED=1u, RW_PROOF_ABSENT=2u, RW_PROOF_UNRESOLVED=4u, RW_PROOF_PRODUCED=8u };
#define RW_WININIT_LIMIT 65536u   /* Windows profile files are at most 64 KiB */
#define RW_WININIT_LINES 512u
#define RW_HASH_LIMIT (64ull*1024u*1024u)
#define RW_COMMAND 1024u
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
};
struct rw_posix { char root[192]; };
int rw_posix_fs(struct rw_posix *,const char *root,struct rw_fs *);
struct rb_broker;
struct rb_link;
struct wr_key;
/* Broker seams (broker.c): the caller's own hive branch HKU\<SID> (mounted
 * when needed, NULL when it cannot be), and the removal of moved queue
 * values with the cache fence and a durable commit. */
struct wr_key *rb_user_branch(struct rb_broker *,const struct rb_identity *);
int rb_remove_values(struct rb_broker *,struct wr_key *const *,const char *const *,unsigned,int maintenance);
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
};
int rw_init(struct rw_engine *,struct rb_broker *,const struct rw_fs *,const char *machine_dir,const char *journal_root,
            int (*account)(void *,uint32_t,struct rb_identity *,int *),void *account_context,
            void (*log)(void *,const char *),void *log_context);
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
/* 1 when SYSTEM may change this path on an administrator's behalf. */
int rw_allowed(const char *native,unsigned mask);
#endif
