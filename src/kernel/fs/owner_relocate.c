/* fx-resizeowner: OWNER records across a FAT resize.
 *
 * A record's proof (owner_object_proof) names a directory by its first
 * cluster and a file by its directory's first cluster and slot. GNU parted's
 * FAT resizer renumbers clusters whenever the FAT or the data area moves
 * (libparted fat/resize.c fat_construct_directory rewrites every first
 * cluster through fat_op_context_map_cluster, slots unchanged), so after a
 * resize every directory proof named a cluster that no longer is that
 * directory and the store failed closed at the next boot (EIO from
 * owner_open_resume's verify): the lock-out of acceptance acc-disk-resize.
 *
 * Like the directory entries libparted itself rewrites, the store follows
 * inside the resize's own journal (fatresize.h record services):
 *  - check (before anything is written): a store that is not settled (an
 *    OWNER batch, a candidate checkpoint or a creator-root operation in
 *    flight) names objects this pass cannot map (staging trees, checkpoint
 *    images carrying root proofs): the resize is refused, nothing changes;
 *  - relocate (libparted done, journal not committed): for both committed
 *    store copies, every record whose proof matches its object in the OLD
 *    file system receives the proof of the same path in the NEW one (same
 *    kind, same slot), the copy's digest and its commit marker follow, and
 *    the bytes are written in place over the new layout through the
 *    journal. A proof that did not match before the resize is left as it
 *    was (never laundered); a path that disappeared refuses the resize.
 * The proof hashes the mounted volume's start as the mount saw it (0 for the
 * kernel's partition views, the partition LBA for whole-disk mounts): the
 * matching convention is kept. Both copies are rewritten, and only their
 * proofs, digests and markers change, so the store sequence is unchanged and
 * either layout reads one consistent store after a power cut.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "owner_internal.h"
#include "fatview.h"
#include "fatresize.h"
#include "resize_records.h"

#define RELOCATE_PATH 64u /* "/CiukiOS/System/Security/Owner/commit.0" and the like */
static const char *const security_roots[2] = { "/System/Security", "/CiukiOS/System/Security" };

/* The resizer links this file without the OWNER core (no host allocation
 * fault injection here). */
static void *ralloc(size_t n) { void *p = n <= 2040 ? fs_alloc(n) : fs_contig_alloc(n); if (p) memset(p, 0, n); return p; }
static void rfree(void *p, size_t n) { if (!p) return; if (n <= 2040) fs_free(p); else fs_contig_free(p, n); }

struct copy {
    uint8_t marker[48];
    uint8_t *store;            /* as read from the old file system */
    uint8_t *patched;
    size_t bytes;
    uint64_t sequence;
    bool valid, settled;
};

static void say(char *reason, size_t n, const char *text)
{
    if (!reason || !n || reason[0]) return;
    size_t k = strlen(text); if (k >= n) k = n - 1;
    memcpy(reason, text, k); reason[k] = 0;
}
static int path_join(char out[RELOCATE_PATH], const char *root, const char *leaf)
{
    size_t a = strlen(root), b = strlen(leaf);
    if (a + b + 1 > RELOCATE_PATH) return -FS_ENAMETOOLONG;
    memcpy(out, root, a); memcpy(out + a, leaf, b + 1);
    return 0;
}
static void copy_free(struct copy *c)
{
    if (c->store) rfree(c->store, c->bytes);
    if (c->patched) rfree(c->patched, c->bytes);
    memset(c, 0, sizeof(*c));
}
/* One committed copy (store.N with its commit.N marker) as owner_load reads
 * it: the marker's size and digest, then the store's own header digest.
 * valid=false (0 returned) when absent or not a complete copy. */
static int copy_load(struct fatview *v, const char *root, unsigned slot, struct copy *c)
{
    memset(c, 0, sizeof(*c));
    char path[RELOCATE_PATH]; struct fatview_entry entry; size_t n = 0;
    int e = path_join(path, root, slot ? "/Owner/commit.1" : "/Owner/commit.0");
    if (!e) e = fatview_lookup(v, path, &entry);
    if (e == -FS_ENOENT) return 0;
    if (!e && (entry.attr & 0x10)) return 0;
    if (!e) e = fatview_read_file(v, &entry, c->marker, sizeof(c->marker), &n);
    if (e == -FS_ENOSPC) return 0;
    if (e) return e;
    uint64_t sequence = ow64(c->marker), bytes = ow64(c->marker + 8);
    if (n != 48 || !sequence || bytes < OWNER_STORE_HEADER || bytes > OWNER_STORE_MAX) return 0;
    if ((e = path_join(path, root, slot ? "/Owner/store.1" : "/Owner/store.0"))) return e;
    e = fatview_lookup(v, path, &entry);
    if (e == -FS_ENOENT) return 0;
    if (e) return e;
    if ((entry.attr & 0x10) || entry.size != bytes) return 0;
    c->bytes = (size_t)bytes;
    c->store = ralloc(c->bytes); c->patched = ralloc(c->bytes);
    if (!c->store || !c->patched) { copy_free(c); return -FS_ENOMEM; }
    e = fatview_read_file(v, &entry, c->store, c->bytes, &n);
    if (e) { copy_free(c); return e; }
    uint8_t digest[32], saved[32];
    sha256(c->store, c->bytes, digest);
    const uint8_t *p = c->store;
    bool ok = !memcmp(digest, c->marker + 16, 32) && !memcmp(p, "CIUKIOWN", 8) && fs_rd32(p + 8) == 1 &&
              fs_rd32(p + 12) == OWNER_STORE_HEADER && ow64(p + 16) == sequence;
    if (ok) {
        memcpy(c->patched, c->store, c->bytes);
        memcpy(saved, p + 128, 32); memset(c->patched + 128, 0, 32);
        sha256(c->patched, c->bytes, digest);
        memcpy(c->patched + 128, saved, 32);
        ok = !memcmp(digest, saved, 32);
    }
    if (!ok) { copy_free(c); return 0; }
    c->sequence = sequence; c->valid = true;
    /* Settled: no active batch (116), no candidate checkpoint (120 == 1)
     * and no creator-root intent (160). */
    c->settled = fs_rd32(p + 116) == UINT32_MAX && fs_rd32(p + 120) != 1 && !ow64(p + 160) && !fs_rd32(p + 184);
    return 0;
}
/* The records of a copy: [*first, *first + *count) 160-byte records. */
static int records_span(const struct copy *c, size_t *first, unsigned *count)
{
    const uint8_t *p = c->store;
    unsigned profiles = fs_rd32(p + 36), roots = fs_rd32(p + 108), pending = fs_rd32(p + 184);
    if (profiles > OWNER_PROFILES || roots > OWNER_ROOTS || pending > OWNER_PROFILES) return -FS_EIO;
    size_t at = OWNER_STORE_HEADER + (fs_rd32(p + 120) ? 160u : 0u) + (ow64(p + 160) ? 128u : 0u);
    unsigned total = profiles + roots + pending;
    if (at + (size_t)total * OWNER_RECORD_BYTES > c->bytes) return -FS_EIO;
    *first = at; *count = total;
    return 0;
}
struct pass {
    struct fatview *old, *new;
    const struct fatresize_view *view;
    char *reason; size_t reason_size;
    unsigned remapped, kept;
};
/* One record: the proof of its path in the old file system, then in the new. */
static int remap(struct pass *x, uint8_t *record)
{
    const char *path = (const char *)record + 40;
    if (path[0] != '/' || !opadded(record + 40, 64)) return 0;
    struct fatview_entry before, after;
    int e = fatview_lookup(x->old, path, &before);
    if (e == -FS_ENOENT) { x->kept++; return 0; } /* retired and removed: nothing names a cluster */
    if (e) return e;
    bool directory = (before.attr & 0x10) != 0;
    const uint64_t starts[2] = { 0, x->view->old_start };
    uint8_t proof[32]; int matched = -1;
    for (unsigned i = 0; i < 2 && matched < 0; i++) {
        owner_proof_raw(x->old->serial, starts[i], directory, before.first, before.parent, before.index, proof);
        if (!memcmp(proof, record + 112, 32)) matched = (int)i;
    }
    if (matched < 0) { x->kept++; return 0; } /* already stale before the resize: never laundered */
    e = fatview_lookup(x->new, path, &after);
    if (e == -FS_ENOENT) { say(x->reason, x->reason_size, "an account folder is missing from the new layout"); return -FS_EIO; }
    if (e) return e;
    if (((after.attr & 0x10) != 0) != directory || (!directory && after.index != before.index)) {
        say(x->reason, x->reason_size, "an account folder changed identity in the new layout");
        return -FS_EIO;
    }
    owner_proof_raw(x->new->serial, matched ? x->view->new_start : 0, directory, after.first, after.parent, after.index,
                    record + 112);
    x->remapped++;
    return 0;
}
static int relocate_root(struct pass *x, const char *root)
{
    struct copy copies[2]; memset(copies, 0, sizeof(copies));
    int e = 0;
    for (unsigned slot = 0; !e && slot < 2; slot++) e = copy_load(x->old, root, slot, &copies[slot]);
    unsigned newest = copies[1].valid && (!copies[0].valid || copies[1].sequence > copies[0].sequence) ? 1 : 0;
    if (!e && copies[newest].valid && !copies[newest].settled) {
        say(x->reason, x->reason_size, "account changes are still being recorded: restart once, then resize");
        e = -FS_EBUSY;
    }
    for (unsigned slot = 0; !e && slot < 2; slot++) {
        struct copy *c = &copies[slot];
        if (!c->valid) continue;
        size_t first; unsigned count;
        if ((e = records_span(c, &first, &count))) break;
        for (unsigned i = 0; !e && i < count; i++) e = remap(x, c->patched + first + (size_t)i * OWNER_RECORD_BYTES);
        if (e || !memcmp(c->patched, c->store, c->bytes)) continue;
        memset(c->patched + 128, 0, 32); sha256(c->patched, c->bytes, c->patched + 128);
        uint8_t marker[48]; memcpy(marker, c->marker, 48); sha256(c->patched, c->bytes, marker + 16);
        char path[RELOCATE_PATH];
        e = path_join(path, root, slot ? "/Owner/store.1" : "/Owner/store.0");
        if (!e) e = fatview_patch_file(x->new, path, c->store, c->patched, c->bytes, x->view->write_new);
        if (!e) e = path_join(path, root, slot ? "/Owner/commit.1" : "/Owner/commit.0");
        if (!e) e = fatview_patch_file(x->new, path, c->marker, marker, sizeof(marker), x->view->write_new);
    }
    copy_free(&copies[0]); copy_free(&copies[1]);
    return e;
}
static int views_open(const struct fatresize_view *view, struct fatview **old, struct fatview **new)
{
    *old = ralloc(sizeof(**old)); *new = view->read_new ? ralloc(sizeof(**new)) : NULL;
    if (!*old || (view->read_new && !*new)) return -FS_ENOMEM;
    int e = fatview_open(*old, view->read_old, view->io);
    if (!e && *new) e = fatview_open(*new, view->read_new, view->io);
    if (!e && ((*old)->type != 32 || (*new && (*new)->type != 32))) e = -FS_EOPNOTSUPP;
    return e;
}
static void views_close(struct fatview *old, struct fatview *new)
{
    if (old) rfree(old, sizeof(*old));
    if (new) rfree(new, sizeof(*new));
}
/* Read-only: the newest copy of every store on the volume must be settled. */
int owner_resize_check(const struct fatresize_view *view, char *reason, size_t reason_size)
{
    struct fatview *old = NULL, *new = NULL;
    int e = views_open(view, &old, &new);
    for (unsigned r = 0; !e && r < 2; r++) {
        struct copy copies[2]; memset(copies, 0, sizeof(copies));
        for (unsigned slot = 0; !e && slot < 2; slot++) e = copy_load(old, security_roots[r], slot, &copies[slot]);
        unsigned newest = copies[1].valid && (!copies[0].valid || copies[1].sequence > copies[0].sequence) ? 1 : 0;
        if (!e && copies[newest].valid && !copies[newest].settled) {
            say(reason, reason_size, "account changes are still being recorded: restart once, then resize");
            e = -FS_EBUSY;
        }
        copy_free(&copies[0]); copy_free(&copies[1]);
    }
    views_close(old, new);
    return e == -FS_EOPNOTSUPP ? 0 : e; /* OWNER stores live on FAT32 only */
}
int owner_resize_relocate(const struct fatresize_view *view, char *reason, size_t reason_size,
                          unsigned *remapped, unsigned *kept)
{
    if (!view->read_new || !view->write_new) return -FS_EINVAL;
    struct pass x = { 0 };
    x.view = view; x.reason = reason; x.reason_size = reason_size;
    int e = views_open(view, &x.old, &x.new);
    for (unsigned r = 0; !e && r < 2; r++) e = relocate_root(&x, security_roots[r]);
    views_close(x.old, x.new);
    if (remapped) *remapped = x.remapped;
    if (kept) *kept = x.kept;
    return e == -FS_EOPNOTSUPP ? 0 : e;
}
