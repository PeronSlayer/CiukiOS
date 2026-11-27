/* Native layout migration executor (docs/validation/fx-layout-exec.md).
 * Private: no SDK interface. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_EXECUTOR_H
#define CIUKI_NATIVE_EXECUTOR_H
#include "native_plan.h"
struct vfs;
struct vfs_table;
struct fat_volume;
/* Sealed files of the bootstrap anchor (physical paths). */
#define NL_EXEC_REQUEST "/System/Update/MIGRATE.REQ" /* the update agent's request */
#define NL_EXEC_RUN "/System/Update/MIGRATE.RUN"     /* identity and plan inputs of the run */
#define NL_EXEC_BAD "/System/Update/MIGRATE.BAD"     /* why the last request was refused or undone */
#define NL_EXEC_STAGED "/System/Update/NATIVE.NEW"   /* the marker before the commit */
#define NL_EXEC_UNDONE "/System/Update/NATIVE.OLD"   /* the marker of an undone migration: ACCOUNT restores the link
                                                      * and recent-list before-images from its rows, then removes it */
#define NL_EXEC_JOURNAL "/System/Update/NLAY"
#define NL_EXEC_PARK "/System/Update/NLPARK"         /* emptied source directories, kept for the inverse */
#define NL_EXEC_BUNDLED "/System/Assets/native-layout/bundled.lst"
#define NL_EXEC_OLD_KERNEL "/System/Rollback/System/VMM.ELF"
#define NL_EXEC_OLD_KERNEL_ASIDE "/System/Rollback/System/VMM.NLM"
/* Executor blockers continue enum nl_plan_blocker. */
enum { NL_EXEC_BLOCK_SPACE=16, NL_EXEC_BLOCK_STALE, NL_EXEC_BLOCK_FAILED };
enum nl_exec_action { NL_EXEC_MIGRATE=1, NL_EXEC_ROLLBACK=2, NL_EXEC_FINALIZE=3 };
enum nl_exec_result { NL_EXEC_IDLE, NL_EXEC_MIGRATED, NL_EXEC_ROLLED_BACK, NL_EXEC_REFUSED, NL_EXEC_FINALIZED };
struct nl_exec_request {
    uint32_t action;
    bool generations;         /* accounts/owners are known */
    uint64_t volume;          /* partition first LBA << 32 | FAT serial */
    uint64_t accounts, owners; /* committed ACCOUNT and OWNER generations */
    uint8_t update[32];       /* SHA-256 identity of the confirmed update (SFC.LST) */
};
void nl_exec_request_encode(const struct nl_exec_request *,uint8_t out[512]);
int nl_exec_request_decode(const uint8_t in[512],struct nl_exec_request *);
/* Update agent side, through a kernel table of the running system. */
int nl_exec_request_write(struct vfs_table *,unsigned drive,const struct nl_exec_request *);
/* 0 no journal, 1 a migration that can still be rolled back or finalized. */
int nl_exec_trial(struct vfs_table *,unsigned drive);

/* Dry run with its report digest (nlmove-1: identity inputs, every
 * relocation and merge in plan order) and the number of journal records the
 * run needs: one per relocation and one per emptied source directory. */
struct nl_plan_survey { unsigned blocker, moves; char path[NL_PLAN_PATH]; uint8_t sha256[32]; };
int nl_plan_survey(const struct nl_plan *,struct nl_namespace *views,struct nl_plan_survey *);
int nl_plan_source(const struct nl_plan *,const char *path,char out[NL_PLAN_PATH]);

/* Boot step on the system volume, before the layout probe and before any
 * client: replays, starts, continues, commits, inverts or finalizes. 0 with
 * *result, or -errno: the volume is then withheld when its tree is mixed.
 * user_rollback: an inverse the update agent asked for has completed. */
int nl_exec_boot(struct vfs *,unsigned drive,uint64_t volume,unsigned *result,bool *user_rollback);
/* The journal's admitted layout after nl_exec_boot: 0, 1, -FS_ENOENT (no
 * journal) or -errno (not admitted: withhold). */
int nl_exec_admission(struct vfs *,unsigned drive,unsigned *layout);
/* Supplied by the ACCOUNT/OWNER lane when it can read both generations
 * without a service, from the Security directory of either layout. */
int native_layout_generations(struct vfs_table *,uint64_t *accounts,uint64_t *owners) __attribute__((weak));
#ifndef FS_HOST
void native_migrate_boot(void);
bool native_migrate_hold(void); /* boot log and pagefile wait for the executor */
#endif
#endif
