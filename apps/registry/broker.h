/* SYSTEM registry broker; all peer identities come from the kernel binding.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_REGISTRY_BROKER_H
#define CIUKI_REGISTRY_BROKER_H
#include "../../sdk/private/registry_protocol.h"
#include "../w32srv/registry.h"
struct rb_identity {
    uint32_t uid, session, groups[8], group_count, process_generation, role;
    /* fx-sshchk: 1 for a member of an interactive (console) logon session
     * (CIUKI_CRED_INTERACTIVE); 0 for SYSTEM services and REMOTE sessions. */
    uint32_t interactive;
    uint32_t machine_sid[3];
    uint64_t volume, account_generation;
    char profile[64], name[32];
};
/* Trusted private boundary, same discipline as apps/accounts/adapter.h.
 * inspect revalidates the retained endpoint/process/session generations and
 * returns committed account/profile data. A copied QUERY_PEER record is not
 * a lease. A missing production binding refuses service startup. */
struct rb_authority {
    void *context;
    int (*registry_role)(void *);
    int (*retain)(void *,uintptr_t);
    void (*release)(void *,uintptr_t);
    int (*inspect)(void *,uintptr_t,struct rb_identity *);
    /* fx-sshchk decision 3, optional: the committed account record of `uid`
     * (profile root, name), for an administrator's REG LOAD of a user who is
     * not logged on. 0 or negative errno; NULL refuses such loads. */
    int (*account)(void *,uint32_t uid,struct rb_identity *,int *enabled);
    /* fx-gamesquit round 2 (lead decision 2), optional: 0 while the lease
     * still names the peer it was accepted for (same endpoint generation,
     * same kernel credential), negative errno otherwise; no account lookup.
     * With it the broker follows Windows NT: the caller's identity is
     * checked when its link is opened (inspect, rb_connect) and kept on the
     * link as its token; each request only confirms the link is live. An
     * account is disabled, deleted or retyped only while it has no live
     * session (ACCOUNTS answers -EBUSY otherwise: apps/accounts/service.c
     * "destructive", kernel_adapter.c active_uid), so no link of such an
     * account outlives the change. NULL keeps the full inspect per check.
     * fx-gamesquit round 3: checked once when a request begins; a client
     * that dies during its request does not fail it or the broker (the
     * reply path retires that link alone). */
    int (*live)(void *,uintptr_t);
    /* fx-w32fix round 2 (lead decision 2), optional: 1 while logon session
     * `session` (console or REMOTE) is active, 0 once it is closing, ended
     * or unknown, negative errno when the kernel cannot say (the hive then
     * stays loaded). A user hive stays loaded while a session of its user
     * is active, even between that user's registry links (Windows unloads
     * HKEY_USERS\<SID> at logoff, UnloadUserProfile). NULL: only links and
     * open handles keep a hive loaded (fixtures). */
    int (*session_live)(void *,uint32_t session);
    /* fx-xf5 round 3, optional: the open file the client of `lease` handed in
     * `slot` for its current request (kernel call 101
     * CIUKI_SECURITY_SERVICE_FILE TAKE: RegLoadKey's hive and .LOG, opened
     * with the client's own rights), moved into this process: the
     * descriptor, or -errno (-ENOENT: none); *access its O_ACCMODE. NULL:
     * no request carries files (the Win32 hive load answers 120). */
    int (*take_file)(void *,uintptr_t lease,unsigned slot,uint32_t *access);
};
struct rb_storage {
    void *context;
    /* Fixed logical root ids only; paths never arrive from an RPC. Reads
     * return malloc-owned data, writes persist atomically with existing
     * text-registry recovery. 0 or negative errno. */
    int (*read)(void *,unsigned,char **,size_t *);
    int (*write)(void *,unsigned,const char *,size_t,uint64_t);
    int (*users)(void *,const struct rb_identity *,char **,size_t *);
    int (*profile)(void *,const struct rb_identity *);
};
#define RB_PARKED_MAX 72u   /* the longest Registry Checker request: BACKUP, 32 + RC_COMMENT */
struct rb_link {
    uintptr_t retained;
    uint32_t id, root, total, received;
    uint64_t expected;
    uint8_t *stage, *reply;
    uint32_t reply_bytes;
    int win32;
    uint8_t *snapshot;
    uint32_t snapshot_bytes, snapshot_offset;
    uint64_t snapshot_token;
    struct rb_identity snapshot_identity;
    struct rb_identity identity;
    /* fx-w32fix round 3 (lead decision 2): a Registry Checker request that
     * waits for the backup job (rb_exchange answered -EINPROGRESS): parked 2
     * is the job's own request, 1 one queued behind it (it touches the
     * backup directory); a copy of the request for its replay (rb_resume). */
    unsigned parked, parked_op;
    uint32_t parked_bytes;
    uint64_t parked_order;
    uint8_t parked_in[RB_PARKED_MAX];
};
struct rb_checker;
struct rb_recovery;
struct rw_engine;
struct rb_ndp_store;
struct rb_ndp_capture;
struct rb_broker {
    struct rb_authority authority;
    struct rb_storage storage;
    struct wr_server *win32;
    struct wr_io raw_io;
    int active_link;
    struct rb_link links[RB_LINK_MAX];
    uint32_t high_id;
    uint64_t high_snapshot;
    int busy, faulted;
    int maintenance; /* fx-acc4: rb_tick/rb_flush/rb_disconnect commit scope */
    /* sec-sysvc2: Registry Checker (checker.h); NULL refuses RB_CHECKER_*. */
    struct rb_checker *checker;
    /* fx-bc-st2: System Recovery capture (recovery.h); NULL refuses it. */
    struct rb_recovery *recovery;
    /* fx-instacc round 2: the restart journals (restart_work.h); NULL
     * refuses RB_RESTART_* with EOPNOTSUPP. */
    struct rw_engine *restart;
    struct rb_ndp_store *ndp;
    /* fx-ndis round 13: the one device co-installer capture session
     * (driver_pack_capture.c), NULL when none. */
    struct rb_ndp_capture *ndp_capture;
    /* fx-w32fix round 3: the link (slot+1) whose request started the backup
     * job, 0 when none or when it left; the order of parked requests. */
    unsigned job_link;
    uint64_t park_order;
};
void rb_storage_posix(struct rb_storage *);
int rb_init(struct rb_broker *,const struct rb_authority *,const struct rb_storage *,struct wr_server *);
void rb_destroy(struct rb_broker *);
int rb_connect(struct rb_broker *,uintptr_t retained,unsigned *slot);
void rb_disconnect(struct rb_broker *,unsigned slot);
int rb_exchange(struct rb_broker *,unsigned slot,unsigned op,const void *,size_t,void *,size_t,size_t *);
/* fx-w32fix round 3 (lead decision 2): a Registry Checker backup is written
 * by a worker (checker.h rb_checker_begin), so the broker keeps serving every
 * other link while it runs. rb_exchange answers -EINPROGRESS for the backup
 * request and for each LIST/BACKUP/DAILY/RESTORE/FIX that arrives while the
 * job runs (they use the backup directory; STATUS is answered at once): the
 * request is parked on its link, and no other request of that link may come
 * before its answer. rb_parked_next names the link whose parked request can
 * proceed now (the finished job's requester first, then the oldest queued
 * one; it drops the reply of a job whose requester left), -1 when none;
 * rb_resume gives that request's answer (-EINPROGRESS again when it started
 * the next job). rb_parked_waiting: 1 while a job runs or a request is
 * parked (the service loop then polls, RB_JOB_POLL_MS). */
/* fx-w32fix round 4 (lead decision 2): System Backup's export
 * (RB_SNAPSHOT_BEGIN) is such a job too: its BEGIN is parked (behind a
 * running backup, or as the job's own request) and rb_resume answers it with
 * the 64-byte header once the worker built the image. rb_parked_waiting is
 * also 1 while a System Recovery capture has not yet received its registry
 * copy (rb_background_step). */
int rb_parked_next(struct rb_broker *);
int rb_resume(struct rb_broker *,unsigned slot,void *,size_t,size_t *);
int rb_parked_waiting(const struct rb_broker *);
/* fx-w32fix round 4 (lead decision 2): the broker thread's work for its
 * background jobs, between requests (the service loop calls it every pass):
 * the registry copy a System Recovery capture asks for while it holds the
 * ACCOUNT/OWNER barrier (recovery.h rb_recovery_copy). */
void rb_background_step(struct rb_broker *);
/* fx-acc4: Win32 requests leave the hives dirty; rb_tick commits a hive
 * dirty for 2000 ms (the service loop calls it every pass), rb_flush commits
 * now (orderly stop). 0 or the wr_commit error; tick is a no-op when
 * faulted, but flush refuses a missing/faulted/busy broker.
 * fx-w32fix round 2: a closing link commits nothing (wr_exit); rb_tick then
 * unloads the user hives its commits left unused.
 * fx-w32fix round 3 (lead decision 1): every request (native, Win32,
 * Registry Checker) marks the service busy (wr_server.request_at), and a
 * dirty hive's commit waits until 2000 ms after the last request, at the
 * latest 10 000 ms after its first change (wr_lazy_due). */
uint32_t rb_tick(struct rb_broker *,uint64_t now);
uint32_t rb_flush(struct rb_broker *);
/* Orderly SIGTERM stop: retry at 1 s intervals, report a persistent failure
 * after 5 s, and retain the broker until a later attempt succeeds. */
struct rb_stop { uint64_t started, next_try; unsigned begun; uint32_t error; };
int rb_stop_step(struct rb_broker *,struct rb_stop *,uint64_t now);
/* Private installer participant step: same cache fence/publication ordering
 * as rb_registry_step, flushing exactly its complete captured hive set.
 * Other dirty loaded profiles/templates are not transaction participants. */
int rb_registry_hive_step(struct rb_broker *,int (*)(void *,struct wr_server *),void *,
                          const unsigned *hives,unsigned count);
/* fx-sshchk decision 3 and round 3: the primary hive is the console
 * user's (or the first user's); every other user's own hive is mounted
 * beside it under HKU\<SID> (wr_mount_profile), and an administrator's
 * HKU\<SID> access loads a user who is not logged on. A mount stays while a
 * link of its user or an open handle uses it; round 4 decision 1 (Windows:
 * no cache) commits and unloads it after the request, link exit or logon
 * that left it unused. fx-w32fix round 2: also while a logon session of its
 * user is active (authority.session_live), and a dirty unused hive is
 * committed by the lazy flush (rb_tick) and unloaded after it, never by the
 * request that left it unused. Memory exhaustion answers 8, never "not
 * found". A
 * console logon demotes the previous primary user's hive to a mount in
 * place: no handle closes. */
/* Single active interactive session, as frozen by the security contract.
 * The caller provides an already broker-loaded private hive. No path or uid
 * can be chosen by request bytes. Bind only while no client links exist. */
int rb_bind_hive(struct rb_broker *,const struct rb_identity *);
#endif
