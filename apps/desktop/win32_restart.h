/* Host-testable, nonblocking desktop session/restart driver. SPDX-License-Identifier: MIT */
#ifndef DESK_WIN32_RESTART_H
#define DESK_WIN32_RESTART_H
#include <w32/server.h>
#include <stddef.h>
#include <stdint.h>
#define DESK_RESTART_IDLE_MS 500u
#define DESK_RESTART_QUIET_MS 5000u
struct desk_restart_ops {
    void *ctx;
    uint32_t (*call)(void *,unsigned op,unsigned action,uint32_t flags,struct w32r_reply *,void *,size_t);
    int (*alive)(void *,uint32_t);
    int (*terminate)(void *,uint32_t);
    int (*launch)(void *,const char *); /* Win32 command line, returns PID */
    void (*notice)(void *,unsigned kind,uint32_t pid,uint32_t flags); /* 1 confirm,2 closing,3 resumed,4 plain end,
                                                                        5 real restart wanted (secured, fx-instacc) */
    void (*record)(void *,const char *,uint32_t);
};
/* fx-instacc round 2: `call` op for the replay's BEGIN/NEXT/END in a logon
 * session (desk_restart_journal_call), never a W32R operation. */
#define DESK_RESTART_JOURNAL 0x7fffu
struct desk_restart {
    unsigned stage,boot_checked;
    uint32_t flags,pid,pids[64],count,child;
    uint64_t deadline,next_poll;
    int error;
    char command[2048];
    unsigned replay;   /* fx-instacc round 2: the logon replay of journalled work (boot check) */
    /* fx-instacc round 2: set once by a logon session's desktop. Its w32srv
     * keeps no restart pass (sec-k06): the replay at logon asks the REGISTRY
     * service's journals (call op DESK_RESTART_JOURNAL), and an accepted
     * EWX_REBOOT is a real restart (notice 5), admitted by the power sequence. */
    unsigned secured;
};
int desk_restart_begin(struct desk_restart *,const struct desk_restart_ops *,uint32_t,uint32_t,uint64_t);
/* fx-instacc round 3: a logon session's replay of the journals without an
 * end-session (the user's programs keep running): straight to BEGIN/NEXT/END
 * on DESK_RESTART_JOURNAL, each command launched and waited for. Used after
 * an uncertain job was re-queued ("run it again"). -EBUSY while the driver
 * runs, -EINVAL outside a logon session. */
int desk_restart_replay(struct desk_restart *,const struct desk_restart_ops *,uint64_t);
void desk_restart_tick(struct desk_restart *,const struct desk_restart_ops *,uint64_t);
/* Apply a worker's successful idle poll on the desktop thread only. */
void desk_restart_idle_result(struct desk_restart *,const struct desk_restart_ops *,const struct w32r_reply *,uint64_t);
/* fx-instacc round 2: the REGISTRY service's restart journals for the
 * session's desktop (sdk/private/registry_protocol.h RB_RESTART_*,
 * apps/registry/restart_work.c). rpc: one request on the desktop's own
 * REGISTRY link, 0 or -errno; record: a "[user N]" diagnostic record (the
 * acceptance markers "[win32] restart begin flags=" / "restart complete
 * handed="). Host tests bind rpc to the production broker in process. */
struct desk_restart_journal {
    void *ctx;
    int (*rpc)(void *,unsigned op,const void *in,size_t n,void *out,size_t cap,size_t *used);
    void (*record)(void *,const char *line);
};
/* The driver's W32R_SHUTDOWN_BEGIN/NEXT/END on the journals: 0, 259 (no
 * more), 170 (busy: retry) or a Win32 error, as w32srv answers them. */
uint32_t desk_restart_journal_call(const struct desk_restart_journal *,unsigned action,uint32_t flags,
                                   struct w32r_reply *,void *,size_t);
struct desk_restart_status { uint32_t programs, held, uncertain, inputs, flags; };
#define DESK_RESTART_ADMINISTRATOR 1u
#define DESK_RESTART_WININIT 2u   /* a WININIT.INI no journal holds */
int desk_restart_journal_status(const struct desk_restart_journal *,struct desk_restart_status *);
struct desk_restart_admission { uint32_t machine, personal, pending, refused, flags; };
int desk_restart_journal_admit(const struct desk_restart_journal *,uint32_t flags,struct desk_restart_admission *);
int desk_restart_journal_approve(const struct desk_restart_journal *,uint32_t *requeued,uint32_t *admitted);
/* What the session's notice should be after STATUS: 0 none, 1 information
 * (a standard user: machine work waits for an administrator), 2 the
 * administrator's approval question. */
unsigned desk_restart_journal_notice(const struct desk_restart_status *);
/* fx-instacc round 3 (lead decision 4): uncertain hand-offs (a job whose
 * HANDED state was persisted before its launch was confirmed: a crash in
 * between). The initiator answers, per job, "Did <program> finish?" Yes
 * (FINISHED: rj_reconcile marks it done), No (RUN_AGAIN: re-queued, the
 * replay runs it again) or Later (nothing: asked at the next logon). */
#define DESK_RESTART_UNCERTAIN_MAX 16u
#define DESK_RESTART_COMMAND 1024u
struct desk_restart_uncertain { uint64_t id; uint32_t scope, kind, total; char command[DESK_RESTART_COMMAND]; };
enum { DESK_RESTART_FINISHED=1u, DESK_RESTART_RUN_AGAIN=2u };
/* RB_RESTART_UNCERTAIN: 0 found (*out filled), 1 none at this index, -errno. */
int desk_restart_journal_uncertain(const struct desk_restart_journal *,unsigned index,struct desk_restart_uncertain *);
/* RB_RESTART_RECONCILE of one listed job: 0 or -errno; records
 * "[win32] restart uncertain job=<id> answer=finished|again error=<e>". */
int desk_restart_journal_reconcile(const struct desk_restart_journal *,const struct desk_restart_uncertain *,unsigned answer);
/* The caller's uncertain jobs to ask about, at most cap: a consumed value
 * (kind 2, it started no process) is settled as finished without a
 * question. Returns the count kept, or -errno when the list could not be read. */
int desk_restart_uncertain_collect(const struct desk_restart_journal *,struct desk_restart_uncertain *,unsigned cap);
/* The program a command line names, as the question shows it: the file
 * name of its quoted first token, or of the unquoted text up to an
 * executable extension (.exe/.com/.bat/.pif) or the first blank; at most
 * cap-1 bytes ("" for none). */
void desk_restart_program_name(const char *command,char *out,size_t cap);
#endif
