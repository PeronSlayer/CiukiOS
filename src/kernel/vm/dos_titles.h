/* fx-accuninst: MS-DOS programs on the private C: of a DOS Box (the unified
 * base plus one dos_save journal), listed and removed for Add/Remove
 * Programs. Each removal is one journal transaction: all of its FAT and
 * directory sectors become visible with a single commit marker, or none.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOS_TITLES_H
#define CIUKI_DOS_TITLES_H
#include "dos_save.h"
#include "../fs/fat.h"
#include "../fs/partition.h"
#define DOS_TITLES_MAX 64u
#define DOS_TITLES_FOLDER "GAME" /* C:\GAME: where the CiukiOS DOS install routes put titles */
struct dos_title { char name[13]; uint32_t kib, programs; };
/* A removed bundled title: its root directory and the first cluster the
 * unified base gives it. Only that untouched copy is removed from a view. */
struct dos_title_gone { char name[13]; uint32_t first; };
struct dos_titles_disk {
    struct dos_save *save;      /* opened journal; NULL: the base alone (read-only) */
    int (*base_read)(void *ctx, uint32_t lba, uint32_t count, void *out);
    void *base_ctx;
    uint32_t base_sectors;
    struct block_cache *cache;
    /* private to dos_titles.c */
    struct blkdev dev;
    struct partition_table parts;
    struct fat_volume fat;
    uint8_t sector[512]; /* the base layout's MBR/BPB scratch */
    bool mounted, wrote;
};
/* 1-8 characters, optional '.' and 1-3 more, from the DOS file-name set
 * (upper case letters, digits, $ % ' - _ @ ~ ` ! ( ) { } ^ # &). */
bool dos_title_name_valid(const char *);
static inline void dos_title_copy(char out[13], const char *in)
{ unsigned n=0; while (in && in[n] && n<12) { out[n]=in[n]; n++; } out[n]=0; }
/* Directories C:\GAME\<name> holding at least one .EXE/.COM/.BAT file. */
int dos_titles_list(struct dos_titles_disk *, struct dos_title *, unsigned cap, unsigned *count);
/* Removes C:\GAME\<name> (a title, as listed) and commits once. */
int dos_titles_remove(struct dos_titles_disk *, const char *name, uint32_t *kib);
/* Removes each still-untouched bundled title directory, committing once
 * when anything was removed; *removed counts them. */
int dos_titles_apply(struct dos_titles_disk *, const struct dos_title_gone *, unsigned count, unsigned *removed);
/* The first cluster of C:\<name> in the base alone (no journal). */
int dos_titles_base_first(struct dos_titles_disk *, const char *name, uint32_t *first);
#endif
