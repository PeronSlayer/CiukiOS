/* fx-sshdisk: disk commands of the native command interpreter (Terminal and
 * SSH): DISKPART, CHKDSK, DEFRAG, FSUTIL VOLUME DISKFREE and the DIR/VOL
 * helpers. Every operation goes through the services Disk Management,
 * ScanDisk and Disk Defragmenter already use (apps/systools/diskmgmt_model.c
 * dm_*, ciuki_scandisk, /dev/media MEDIA_DEFRAG_*); the ops table below is
 * that boundary, replaced by host tests.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_TERMINAL_DISKCMDS_H
#define CIUKI_TERMINAL_DISKCMDS_H
#include "terminal.h"
#include "../systools/diskmgmt.h"
#include <ciuki/abi.h>

struct term_disk_ops {
    /* Disk Management's worker calls (dm_collect, dm_execute, dm_execute_resize). */
    int (*collect)(struct dm_snapshot *);
    int (*execute)(const struct dm_request *, char *letter, int *restart);
    int (*resize)(const struct dm_request *, struct dm_resize_answer *, int *restart);
    int (*resize_status)(unsigned disk, struct ciuki_disk_resize *);   /* pt_resize_status */
    int administrator;                                                /* -1: ask the kernel */
    int (*is_administrator)(void);
    /* ScanDisk engine (system call 99 SCANDISK); 0 or -errno. */
    int (*scandisk)(unsigned drive, uint32_t flags, struct ciuki_scandisk *);
    /* Disk Defragmenter (MEDIA_DEFRAG_ANALYZE / _STEP); 0 or -errno. */
    int (*defrag)(int step, struct ciuki_media_defrag *);
    int (*generation)(unsigned drive, uint32_t *);                     /* MEDIA_GET_STATE */
    /* Drive space with the "still counting" flag (MEDIA_GET_SPACE). */
    int (*space)(unsigned drive, uint64_t *total, uint64_t *free_bytes, uint32_t *cluster_bytes, int *counting);
    int (*serial)(unsigned drive, uint32_t *serial);                   /* MEDIA_GET_LABEL serial */
    int (*image)(uint32_t operation, struct ciuki_media_image *);
};
/* The native table (diskcmds_native.c); host tests install their own. */
extern const struct term_disk_ops term_disk_native_ops;
void term_disk_set_ops(const struct term_disk_ops *);
const struct term_disk_ops *term_disk_ops(void);

/* 1 when argv[0] is DISKPART, CHKDSK, DEFRAG or FSUTIL; *result its outcome. */
int term_diskcmd(struct terminal *, int argc, char **argv, int *result);
/* DIR footer: the free bytes of the drive holding an absolute path, -errno. */
int term_disk_free(struct terminal *, const char *path, uint64_t *free_bytes);
/* VOL: the volume serial number, 0 when unknown. */
uint32_t term_disk_serial(unsigned drive);
/* Windows-style numbers and sizes: "1,234,567" (catalogued separator) and
 * DiskPart's "465 GB" / "1023 MB" / "64 KB" / "512 B" (never KiB/MiB). */
void term_group(uint64_t value, char *out, size_t cap);
void term_size(uint64_t bytes, char *out, size_t cap);
#endif
