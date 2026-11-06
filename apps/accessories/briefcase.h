/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_BRIEFCASE_H
#define CIUKI_BRIEFCASE_H
#include "acc.h"
#include "../files/model.h"
#define BC_FILES 256
#define BC_CATALOG ".ciuki-briefcase"
enum bc_status { BC_CURRENT, BC_FROM_ORIGINAL, BC_TO_ORIGINAL, BC_CONFLICT,
                 BC_ORIGINAL_MISSING, BC_COPY_MISSING, BC_UNAVAILABLE };
enum bc_choice { BC_AUTOMATIC, BC_USE_ORIGINAL, BC_USE_COPY };
struct bc_stamp { uint64_t size; uint8_t hash[32]; };
/* Per-member baselines distinguish independent folder edits after reopening. */
#define BC_MEMBERS 4096u
struct bc_member { char path[FM_PATH]; struct bc_stamp stamp; unsigned type; };
struct bc_entry {
    char name[FM_NAME], original[FM_PATH];
    struct bc_stamp base;
    enum bc_status status;
    int error;
    struct bc_member *members;
    unsigned member_count;
    int tree;
};
struct briefcase {
    const struct fm_vfs *fs;
    char folder[FM_PATH];
    struct bc_entry *entries;
    unsigned count;
    uint8_t catalog_hash[32];
    int (*checkpoint)(void *);
    void *checkpoint_ctx;
    /* The bridge sees private input snapshots and an unpublished output.
     * -ENOSYS means no registered reconciler; all other errors are retained. */
    int (*reconcile)(void *, const char *, const char *, const char *, const char *);
    void *reconcile_ctx;
};
/* All operations return 0/-errno. A VFS must reject links in stat_path.
 * Mutation locks the catalogue and refuses a stale in-memory view. Existing
 * data is published only after a closed/synced stage and content recheck. */
int bc_open(struct briefcase *, const struct fm_vfs *, const char *folder, int create);
void bc_close(struct briefcase *);
int bc_add(struct briefcase *, const char *original);
int bc_refresh(struct briefcase *);
int bc_update(struct briefcase *, unsigned index, enum bc_choice);
int bc_split(struct briefcase *, unsigned index); /* retain the copy, forget its relationship */
const char *bc_status_name(enum bc_status);

#define BC_W 700
#define BC_H 440
enum { BC_LIST=1, BC_STATUS, BC_ADD=10, BC_REFRESH, BC_UPDATE, BC_UPDATE_ALL,
       BC_SPLIT, BC_ORIGINAL, BC_NEW, BC_OPEN, BC_EXIT, BC_ABOUT,
       BC_ADD_FOLDER, BC_D_ADD=100, BC_D_FOLDER, BC_D_CONFLICT, BC_D_SPLIT, BC_D_INFO, BC_D_ADD_FOLDER };
struct bc_app {
    struct du_ui *ui;
    struct briefcase model;
    const struct fm_vfs *fs;
    du_lister list; void *list_ctx;
    void (*quit)(void *); void *host;
    struct du_item items[BC_FILES];
    struct du_menu menus[3]; struct du_menu_item file[6], edit[5], help[1];
    unsigned pending;
    int create;
    uint64_t poll_at;
    void (*pump)(void *);
    int busy,cancel;
    int (*reconcile)(void *, const char *, const char *, const char *, const char *);
};
int bc_attach(struct bc_app *, struct du_ui *, const struct fm_vfs *);
int bc_app_open(struct bc_app *, const char *, int create);
void bc_event(struct du_ui *, const struct du_event *, void *);
void bc_detach(struct bc_app *);
void bc_poll(struct bc_app *); /* reconnecting originals: update, retain conflicts */
#endif
