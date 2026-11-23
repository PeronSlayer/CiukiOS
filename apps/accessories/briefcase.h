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
/* Per-member baselines distinguish independent folder edits after reopening.
 * fx-bigfolders round 2: a folder's members are as many as its files and folders (4,096 before). The bound left is
 * the catalogue's: it is read and written whole, holds at most BC_CATALOG_BYTES, and a member takes at least 89 of
 * them (8 bytes of length and type, two 40-byte baselines, a path of one character), so no valid catalogue has more
 * members than BC_MEMBERS; a folder whose members do not fit the catalogue is refused when it is saved (-E2BIG). */
#define BC_CATALOG_BYTES (8u << 20)
#define BC_MEMBERS (BC_CATALOG_BYTES / 89u)
/* Catalogue v3: each member keeps one baseline per replica (stamp for the
 * original, copy_stamp for the Briefcase copy), so files inside a folder have
 * their own synchronised state and may differ by design, as single files do. */
struct bc_member { char path[FM_PATH]; struct bc_stamp stamp, copy_stamp; unsigned type; };
/* A folder member's own status (bc_member_states). */
struct bc_member_state { char path[FM_PATH]; enum bc_status status; unsigned type; };
struct bc_entry {
    char name[FM_NAME], original[FM_PATH];
    /* Per-replica baselines (catalogue v2). A registered NotifyReplica or
     * SingleChangeHook reconciler may leave the two replicas intentionally
     * different (Jet: Design Master and replica); each side is then compared
     * with its own last synchronised state. Older catalogues load copy=base. */
    struct bc_stamp base, copy_base;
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
    /* INotifyReplica::YouAreAReplica on Add (Roles\NotifyReplica): document,
     * private replica snapshot, the other replica's live path, and an output
     * path (NULL: notify only, never persist). 0 = notified and the object
     * saved new state to output; 1 = notified, nothing to save; -ENOSYS = no
     * NotifyReplica role. Add never fails because of a notification. */
    int (*notify)(void *, const char *, const char *, const char *, const char *);
    /* RECONCILEF_ONLYYOUWERECHANGED (reconciler class has SingleChangeHook):
     * document, private snapshot of the changed replica, private snapshot of
     * the unchanged one. 0 = REC_S_IDIDTHEUPDATES, the unchanged snapshot now
     * holds its new content; -ENOSYS = no hook / S_FALSE / S_OK: bit copy. */
    int (*propagate)(void *, const char *, const char *, const char *);
    int notify_error; /* last failed notification on Add, 0 when none */
    int converted;    /* bc_open turned a Send To (CIUKBC01) catalogue into v3; its backup is <catalogue>.files-backup */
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
/* 1 when another process changed the catalogue (Send To, a second window):
 * the shell change notification of an Add. 0 unchanged, -errno unreadable. */
int bc_catalog_changed(struct briefcase *);
/* Per-file states of a folder entry (union of both replicas and the
 * baseline, sorted by path). *out is malloc'd; 0 or -errno. */
int bc_member_states(struct briefcase *, unsigned index, struct bc_member_state **out, unsigned *count);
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
    du_lister_each list_each;   /* fx-bigfolders round 2: the Add dialogs' folder as a stream (list_ctx), preferred to list; both NULL: the toolkit's own */
    void (*quit)(void *); void *host;
    struct du_item items[BC_FILES];
    struct du_menu menus[3]; struct du_menu_item file[6], edit[5], help[1];
    unsigned pending;
    int create;
    uint64_t poll_at;
    void (*pump)(void *);
    int busy,cancel;
    int (*reconcile)(void *, const char *, const char *, const char *, const char *);
    int (*notify)(void *, const char *, const char *, const char *, const char *);
    int (*propagate)(void *, const char *, const char *, const char *);
    /* Docking (WM_DEVICECHANGE / DBT_CONFIGCHANGED): a readable observer
     * descriptor (the host passes /dev/media and lists it in ui->wait_fds so
     * the loop wakes). dock_ack consumes the event; 0 = acknowledged. */
    int dock_fd;
    int (*dock_ack)(void *, int);
    unsigned docked, dock_updates; /* events handled, files updated by them */
    int dock_pending, reloaded;    /* consumed event awaiting the model; external Adds seen */
};
int bc_attach(struct bc_app *, struct du_ui *, const struct fm_vfs *);
int bc_app_open(struct bc_app *, const char *, int create);
void bc_event(struct du_ui *, const struct du_event *, void *);
void bc_detach(struct bc_app *);
void bc_poll(struct bc_app *); /* docking events, reconnecting originals, external Adds */
#endif
