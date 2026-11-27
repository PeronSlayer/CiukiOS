/* Internal app/libdisk interface; not an installed public SDK header.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_PARTITION_TOOL_H
#define CIUKI_PARTITION_TOOL_H
#include "include/libdisk.h"
#define PT_SECTORS 65u
struct pt_table {
    unsigned disk, count;
    struct disk_identity id;
    uint32_t lba[PT_SECTORS];
    uint8_t original[PT_SECTORS][512];
    uint8_t sector[PT_SECTORS][512];
    bool large;
};
enum pt_kind { PT_PRIMARY, PT_EXTENDED, PT_LOGICAL };
/* Numbering: primary slots 1..4; logical drives 5... (EBR order). */
int pt_read(unsigned disk, struct pt_table *);
int pt_create(struct pt_table *, enum pt_kind, uint32_t start, uint32_t sectors);
int pt_delete(struct pt_table *, unsigned number);
int pt_active(struct pt_table *, unsigned primary);
/* Revalidates every table sector after taking the exclusive kernel lease.
 * EBR children are flushed before links, one changed existing sector last.
 * Refuses multi-parent edits in a single commit (apply operations one by one). */
int pt_commit(struct pt_table *);
int pt_format(struct pt_table *, uint32_t start, uint32_t sectors, unsigned filesystem, unsigned flags, const char *label);
/* Format, publish type and attach the selected volume under one lease. */
int pt_format_attach(struct pt_table *, uint32_t start, uint32_t sectors, unsigned filesystem, unsigned flags, const char *label, char *letter);
/* 0: attached at once, including on the system disk; otherwise -errno. */
int pt_rescan(unsigned disk, uint32_t start, uint32_t sectors, char *letter);
/* Publish only the selected extent and return its assigned letter. */
int pt_rescan_target(unsigned disk, uint32_t start, uint32_t sectors, char *letter);
struct ciuki_media_format;
/* Retained letter of a fixed FAT partition that failed to mount.
 * Execute formats and attaches immediately. */
int pt_format_drive(unsigned drive, bool execute, struct ciuki_media_format *);
int pt_info(unsigned disk, uint32_t start, uint32_t sectors, unsigned *filesystem, char label[12]);
struct ciuki_disk_resize;
/* fx-diskresize: Resize/Move of the FAT partition [r->start, +r->sectors)
 * under the editor lease (QUERY, APPLY, SCHEDULE, CANCEL; abi.h
 * DISK_PARTITION_RESIZE). The table must still match t (same identity).
 * The kernel's answer (limits, flags, reason) is copied back into *r. */
int pt_resize(struct pt_table *, struct ciuki_disk_resize *);
/* STATUS / ABORT: administrator only, no lease. */
int pt_resize_status(unsigned disk, struct ciuki_disk_resize *);
#endif
