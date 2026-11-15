/* fx-accuninst: MS-DOS programs on the private C: of a DOS Box (the unified
 * base plus one dos_save journal), listed and removed for Add/Remove
 * Programs. Each removal is one journal transaction: all of its FAT and
 * directory sectors become visible with a single commit marker, or none.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOS_TITLES_H
#define CIUKI_DOS_TITLES_H
#include "dos_save.h"
struct ciuki_dosvm_private_entry;
#include "../fs/fat.h"
#include "../fs/partition.h"
#define DOS_TITLES_MAX 64u
#define DOS_TITLES_FOLDER "GAME" /* original installer discovery fallback */
#define DOS_TITLES_RECORDS "CIUKOWN" /* explicit per-user installer records */
#define DOS_TITLES_PAGE 8u
#define DOS_TITLE_FILES_MAX 1024u
struct dos_title { char name[13]; uint32_t kib, programs; char location[260]; };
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
/* Inferred 8.3 directory name, or OWN:<id> for an explicit registration. */
bool dos_title_identity_valid(const char *);
static inline void dos_title_copy(char out[13], const char *in)
{ unsigned n=0; while (in && in[n] && n<12) { out[n]=in[n]; n++; } out[n]=0; }
/* Explicit records plus the existing C:\GAME\<name> fallback. */
int dos_titles_list(struct dos_titles_disk *, struct dos_title *, unsigned cap, unsigned *count);
int dos_titles_page(struct dos_titles_disk *,struct dos_title *,unsigned cap,unsigned *count,const char *after,bool *more);
/* Explicit: exact files and record. Fallback: the existing bounded tree.
 * Both use one journal transaction and exclude base/shared record paths. */
int dos_titles_remove(struct dos_titles_disk *, const char *name, uint32_t *kib);
/* Removes each still-untouched bundled title directory, committing once
 * when anything was removed; *removed counts them. */
int dos_titles_apply(struct dos_titles_disk *, const struct dos_title_gone *, unsigned count, unsigned *removed);
/* fx-bc-dos2: one file of the view, by absolute 8.3 DOS path ("C:\DIR\F.EXT",
 * case-insensitive, at most 8 components). Read-only: the journal is never
 * written. -FS_ENOENT absent, -FS_EFBIG larger than cap, -FS_EISDIR a
 * directory, -FS_EINVAL a malformed path. */
int dos_titles_read(struct dos_titles_disk *, const char *path, void *out, uint32_t cap, uint32_t *bytes);
int dos_titles_entry(struct dos_titles_disk *,struct ciuki_dosvm_private_entry *);
/* The first cluster of C:\<name> in the base alone (no journal). */
int dos_titles_base_first(struct dos_titles_disk *, const char *name, uint32_t *first);
#endif
