/* fx-resizeowner: the FAT resizer's record services (fatresize.h).
 *
 * Every record CiukiOS keeps on a FAT volume that names its physical layout
 * (cluster numbers, directory slots, sectors, FAT size) either follows a
 * resize inside the resize's own journal or, when it is a recovery record
 * whose replay is still due, refuses the resize until that replay has run
 * (the old layout stays untouched). The audit of the whole class, with the
 * records that are re-derived each boot or advisory, is in
 * docs/validation/fx-resizeowner.md.
 *  - OWNER stores: relocated (owner_relocate.c); refused while not settled.
 *  - CIUKIDF.LOG with a pending redo (fat_defrag_compact.inc): its FAT
 *    sector images, cluster numbers and FAT size describe the old layout and
 *    are replayed at the next writable mount: refused until then.
 *  - /System/Update/NLAY (native_layout.c): intents and the inverse history
 *    of a layout migration carry absolute LBAs and before/after sector bytes;
 *    a rollback after a resize would find neither: refused until the
 *    migration is finalized (the executor then retires the journal).
 *  - a scheduled or interrupted FAT16 -> FAT32 conversion (fat_convert.inc,
 *    CIUKINXT/CIUKICVT in the boot sector) binds partition start and length:
 *    refused until the conversion has run.
 *  - the unified DOS base's verification stamp (vm/dosvm_image.c,
 *    \SYSTEM\DOS\UNIFIED.VFY: the image's first cluster, directory cluster
 *    and slot with its SHA-256): relocated when it matched the old layout, so
 *    the next start does not hash the whole base again.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "resize_records.h"
#include "fatview.h"
#include <ciuki/sha256.h>

extern void klog(const char *, ...) __attribute__((weak));

static void say(char *reason, size_t n, const char *text)
{
    if (!reason || !n || reason[0]) return;
    size_t k = strlen(text); if (k >= n) k = n - 1;
    memcpy(reason, text, k); reason[k] = 0;
}
/* A file whose first sector is not all zero (CIUKIDF.LOG's empty state). */
static int nonzero_head(struct fatview *v, const char *path, bool *pending)
{
    struct fatview_entry entry; *pending = false;
    int e = fatview_lookup(v, path, &entry);
    if (e == -FS_ENOENT) return 0;
    if (e) return e;
    if ((entry.attr & 0x10) || !entry.size) return 0;
    uint64_t sector;
    if ((e = fatview_file_sector(v, &entry, 0, &sector)) || (e = v->read(v->ctx, sector, 1, v->sector))) return e;
    for (unsigned i = 0; i < 512 && i < entry.size; i++) if (v->sector[i]) { *pending = true; break; }
    return 0;
}
int resize_records_check(void *ctx, const struct fatresize_view *view, char *reason, size_t reason_size)
{
    (void)ctx;
    struct fatview *v = fs_page_alloc();
    _Static_assert(sizeof(struct fatview) <= 4096, "fatview fits a page");
    if (!v) return -FS_ENOMEM;
    int e = view->read_old(view->io, 0, 1, v->sector);
    if (!e && (!memcmp(v->sector + 128, "CIUKINXT", 8) || !memcmp(v->sector + 3, "CIUKICVT", 8))) {
        say(reason, reason_size, "a FAT32 conversion of this drive must finish first");
        e = -FS_EBUSY;
    }
    if (!e) {
        e = fatview_open(v, view->read_old, view->io);
        if (e == -FS_EOPNOTSUPP) e = 1; /* nothing below exists on another file system */
    }
    bool pending = false;
    if (!e) e = nonzero_head(v, "/CIUKIDF.LOG", &pending);
    if (!e && pending) {
        say(reason, reason_size, "an interrupted defragmentation must finish first: restart once");
        e = -FS_EBUSY;
    }
    if (!e) {
        struct fatview_entry journal;
        int found = fatview_lookup(v, "/System/Update/NLAY", &journal);
        if (!found) {
            say(reason, reason_size, "the folder layout change must be kept or undone first");
            e = -FS_EBUSY;
        } else if (found != -FS_ENOENT) e = found;
    }
    fs_page_free(v);
    if (e == 1) e = 0;
    if (!e) e = owner_resize_check(view, reason, reason_size);
    return e;
}
/* UNIFIED.VFY (dosvm_image.c stamp_encode): magic, size, first cluster,
 * directory cluster, slot, write date/time, zero, hex digest, then the
 * SHA-256 of bytes 0..95. A stamp that matched the base in the old layout
 * names the same base in the new one; any other stamp is left to the
 * background verification, which rewrites it. 1: relocated. */
#define DOS_BASE "/SYSTEM/DOS/UNIFIED.IMG"
#define DOS_STAMP "/SYSTEM/DOS/UNIFIED.VFY"
static int relocate_dos_stamp(struct fatview *old, struct fatview *new, const struct fatresize_view *view)
{
    struct fatview_entry stamp, before, after; uint8_t record[128], patched[128], sum[32]; size_t n = 0;
    int e = fatview_lookup(old, DOS_STAMP, &stamp);
    if (!e && (stamp.attr & 0x10 || stamp.size != sizeof(record))) return 0;
    if (!e) e = fatview_read_file(old, &stamp, record, sizeof(record), &n);
    if (!e) e = fatview_lookup(old, DOS_BASE, &before);
    if (e == -FS_ENOENT) return 0;
    if (e) return e;
    sha256(record, 96, sum);
    if (memcmp(record, "CIUVFY01", 8) || memcmp(sum, record + 96, 32) || fs_rd32(record + 8) != before.size ||
        fs_rd32(record + 12) != before.first || fs_rd32(record + 16) != before.parent ||
        fs_rd32(record + 20) != before.index || (before.attr & 0x10)) return 0;
    if ((e = fatview_lookup(new, DOS_BASE, &after))) return e == -FS_ENOENT ? -FS_EIO : e;
    if ((after.attr & 0x10) || after.size != before.size || after.index != before.index) return -FS_EIO;
    memcpy(patched, record, sizeof(record));
    fs_wr32(patched + 12, after.first); fs_wr32(patched + 16, after.parent);
    sha256(patched, 96, patched + 96);
    e = fatview_patch_file(new, DOS_STAMP, record, patched, sizeof(record), view->write_new);
    return e ? e : 1;
}
int resize_records_relocate(void *ctx, const struct fatresize_view *view, char *reason, size_t reason_size)
{
    (void)ctx;
    unsigned remapped = 0, kept = 0;
    int e = owner_resize_relocate(view, reason, reason_size, &remapped, &kept), stamp = 0;
    if (!e) {
        struct fatview *old = fs_page_alloc(), *new = fs_page_alloc();
        stamp = old && new ? 0 : -FS_ENOMEM;
        if (!stamp) stamp = fatview_open(old, view->read_old, view->io);
        if (!stamp) stamp = fatview_open(new, view->read_new, view->io);
        if (!stamp) stamp = relocate_dos_stamp(old, new, view);
        if (stamp == -FS_EOPNOTSUPP) stamp = 0;
        if (old) fs_page_free(old);
        if (new) fs_page_free(new);
        if (stamp < 0) { e = stamp; say(reason, reason_size, "the DOS base record could not follow the new layout"); }
    }
    if (klog) klog("[resize] records owner_proofs=%u unchanged=%u dos_stamp=%d result=%d", remapped, kept, stamp, e);
    return e;
}
