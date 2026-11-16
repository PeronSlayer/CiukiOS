/* Move plan of a layout-0 system volume to layout 1, one operation at a time
 * from the CURRENT tree (docs/validation/fx-layout.md R3-10). The host planner
 * scripts/native_layout_migrate.py is the oracle. Private.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_PLAN_H
#define CIUKI_NATIVE_PLAN_H
#include "native_namespace.h"
#include "path.h"
#define NL_PLAN_PATH 520u
#define NL_PLAN_ACCOUNTS 64u
#define NL_PLAN_BUNDLED 96u
enum nl_plan_kind { NL_PLAN_DONE, NL_PLAN_MKDIR, NL_PLAN_MOVE, NL_PLAN_RMDIR };
enum nl_plan_blocker { NL_BLOCK_NONE, NL_BLOCK_OCCUPIED, NL_BLOCK_FILE_IN_THE_WAY, NL_BLOCK_UNOWNED_PROFILE,
    NL_BLOCK_TOO_MANY_VIEWS, NL_BLOCK_PATH };
struct nl_plan_account {
    uint32_t uid;
    char old_root[64]; /* committed layout-0 root */
    char new_root[64]; /* /CiukiOS/Users/<folder> */
};
struct nl_plan_op {
    unsigned kind;
    char source[NL_PLAN_PATH]; /* MKDIR and RMDIR: the directory */
    char target[NL_PLAN_PATH]; /* MOVE only */
};
/* The volume, with physical paths ('/' separators, no views bound). */
struct nl_plan_tree {
    void *ctx;
    int (*kind)(void *,const char *path); /* 0 absent, 1 file, 2 directory, -errno */
    /* The child of directory that follows `after` (NULL: the first) in
     * case-folded name order: 1 with its actual name, 0 none, -errno. */
    int (*next)(void *,const char *directory,const char *after,char name[FS_NAME_BYTES],bool *directory_out);
};
struct nl_plan {
    struct nl_plan_tree tree;
    const struct nl_plan_account *accounts;
    unsigned account_count;
    const char (*bundled)[64]; /* legacy "/Programs/<entry>" of the build */
    unsigned bundled_count;
};
/* 0, -ESRCH (a profile directory without a committed account) or
 * -ENAMETOOLONG. */
int nl_plan_target(const struct nl_plan *,const char *path,char out[NL_PLAN_PATH]);
/* The first operation the current tree still needs; NL_PLAN_DONE when it is
 * the complete layout-1 tree. Never changes the volume. */
int nl_plan_next(const struct nl_plan *,struct nl_plan_op *);
/* Volatile continuation of the same traversal. Advance only after the last
 * returned operation succeeded. After recovery create a fresh cursor over
 * the replayed tree; no cursor state is trusted across a boot. */
struct nl_plan_cursor;
struct nl_plan_cursor *nl_plan_cursor_new(void);
void nl_plan_cursor_free(struct nl_plan_cursor *);
int nl_plan_cursor_next(const struct nl_plan *,struct nl_plan_cursor *,struct nl_plan_op *);
/* Dry run before the first move: adds to `views` (already holding the
 * built-in table and any staged rows) every row the migrated tree needs, and
 * reports the first blocker with its path. 0 with *blocker==NL_BLOCK_NONE
 * means the plan can run to the end without overwriting anything. */
int nl_plan_check(const struct nl_plan *,struct nl_namespace *views,unsigned *blocker,char path[NL_PLAN_PATH]);
/* A plan tree over a kernel table of the volume (no subject, no views). */
struct vfs_table;
void nl_plan_table_tree(struct nl_plan_tree *,struct vfs_table *,unsigned drive);
/* Supplied by the ACCOUNT/OWNER lane (see the round 4 interface notes). */
int native_layout_accounts(struct vfs_table *,struct nl_plan_account *,unsigned capacity,unsigned *count) __attribute__((weak));
int native_layout_rebind(struct vfs_table *,const struct nl_plan_account *,unsigned count,bool inverse) __attribute__((weak));
#endif
