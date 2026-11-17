/* Disk Management: private application model and real-toolkit controller.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DISKMGMT_H
#define CIUKI_DISKMGMT_H
#include "../../sdk/libdisk/partition_tool.h"
#include "../libdeskui/deskui.h"
#define DM_REGIONS 544u
#define DM_WIDTH 760
#define DM_HEIGHT 560
struct dm_region {
    unsigned disk, number, filesystem;
    uint32_t start, sectors;
    int free, logical, container, mounted, system, active, unformatted;
    char letter, label[12];
    uint64_t available;
    int space_known;
};
/* fx-diskresize: the kernel's answer to the last Resize/Move request
 * (abi.h struct ciuki_disk_resize fields) and each disk's pending request. */
struct dm_resize_answer {
    int valid;
    uint32_t min_sectors, max_sectors, flags, cluster_bytes, fat_type, drive;
    int32_t result;
    char reason[64];
};
struct dm_snapshot {
    struct disk_entry disk[DISK_SLOTS];
    struct dm_region region[DM_REGIONS];
    unsigned count;
    struct dm_resize_answer resize;
    uint32_t resize_state[DISK_SLOTS];   /* CIUKI_RESIZE_SCHEDULED/COMMITTED/FAILED, 0 none */
    int32_t resize_error[DISK_SLOTS];
};
enum dm_operation { DM_REFRESH, DM_CREATE, DM_FORMAT, DM_DELETE, DM_RESIZE_QUERY, DM_RESIZE };
struct dm_request {
    enum dm_operation op;
    struct dm_region region;
    struct disk_identity identity;
    enum pt_kind kind;
    uint32_t sectors, flags;
    char label[12];
    uint32_t new_start;   /* DM_RESIZE: the new extent is new_start + sectors */
};
/* Worker-only model calls. The optional space query returns free bytes for
 * an already mounted letter, never opens a raw volume or counts free space. */
int dm_collect(struct dm_snapshot *,int (*space)(char,uint64_t *));
int dm_execute(const struct dm_request *,int administrator,char *letter,int *restart);
/* DM_RESIZE_QUERY / DM_RESIZE: Resize/Move through pt_resize. A system or
 * busy data volume is scheduled for the next start (*restart set). */
int dm_execute_resize(const struct dm_request *,int administrator,struct dm_resize_answer *,int *restart);
enum { DMV_LIST=1, DMV_BAR, DMV_NEW, DMV_FORMAT, DMV_DELETE, DMV_REFRESH,
       DMV_SIZE, DMV_PRIMARY, DMV_EXTENDED, DMV_LOGICAL, DMV_LABEL, DMV_QUICK,
       DMV_APPLY, DMV_CANCEL, DMV_STATUS, DMV_HINT, DMV_RESIZE, DMV_BEFORE, DMV_CONFIRM=100, DMV_RESULT };
struct dm_host {
    void *ctx;
    int administrator;
    int (*begin)(void *,const struct dm_request *);
    /* 1 adopts a completed snapshot; 0 pending; negative polling failure. */
    int (*poll)(void *,struct dm_snapshot *,int *,char *,int *);
};
struct dm_app {
    struct du_ui *ui;
    struct dm_host host;
    struct dm_snapshot snapshot;
    struct dm_request pending;
    struct du_item items[DM_REGIONS];
    char cells[DM_REGIONS][7][64];
    int selected, editing, busy;
    enum dm_operation running;   /* the operation the worker is running */
    char message[160];
};
void dmv_init(struct dm_app *,struct du_ui *,const struct dm_host *);
void dmv_event(struct du_ui *,const struct du_event *,void *);
void dmv_poll(struct dm_app *);
#endif
