/* sec-sysvc: the SYSTEM driver-pack store service (sysvc.h). The sealed
 * store C:\SYSTEM\DRIVERS (K-Q4: kernel/boot inputs are SYSTEM maintenance
 * only) changes only here, after an administrator check on the caller's
 * retained subject. The on-disk format is the importer's and the NDIS gate's
 * (apps/control/driver_pack_io.c, ndis/package_kernel.c):
 * <store>/<package>/{manifest.ndp, registry.ndp, the manifest's files}.
 * Install stages <package>.stage with transaction.ndp, copies every file from
 * the caller's package folder (read as the caller, never as SYSTEM, so the
 * service cannot carry a file the administrator could not read), verifies the
 * bytes it wrote against the sealed manifest. An immutable BEGIN/COMMIT
 * journal then makes publication, replacement and removal recoverable; the
 * previous package survives until COMMIT is durable. The store's share handle
 * serializes writers and excludes admission readers. Legacy remove.ndp
 * inventories remain readable for completing older interrupted removals.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h> /* before the C library headers (FS_HOST): its macros win */
#include "sysvc.h"
#include <ciuki/folder_path.h>
#include "vfs.h"
#include "fat.h"
#include "../ndis/package.h"
#include "../ndis/config_store.h"
#include "../ndis/reg_effects.h"
#include "../ndis/setup_files.h"
#include "../../../sdk/private/ndis_store.h"
#include "../../../sdk/private/pack_stream.h"
#include "../../../sdk/private/system_ansi.h"
#include <ciuki/elf.h>
#include <ciuki/security.h>
#include <ciuki/sha256.h>
#ifdef FS_HOST
#include <stdio.h>
#define pack_log(...) do { printf(__VA_ARGS__); putchar('\n'); } while (0)
#else
#include <ciuki/kernel.h>
#define pack_log(...) klog(__VA_ARGS__)
#endif
_Static_assert(NDP_MANIFEST_MAX == CIUKI_DRIVER_PACK_MANIFEST_BYTES, "driver pack manifest ABI");
_Static_assert(NDP_FILES == CIUKI_DRIVER_PACK_FILES, "driver pack file bound");
_Static_assert(NDP_FILE_LIMIT == CIUKI_PACK_INF_LIMIT && NDP_INF_LIMIT == CIUKI_PACK_INF_LIMIT, "package file size bounds");
/* fx-ndis round 33 (agent D): NDJ2 adds the companion's two manifests and plan. */
_Static_assert(NDS_CHECKPOINT_MAX==3u*(4u*1024u*1024u+40u)+4u*NDP_MANIFEST_MAX+2u*NDP_REG_RECORD_MAX+1024u,
               "private checkpoint extent bound");
#define COPY_BYTES 4096u
#define PACK_JOURNAL "_ndp.transaction"
#define PACK_PENDING "_ndp.pending" /* fx-ndis round 11: committed restart operations */
#define PACK_LOCK "_ndp.lock"
/* The begin record is immutable. A separately committed copy of its digest
 * selects roll-forward; until then recovery restores the previous namespace.
 * Neither file is a progress counter that a torn rewrite can move backwards. */
struct pack_begin {
    uint32_t version, size, removing;
    char next[64], previous[64];
    uint8_t next_seal[32], previous_seal[32], seal[32];
    uint32_t checkpoint_bytes;
    uint8_t checkpoint_hash[32];
};
#define PACK_BEGIN_V1 236u
_Static_assert(offsetof(struct pack_begin,checkpoint_bytes) == PACK_BEGIN_V1, "v1 journal prefix");
_Static_assert(sizeof(struct pack_begin) == 272, "driver pack begin record");

/* fx-ndis round 14 (NDP v8): a manifest record in a buffer of at least its
 * own length (and at least a v7 struct, so header fields are always there). */
struct pack_record { struct ndp_manifest *m; size_t cap; };
static int record_reserve(struct pack_record *r, size_t bytes)
{
    if (bytes < sizeof(struct ndp_manifest)) bytes = sizeof(struct ndp_manifest);
    if (bytes > NDP_MANIFEST_MAX) return -E2BIG;
    if (r->m && r->cap >= bytes) return 0;
    struct ndp_manifest *m = fs_contig_alloc(bytes);
    if (!m) return -ENOMEM;
    if (r->m) fs_contig_free(r->m, r->cap);
    r->m = m; r->cap = bytes; return 0;
}
static void record_release(struct pack_record *r)
{ if (r->m) fs_contig_free(r->m, r->cap); r->m = 0; r->cap = 0; }
/* A copy of a valid record (any version). */
static int record_set(struct pack_record *r, const struct ndp_manifest *src)
{
    size_t bytes = ndp_manifest_bytes(src->version, src->size);
    if (!bytes) return -EINVAL;
    if (r->m == src) return 0;
    int e = record_reserve(r, bytes);
    if (e) return e;
    memset(r->m, 0, sizeof(*r->m)); memcpy(r->m, src, bytes); return 0;
}
/* One heap area per request (a vfs_table alone is about 20 KiB). path is the
 * helpers' scratch; callers keep their own paths in stage/final/pattern. */
struct store {
    struct vfs_table t;
    unsigned drive;
    uint32_t drives; /* round 19: other volumes holding targets, flushed at every barrier */
    bool table;
    int lock;
    char root[FS_PATH_BYTES], path[FS_PATH_BYTES], pattern[FS_PATH_BYTES];
    char stage_path[FS_PATH_BYTES], final_path[FS_PATH_BYTES];
    char stage[80], found[64], removing[64];
    struct vfs_find find;
    struct fat_entry entry;
    struct pack_record scratch, previous, observed;
    uint8_t buffer[COPY_BYTES];
    struct pack_begin begin;
    /* fx-ndis round 11: the initiating administrator; destination files are
     * written on a table bound to it (pack_files_*). */
    struct security_subject *subject;
    bool begin_prepared;
    bool registry_ready;
    bool registry_forward;
    bool registry_pending;
    /* fx-ndis round 12 (lead decision 1): the adapters whose service the
     * prepared plan deletes with SPSVCINST_STOPSERVICE; stopped after COMMIT. */
    unsigned stops;
    struct { char package[64], service[64]; struct ndp_device device; } stop[NDP_SERVICE_DELETES];
    /* fx-ndis round 33 (agent D, lead decision 5): the companion package of
     * a two-package transaction, read from the NDJ2 checkpoint by recovery. */
    struct pack_record companion_next, companion_old;
    bool companion, companion_has_old;
};
static void sysvc_pack_snapshot_reap(void);
struct store;
static int pack_files_recover(struct store *, bool commit, const struct ndp_manifest *next, const struct ndp_manifest *previous);
static int pack_files_pending(struct store *);
static int pack_files_cleanup(struct store *, const char *directory, const char *record, char kind);
static bool pending_consumed;
static void reason_set(char reason[SYSVC_REASON], const char *text)
{
    size_t n = strlen(text);
    if (n >= SYSVC_REASON) n = SYSVC_REASON - 1;
    memcpy(reason, text, n); reason[n] = 0;
}
static int store_open(struct store **out)
{
    struct store *st = fs_contig_alloc(sizeof(*st));
    *out = st;
    if (!st) return -ENOMEM;
    memset(st, 0, sizeof(*st)); st->lock = -1;
    int e = record_reserve(&st->scratch, 0);
    if (!e) e = record_reserve(&st->previous, 0);
    if (!e) e = record_reserve(&st->observed, 0);
    if (e) return e;
    e = sysvc_table(&st->t, 0, &st->drive);
    if (!e) { st->table = true; e = sysvc_folder_path(st->root, st->drive, FOLDER_ID_DRIVERS, 0, 0); }
    return e;
}
static void store_close(struct store *st)
{
    if (!st) return;
    if (st->table) {
        (void)vfs_flush_drive(&st->t, st->drive);
        if (st->lock >= 0) (void)vfs_close(&st->t, st->lock);
        vfs_table_destroy(&st->t);
    }
    record_release(&st->scratch); record_release(&st->previous); record_release(&st->observed);
    record_release(&st->companion_next); record_release(&st->companion_old);
    fs_contig_free(st, sizeof(*st));
}
static int entry_path(const struct store *st, const char *directory, const char *name, char out[FS_PATH_BYTES])
{
    size_t a = strlen(st->root), b = directory ? strlen(directory) : 0, c = name ? strlen(name) : 0;
    if (a + b + c + 3 > FS_PATH_BYTES) return -ENAMETOOLONG;
    memcpy(out, st->root, a);
    if (directory) { out[a++] = '/'; memcpy(out + a, directory, b); a += b; }
    if (name) { out[a++] = '/'; memcpy(out + a, name, c); a += c; }
    out[a] = 0;
    return 0;
}
static bool suffix(const char *name, const char *end)
{
    size_t n = strlen(name), m = strlen(end);
    return n > m && !memcmp(name + n - m, end, m);
}
static bool equal(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned x=(unsigned char)*a,y=(unsigned char)*b;
        if(x>='A' && x<='Z') x+=32;
        if(y>='A' && y<='Z') y+=32;
        if(x!=y) return false;
        a++;b++;
    }
    return !*a && !*b;
}
static bool terminated_name(const char name[64])
{
    for (unsigned i = 0; i < 64; i++) if (!name[i]) return true;
    return false;
}
static int read_blob(struct store *st, const char *directory, const char *name, void *out, size_t bytes)
{
    int e = entry_path(st, directory, name, st->path);
    int fd = e ? e : vfs_open(&st->t, st->path, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return fd == -FS_ENOTDIR ? -ENOENT : sysvc_error(fd);
    struct fat_entry entry; uint64_t position; size_t done = 0, got = 0;
    e = sysvc_error(vfs_handle_stat(&st->t, fd, &entry, &position));
    if (!e && entry.size != bytes) e = -EINVAL;
    while (!e && done < bytes) {
        e = sysvc_error(vfs_read(&st->t, fd, (uint8_t *)out + done, bytes - done, &got));
        if (!e && !got) e = -EIO;
        done += got;
    }
    int closed = sysvc_error(vfs_close(&st->t, fd));
    if (!e) e = closed;
    return e;
}
static void begin_hash(const struct pack_begin *b,uint8_t digest[32])
{
    struct sha256_ctx hash;sha256_init(&hash);
    sha256_update(&hash,b,offsetof(struct pack_begin,seal));
    if(b->version>=2) sha256_update(&hash,&b->checkpoint_bytes,sizeof(*b)-PACK_BEGIN_V1);
    sha256_final(&hash,digest);
}
static int read_begin(struct store *st)
{
    memset(&st->begin,0,sizeof(st->begin));
    int e=read_blob(st,PACK_JOURNAL,"begin.ndp",&st->begin,PACK_BEGIN_V1);
    if(e==-EINVAL) {
        e=read_blob(st,PACK_JOURNAL,"begin.ndp",&st->begin,sizeof(st->begin));
        if(!e && st->begin.version!=2 && st->begin.version!=3) e=-EILSEQ;
    } else if(!e && st->begin.version!=1) e=-EILSEQ;
    return e;
}
/* Stream the immutable payload; no full-hive allocation in the kernel. */
static int checkpoint_hash(struct store *st,uint32_t bytes,uint8_t digest[32])
{
    if(!bytes || bytes>NDS_CHECKPOINT_MAX) return -EILSEQ;
    int e=entry_path(st,PACK_JOURNAL,"checkpoint.ndp",st->path);
    int fd=e?e:vfs_open(&st->t,st->path,VFS_READ,VFS_DENY_WRITE,0);
    if(fd<0) return sysvc_error(fd);
    struct fat_entry entry;uint64_t position;
    e=sysvc_error(vfs_handle_stat(&st->t,fd,&entry,&position));
    if(!e && entry.size!=bytes) e=-EILSEQ;
    struct sha256_ctx hash;sha256_init(&hash);
    uint32_t at=0;
    while(!e && at<bytes) {
        size_t got=0,want=bytes-at;if(want>sizeof(st->buffer)) want=sizeof(st->buffer);
        e=sysvc_error(vfs_read(&st->t,fd,st->buffer,want,&got));
        if(!e && got!=want) e=-EIO;
        if(!e) { sha256_update(&hash,st->buffer,got);at+=(uint32_t)got; }
    }
    int closed=sysvc_error(vfs_close(&st->t,fd));if(!e) e=closed;
    if(!e) sha256_final(&hash,digest);return e;
}
/* One whole record: a valid manifest image (manifest, remove, transaction).
 * fx-ndis round 15: a v1-v8 file is converted to its v9 record
 * (ndp_upgrade) through a scratch copy of the file. */
static int read_record(struct store *st, const char *directory, const char *name, struct pack_record *r)
{
    int e = entry_path(st, directory, name, st->path);
    int fd = e ? e : vfs_open(&st->t, st->path, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return fd == -FS_ENOTDIR ? -ENOENT : sysvc_error(fd);
    struct fat_entry entry; uint64_t position; size_t at = 0;
    uint32_t head[2] = { 0, 0 };
    e = sysvc_error(vfs_handle_stat(&st->t, fd, &entry, &position));
    if (!e && (entry.size < sizeof(head) || entry.size > NDP_MANIFEST_MAX)) e = -EINVAL;
    while (!e && at < sizeof(head)) {
        size_t got = 0;
        e = sysvc_error(vfs_read(&st->t, fd, (uint8_t *)head + at, sizeof(head) - at, &got));
        if (!e && !got) e = -EIO;
        at += got;
    }
    if (!e && ndp_file_bytes(head[0], head[1]) != entry.size) e = -EINVAL;
    bool legacy = head[0] != NDP_VERSION;
    size_t cap = !legacy || entry.size >= NDP_V7_BYTES ? entry.size : NDP_V7_BYTES;
    uint8_t *raw = 0;
    if (!e && legacy) { raw = fs_contig_alloc(cap); if (!raw) e = -ENOMEM; }
    if (!e && !legacy) e = record_reserve(r, entry.size);
    if (!e) {
        if (!legacy) raw = (uint8_t *)r->m;
        memset(raw, 0, cap); memcpy(raw, head, sizeof(head));
    }
    while (!e && at < entry.size) {
        size_t got = 0;
        e = sysvc_error(vfs_read(&st->t, fd, raw + at, entry.size - at, &got));
        if (!e && !got) e = -EIO;
        at += got;
    }
    int closed = sysvc_error(vfs_close(&st->t, fd));
    if (!e) e = closed;
    if (!e && !legacy) {
        /* A package's own file is the record (zero origin); the journal's
         * old.ndp is the previous package's in-memory record, which is a
         * converted one when that package was installed by an older
         * version. */
        struct ndp_manifest *m = r->m;
        static const uint8_t none[sizeof(m->origin)];
        bool converted_allowed = directory && equal(directory, PACK_JOURNAL) && equal(name, "old.ndp");
        return entry.size == m->size && (converted_allowed || !memcmp(&m->origin, none, sizeof(none))) &&
               ndp_manifest_valid(m) ? 0 : -EINVAL;
    }
    size_t total = e ? 0 : ndp_upgrade_bytes(raw, entry.size, cap);
    if (!e && !total) e = -EINVAL;
    if (!e) e = record_reserve(r, total);
    if (!e && !ndp_upgrade(raw, entry.size, cap, r->m, r->cap)) e = -EINVAL;
    if (raw) fs_contig_free(raw, cap);
    return e;
}
static int write_new_pair(struct store *st, const char *directory, const char *name, const void *data, size_t bytes,
                          const void *tail,size_t extra)
{
    int e = entry_path(st, directory, name, st->path);
    int fd = e ? e : vfs_open(&st->t, st->path, VFS_WRITE | VFS_CREATE | VFS_EXCLUSIVE, VFS_DENY_ALL, 0);
    if (fd < 0) return sysvc_error(fd);
    size_t done = 0;
    e = bytes ? sysvc_error(vfs_write(&st->t, fd, data, bytes, &done)) : 0;
    if (!e && done != bytes) e = -EIO;
    if(!e && extra) {
        done=0;e=sysvc_error(vfs_write(&st->t,fd,tail,extra,&done));
        if(!e && done!=extra) e=-EIO;
    }
    if (!e) e = sysvc_error(vfs_commit(&st->t, fd));
    int closed = sysvc_error(vfs_close(&st->t, fd));
    return e ? e : closed;
}
static int write_new(struct store *st,const char *directory,const char *name,const void *data,size_t bytes)
{ return write_new_pair(st,directory,name,data,bytes,NULL,0); }
static int remove_entry(struct store *st, const char *directory, const char *name)
{
    int e = entry_path(st, directory, name, st->path);
    if (!e) e = vfs_delete(&st->t, st->path);
    return e == -FS_ENOENT || e == -FS_ENOTDIR ? 0 : sysvc_error(e);
}
/* The real volume durability boundary, with a host-only power-cut observer.
 * An error preserves the journal and is never counted as a successful commit. */
static int pack_barrier(struct store *st, const char *step)
{
    int e = sysvc_error(vfs_flush_drive(&st->t, st->drive));
    for (unsigned d = 0; !e && d < 26; d++) if ((st->drives >> d) & 1) e = sysvc_error(vfs_flush_drive(&st->t, d));
#ifdef FS_HOST
    extern int sysvc_pack_test_barrier(const char *) __attribute__((weak));
    if (!e && sysvc_pack_test_barrier) e = sysvc_pack_test_barrier(step);
#else
    (void)step;
#endif
    return e;
}
static int store_lock(struct store *st)
{
    sysvc_pack_snapshot_reap();
    int e = entry_path(st, 0, PACK_LOCK, st->path);
    if (e) return e;
    st->lock = vfs_open(&st->t, st->path, VFS_READ | VFS_WRITE | VFS_CREATE, VFS_DENY_ALL, 0);
    return st->lock < 0 ? sysvc_error(st->lock) : 0;
}
/* Every file the manifest names, then the folder: rmdir never removes an
 * unexpected file. manifest.ndp goes first so the gate never loads a
 * partly removed package; the marker (remove.ndp or transaction.ndp) last. */
static int cleanup(struct store *st, const char *directory, const struct ndp_manifest *m)
{
    int r = remove_entry(st, directory, "manifest.ndp");
    for (unsigned i = 0; i < m->file_count; i++) { int e = remove_entry(st, directory, m->files[i].name); if (!r) r = e; }
    int e = remove_entry(st, directory, "registry.ndp");
    if (!r) r = e;
    /* fx-ndis round 21: the driver's NdisWriteConfiguration record goes
     * with its package, as the adapter's key does on Windows. */
    e = remove_entry(st, directory, "config.ndp");
    if (!r) r = e;
    e = remove_entry(st, directory, "config.tmp");
    if (!r) r = e;
    uint8_t zero[32]={0};
    if (!r && memcmp(m->ownership_hash,zero,32)) r=remove_entry(st,directory,"ownership.ndp");
    /* fx-ndis round 11: the originals its owned record lists, then the
     * record; a DelService marker another package left. */
    if (!r) r = pack_files_cleanup(st, directory, "files.ndp", 'o');
    if (!r) r = remove_entry(st, directory, "deleted.ndp");
    if (r) return r;
    if ((r = remove_entry(st, directory, "transaction.ndp")) || (r = remove_entry(st, directory, "remove.ndp"))) return r;
    r = entry_path(st, directory, 0, st->path);
    return r ? r : sysvc_error(vfs_rmdir(&st->t, st->path));
}

static int directory_present(struct store *st, const char *directory)
{
    struct fat_entry entry;
    int e = entry_path(st, directory, 0, st->path);
    if (!e) e = vfs_stat(&st->t, st->path, &entry);
    if (e == -FS_ENOENT || e == -FS_ENOTDIR) return 0;
    return e ? sysvc_error(e) : (entry.attr & FAT_ATTR_DIR) ? 1 : -EEXIST;
}
static int rename_directory(struct store *st, const char *from, const char *to)
{
    char a[FS_PATH_BYTES], b[FS_PATH_BYTES];
    int e = directory_present(st, to);
    if (e) return e < 0 ? e : -EEXIST;
    e = entry_path(st, from, 0, a);
    if (!e) e = entry_path(st, to, 0, b);
    /* The absent-target variant reserves LFN slots. A longer .remove name
     * must not depend on deleted slots immediately before the old short entry. */
    return e ? e : sysvc_error(vfs_rename_relocate(&st->t, a, b));
}
static int record_matches(struct store *st, const char *directory, const uint8_t seal[32])
{
    int e = read_record(st, directory, "manifest.ndp", &st->observed);
    return e ? e : memcmp(st->observed.m->seal, seal, 32) ? -EILSEQ : 0;
}
static int cleanup_owned(struct store *st, const char *directory, const struct ndp_manifest *m)
{
    int e = directory_present(st, directory);
    if (e <= 0) return e;
    /* A missing manifest is allowed only for replaying our partial cleanup.
     * A different or corrupt manifest is never an inventory to delete. */
    e = record_matches(st, directory, m->seal);
    if (e && e != -ENOENT) return e;
    return cleanup(st, directory, m);
}
static int journal_clear(struct store *st)
{
    /* Drop BEGIN durably first. Dropping COMMIT first could turn a committed
     * cleanup into a rollback after its old package had already been deleted. */
    int e = remove_entry(st, PACK_JOURNAL, "begin.ndp");
    if (!e) e = pack_barrier(st, "journal-retired");
    const char *files[] = { "begin.tmp", "commit.tmp", "commit.ndp", "new.ndp", "old.ndp", "checkpoint.tmp", "checkpoint.ndp", "bound.ndp",
                            "new2.ndp", "old2.ndp", "bound2.ndp" };   /* round 33: the companion's */
    for (unsigned i = 0; !e && i < sizeof(files)/sizeof(files[0]); i++) e = remove_entry(st, PACK_JOURNAL, files[i]);
    /* fx-ndis round 11: the before-images the plan lists, then the plan. */
    if (!e) e = pack_files_cleanup(st, PACK_JOURNAL, "files.ndp", 'b');
    if (!e) {
        e = entry_path(st, PACK_JOURNAL, 0, st->path);
        if (!e) e = vfs_rmdir(&st->t, st->path);
        if (e == -FS_ENOENT || e == -FS_ENOTDIR) e = 0;
        else e = sysvc_error(e);
    }
    return e ? e : pack_barrier(st, "journal-cleared");
}
static int verify_directory(struct store *, const char *, const struct ndp_manifest *);
static int checkpoint_read(struct store *,const char *,uint32_t,void *,size_t);
static uint32_t checkpoint_u32(const uint8_t *);
/* Derive, never upload, the final inventory. BEGIN binds the exact checkpoint
 * and original selection. Only the trusted REGISTRY writer can create v3. */
/* fx-ndis round 15 (lead decision 4): the plan is a v3 record of its own
 * size (checkpoint word 32) and its ledger is the v3 record at the plan's
 * ledger offset, of its own size; released with ledger_release. */
static void ledger_release(struct ndp_reg_ledger *l) { if (l) fs_contig_free(l, l->size); }
/* fx-ndis round 33 (agent D): the companion package (defined below). */
static int companion_load(struct store *);
static int companion_recover(struct store *, bool commit);
static void companion_stage_name(const struct ndp_manifest *, char out[80]);
static int journal_bound(struct store *st,struct ndp_manifest *m,struct ndp_reg_ledger **out)
{
    *out=0;
    if(ndp_rules(m)==1) return m->effect_count?-EILSEQ:0;
    uint8_t h[64]={0},uid[4]={0};
    int e=checkpoint_read(st,"checkpoint.ndp",0,h,sizeof(h));
    if(!e) e=checkpoint_read(st,"checkpoint.ndp",64,uid,sizeof(uid));
    uint32_t next=checkpoint_u32(h+24),old=checkpoint_u32(h+28),plan_bytes=checkpoint_u32(h+32);
    uint64_t plan_at=424ull+next+old;
    /* Round 33: an NDJ2 checkpoint (with a companion) keeps this layout first. */
    const bool two=!memcmp(h,"NDJ2",4);
    if(!e && ((!two && memcmp(h,"NDJ1",4)) || checkpoint_u32(h+4)!=(two?2u:1u) || checkpoint_u32(h+8)!=64 || next!=m->size ||
       plan_bytes<sizeof(struct ndp_reg_plan)+NDP_REG_LEDGER_EMPTY+32u || plan_bytes>NDP_REG_RECORD_MAX ||
       plan_at+plan_bytes>st->begin.checkpoint_bytes)) e=-EILSEQ;
    struct ndp_reg_plan head;memset(&head,0,sizeof(head));
    if(!e) e=checkpoint_read(st,"checkpoint.ndp",(uint32_t)plan_at,&head,sizeof(head));
    if(!e && (head.size!=plan_bytes || head.ledger<sizeof(head) || head.ledger>plan_bytes-32u-NDP_REG_LEDGER_EMPTY)) e=-EILSEQ;
    uint8_t lh[8]={0};
    if(!e) e=checkpoint_read(st,"checkpoint.ndp",(uint32_t)(plan_at+head.ledger),lh,sizeof(lh));
    uint32_t bytes=checkpoint_u32(lh+4);
    if(!e && (bytes<NDP_REG_LEDGER_EMPTY || bytes>plan_bytes-32u-head.ledger)) e=-EILSEQ;
    struct ndp_reg_ledger *l=e?0:fs_contig_alloc(bytes);
    if(!e && !l) e=-ENOMEM;
    if(!e) e=checkpoint_read(st,"checkpoint.ndp",(uint32_t)(plan_at+head.ledger),l,bytes);
    if(!e && (l->size!=bytes || !ndp_reg_ledger_valid(l) || l->uid!=checkpoint_u32(uid))) e=-EILSEQ;
    if(!e) e=ndp_reg_bind(m,l);
    if(e) { if(l) fs_contig_free(l,bytes); } else *out=l;
    return e;
}
/* Rollback may encounter either side of the manifest switch. The checkpoint
 * derives both identities; no filename or missing manifest grants a new claim. */
static int cleanup_bound(struct store *st,const char *directory,const struct ndp_manifest *m)
{
    int e=directory_present(st,directory);if(e<=0) return e;
    e=record_matches(st,directory,m->seal);
    if(e==-EILSEQ && !memcmp(st->observed.m->seal,st->begin.next_seal,32)) e=0;
    if(e && e!=-ENOENT) return e;
    return cleanup(st,directory,m);
}
/* Idempotent rollback before COMMIT, cleanup after it. All inventory comes
 * from sealed, SYSTEM-only immutable records, never a directory scan. */
static int journal_recover(struct store *st)
{
    st->registry_pending=false;
    st->companion=st->companion_has_old=false;
    int present = directory_present(st, PACK_JOURNAL);
    if (present <= 0) return present;
    int e = pack_barrier(st, "recover-enter");
    if (e) return e;
    struct pack_begin *b = &st->begin;
    e = read_begin(st);
    if (e == -ENOENT) {
        /* BEGIN was never published: discard only a stage whose immutable
         * transaction inventory agrees with the fully written new plan. */
        if (!read_record(st, PACK_JOURNAL, "new.ndp", &st->scratch)) {
            char staged[80]; size_t n = strlen(st->scratch.m->package);
            memcpy(staged, st->scratch.m->package, n); memcpy(staged + n, ".stage", 7);
            int exists = directory_present(st, staged);
            if (exists < 0) return exists;
            if (exists) {
                e = read_record(st, staged, "transaction.ndp", &st->observed);
                if (e || memcmp(st->observed.m->seal, st->scratch.m->seal, 32)) return e ? e : -EILSEQ;
                if ((e = cleanup_owned(st, staged, st->scratch.m))) return e;
            }
        }
        /* Round 33: the companion's stage, by the same proof. */
        if (!read_record(st, PACK_JOURNAL, "new2.ndp", &st->scratch)) {
            char staged[80]; companion_stage_name(st->scratch.m, staged);
            int exists = directory_present(st, staged);
            if (exists < 0) return exists;
            if (exists) {
                e = read_record(st, staged, "transaction.ndp", &st->observed);
                if (e || memcmp(st->observed.m->seal, st->scratch.m->seal, 32)) return e ? e : -EILSEQ;
                if ((e = cleanup_owned(st, staged, st->scratch.m))) return e;
            }
        }
        return journal_clear(st);
    }
    if (e) return e;
    uint8_t digest[32], committed[32];
    begin_hash(b,digest);
    if ((b->version!=1 && b->version!=2 && b->version!=3) || b->size!=(b->version==1?PACK_BEGIN_V1:sizeof(*b)) || b->removing > 1 ||
        !terminated_name(b->next) || !terminated_name(b->previous) ||
        memcmp(digest, b->seal, 32) || (!b->removing && !ndp_component(b->next)) ||
        (b->previous[0] && !ndp_component(b->previous)) || (b->removing && (!b->previous[0] || b->next[0]))) return -EILSEQ;
    char stage[80], backup[80];
    size_t n = strlen(b->next), old = strlen(b->previous);
    memcpy(stage, b->next, n); memcpy(stage + n, ".stage", 7);
    memcpy(backup, b->previous, old); memcpy(backup + old, ".remove", 8);
    if (!b->removing) {
        e = read_record(st, PACK_JOURNAL, "new.ndp", &st->scratch);
        if (e || strncmp(st->scratch.m->package, b->next, sizeof(b->next)) || memcmp(st->scratch.m->seal, b->next_seal, 32)) return e ? e : -EILSEQ;
    }
    if (old) {
        e = read_record(st, PACK_JOURNAL, "old.ndp", &st->previous);
        if (e || strncmp(st->previous.m->package, b->previous, sizeof(b->previous)) || memcmp(st->previous.m->seal, b->previous_seal, 32)) return e ? e : -EILSEQ;
    }
    e = read_blob(st, PACK_JOURNAL, "commit.ndp", committed, sizeof(committed));
    if (e && e != -ENOENT) return e;
    if (!e && memcmp(committed, b->seal, 32)) return -EILSEQ;
    bool commit = !e;
    if(b->version>=2) {
        e=checkpoint_hash(st,b->checkpoint_bytes,digest);
        if(e || memcmp(digest,b->checkpoint_hash,32)) return e?e:-EILSEQ;
        st->registry_forward=commit;
        st->registry_pending=true;
        /* Namespace replay/retirement must follow durable registry replay.
         * COMMIT still selects the decision; the broker cannot supply it. */
        if(!st->registry_ready) return -EAGAIN;
    }
    if(b->version==3 && !b->removing) {
        struct ndp_reg_ledger *ledger=0;e=journal_bound(st,st->scratch.m,&ledger);
        ledger_release(ledger);if(e) return e;
    }
    /* Round 33: the companion package an NDJ2 checkpoint names. */
    if(b->version==3 && (e=companion_load(st))) return e;
    /* fx-ndis round 11: destination files first (their undo needs only the
     * journal's before-images), then the package namespace. */
    if ((e = pack_files_recover(st, commit, b->removing ? NULL : st->scratch.m, old ? st->previous.m : NULL))) return e;
    if (commit) {
        if (!b->removing && (e = record_matches(st, b->next, st->scratch.m->seal))) return e;
        if (!b->removing && (e = verify_directory(st, b->next, st->scratch.m))) return e;
        if (!b->removing && (e = remove_entry(st, b->next, "transaction.ndp"))) return e;
        if (old && (e = cleanup_owned(st, backup, st->previous.m))) return e;
    } else {
        int saved = old ? directory_present(st, backup) : 0;
        if (saved < 0) return saved;
        if (saved && (e = record_matches(st, backup, b->previous_seal))) return e;
        if (!b->removing && (!old || saved || !equal(b->next, b->previous))) {
            e = b->version==3?cleanup_bound(st,b->next,st->scratch.m):cleanup_owned(st, b->next, st->scratch.m);
            if (e) return e;
        }
        if (saved) {
            if ((e = rename_directory(st, backup, b->previous))) return e;
        } else if (old && (e = record_matches(st, b->previous, b->previous_seal))) return e;
        if (!b->removing && (e = b->version==3?cleanup_bound(st,stage,st->scratch.m):cleanup_owned(st, stage, st->scratch.m))) return e;
    }
    /* Round 33: the companion's namespace, decided by the same COMMIT. */
    if ((e = companion_recover(st, commit))) return e;
    e = pack_barrier(st, commit ? "recovered-commit" : "recovered-rollback");
    return e ? e : journal_clear(st);
}
static int journal_begin(struct store *st, const struct ndp_manifest *m, bool replacing, bool removing)
{
    struct pack_begin *b = &st->begin;
    memset(b, 0, sizeof(*b)); b->version = 1; b->size = PACK_BEGIN_V1; b->removing = removing;
    if (!removing) { memcpy(b->next, m->package, sizeof(b->next)); memcpy(b->next_seal, m->seal, 32); }
    if (replacing) { memcpy(b->previous, st->previous.m->package, sizeof(b->previous)); memcpy(b->previous_seal, st->previous.m->seal, 32); }
    sha256(b, offsetof(struct pack_begin, seal), b->seal);
    int e = entry_path(st, PACK_JOURNAL, 0, st->path);
    if (!e) e = sysvc_error(vfs_mkdir(&st->t, st->path, 0));
    if (e == -EEXIST && st->begin_prepared) e = 0; /* the destination-file plan created it (pack_files_prepare) */
    if (!e && !removing) e = write_new(st, PACK_JOURNAL, "new.ndp", m, m->size);
    if (!e && replacing) e = write_new(st, PACK_JOURNAL, "old.ndp", st->previous.m, st->previous.m->size);
    if (!e) e = write_new(st, PACK_JOURNAL, "begin.tmp", b, b->size);
    if (!e) e = pack_barrier(st, "begin-prepared");
    char a[FS_PATH_BYTES], c[FS_PATH_BYTES];
    if (!e) e = entry_path(st, PACK_JOURNAL, "begin.tmp", a);
    if (!e) e = entry_path(st, PACK_JOURNAL, "begin.ndp", c);
    if (!e) e = sysvc_error(vfs_rename(&st->t, a, c));
    return e ? e : pack_barrier(st, "begin-durable");
}
static int journal_commit(struct store *st)
{
    char a[FS_PATH_BYTES], b[FS_PATH_BYTES];
    int e = pack_barrier(st, "apply-durable");
    if (!e) e = write_new(st, PACK_JOURNAL, "commit.tmp", st->begin.seal, 32);
    if (!e) e = entry_path(st, PACK_JOURNAL, "commit.tmp", a);
    if (!e) e = entry_path(st, PACK_JOURNAL, "commit.ndp", b);
    if (!e) e = sysvc_error(vfs_rename(&st->t, a, b));
    return e ? e : pack_barrier(st, "commit-durable");
}
int sysvc_pack_recover(char reason[SYSVC_REASON])
{
    /* A verification snapshot has no BEGIN yet. Retire its dead endpoint even
     * on the clean-store fast path, before an admission reader takes the lock. */
    sysvc_pack_snapshot_reap();
    struct store *st;
    int e = store_open(&st);
    if (!e) {
        int pending = directory_present(st, PACK_JOURNAL);
        e = pending < 0 ? pending : 0;
        /* A clean/legacy store needs no write just to boot (including a
         * read-only volume). Admission itself holds/checks the read guard,
         * so a writer that starts after this observation still excludes it. */
        if (pending > 0 && !(e = store_lock(st))) e = journal_recover(st);
        /* fx-ndis round 11: restart replacements/deletions, once per boot.
         * They never gate miniport admission (packages load from the store);
         * a failure is logged and retried by the next recovery call. */
        if (!e && !pending_consumed) {
            int queued = directory_present(st, PACK_PENDING);
            int q = queued < 0 ? queued : queued && st->lock < 0 ? store_lock(st) : 0;
            if (!q && queued > 0) q = pack_files_pending(st);
            else if (!q) pending_consumed = true;
            if (q) pack_log("[sysvc] driver pack restart operations deferred result=%d", q);
        }
    }
    reason_set(reason, e ? "Driver package recovery must finish before loading adapters." : "");
    store_close(st);
    return e;
}

/* ---- fx-ndis round 21 (lead decision 1): NdisWriteConfiguration values ----
 * The values a miniport writes persist across reboots in its package's
 * directory, as Windows keeps them under the adapter's registry key: one
 * sealed record (ndis/config_store.h) bound to the package's manifest seal.
 * Written by the NDIS worker at PASSIVE level through the store lock, never
 * during an install/removal transaction (its BEGIN present: -EBUSY, the
 * worker retries), and only into the installed package the seal names
 * (another or a replaced package: -ESTALE). Two files make the replacement
 * atomic: the new record goes to config.tmp and is made durable, then it
 * replaces config.ndp. Load takes the valid record with the higher sequence:
 * a cut before the replacement keeps the last durable state, a cut inside
 * it leaves config.tmp valid. Removal deletes both (cleanup above). */
static int file_replace(struct vfs_table *, const char *, const char *);
#define PACK_CONFIG "config.ndp"
#define PACK_CONFIG_NEXT "config.tmp"
static int config_read(struct store *st, const char *package, const char *name, void *out, size_t cap, size_t *bytes)
{
    int e = entry_path(st, package, name, st->path);
    int fd = e ? e : vfs_open(&st->t, st->path, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return fd == -FS_ENOENT || fd == -FS_ENOTDIR ? -ENOENT : sysvc_error(fd);
    struct fat_entry entry; uint64_t position; size_t done = 0, got = 0;
    e = sysvc_error(vfs_handle_stat(&st->t, fd, &entry, &position));
    if (!e && entry.size > cap) e = -EFBIG;
    while (!e && done < entry.size) {
        e = sysvc_error(vfs_read(&st->t, fd, (uint8_t *)out + done, entry.size - done, &got));
        if (!e && !got) e = -EIO;
        done += got;
    }
    int closed = sysvc_error(vfs_close(&st->t, fd));
    if (!e) e = closed;
    if (!e) *bytes = done;
    return e;
}
static int config_open(const char *package, struct store **out)
{
    *out = 0;
    if (!package || strlen(package) >= 64 || !ndp_component(package)) return -EINVAL;
    int e = store_open(out);
    if (!e) e = store_lock(*out);
    if (!e) { int pending = directory_present(*out, PACK_JOURNAL); e = pending < 0 ? pending : pending ? -EBUSY : 0; }
    return e;
}
int sysvc_pack_config_store(const char *package, const uint8_t seal[32], const void *record, size_t bytes)
{
    if (!seal || !record || !ndis_config_decode(record, bytes, seal, 0, 0, 0)) return -EINVAL;
    struct store *st;
    int e = config_open(package, &st);
    if (!e) e = record_matches(st, package, seal);
    if (e == -ENOENT || e == -EILSEQ) e = -ESTALE;
    if (!e) e = remove_entry(st, package, PACK_CONFIG_NEXT);
    if (!e) e = write_new(st, package, PACK_CONFIG_NEXT, record, bytes);
    if (!e) e = pack_barrier(st, "config-written");
    if (!e) {
        char target[FS_PATH_BYTES];
        e = entry_path(st, package, PACK_CONFIG, target);
        if (!e) e = entry_path(st, package, PACK_CONFIG_NEXT, st->path);
        if (!e) e = file_replace(&st->t, st->path, target);
    }
    if (!e) e = pack_barrier(st, "config-replaced");
    store_close(st);
    return e;
}
/* The valid record with the higher sequence of a package's two files, into
 * out[cap] (store lock held); -ENOENT when neither is a valid record under
 * seal. A file larger than cap cannot be a record of this cap. */
static int config_select(struct store *st, const char *package, const uint8_t seal[32], void *out, size_t cap, size_t *bytes)
{
    size_t a = 0, b = 0; uint32_t sa = 0, sb = 0; int va = 0, vb = 0;
    int e = config_read(st, package, PACK_CONFIG, out, cap, &a);
    if (!e) va = ndis_config_decode(out, a, seal, &sa, 0, 0);
    if (e == -ENOENT || e == -EFBIG) e = 0;
    if (!e) {
        e = config_read(st, package, PACK_CONFIG_NEXT, out, cap, &b);
        if (!e) vb = ndis_config_decode(out, b, seal, &sb, 0, 0);
        if (e == -ENOENT || e == -EFBIG) e = 0;
    }
    if (!e) {
        if (vb && (!va || sb > sa)) *bytes = b;
        else if (va && !(e = config_read(st, package, PACK_CONFIG, out, cap, &a)) &&
                 ndis_config_decode(out, a, seal, 0, 0, 0)) *bytes = a;
        else if (!e) e = -ENOENT;
    }
    return e;
}
int sysvc_pack_config_load(const char *package, const uint8_t seal[32], void *out, size_t cap, size_t *bytes)
{
    if (!seal || !out || !bytes) return -EINVAL;
    *bytes = 0;
    struct store *st;
    int e = config_open(package, &st);
    if (!e) e = record_matches(st, package, seal);
    if (!e) e = config_select(st, package, seal, out, cap, bytes);
    store_close(st);
    return e;
}
/* fx-ndis round 22 (lead decision 4): an update keeps the values the driver
 * wrote, as Windows keeps the adapter's instance key (and the values
 * NdisWriteConfiguration put there) when a driver is updated. The previous
 * package's newest valid record is bound to the new package's seal and
 * staged as its config.ndp, so it is published, rolled back and recovered
 * with the rest of the staged package (cleanup removes it with the stage; the
 * previous package's own record stays until the update commits). The update
 * needs the adapter disabled (no host writes during it). No valid record:
 * nothing to carry; an unreadable store fails the update, so values that
 * could not be read are never silently dropped. The buffer is the size of
 * the larger file, at most NDIS_CONFIG_RECORD_MAX. */
static int config_carry(struct store *st, const char *previous, const struct ndp_manifest *old, const struct ndp_manifest *m)
{
    if (!previous || !old) return 0;
    size_t cap = 0;
    static const char *const names[2] = { PACK_CONFIG, PACK_CONFIG_NEXT };
    for (unsigned i = 0; i < 2; i++) {
        struct fat_entry entry;
        int e = entry_path(st, previous, names[i], st->path);
        if (!e) e = sysvc_error(vfs_stat(&st->t, st->path, &entry));
        if (e == -FS_ENOENT || e == -FS_ENOTDIR || e == -ENOENT || e == -ENOTDIR) continue;
        if (e) return e;
        if (entry.size > cap) cap = entry.size;
    }
    if (cap > NDIS_CONFIG_RECORD_MAX) cap = NDIS_CONFIG_RECORD_MAX;
    if (cap < NDIS_CONFIG_HEADER + 32) return 0;
    uint8_t *record = fs_contig_alloc(cap);
    if (!record) return -ENOMEM;
    size_t bytes = 0;
    int e = config_select(st, previous, old->seal, record, cap, &bytes);
    if (e == -ENOENT) e = 0;
    else if (!e) e = ndis_config_reseal(record, bytes, old->seal, m->seal) ? write_new(st, st->stage, PACK_CONFIG, record, bytes) : -EILSEQ;
    fs_contig_free(record, cap);
    if (!e && bytes) pack_log("[sysvc] driver pack update package=%s: written configuration kept (%u bytes)", m->package, (unsigned)bytes);
    return e;
}

enum found { FOUND_NONE, FOUND_INSTALLED, FOUND_REMOVING };
/* The device's package folder (st->found): installed (manifest.ndp), or an
 * interrupted removal (remove.ndp, or the importer's older <package>.remove
 * folder). An installed package wins over a removal of the same device; two
 * installed packages for one device are contradictory (EEXIST). The found
 * record is left in st->scratch. */
/* fx-ndis round 27: per devnode. A child package (NDP_KIND_CHILD) belongs to
 * the child device a bus driver enumerated on the function, not to the
 * function itself: child selects the child's slot (one package) or the
 * function's (a miniport or bus package), as Windows keeps one driver per
 * devnode. */
/* fx-ndis round 30 (Intel ANS stage (b)): the devnode group of a package
 * kind: a PCI function's own package (miniport or bus), a bus child's, or
 * a component installed without a device (protocol, virtual miniport),
 * each component kind its own group. */
/* fx-ndis round 32: group 4, a bus package installed on a devnode below
 * the function (package.h ndp_child_bus), one per devnode ID: it is not
 * the function's own package, and two devnodes' bus packages coexist. */
#define GROUP_CHILD_BUS 4u
static unsigned package_group(uint32_t kind, const char *hardware_id)
{
    return kind == NDP_KIND_CHILD ? 1u : kind == NDP_KIND_PROTOCOL ? 2u : kind == NDP_KIND_VIRTUAL ? 3u :
           hardware_id && ndp_child_bus(kind, hardware_id) ? GROUP_CHILD_BUS : 0u;
}
/* The groups keyed by an ID (a component's ComponentId, a devnode's ID). */
static bool group_keyed(unsigned group) { return group >= 2u; }
/* Device IDs compare case-insensitively (Windows' PnP manager); component
 * IDs keep round 30's exact comparison. */
static bool group_id_equal(unsigned group, const char *a, const char *b, size_t cap)
{
    if (group != GROUP_CHILD_BUS) return !strncmp(a, b, cap);
    for (size_t i = 0; i < cap; i++) {
        char x = a[i], y = b[i];
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (y >= 'a' && y <= 'z') y = (char)(y - 32);
        if (x != y) return false;
        if (!x) return true;
    }
    return true;
}
/* component: for a keyed group, its ID (NULL: any one, as a v1 removal
 * request names only the kind). package (round 32, a v2 removal): only
 * that package's folder (or its importer tombstone <package>.remove). */
static int find_package_named(struct store *st, const struct ndp_device *d, unsigned group, const char *component,
                              const char *package, enum found *found);
static int find_package_group(struct store *st, const struct ndp_device *d, unsigned group, const char *component, enum found *found)
{ return find_package_named(st, d, group, component, NULL, found); }
static int find_package(struct store *st, const struct ndp_device *d, bool child, enum found *found)
{ return find_package_group(st, d, child ? 1u : 0u, NULL, found); }
static bool package_folder(const char *name, const char *package)
{
    if (!package) return true;
    size_t n = strlen(package);
    return !strncmp(name, package, n) && (!name[n] || !strncmp(name + n, ".remove", 8));
}
static int find_package_named(struct store *st, const struct ndp_device *d, unsigned group, const char *component,
                              const char *package, enum found *found)
{
    unsigned installed = 0;
    *found = FOUND_NONE; st->found[0] = st->removing[0] = 0;
    int e = entry_path(st, 0, "*", st->pattern);
    if (!e) e = vfs_find_first(&st->t, st->pattern, FAT_ATTR_DIR | FAT_ATTR_HIDDEN | FAT_ATTR_SYSTEM, &st->find, &st->entry);
    while (!e) {
        char name[64];
        size_t n = strlen(st->entry.name);
        bool candidate = (st->entry.attr & FAT_ATTR_DIR) && n < sizeof(name) && st->entry.name[0] != '.' &&
                         !suffix(st->entry.name, ".stage");
        if (candidate) {
            memcpy(name, st->entry.name, n + 1);
            enum found kind = FOUND_NONE;
            if (suffix(name, ".remove")) { if (!read_record(st, name, "manifest.ndp", &st->scratch)) kind = FOUND_REMOVING; }
            else if (!read_record(st, name, "remove.ndp", &st->scratch)) kind = FOUND_REMOVING;
            else if (!read_record(st, name, "manifest.ndp", &st->scratch)) kind = FOUND_INSTALLED;
            if (kind != FOUND_NONE && !memcmp(&st->scratch.m->device, d, sizeof(*d)) &&
                package_group(st->scratch.m->tail.kind, st->scratch.m->hardware_id) == group && package_folder(name, package) &&
                (!component || group_id_equal(group, st->scratch.m->hardware_id, component, sizeof(st->scratch.m->hardware_id)))) {
                if (kind == FOUND_INSTALLED && !installed++) memcpy(st->found, name, n + 1);
                if (kind == FOUND_REMOVING && !st->removing[0]) memcpy(st->removing, name, n + 1);
            }
        }
        e = vfs_find_next(&st->t, &st->find, &st->entry);
    }
    if (e == -FS_ENOENT || e == -FS_ENOTDIR) e = 0;
    e = sysvc_error(e);
    if (!e && installed > 1) e = -EEXIST;
    if (!e && installed) { *found = FOUND_INSTALLED; e = read_record(st, st->found, "manifest.ndp", &st->scratch); }
    else if (!e && st->removing[0]) {
        *found = FOUND_REMOVING; memcpy(st->found, st->removing, sizeof(st->found));
        e = read_record(st, st->found, suffix(st->found, ".remove") ? "manifest.ndp" : "remove.ndp", &st->scratch);
    }
    return e;
}

/* ndp_verify reader over the staged folder, one handle kept per file. */
struct stage_reader {
    struct store *st;
    const char *directory;
    char name[64];
    int fd;
};
static int stage_read(void *ctx, const char *name, uint32_t offset, void *out, size_t capacity, size_t *got)
{
    struct stage_reader *r = ctx;
    *got = 0;
    if (r->fd < 0 || !equal(r->name, name)) {
        if (r->fd >= 0) { (void)vfs_close(&r->st->t, r->fd); r->fd = -1; }
        size_t n = strlen(name);
        if (n >= sizeof(r->name) || entry_path(r->st, r->directory, name, r->st->path)) return -1;
        memcpy(r->name, name, n + 1);
        r->fd = vfs_open(&r->st->t, r->st->path, VFS_READ, VFS_DENY_WRITE, 0);
        if (r->fd < 0) return -1;
    }
    uint64_t position;
    if (vfs_seek(&r->st->t, r->fd, offset, VFS_SEEK_SET, &position)) return -1;
    return vfs_read(&r->st->t, r->fd, out, capacity, got) ? -1 : 0;
}
static int verify_directory(struct store *st, const char *directory, const struct ndp_manifest *m)
{
    struct stage_reader r = { st, directory, "", -1 };
    int e = ndp_verify(m, &m->device, stage_read, &r) ? 0 : -EILSEQ;
    if (r.fd >= 0) { int closed = sysvc_error(vfs_close(&st->t, r.fd)); if (!e) e = closed; }
    return e;
}
/* ---- fx-ndis round 11 (lead decision 5) and round 12 (decisions 2, 3):
 * INF-named destination files ----
 * CopyFiles/DelFiles effects as SetupAPI applies them (ndis/setup_files.h),
 * inside this journal. Before BEGIN: a self-sealed plan bound to BEGIN's
 * identities (_ndp.transaction/files.ndp) and the next package's owned
 * record (<stage>/files.ndp) with the originals another installed package
 * hands over (copied from its oNN.ndp). After publication, before COMMIT:
 * each write goes through a temporary file in the target directory and a
 * rename, on a table bound to the initiating administrator, so SYSTEM never
 * writes where that administrator could not.
 * Round 12 (lead decision 3): the bytes a target had are never copied; they
 * move by rename on the same volume, as Windows keeps a replaced file for
 * rollback: first beside the target through the bound table (which proves
 * the administrator may rename it), then into the store: to the next
 * package's oNN.ndp when they become its original, else to the journal's
 * bNN.ndp, discarded after COMMIT. So the size of an existing target does
 * not matter. Recovery before COMMIT renames every kept file back (a foreign
 * write is kept). In-use targets are replaced or deleted at the next restart
 * (_ndp.pending, consumed by the first recovery of each boot), as
 * MOVEFILE_DELAY_UNTIL_REBOOT does; the replaced target then moves into its
 * owner's oNN.ndp when it is that original. Removal renames an original
 * back while the target still holds the package's bytes and no other
 * installed package claims them. Missing directories are created and never
 * removed (SetupAPI leaves them too). Record paths are the VFS's UTF-8
 * spelling of the manifest's ANSI names (round 12 decision 2: Windows long
 * names), at most PACK_REL bytes: MAX_PATH's 260 characters less "C:\"
 * for an ASCII path.
 * Round 18 (lead decision 3): a record path is the target's Win32 path
 * below the system volume's root (package.h ndp_dirid_folder: "WINDOWS/
 * SYSTEM/x.sys", "Program Files/Vendor/x.exe", "x.ini"), opened through the
 * volume's logical namespace as a Win32 program opens it, so CopyFiles and
 * DelFiles outside the Windows folder (the drive root, Program Files, the
 * shared folders) are recorded, kept and rolled back exactly as below it.
 * The driver store itself is never a target. Records are version 3 (round
 * 12's version 2 paths were relative to the Windows folder; no image ever
 * carried them, round 13 lead decision 3, so they are not read). */
#define PACK_OWNED_MAX (NDP_FILES+NDP_DELETES)
#define PACK_STEPS (2u*PACK_OWNED_MAX)
#define PACK_REL 260u
#define PACK_PENDING_MAX 256u
#define PACK_RECORD_VERSION 3u
/* Round 30: OWN_INI, the lines an UpdateInis/UpdateIniFields entry changed
 * in an INI file: original_bytes/original_hash describe the change log
 * <package>/uNN.ndp (setup_files.h), whose undo is the removal; original
 * is 0 (the file itself is never restored whole). */
enum { OWN_COPY=1, OWN_DELETE=2, OWN_INI=3 };
enum { STEP_WRITE=1, STEP_DELETE=2, STEP_RESTART_WRITE=3, STEP_RESTART_DELETE=4,
       STEP_ADOPT=5 /* round 12: an update takes the previous package's original oNN.ndp (source) as its oII.ndp (item), by rename */ };
/* Round 30: SRC_JOURNAL, bytes the preparation computed or copied (an
 * edited INI file, a renamed file's bytes) in the journal's sNN.ndp. */
enum { SRC_NONE=0, SRC_NEXT=1, SRC_OLD=2, SRC_JOURNAL=3 };
/* Where a step keeps the bytes its target had (round 12): nowhere (absent
 * target), the journal's bNN.ndp, or the next package's original oII.ndp
 * (item II). For a restart step: whether the restart keeps them (ORIGINAL)
 * or discards them. */
enum { KEEP_NONE=0, KEEP_JOURNAL=1, KEEP_ORIGINAL=2 };
/* One target the package owns: its bytes (COPY) or the deletion it made
 * (DELETE), and the bytes the target had before (oNN.ndp), if any. A
 * deferred (restart) target's oNN.ndp appears at that restart; a missing
 * one counts as no original. */
struct pack_owned {
    char path[PACK_REL];            /* below the volume root, '/' separated, UTF-8 */
    uint32_t kind, installed_bytes, original, original_bytes, deferred, reserved;
    uint8_t installed_hash[32], original_hash[32];
};
struct pack_owned_file {
    char magic[4];
    uint32_t version, size, count;  /* "NDF1" version 3 (round 18) */
    char package[64];
    struct pack_owned item[PACK_OWNED_MAX];
    uint8_t seal[32];
};
struct pack_step {
    char path[PACK_REL], source[64]; /* source: a file of the next package, or oNN.ndp of the previous one */
    uint32_t action, before, before_bytes, after_bytes, source_kind, keep, item, next_owned;
    uint8_t before_hash[32], after_hash[32];
};
/* Round 10 decision 1: a DelService entry naming an installed package's
 * service (existing: that package already carried a marker). */
struct pack_service {
    char package[64], service[64], event_type[16], event_name[64];
    uint32_t flags, existing;
};
/* "NDP5" version 3 (round 18). Round 13 lead decision 3: no Round 11 image
 * ever ran, so no Round 11 record (plan, owned or restart record, version 1)
 * exists on any volume, nor a round 12-17 one (version 2); only version 3
 * is read, any other refuses. */
struct pack_plan {
    char magic[4];
    uint32_t version, size, count, removing, services;
    uint8_t next_seal[32], previous_seal[32];
    struct pack_step step[PACK_STEPS];
    struct pack_service service[NDP_SERVICE_DELETES];
    uint8_t seal[32];
};
/* A committed restart operation: the temporary file (beside the target) is
 * renamed over it, or the target deleted; keep: the target first moves to
 * the owner's oNN.ndp (item) when it still holds that recorded original.
 * owned: only while the owning package (name and seal) is still installed,
 * so a removal or an update before the restart cancels it. "NDQ1" v3. */
struct pack_pending {
    char magic[4];
    uint32_t version, size, action;
    char path[PACK_REL], temp[32], owner[64];
    uint8_t owner_seal[32], after_hash[32];
    uint32_t after_bytes, owned, keep, item;
    uint8_t seal[32];
};
_Static_assert(sizeof(struct pack_owned)==348 && sizeof(struct pack_step)==420,
               "file effect records");
struct pack_target { bool exists, in_use, versioned; uint32_t bytes, ms, ls; uint8_t hash[32]; };
struct pack_claim { bool found; char dir[64]; struct pack_owned owned; unsigned item; };
struct pack_work {
    struct vfs_table bound;
    bool bound_ready;
    struct pack_plan plan;
    struct pack_owned_file next, old, other;
    struct pack_pending pending;
    struct pack_claim *claim;       /* [PACK_STEPS], preparation only */
    char (*rel)[PACK_REL];          /* [PACK_STEPS], preparation only */
    unsigned rels;
    char path[FS_PATH_BYTES], temp[FS_PATH_BYTES], from[FS_PATH_BYTES], hold[FS_PATH_BYTES], keep[FS_PATH_BYTES];
    struct fat_entry entry;
    struct vfs_find find;
    char names[PACK_PENDING_MAX][16]; /* restart records, collected before any directory change */
    /* Where each next-package original comes from: a claimant's oNN.ndp
     * (claim; copied after files.ndp is written) or the target itself
     * (target; renamed there when the step applies). */
    struct { bool claim, target, adopt; char dir[64]; unsigned item; } origin[PACK_OWNED_MAX];
    const char *previous_dir;       /* preparation: the package an update replaces */
    struct ndp_deleted_marker marker;
    /* Round 30, preparation only: targets a rename or an INI change took
     * (by interest index), and the journal sources and change logs to
     * write once the records listing them are durable. */
    bool taken[PACK_STEPS];
    struct pack_source_out *out;    /* [PACK_STEPS] */
    unsigned outs;
};
struct pack_source_out {
    char rel[PACK_REL];
    unsigned step, item;            /* step: the step whose sNN.ndp this is (UINT32_MAX none) */
    bool copy, owned;               /* copy: sNN.ndp is rel's current bytes (a rename) */
    uint32_t bytes; uint8_t hash[32];
    uint8_t *data; size_t cap;      /* an edited INI file */
    uint8_t *log; size_t log_bytes, log_cap;
};
static const char *last_slash(const char *s) { const char *at = 0; for (; *s; s++) if (*s == '/') at = s; return at; }
static bool has_nul(const char *s, size_t n) { for (size_t i = 0; i < n; i++) if (!s[i]) return true; return false; }
static void pack_files_seal(const void *record, size_t bytes, uint8_t out[32]) { sha256(record, bytes, out); }
static void hex8(char *out, const uint8_t *seal, unsigned extra)
{
    static const char digits[] = "0123456789abcdef";
    for (unsigned i = 0; i < 4; i++) { out[i*2] = digits[seal[i] >> 4]; out[i*2+1] = digits[seal[i] & 15]; }
    out[8] = digits[(extra >> 4) & 15]; out[9] = digits[extra & 15]; out[10] = 0;
}
static void index_name(char name[16], char kind, unsigned i)
{ memcpy(name, "x00.ndp", 8); name[0] = kind; name[1] = (char)('0' + i / 10); name[2] = (char)('0' + i % 10); }
/* Round 18: the target's logical path on the store's volume. Round 19 (lead
 * decisions 1 and 2): a record path "X:/..." names a target on another
 * volume (DIRID -1 on another drive, DIRID 1 on the media's drive); FAT
 * names never contain ':', so no system-volume path has that form. */
static unsigned rel_drive(const struct store *st, const char *rel, const char **below)
{
    if (rel[0] >= 'A' && rel[0] <= 'Z' && rel[1] == ':' && (rel[2] == '/' || !rel[2])) { *below = rel[2] ? rel + 3 : ""; return (unsigned)(rel[0] - 'A'); }
    *below = rel; return st->drive;
}
static bool rel_remote(const struct store *st, const char *rel) { const char *below; return rel_drive(st, rel, &below) != st->drive; }
static int target_path(struct store *st, const char *rel, char out[FS_PATH_BYTES])
{
    const char *below; unsigned d = rel_drive(st, rel, &below);
    if (d != st->drive) st->drives |= 1u << d;
    return sysvc_path(out, d, below, 0, 0);
}
/* rel begins with folder (a machine folder path, leading '/' ignored) as
 * complete components, ASCII case folded (the FAT namespace folds case). */
static bool rel_below(const char *rel, const char *folder)
{
    if (!folder) return false;
    while (*folder == '/') folder++;
    for (; *folder; folder++, rel++) {
        char a = *rel, b = *folder;
        if (a >= 'a' && a <= 'z') a = (char)(a - 32);
        if (b >= 'a' && b <= 'z') b = (char)(b - 32);
        if (!a || a != b) return false;
    }
    return !*rel || *rel == '/';
}
/* The target below the volume root, as the VFS spells it: the manifest's
 * ANSI long names (round 12 decision 2) in UTF-8, '/' separated. Round 18:
 * the driver store (either spelling of its folder) is never a target, so
 * no INF can rewrite another package's records through DIRID 24 or -1. */
static int dest_rel(const struct ndp_manifest *m, uint32_t dirid, const char *subdir, const char *name, char rel[PACK_REL])
{
    /* Round 19: the destination's full Win32 path (package.c
     * ndp_destination_win32: a mapped DIRID on C:, DIRID 1 the media folder,
     * DIRID -1 on any volume); C: targets keep the round 18 form below the
     * system volume's root, another volume's are "X:/...". */
    char win32[PACK_REL + 4], utf8[PACK_REL + 4];
    int e = ndp_destination_win32(m, dirid, subdir, name, win32, sizeof(win32));
    if (!e) e = ndp_ansi_utf8(ciuki_ansi_locale_page(m->language), win32, utf8, sizeof(utf8));
    if (e) return e == -2 ? -ENOENT : e;
    if (utf8[1] != ':' || utf8[2] != '\\') return -EINVAL;
    const char *below = utf8 + 3; size_t n = strlen(below);
    if (utf8[0] == 'C') { if (n >= PACK_REL) return -ENAMETOOLONG; memcpy(rel, below, n + 1); }
    else { if (n + 3 >= PACK_REL) return -ENAMETOOLONG; rel[0] = utf8[0]; rel[1] = ':'; rel[2] = '/'; memcpy(rel + 3, below, n + 1); }
    for (char *c = rel; *c; c++) if (*c == '\\') *c = '/';
    if (utf8[0] == 'C' && (rel_below(rel, NDP_ROOT) || rel_below(rel, nl_name_machine_path(FOLDER_ID_DRIVERS, false)) ||
        rel_below(rel, nl_name_machine_path(FOLDER_ID_DRIVERS, true)))) return -EACCES;
    return 0;
}
/* A name beside a target: ~nd<plan seal 8 hex><step><ext> (ext ".tmp": the
 * new bytes; ".old": the target moved aside, round 12). */
static int beside_path(const char *target, const uint8_t seal[32], unsigned step, const char *ext, char out[FS_PATH_BYTES])
{
    const char *slash = last_slash(target);
    size_t dir = slash ? (size_t)(slash - target) + 1 : 0;
    if (dir + 18 > FS_PATH_BYTES) return -ENAMETOOLONG;
    memcpy(out, target, dir); memcpy(out + dir, "~nd", 3);
    hex8(out + dir + 3, seal, step); memcpy(out + dir + 13, ext, 5);
    return 0;
}
static bool rel_equal(const char *a, const char *b) { return equal(a, b); }
struct version_source { struct vfs_table *t; int fd; };
static int version_read(void *ctx, uint32_t offset, void *out, uint32_t bytes)
{
    struct version_source *s = ctx; uint64_t at; size_t got = 0;
    if (vfs_seek(s->t, s->fd, offset, VFS_SEEK_SET, &at) || vfs_read(s->t, s->fd, out, bytes, &got) || got != bytes) return -1;
    return 0;
}
/* Size, SHA-256 and (optionally) VS_FIXEDFILEINFO of a file; absent is not
 * an error. Read without denying other openers (an in-use target is still
 * observed; its replacement waits for the restart). Any size (round 12):
 * the file is streamed, never held. */
static int file_observe(struct vfs_table *t, const char *path, uint8_t *buffer, struct pack_target *o, bool version)
{
    memset(o, 0, sizeof(*o));
    int fd = vfs_open(t, path, VFS_READ, VFS_DENY_NONE, 0);
    if (fd == -FS_ENOENT || fd == -FS_ENOTDIR) return 0;
    if (fd < 0) return sysvc_error(fd);
    struct fat_entry entry; uint64_t position;
    int e = sysvc_error(vfs_handle_stat(t, fd, &entry, &position));
    if (!e && (entry.attr & FAT_ATTR_DIR)) e = -EISDIR;
    struct sha256_ctx hash; sha256_init(&hash);
    for (uint32_t at = 0; !e && at < entry.size;) {
        size_t got = 0, want = entry.size - at; if (want > COPY_BYTES) want = COPY_BYTES;
        e = sysvc_error(vfs_read(t, fd, buffer, want, &got));
        if (!e && got != want) e = -EIO;
        if (!e) { sha256_update(&hash, buffer, got); at += (uint32_t)got; }
    }
    if (!e) { sha256_final(&hash, o->hash); o->exists = true; o->bytes = entry.size; }
    if (!e && version) {
        struct version_source s = { t, fd };
        int v = ndp_file_version_read(version_read, &s, entry.size, &o->ms, &o->ls);
        o->versioned = v == 1;
    }
    int closed = sysvc_error(vfs_close(t, fd));
    return e ? e : closed;
}
static bool target_is(const struct pack_target *t, uint32_t bytes, const uint8_t hash[32])
{ return t->exists && t->bytes == bytes && !memcmp(t->hash, hash, 32); }
/* Open by anyone: a deny-all read open fails with a sharing violation
 * (vfs.c open_claim: -FS_EACCES between native opens, -VFS_ESHARE or
 * -VFS_ECRITICAL_SHARE against a DOS opener). Callers have just read the
 * file through the same table, so EACCES here is a sharing conflict, not
 * a permission refusal. */
static int file_in_use(struct vfs_table *t, const char *path)
{
    int fd = vfs_open_claim(t, path, VFS_READ, VFS_DENY_ALL, 0, 255, 0);
    if (fd == -VFS_ESHARE || fd == -VFS_ECRITICAL_SHARE || fd == -FS_EACCES) return 1;
    if (fd == -FS_ENOENT || fd == -FS_ENOTDIR) return 0;
    if (fd < 0) return sysvc_error(fd);
    return sysvc_error(vfs_close(t, fd));
}
/* 1 present, 0 absent, <0 error. */
static int file_present(struct vfs_table *t, const char *path)
{
    struct fat_entry entry;
    int e = vfs_stat(t, path, &entry);
    if (e == -FS_ENOENT || e == -FS_ENOTDIR) return 0;
    return e ? sysvc_error(e) : 1;
}
/* Exactly bytes/hash from one file into a new one (exclusive create). */
static int file_copy(struct vfs_table *ft, const char *from, enum vfs_share share, struct vfs_table *tt, const char *to,
                     uint32_t bytes, const uint8_t hash[32], uint8_t *buffer)
{
    int in = vfs_open(ft, from, VFS_READ, share, 0);
    if (in < 0) return in == -FS_ENOENT || in == -FS_ENOTDIR ? -ENOENT : sysvc_error(in);
    int out = vfs_open(tt, to, VFS_WRITE | VFS_CREATE | VFS_EXCLUSIVE, VFS_DENY_ALL, 0);
    if (out < 0) { (void)vfs_close(ft, in); return sysvc_error(out); }
    struct fat_entry entry; uint64_t position; uint8_t digest[32];
    int e = sysvc_error(vfs_handle_stat(ft, in, &entry, &position));
    if (!e && entry.size != bytes) e = -ESTALE;
    struct sha256_ctx h; sha256_init(&h);
    for (uint32_t at = 0; !e && at < bytes;) {
        size_t got = 0, done = 0, want = bytes - at; if (want > COPY_BYTES) want = COPY_BYTES;
        e = sysvc_error(vfs_read(ft, in, buffer, want, &got));
        if (!e && got != want) e = -EIO;
        if (!e) e = sysvc_error(vfs_write(tt, out, buffer, got, &done));
        if (!e && done != got) e = -EIO;
        if (!e) { sha256_update(&h, buffer, got); at += (uint32_t)got; }
    }
    sha256_final(&h, digest);
    if (!e && memcmp(digest, hash, 32)) e = -ESTALE;
    if (!e) e = sysvc_error(vfs_commit(tt, out));
    int closed = sysvc_error(vfs_close(tt, out)), read_closed = sysvc_error(vfs_close(ft, in));
    if (e) (void)vfs_delete(tt, to);
    return e ? e : closed ? closed : read_closed;
}
static int file_remove(struct vfs_table *t, const char *path)
{
    int e = vfs_delete(t, path);
    return e == -FS_ENOENT || e == -FS_ENOTDIR ? 0 : sysvc_error(e);
}
/* Renames reserve fresh LFN slots (vfs_rename_relocate): an in-place FAT
 * rename keeps the short entry's index and fails (ENOSPC) when the new long
 * name needs more slots than are free before it, as a long destination
 * name or a ~nd...old name may. The destination is always absent here. */
static int file_replace(struct vfs_table *t, const char *temp, const char *target)
{
    int e = file_remove(t, target);
    return e ? e : sysvc_error(vfs_rename_relocate(t, temp, target));
}
/* A rename on one volume (round 12): the bytes move, nothing is copied.
 * An absent source is -ENOENT; the destination must be absent. */
static int file_move(struct vfs_table *t, const char *from, const char *to)
{
#ifdef FS_HOST
    /* Host fixtures: a power cut between any two renames. */
    extern int sysvc_pack_test_move(const char *, const char *) __attribute__((weak));
    if (sysvc_pack_test_move && sysvc_pack_test_move(from, to)) return -EIO;
#endif
    int e = vfs_rename_relocate(t, from, to);
    return e == -FS_ENOENT || e == -FS_ENOTDIR ? -ENOENT : sysvc_error(e);
}
/* Proves the bound subject may create a file in that directory now. */
static int directory_writable(struct vfs_table *t, const char *probe)
{
    int fd = vfs_open(t, probe, VFS_WRITE | VFS_CREATE | VFS_EXCLUSIVE, VFS_DENY_ALL, 0);
    int e = fd < 0 ? sysvc_error(fd) : sysvc_error(vfs_close(t, fd));
    return e ? e : file_remove(t, probe);
}
/* Every missing directory above path (SetupAPI creates destination dirs). */
static int make_parents(struct vfs_table *t, char *path)
{
    size_t n = strlen(path);
    for (size_t i = 3; i < n; i++) if (path[i] == '/') {
        struct fat_entry entry; path[i] = 0;
        int e = vfs_stat(t, path, &entry);
        if (e == -FS_ENOENT || e == -FS_ENOTDIR) { e = vfs_mkdir(t, path, 0); if (e == -FS_EEXIST) e = 0; }
        else if (!e && !(entry.attr & FAT_ATTR_DIR)) e = -FS_ENOTDIR;
        path[i] = '/';
        if (e) return sysvc_error(e);
    }
    return 0;
}
static int owned_check(const struct pack_owned_file *o)
{
    uint8_t seal[32]; pack_files_seal(o, offsetof(struct pack_owned_file, seal), seal);
    if (memcmp(o->magic, "NDF1", 4) || o->version != PACK_RECORD_VERSION || o->size != sizeof(*o) || o->count > PACK_OWNED_MAX ||
        !terminated_name(o->package) || memcmp(seal, o->seal, 32)) return -EILSEQ;
    for (unsigned i = 0; i < o->count; i++)
        if (!has_nul(o->item[i].path, PACK_REL) || o->item[i].kind < OWN_COPY || o->item[i].kind > OWN_INI ||
            (o->item[i].kind == OWN_INI && o->item[i].original)) return -EILSEQ;
    return 0;
}
static int owned_read(struct store *st, const char *directory, struct pack_owned_file *o)
{
    int e = read_blob(st, directory, "files.ndp", o, sizeof(*o));
    if (e == -EINVAL) return -EILSEQ; /* another size: not a version-2 record */
    return e ? e : owned_check(o);
}
static int plan_read(struct store *st, struct pack_plan *p)
{
    int e = read_blob(st, PACK_JOURNAL, "files.ndp", p, sizeof(*p));
    if (e == -EINVAL) return -EILSEQ; /* another size: not a version-3 plan */
    if (e) return e;
    uint8_t seal[32]; pack_files_seal(p, offsetof(struct pack_plan, seal), seal);
    if (memcmp(p->magic, "NDP5", 4) || p->version != PACK_RECORD_VERSION || p->size != sizeof(*p) || p->count > PACK_STEPS ||
        p->services > NDP_SERVICE_DELETES || memcmp(seal, p->seal, 32)) return -EILSEQ;
    for (unsigned i = 0; i < p->count; i++) {
        const struct pack_step *s = &p->step[i];
        if (!has_nul(s->path, PACK_REL) || !has_nul(s->source, sizeof(s->source)) || s->keep > KEEP_ORIGINAL ||
            s->action < STEP_WRITE || s->action > STEP_ADOPT || s->source_kind > SRC_JOURNAL ||
            ((s->keep == KEEP_ORIGINAL || s->action == STEP_ADOPT) && s->item >= PACK_OWNED_MAX)) return -EILSEQ;
        if (s->source_kind == SRC_JOURNAL) {
            char name[16]; index_name(name, 's', i);
            if (memcmp(s->source, name, 8) || (s->action != STEP_WRITE && s->action != STEP_RESTART_WRITE)) return -EILSEQ;
        }
    }
    for (unsigned i = 0; i < p->services; i++)
        if (!terminated_name(p->service[i].package) || !ndp_component(p->service[i].package)) return -EILSEQ;
    return 0;
}
/* Exact inventory removal: the oNN/bNN files a sealed record lists (kind
 * 'o': an owned record's originals, 'b': a plan's journal-kept targets),
 * then the record itself, so an interrupted cleanup replays from the same
 * list. No record: nothing of these was ever written. A corrupt record is
 * retained. */
static int pack_files_cleanup(struct store *st, const char *directory, const char *record, char kind)
{
    size_t bytes = kind == 'o' ? sizeof(struct pack_owned_file) : sizeof(struct pack_plan);
    void *data = fs_contig_alloc(bytes);
    if (!data) return -ENOMEM;
    int e = kind == 'o' ? owned_read(st, directory, data) : plan_read(st, data);
    if (e == -ENOENT) { fs_contig_free(data, bytes); return 0; }
    if (!e) {
        unsigned count = kind == 'o' ? ((struct pack_owned_file *)data)->count : ((struct pack_plan *)data)->count;
        for (unsigned i = 0; !e && i < count; i++) {
            bool present = kind == 'o' ? ((struct pack_owned_file *)data)->item[i].original != 0 :
                                         ((struct pack_plan *)data)->step[i].keep == KEEP_JOURNAL;
            char name[16]; index_name(name, kind, i);
            if (present) e = remove_entry(st, directory, name);
            /* Round 30: an INI change log; a journal-held step source. */
            bool extra = kind == 'o' ? ((struct pack_owned_file *)data)->item[i].kind == OWN_INI :
                                       ((struct pack_plan *)data)->step[i].source_kind == SRC_JOURNAL;
            if (!e && extra) { index_name(name, kind == 'o' ? 'u' : 's', i); e = remove_entry(st, directory, name); }
        }
    }
    if (!e) e = remove_entry(st, directory, record);
    fs_contig_free(data, bytes);
    return e;
}
static int pack_files_bound(struct store *st, struct pack_work *w)
{
    if (w->bound_ready) return 0;
    if (!st->subject) return -EPERM;
    unsigned drive = st->drive;
    int e = sysvc_table(&w->bound, st->subject, &drive);
    if (!e && drive != st->drive) { vfs_table_destroy(&w->bound); e = -EXDEV; }
    w->bound_ready = !e;
    return e;
}
static struct pack_work *pack_work_new(void)
{
    struct pack_work *w = fs_contig_alloc(sizeof(*w));
    if (w) memset(w, 0, sizeof(*w));
    return w;
}
static void pack_files_done(struct pack_work *w)
{
    if (!w) return;
    if (w->bound_ready) vfs_table_destroy(&w->bound);
    if (w->claim) fs_contig_free(w->claim, PACK_STEPS * sizeof(*w->claim));
    if (w->rel) fs_contig_free(w->rel, PACK_STEPS * sizeof(*w->rel));
    if (w->out) {
        for (unsigned i = 0; i < w->outs; i++) {
            if (w->out[i].data) fs_contig_free(w->out[i].data, w->out[i].cap);
            if (w->out[i].log) fs_contig_free(w->out[i].log, w->out[i].log_cap);
        }
        fs_contig_free(w->out, PACK_STEPS * sizeof(*w->out));
    }
    fs_contig_free(w, sizeof(*w));
}
static int interest(struct pack_work *w, const char *rel)
{
    for (unsigned i = 0; i < w->rels; i++) if (rel_equal(w->rel[i], rel)) return (int)i;
    if (w->rels == PACK_STEPS) return -ENOSPC;
    memcpy(w->rel[w->rels], rel, PACK_REL);
    return (int)w->rels++;
}
/* One pass over the store: the first other installed package whose owned
 * record claims each target of interest with the target's current bytes. */
static int claims_scan(struct store *st, struct pack_work *w, const struct pack_target *current,
                       const char *skip1, const char *skip2)
{
    int e = entry_path(st, 0, "*", st->pattern);
    if (!e) e = vfs_find_first(&st->t, st->pattern, FAT_ATTR_DIR | FAT_ATTR_HIDDEN | FAT_ATTR_SYSTEM, &w->find, &w->entry);
    while (!e) {
        char name[64]; size_t n = strlen(w->entry.name);
        if ((w->entry.attr & FAT_ATTR_DIR) && n < sizeof(name) && w->entry.name[0] != '.' && w->entry.name[0] != '_' &&
            !suffix(w->entry.name, ".stage") && !suffix(w->entry.name, ".remove") &&
            !(skip1 && equal(w->entry.name, skip1)) && !(skip2 && equal(w->entry.name, skip2))) {
            memcpy(name, w->entry.name, n + 1);
            if (!owned_read(st, name, &w->other))
                for (unsigned i = 0; i < w->other.count; i++) for (unsigned k = 0; k < w->rels; k++) {
                    const struct pack_owned *o = &w->other.item[i];
                    if (!w->claim[k].found && o->kind == OWN_COPY && rel_equal(o->path, w->rel[k]) &&
                        target_is(&current[k], o->installed_bytes, o->installed_hash)) {
                        w->claim[k].found = true; memcpy(w->claim[k].dir, name, n + 1);
                        w->claim[k].owned = *o; w->claim[k].item = i;
                    }
                }
        }
        e = vfs_find_next(&st->t, &w->find, &w->entry);
    }
    return e == -FS_ENOENT || e == -FS_ENOTDIR ? 0 : sysvc_error(e);
}
static int step_add(struct pack_work *w, const char *rel, unsigned action, const struct pack_target *t,
                    unsigned source_kind, const char *source, uint32_t after_bytes, const uint8_t *after_hash,
                    unsigned keep, unsigned item, bool next_owned)
{
    struct pack_plan *p = &w->plan;
    if (p->count == PACK_STEPS) return -ENOSPC;
    struct pack_step *s = &p->step[p->count++];
    size_t n = strlen(rel);
    if (n >= PACK_REL) return -ENAMETOOLONG;
    memcpy(s->path, rel, n + 1); s->action = action;
    s->before = t->exists; s->before_bytes = t->bytes; memcpy(s->before_hash, t->hash, 32);
    s->source_kind = source_kind; if (source) memcpy(s->source, source, strlen(source) + 1);
    s->after_bytes = after_bytes; if (after_hash) memcpy(s->after_hash, after_hash, 32);
    s->keep = t->exists ? keep : KEEP_NONE; s->item = item; s->next_owned = next_owned;
    return 0;
}
/* An original oNN.ndp in a store directory: present (1), absent (0). */
static int original_present(struct store *st, struct pack_work *w, const char *directory, unsigned item)
{
    char name[16]; index_name(name, 'o', item);
    int e = entry_path(st, directory, name, w->from);
    return e ? e : file_present(&st->t, w->from);
}
/* The next package's record of a target, with its original: the claimant's
 * (an update or another package that installed these bytes; copied into
 * the stage as oNN.ndp) or the target's current bytes (renamed into the
 * package directory when the step applies). *index: the record's item. */
static int owned_add(struct store *st, struct pack_work *w, const char *rel, unsigned kind,
                     const struct pack_target *t, const struct pack_claim *claim, uint32_t bytes, const uint8_t *hash,
                     bool deferred, unsigned *index)
{
    struct pack_owned_file *n = &w->next;
    if (n->count == PACK_OWNED_MAX) return -ENOSPC;
    unsigned at = n->count++;
    if (index) *index = at;
    struct pack_owned *o = &n->item[at];
    memset(o, 0, sizeof(*o)); memcpy(o->path, rel, PACK_REL); o->kind = kind; o->deferred = deferred;
    o->installed_bytes = bytes; if (hash) memcpy(o->installed_hash, hash, 32);
    if (claim && claim->found) {
        if (!claim->owned.original) return 0;
        int present = original_present(st, w, claim->dir, claim->item);
        if (present <= 0) return present; /* a deferred original not yet kept: none */
        o->original = 1; o->original_bytes = claim->owned.original_bytes; memcpy(o->original_hash, claim->owned.original_hash, 32);
        /* The package an update replaces hands its original over by rename
         * (STEP_ADOPT); another installed package keeps its own (a copy). */
        if (w->previous_dir && equal(claim->dir, w->previous_dir)) w->origin[at].adopt = true;
        else w->origin[at].claim = true;
        memcpy(w->origin[at].dir, claim->dir, 64); w->origin[at].item = claim->item;
        return 0;
    }
    if (!t->exists) return 0;
    o->original = 1; o->original_bytes = t->bytes; memcpy(o->original_hash, t->hash, 32);
    w->origin[at].target = true;
    return 0;
}
/* The originals another package hands over, into the stage (after the
 * record): store-internal copies of its oNN.ndp, which it keeps. */
static int originals_copy(struct store *st, struct pack_work *w, const char *stage)
{
    int e = 0;
    for (unsigned i = 0; !e && i < w->next.count; i++) {
        const struct pack_owned *o = &w->next.item[i];
        if (!o->original || !w->origin[i].claim) continue;
        char name[16], from[16]; index_name(name, 'o', i); index_name(from, 'o', w->origin[i].item);
        e = entry_path(st, stage, name, w->temp);
        if (!e) e = entry_path(st, w->origin[i].dir, from, w->from);
        if (!e) e = file_copy(&st->t, w->from, VFS_DENY_WRITE, &st->t, w->temp, o->original_bytes, o->original_hash, st->buffer);
    }
    return e;
}
/* DelService (Round 10 decision 1, SetupAPI: an absent service is success,
 * an installed one is deleted): every other installed package whose
 * associated service the next package names. Identical adapters share a
 * service name, as Windows devices share one service, so each is marked.
 * Round 12 decision 1: with SPSVCINST_STOPSERVICE its device is listed for
 * the stop request after COMMIT (st->stop). */
static int services_resolve(struct store *st, struct pack_work *w, const struct ndp_manifest *next, const char *skip)
{
    struct pack_plan *p = &w->plan;
    int e = entry_path(st, 0, "*", st->pattern);
    if (!e) e = vfs_find_first(&st->t, st->pattern, FAT_ATTR_DIR | FAT_ATTR_HIDDEN | FAT_ATTR_SYSTEM, &w->find, &w->entry);
    while (!e) {
        char name[64]; size_t n = strlen(w->entry.name);
        if ((w->entry.attr & FAT_ATTR_DIR) && n < sizeof(name) && w->entry.name[0] != '.' && w->entry.name[0] != '_' &&
            !suffix(w->entry.name, ".stage") && !suffix(w->entry.name, ".remove") && ndp_component(w->entry.name) &&
            !(skip && equal(w->entry.name, skip)) && !equal(w->entry.name, next->package)) {
            memcpy(name, w->entry.name, n + 1);
            if (!read_record(st, name, "manifest.ndp", &st->observed))
                for (unsigned i = 0; i < next->service_delete_count; i++) {
                    const struct ndp_service_delete *d = &next->service_deletes[i];
                    if (!equal(st->observed.m->service, d->name)) continue;
                    if (p->services == NDP_SERVICE_DELETES) return -ENOSPC;
                    struct pack_service *v = &p->service[p->services++];
                    memset(v, 0, sizeof(*v)); memcpy(v->package, name, n + 1);
                    memcpy(v->service, d->name, sizeof(v->service)); memcpy(v->event_type, d->event_type, sizeof(v->event_type));
                    memcpy(v->event_name, d->event_name, sizeof(v->event_name)); v->flags = d->flags;
                    int found = read_blob(st, name, "deleted.ndp", &w->marker, sizeof(w->marker));
                    v->existing = found != -ENOENT;
                    if (!v->existing && (d->flags & NDP_SPSVCINST_STOPSERVICE) && st->stops < NDP_SERVICE_DELETES) {
                        memcpy(st->stop[st->stops].package, name, n + 1);
                        memcpy(st->stop[st->stops].service, d->name, sizeof(st->stop[0].service));
                        st->stop[st->stops++].device = st->observed.m->device;
                    }
                }
        }
        e = vfs_find_next(&st->t, &w->find, &w->entry);
    }
    e = e == -FS_ENOENT || e == -FS_ENOTDIR ? 0 : sysvc_error(e);
    for (unsigned i = 0; !e && i < next->service_delete_count; i++) {
        bool named = false;
        for (unsigned k = 0; k < p->services; k++) named |= equal(p->service[k].service, next->service_deletes[i].name);
        if (!named) pack_log("[sysvc] driver pack DelService service=%s flags=0x%x by=%s: absent (success)",
                             next->service_deletes[i].name, next->service_deletes[i].flags, next->package);
    }
    return e;
}
/* ---- fx-ndis round 30 (round 29 lead decision 2): RenFiles, UpdateInis
 * and UpdateIniFields (package.h v11 setup records) ----
 * Applied in SetupAPI's order (Wine 10.0 setupapi install.c
 * SetupInstallFromInfSectionW, queue.c SetupCommitFileQueueW): files
 * (deletions, renames, copies), then INI files. Both are planned with the
 * existing steps, so they are journaled, kept and recovered as CopyFiles
 * and DelFiles are:
 *  - a rename (Microsoft "INF RenFiles Directive"; MoveFile) writes the new
 *    name from a journal copy of the old file's bytes (sNN.ndp) and deletes
 *    the old name keeping its bytes as the package's original; removal
 *    deletes the new name and restores the old one. A missing old file, an
 *    existing new one or an old file in use is skipped, as SetupAPI's
 *    default queue callback skips a failed rename (SPFILENOTIFY_RENAMEERROR:
 *    FILEOP_SKIP).
 *  - an INI file's new bytes are computed here (setup_files.c) on the file
 *    as it is: the previous package's own changes undone first (an update or
 *    a removal), then the next package's applied; one WRITE step from a
 *    journal source, its before-image in the journal for rollback. The
 *    package owns the change log (uNN.ndp), never the whole file, so its
 *    removal undoes exactly its lines and leaves other packages' and the
 *    user's changes. */
static int file_load(struct vfs_table *t, const char *path, uint8_t *out, uint32_t bytes, const uint8_t hash[32])
{
    int fd = vfs_open(t, path, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return fd == -FS_ENOENT || fd == -FS_ENOTDIR ? -ESTALE : sysvc_error(fd);
    struct fat_entry entry; uint64_t position; size_t done = 0, got = 0; uint8_t digest[32];
    int e = sysvc_error(vfs_handle_stat(t, fd, &entry, &position));
    if (!e && entry.size != bytes) e = -ESTALE;
    while (!e && done < bytes) {
        e = sysvc_error(vfs_read(t, fd, out + done, bytes - done, &got));
        if (!e && !got) e = -EIO;
        done += got;
    }
    int closed = sysvc_error(vfs_close(t, fd));
    if (!e) e = closed;
    if (!e) { sha256(out, bytes, digest); if (memcmp(digest, hash, 32)) e = -ESTALE; }
    return e;
}
/* The next package copies a file to rel (CopyFiles). */
static bool next_copies(const struct ndp_manifest *next, const char *rel, char scratch[PACK_REL])
{
    for (unsigned i = 0; next && i < next->file_count; i++)
        if (next->destinations[i].dirid && !dest_rel(next, next->destinations[i].dirid, next->destinations[i].subdir,
                                                     ndp_destination_name(next, i), scratch) && rel_equal(scratch, rel)) return true;
    return false;
}
static struct pack_source_out *source_out(struct pack_work *w, const char *rel)
{
    for (unsigned i = 0; i < w->outs; i++) if (!w->out[i].copy && rel_equal(w->out[i].rel, rel)) return &w->out[i];
    if (w->outs == PACK_STEPS) return 0;
    struct pack_source_out *o = &w->out[w->outs++];
    memset(o, 0, sizeof(*o)); memcpy(o->rel, rel, PACK_REL); o->step = UINT32_MAX;
    return o;
}
static bool setup_applies(const struct ndp_setup_view *v, bool class_apply)
{ return !(v->flags & NDP_DEST_CLASS_INSTALL) || class_apply; }
static int renames_plan(struct store *st, struct pack_work *w, const struct ndp_manifest *next, const struct pack_target *current,
                        bool have_old, const char *previous_dir, bool class_apply)
{
    int e = 0; char rel_new[PACK_REL], rel_old[PACK_REL];
    for (unsigned i = 0; !e && next && i < ndp_setup_count(next); i++) {
        struct ndp_setup_view v;
        if (!ndp_setup_at(next, i, &v)) return -EILSEQ;
        if (v.kind != NDP_SETUP_RENAME || !setup_applies(&v, class_apply)) continue;
        const bool owned = !(v.flags & NDP_DEST_CLASS_INSTALL);
        e = dest_rel(next, v.dirid, v.subdir, v.name, rel_new);
        if (!e) e = dest_rel(next, v.dirid, v.subdir, v.field[0], rel_old);
        int kn = e ? -1 : interest(w, rel_new), ko = e ? -1 : interest(w, rel_old);
        if (kn < 0 || ko < 0) return e ? e : -EINVAL;
        const struct pack_target *tn = &current[kn], *to = &current[ko];
        if (w->taken[kn] || w->taken[ko] || next_copies(next, rel_new, w->path)) {
            pack_log("[sysvc] driver pack RenFiles %s -> %s skipped: target also copied or renamed", rel_old, rel_new); continue;
        }
        if (to->exists && !tn->exists && !to->in_use) {
            unsigned index = 0;
            if (w->outs == PACK_STEPS) return -ENOSPC;
            struct pack_source_out *o = &w->out[w->outs++];
            memset(o, 0, sizeof(*o)); memcpy(o->rel, rel_old, PACK_REL); o->copy = true; o->step = w->plan.count;
            o->bytes = to->bytes; memcpy(o->hash, to->hash, 32);
            char source[16]; index_name(source, 's', w->plan.count);
            if (owned) e = owned_add(st, w, rel_new, OWN_COPY, tn, NULL, to->bytes, to->hash, false, &index);
            if (!e) e = step_add(w, rel_new, STEP_WRITE, tn, SRC_JOURNAL, source, to->bytes, to->hash, KEEP_JOURNAL, index, owned);
            /* The old name goes, unless the package copies a file there
             * (that copy keeps the old bytes as its original). */
            if (!e && !next_copies(next, rel_old, w->path)) {
                if (!owned) e = step_add(w, rel_old, STEP_DELETE, to, SRC_NONE, NULL, 0, NULL, KEEP_JOURNAL, 0, false);
                else {
                    e = owned_add(st, w, rel_old, OWN_DELETE, to, NULL, 0, NULL, false, &index);
                    if (!e) e = step_add(w, rel_old, STEP_DELETE, to, SRC_NONE, NULL, 0, NULL, KEEP_ORIGINAL, index, true);
                }
            }
            w->taken[kn] = w->taken[ko] = true;
            continue;
        }
        /* An update of the package that made this rename keeps it, with the
         * old name's original. */
        if (owned && have_old && !to->exists && tn->exists) {
            int jn = -1, jo = -1;
            for (unsigned j = 0; j < w->old.count; j++) {
                const struct pack_owned *o = &w->old.item[j];
                if (o->kind == OWN_COPY && rel_equal(o->path, rel_new) && target_is(tn, o->installed_bytes, o->installed_hash)) jn = (int)j;
                if (o->kind == OWN_DELETE && rel_equal(o->path, rel_old)) jo = (int)j;
            }
            if (jn >= 0 && jo >= 0) {
                struct pack_claim c = { .found = true, .owned = w->old.item[jn], .item = (unsigned)jn };
                memcpy(c.dir, previous_dir, strlen(previous_dir) + 1);
                e = owned_add(st, w, rel_new, OWN_COPY, tn, &c, tn->bytes, tn->hash, false, NULL);
                c.owned = w->old.item[jo]; c.item = (unsigned)jo;
                if (!e) e = owned_add(st, w, rel_old, OWN_DELETE, to, &c, 0, NULL, false, NULL);
                w->taken[kn] = w->taken[ko] = true;
                continue;
            }
        }
        pack_log("[sysvc] driver pack RenFiles %s -> %s skipped (old %s, new %s%s)", rel_old, rel_new,
                 to->exists ? "present" : "absent", tn->exists ? "present" : "absent", to->in_use ? ", in use" : "");
    }
    return e;
}
/* An INI record of the next package that edits o's file. */
static bool ini_record(const struct ndp_manifest *next, unsigned i, const char *file, bool class_apply, struct ndp_setup_view *v,
                       char rel[PACK_REL], int *e)
{
    if (!ndp_setup_at(next, i, v)) { *e = -EILSEQ; return false; }
    return v->kind != NDP_SETUP_RENAME && setup_applies(v, class_apply) && !dest_rel(next, v->dirid, v->subdir, v->name, rel) &&
           rel_equal(rel, file);
}
/* One INI file: the previous package's change log undone, the next
 * package's records applied in order, the result planned as one write. */
static int ini_plan_one(struct store *st, struct pack_work *w, struct pack_source_out *o, const struct ndp_manifest *next,
                        const struct pack_target *t, const struct pack_owned *prior, unsigned prior_item, const char *previous_dir,
                        bool class_apply)
{
    char rel[PACK_REL]; int e = 0; struct ndp_setup_view v;
    size_t cap = t->exists ? t->bytes : 0, log_cap = 0, prior_bytes = prior ? prior->original_bytes : 0;
    uint8_t *prior_log = 0;
    if (prior && prior_bytes) {
        char name[16]; uint8_t digest[32]; index_name(name, 'u', prior_item);
        if (!(prior_log = fs_contig_alloc(prior_bytes))) return -ENOMEM;
        e = read_blob(st, previous_dir, name, prior_log, prior_bytes);
        if (!e) { sha256(prior_log, prior_bytes, digest); if (memcmp(digest, prior->original_hash, 32) || !ndp_ini_log_valid(prior_log, prior_bytes)) e = -EILSEQ; }
        if (!e) cap += ndp_ini_undo_room(prior_log, prior_bytes);
    }
    for (unsigned i = 0; !e && next && i < ndp_setup_count(next); i++) {
        if (!ini_record(next, i, o->rel, class_apply, &v, rel, &e)) continue;
        size_t room = ndp_ini_file_room(&v, cap);
        if (!(v.flags & NDP_DEST_CLASS_INSTALL)) log_cap += ndp_ini_log_room(&v, cap);
        if (room > UINT32_MAX - cap) { e = -E2BIG; break; }
        cap += room;
    }
    if (!e && (!(o->data = fs_contig_alloc(cap ? cap : 1)) || (log_cap && !(o->log = fs_contig_alloc(log_cap))))) e = -ENOMEM;
    if (!e) { o->cap = cap ? cap : 1; o->log_cap = log_cap; }
    struct ndp_ini_buffer file = { o->data, 0, cap }, log = { o->log, 0, log_cap };
    if (!e && t->exists) { e = target_path(st, o->rel, w->path); if (!e) e = file_load(&w->bound, w->path, o->data, t->bytes, t->hash); file.bytes = t->bytes; }
    if (!e && prior_log) e = ndp_ini_undo(&file, prior_log, prior_bytes);
    for (unsigned i = 0; !e && next && i < ndp_setup_count(next); i++)
        if (ini_record(next, i, o->rel, class_apply, &v, rel, &e)) e = ndp_ini_apply(&file, &v, (v.flags & NDP_DEST_CLASS_INSTALL) ? NULL : &log);
    if (prior_log) fs_contig_free(prior_log, prior_bytes);
    if (e) return e == -ENOSPC ? -E2BIG : e;
    o->bytes = (uint32_t)file.bytes; sha256(o->data, file.bytes, o->hash); o->log_bytes = log.bytes;
    if (log.bytes) {
        if (w->next.count == PACK_OWNED_MAX) return -ENOSPC;
        unsigned at = w->next.count++;
        struct pack_owned *own = &w->next.item[at];
        memset(own, 0, sizeof(*own)); memcpy(own->path, o->rel, PACK_REL); own->kind = OWN_INI;
        own->installed_bytes = o->bytes; memcpy(own->installed_hash, o->hash, 32);
        own->original_bytes = (uint32_t)log.bytes; sha256(o->log, log.bytes, own->original_hash);
        o->owned = true; o->item = at;
    }
    if (!target_is(t, o->bytes, o->hash) && (t->exists || o->bytes)) {
        char source[16]; index_name(source, 's', w->plan.count);
        o->step = w->plan.count;
        e = step_add(w, o->rel, t->in_use ? STEP_RESTART_WRITE : STEP_WRITE, t, SRC_JOURNAL, source, o->bytes, o->hash,
                     KEEP_JOURNAL, 0, false);
    }
    return e;
}
static int ini_plan(struct store *st, struct pack_work *w, const struct ndp_manifest *next, const struct pack_target *current,
                    bool have_old, const char *previous_dir, bool class_apply)
{
    char rel[PACK_REL]; int e = 0;
    /* Every INI file of the next package's records, then the previous
     * package's, each once. */
    for (unsigned i = 0; !e && next && i < ndp_setup_count(next); i++) {
        struct ndp_setup_view v;
        if (!ndp_setup_at(next, i, &v)) return -EILSEQ;
        if (v.kind == NDP_SETUP_RENAME || !setup_applies(&v, class_apply)) continue;
        e = dest_rel(next, v.dirid, v.subdir, v.name, rel);
        if (!e && next_copies(next, rel, w->path)) {
            pack_log("[sysvc] driver pack UpdateInis on %s, which the package also copies: refused", rel); e = -EINVAL;
        }
        if (!e && !source_out(w, rel)) e = -ENOSPC;
    }
    for (unsigned j = 0; !e && have_old && j < w->old.count; j++)
        if (w->old.item[j].kind == OWN_INI && !source_out(w, w->old.item[j].path)) e = -ENOSPC;
    for (unsigned i = 0; !e && i < w->outs; i++) {
        struct pack_source_out *o = &w->out[i];
        if (o->copy) continue;
        int k = interest(w, o->rel);
        if (k < 0) return k;
        const struct pack_owned *prior = 0; unsigned prior_item = 0;
        for (unsigned j = 0; have_old && j < w->old.count; j++)
            if (w->old.item[j].kind == OWN_INI && rel_equal(w->old.item[j].path, o->rel)) { prior = &w->old.item[j]; prior_item = j; }
        e = ini_plan_one(st, w, o, next, &current[k], prior, prior_item, previous_dir, class_apply);
        w->taken[k] = true;
    }
    return e;
}
static bool plan_required(const struct ndp_manifest *next, const struct ndp_manifest *previous)
{ return (next && ndp_manifest_file_effects(next)) || (previous && ndp_manifest_file_effects(previous)); }
/* Before BEGIN, under the store lock, after complete staging. next is NULL
 * for a removal; previous_dir is the installed directory of the package
 * being replaced or removed (NULL for a fresh install). */
/* fx-ndis round 28 (lead decision 2): class_apply is the REGISTRY
 * participant's decision that the INF's class is not installed yet (NDS_CLASS
 * at SEAL); without it the next package's NDP_DEST_CLASS_INSTALL copies and
 * deletions are skipped, as Windows ignores [ClassInstall32] for an
 * installed class. With it they are planned as unowned steps: the target's
 * previous bytes kept in the journal for rollback, no ownership record, so
 * the package's removal and updates never undo them. */
static int pack_files_prepare(struct store *st, const struct ndp_manifest *next, const char *stage,
                              const struct ndp_manifest *previous, const char *previous_dir, bool class_apply)
{
    st->stops = 0;
    if (!plan_required(next, previous)) return 0;
    int made = entry_path(st, PACK_JOURNAL, 0, st->path);
    if (!made) { made = sysvc_error(vfs_mkdir(&st->t, st->path, 0)); if (!made) st->begin_prepared = true; else if (made == -EEXIST) made = 0; }
    if (made) return made;
    struct pack_work *w = pack_work_new();
    if (!w) return -ENOMEM;
    w->claim = fs_contig_alloc(PACK_STEPS * sizeof(*w->claim));
    w->rel = fs_contig_alloc(PACK_STEPS * sizeof(*w->rel));
    w->out = fs_contig_alloc(PACK_STEPS * sizeof(*w->out));
    struct pack_target *current = fs_contig_alloc(PACK_STEPS * sizeof(*current));
    int e = current && w->claim && w->rel && w->out ? pack_files_bound(st, w) : -ENOMEM;
    if (!e) {
        memset(current, 0, PACK_STEPS * sizeof(*current));
        memset(w->claim, 0, PACK_STEPS * sizeof(*w->claim)); memset(w->rel, 0, PACK_STEPS * sizeof(*w->rel));
    }
    bool have_old = false;
    w->previous_dir = previous_dir;
    if (!e && previous_dir) {
        e = owned_read(st, previous_dir, &w->old);
        if (!e) have_old = true;
        else if (e == -ENOENT && !ndp_manifest_file_effects(previous)) e = 0;
    }
    struct pack_plan *p = &w->plan;
    memcpy(p->magic, "NDP5", 4); p->version = PACK_RECORD_VERSION; p->size = sizeof(*p); p->removing = !next;
    if (next) memcpy(p->next_seal, next->seal, 32);
    if (previous) memcpy(p->previous_seal, previous->seal, 32);
    memcpy(w->next.magic, "NDF1", 4); w->next.version = PACK_RECORD_VERSION; w->next.size = sizeof(w->next);
    if (next) memcpy(w->next.package, next->package, sizeof(w->next.package));
    /* Targets of interest: the next package's copies and deletions, then
     * the previous package's owned targets. */
    unsigned copies = 0;
    for (unsigned i = 0; !e && next && i < next->file_count; i++) if (next->destinations[i].dirid) {
        e = dest_rel(next, next->destinations[i].dirid, next->destinations[i].subdir, ndp_destination_name(next, i), w->path);
        int k = e ? e : interest(w, w->path); if (k < 0) e = k; else copies = w->rels;
    }
    for (unsigned i = 0; !e && next && i < next->delete_count; i++) {
        e = dest_rel(next, next->deletes[i].dirid, next->deletes[i].subdir, next->deletes[i].name, w->path);
        int k = e ? e : interest(w, w->path); if (k < 0) e = k;
    }
    for (unsigned i = 0; !e && have_old && i < w->old.count; i++) { int k = interest(w, w->old.item[i].path); if (k < 0) e = k; }
    /* Round 30: both names of each rename, each INI file. */
    for (unsigned i = 0; !e && next && i < ndp_setup_count(next); i++) {
        struct ndp_setup_view v;
        if (!ndp_setup_at(next, i, &v)) { e = -EILSEQ; break; }
        e = dest_rel(next, v.dirid, v.subdir, v.name, w->path);
        int k = e ? e : interest(w, w->path); if (k < 0) { e = k; break; }
        if (v.kind == NDP_SETUP_RENAME) { e = dest_rel(next, v.dirid, v.subdir, v.field[0], w->path); k = e ? e : interest(w, w->path); if (k < 0) e = k; }
    }
    for (unsigned k = 0; !e && k < w->rels; k++) {
        e = target_path(st, w->rel[k], w->path);
        if (!e) e = file_observe(&w->bound, w->path, st->buffer, &current[k], true);
        int busy = e ? 0 : file_in_use(&w->bound, w->path);
        if (busy < 0) e = busy; else current[k].in_use = busy == 1;
    }
    /* A claim needs an existing target holding the claimant's bytes. */
    bool any = false;
    for (unsigned k = 0; k < w->rels; k++) any |= current[k].exists;
    if (!e && any) e = claims_scan(st, w, current, previous_dir, next ? next->package : NULL);
    /* Copies, in file order. */
    for (unsigned i = 0; !e && next && i < next->file_count; i++) if (next->destinations[i].dirid) {
        const struct ndp_destination *d = &next->destinations[i];
        e = dest_rel(next, d->dirid, d->subdir, ndp_destination_name(next, i), w->path);
        int k = e ? -1 : interest(w, w->path);
        if (k < 0) { if (!e) e = -EINVAL; break; }
        const struct pack_target *t = &current[k];
        struct pack_claim claim = w->claim[k];
        for (unsigned j = 0; have_old && j < w->old.count; j++) {
            const struct pack_owned *o = &w->old.item[j];
            if (o->kind == OWN_COPY && rel_equal(o->path, w->rel[k]) && target_is(t, o->installed_bytes, o->installed_hash)) {
                claim.found = true; memcpy(claim.dir, previous_dir, strlen(previous_dir) + 1); claim.owned = *o; claim.item = j;
            }
        }
        const struct ndp_file *f = &next->files[i];
        const bool class_file = (d->flags & NDP_DEST_CLASS_INSTALL) != 0;
        const uint32_t copyflags = d->flags & ~NDP_DEST_CLASS_INSTALL;
        /* Round 28: a class file is never owned; a target another package
         * owns stays that package's. */
        if (class_file && (!class_apply || w->claim[k].found)) continue;
        if (target_is(t, f->bytes, f->hash)) {
            if (claim.found && !class_file) e = owned_add(st, w, w->rel[k], OWN_COPY, t, &claim, f->bytes, f->hash, false, NULL);
            continue; /* the same bytes: nothing to write */
        }
        struct ndp_copy_target target = { .exists = t->exists, .in_use = t->in_use, .target_versioned = t->versioned,
                                          .target_ms = t->ms, .target_ls = t->ls };
        if (t->exists && !(copyflags & NDP_COPYFLG_NOVERSIONCHECK)) {
            struct pack_target source;
            e = entry_path(st, stage, f->name, w->from);
            if (!e) e = file_observe(&st->t, w->from, st->buffer, &source, true);
            target.source_versioned = source.versioned; target.source_ms = source.ms; target.source_ls = source.ls;
        }
        if (e) break;
        enum ndp_copy_result r = ndp_copy_decide(copyflags, &target);
        if (r == NDP_COPY_REFUSE) { e = -EINVAL; break; }
        if (r == NDP_COPY_KEEP) {
            if (claim.found && !class_file) e = owned_add(st, w, w->rel[k], OWN_COPY, t, &claim, t->bytes, t->hash, false, NULL);
            continue;
        }
        bool restart = r == NDP_COPY_AT_RESTART; unsigned index = 0;
        if (class_file) {
            e = step_add(w, w->rel[k], restart ? STEP_RESTART_WRITE : STEP_WRITE, t, SRC_NEXT, f->name, f->bytes, f->hash,
                         KEEP_JOURNAL, 0, false);
            continue;
        }
        e = owned_add(st, w, w->rel[k], OWN_COPY, t, &claim, f->bytes, f->hash, restart, &index);
        if (!e) e = step_add(w, w->rel[k], restart ? STEP_RESTART_WRITE : STEP_WRITE, t, SRC_NEXT, f->name, f->bytes, f->hash,
                             w->origin[index].target ? KEEP_ORIGINAL : KEEP_JOURNAL, index, true);
    }
    /* Deletions not superseded by a copy of the same target. */
    for (unsigned i = 0; !e && next && i < next->delete_count; i++) {
        const struct ndp_delete *d = &next->deletes[i];
        e = dest_rel(next, d->dirid, d->subdir, d->name, w->path);
        int k = e ? -1 : interest(w, w->path);
        if (k < 0) { if (!e) e = -EINVAL; break; }
        if ((unsigned)k < copies) continue;
        const struct pack_target *t = &current[k];
        /* Round 28: a [ClassInstall32] DelFiles entry: unowned, under the
         * class decision, never restored by the package's removal. */
        if (d->flags & NDP_DEST_CLASS_INSTALL) {
            if (!class_apply || w->claim[k].found) continue;
            enum ndp_delete_result cr = ndp_delete_decide(d->flags & ~NDP_DEST_CLASS_INSTALL, t->exists, t->in_use);
            if (cr == NDP_DELETE_NOW || cr == NDP_DELETE_AT_RESTART)
                e = step_add(w, w->rel[k], cr == NDP_DELETE_AT_RESTART ? STEP_RESTART_DELETE : STEP_DELETE, t, SRC_NONE, NULL, 0, NULL,
                             KEEP_JOURNAL, 0, false);
            continue;
        }
        enum ndp_delete_result r = ndp_delete_decide(d->flags, t->exists, t->in_use);
        if (r != NDP_DELETE_NOW && r != NDP_DELETE_AT_RESTART) {
            /* An update keeps the previous package's deletion and original. */
            for (unsigned j = 0; !e && have_old && !t->exists && j < w->old.count; j++) {
                const struct pack_owned *o = &w->old.item[j];
                if (o->kind != OWN_DELETE || !rel_equal(o->path, w->rel[k])) continue;
                struct pack_claim c = { .found = true, .owned = *o, .item = j };
                memcpy(c.dir, previous_dir, strlen(previous_dir) + 1);
                e = owned_add(st, w, w->rel[k], OWN_DELETE, t, &c, 0, NULL, false, NULL);
            }
            continue;
        }
        bool restart = r == NDP_DELETE_AT_RESTART; unsigned index = 0;
        e = owned_add(st, w, w->rel[k], OWN_DELETE, t, NULL, 0, NULL, restart, &index);
        if (!e) e = step_add(w, w->rel[k], restart ? STEP_RESTART_DELETE : STEP_DELETE, t, SRC_NONE, NULL, 0, NULL,
                             KEEP_ORIGINAL, index, true);
    }
    /* Round 30: renames, then INI files (SetupAPI: files, then INIs). */
    if (!e) e = renames_plan(st, w, next, current, have_old, previous_dir, class_apply);
    if (!e) e = ini_plan(st, w, next, current, have_old, previous_dir, class_apply);
    /* The previous package's targets the next one does not take over. Its
     * originals move back from <previous>.remove when the step applies. */
    for (unsigned j = 0; !e && have_old && j < w->old.count; j++) {
        const struct pack_owned *o = &w->old.item[j];
        int k = interest(w, o->path);
        if (k < 0) { e = k; break; }
        if (o->kind == OWN_INI || w->taken[k]) continue;   /* round 30: planned above */
        bool covered = false;
        /* Round 28: a class file never takes over an owned target. */
        for (unsigned i = 0; next && i < next->file_count && !covered; i++) if (next->destinations[i].dirid &&
            !(next->destinations[i].flags & NDP_DEST_CLASS_INSTALL) &&
            !dest_rel(next, next->destinations[i].dirid, next->destinations[i].subdir, ndp_destination_name(next, i), w->path))
            covered = rel_equal(w->path, o->path);
        for (unsigned i = 0; next && i < next->delete_count && !covered; i++)
            if (!(next->deletes[i].flags & NDP_DEST_CLASS_INSTALL) &&
                !dest_rel(next, next->deletes[i].dirid, next->deletes[i].subdir, next->deletes[i].name, w->path)) covered = rel_equal(w->path, o->path);
        if (covered) continue;
        const struct pack_target *t = &current[k];
        char source[16]; index_name(source, 'o', j);
        int original = o->original ? original_present(st, w, previous_dir, j) : 0;
        if (original < 0) { e = original; break; }
        if (o->kind == OWN_COPY) {
            if (!target_is(t, o->installed_bytes, o->installed_hash) || w->claim[k].found) continue;
            if (original) e = step_add(w, o->path, t->in_use ? STEP_RESTART_WRITE : STEP_WRITE, t, SRC_OLD, source,
                                       o->original_bytes, o->original_hash, KEEP_JOURNAL, j, false);
            else e = step_add(w, o->path, t->in_use ? STEP_RESTART_DELETE : STEP_DELETE, t, SRC_NONE, NULL, 0, NULL,
                              KEEP_JOURNAL, j, false);
        } else if (o->kind == OWN_DELETE && !t->exists && original)
            e = step_add(w, o->path, STEP_WRITE, t, SRC_OLD, source, o->original_bytes, o->original_hash, KEEP_NONE, j, false);
    }
    for (unsigned i = 0; !e && i < w->next.count; i++) if (w->origin[i].adopt) {
        struct pack_target none = { 0 }; char source[16]; index_name(source, 'o', w->origin[i].item);
        e = step_add(w, "", STEP_ADOPT, &none, SRC_OLD, source, 0, NULL, KEEP_NONE, i, true);
    }
    if (!e && next && next->service_delete_count) e = services_resolve(st, w, next, previous_dir);
    /* Each sealed inventory precedes the files it lists, so an interrupted
     * preparation is removed exactly from it (pack_files_cleanup). */
    if (!e && next && ndp_manifest_file_effects(next)) {
        pack_files_seal(&w->next, offsetof(struct pack_owned_file, seal), w->next.seal);
        e = write_new(st, stage, "files.ndp", &w->next, sizeof(w->next));
        if (!e) e = originals_copy(st, w, stage);
        /* Round 30: the INI change logs the record lists. */
        for (unsigned i = 0; !e && i < w->outs; i++) if (w->out[i].owned) {
            char name[16]; index_name(name, 'u', w->out[i].item);
            e = write_new(st, stage, name, w->out[i].log, w->out[i].log_bytes);
        }
    }
    if (!e) {
        pack_files_seal(p, offsetof(struct pack_plan, seal), p->seal);
        e = write_new(st, PACK_JOURNAL, "files.ndp", p, sizeof(*p));
    }
    /* Round 30: the journal sources the plan lists (an edited INI file, a
     * renamed file's bytes copied through the bound table). */
    for (unsigned i = 0; !e && i < w->outs; i++) {
        const struct pack_source_out *o = &w->out[i];
        if (o->step == UINT32_MAX) continue;
        char name[16]; index_name(name, 's', o->step);
        if (!o->copy) { e = write_new(st, PACK_JOURNAL, name, o->data, o->bytes); continue; }
        e = target_path(st, o->rel, w->path);
        if (!e) e = entry_path(st, PACK_JOURNAL, name, w->temp);
        if (!e) e = file_copy(&w->bound, w->path, VFS_DENY_WRITE, &st->t, w->temp, o->bytes, o->hash, st->buffer);
    }
    if (!e) e = pack_barrier(st, "files-prepared");
    if (e) { st->stops = 0; pack_log("[sysvc] driver pack destination files refused package=%s result=%d", next ? next->package : previous ? previous->package : "?", e); }
    fs_contig_free(current, PACK_STEPS * sizeof(*current));
    pack_files_done(w);
    return e;
}
/* The store place of a step's kept target bytes (KEEP_JOURNAL/ORIGINAL). */
static int keep_path(struct store *st, const struct pack_step *s, unsigned n, char out[FS_PATH_BYTES])
{
    char name[16];
    if (s->keep == KEEP_ORIGINAL) { index_name(name, 'o', s->item); return entry_path(st, st->begin.next, name, out); }
    index_name(name, 'b', n); return entry_path(st, PACK_JOURNAL, name, out);
}
/* The previous package's original a SRC_OLD step moves (in <previous>.remove). */
static int old_source(struct store *st, const struct pack_step *s, char out[FS_PATH_BYTES])
{
    char backup[80]; size_t old = strlen(st->begin.previous);
    if (!old) return -EILSEQ;
    memcpy(backup, st->begin.previous, old); memcpy(backup + old, ".remove", 8);
    return entry_path(st, backup, s->source, out);
}
/* The target, still holding exactly the bytes the plan observed, moves
 * aside through the bound table, then into the store. */
static int keep_target(struct store *st, struct pack_work *w, const struct pack_step *s, unsigned n)
{
    struct pack_target t;
    int e = file_observe(&w->bound, w->path, st->buffer, &t, false);
    if (!e && !target_is(&t, s->before_bytes, s->before_hash)) e = -ESTALE; /* changed since preparation */
    if (!e) e = file_move(&w->bound, w->path, w->hold);
    if (!e) e = keep_path(st, s, n, w->keep);
    /* Round 19: from another volume, an exact copy into the store; the
     * aside copy goes only once that copy is committed (recovery restores
     * from whichever complete copy remains). */
    if (!e && rel_remote(st, s->path)) {
        e = file_copy(&st->t, w->hold, VFS_DENY_WRITE, &st->t, w->keep, s->before_bytes, s->before_hash, st->buffer);
        if (!e) e = file_remove(&st->t, w->hold);
    } else if (!e) e = file_move(&st->t, w->hold, w->keep);
    return e;
}
/* After the namespace switch, before COMMIT (BEGIN supplies the package
 * directories). Failure leaves recovery to undo every applied step. */
static int pack_files_apply(struct store *st)
{
    const struct pack_begin *b = &st->begin;
    struct pack_work *w = pack_work_new();
    if (!w) return -ENOMEM;
    int e = plan_read(st, &w->plan);
    if (e == -ENOENT) { pack_files_done(w); return 0; }
    struct pack_plan *p = &w->plan;
    if (!e && (p->removing != b->removing || memcmp(p->next_seal, b->next_seal, 32) || memcmp(p->previous_seal, b->previous_seal, 32))) e = -EILSEQ;
    if (!e && p->count) e = pack_files_bound(st, w);
    for (unsigned i = 0; !e && i < p->count; i++) {
        const struct pack_step *s = &p->step[i];
        bool write = s->action == STEP_WRITE || s->action == STEP_RESTART_WRITE;
        if (s->action == STEP_ADOPT) {
            char name[16]; index_name(name, 'o', s->item);
            e = old_source(st, s, w->from);
            if (!e) e = entry_path(st, b->next, name, w->keep);
            if (!e) e = file_move(&st->t, w->from, w->keep);
            continue;
        }
        e = target_path(st, s->path, w->path);
        if (!e) e = beside_path(w->path, p->seal, i, ".tmp", w->temp);
        if (!e) e = beside_path(w->path, p->seal, i, ".old", w->hold);
        if (!e && write) e = make_parents(&w->bound, w->path);
        if (!e && write && (s->source_kind == SRC_NEXT || s->source_kind == SRC_JOURNAL)) {
            e = entry_path(st, s->source_kind == SRC_JOURNAL ? PACK_JOURNAL : b->next, s->source, w->from);
            if (!e) e = file_remove(&w->bound, w->temp);
            if (!e) e = file_copy(&st->t, w->from, VFS_DENY_WRITE, &w->bound, w->temp, s->after_bytes, s->after_hash, st->buffer);
        } else if (!e && write) {
            /* A previous original moves back: no copy (round 12); to another
             * volume (round 19) a copy, the source staying until COMMIT. */
            e = old_source(st, s, w->from);
            if (!e) e = directory_writable(&w->bound, w->temp);
            if (!e && rel_remote(st, s->path))
                e = file_copy(&st->t, w->from, VFS_DENY_WRITE, &w->bound, w->temp, s->after_bytes, s->after_hash, st->buffer);
            else if (!e) e = file_move(&st->t, w->from, w->temp);
        }
        if (!e && (s->action == STEP_WRITE || s->action == STEP_DELETE) && s->keep) e = keep_target(st, w, s, i);
        /* The rename refuses a target created since preparation (EEXIST). */
        if (!e && s->action == STEP_WRITE) { e = file_move(&w->bound, w->temp, w->path); if (e == -EEXIST) e = -ESTALE; }
        if (!e && s->action == STEP_RESTART_DELETE) e = directory_writable(&w->bound, w->temp);
        if (!e && (s->action == STEP_RESTART_WRITE || s->action == STEP_RESTART_DELETE)) {
            struct pack_pending *q = &w->pending; memset(q, 0, sizeof(*q));
            memcpy(q->magic, "NDQ1", 4); q->version = PACK_RECORD_VERSION; q->size = sizeof(*q); q->action = s->action;
            memcpy(q->path, s->path, PACK_REL);
            const char *leaf = last_slash(w->temp); memcpy(q->temp, leaf + 1, strlen(leaf + 1) + 1);
            q->after_bytes = s->after_bytes; memcpy(q->after_hash, s->after_hash, 32);
            if (s->next_owned && b->next[0]) {
                q->owned = 1; memcpy(q->owner, b->next, 64); memcpy(q->owner_seal, b->next_seal, 32);
                q->keep = s->keep == KEEP_ORIGINAL; q->item = s->item;
            }
            pack_files_seal(q, offsetof(struct pack_pending, seal), q->seal);
            char name[16]; hex8(name, p->seal, i); memcpy(name + 10, ".ndp", 5);
            e = entry_path(st, PACK_PENDING, 0, w->from);
            if (!e) { e = vfs_mkdir(&st->t, w->from, 0); e = e == -FS_EEXIST ? 0 : sysvc_error(e); }
            if (!e) e = remove_entry(st, PACK_PENDING, name);
            if (!e) e = write_new(st, PACK_PENDING, name, q, sizeof(*q));
        }
    }
    /* DelService: the marker that deletes another package's service. With
     * SPSVCINST_STOPSERVICE its running host is stopped after COMMIT
     * (round 12 decision 1, sysvc_pack_ops.stop). */
    for (unsigned i = 0; !e && i < p->services; i++) {
        const struct pack_service *v = &p->service[i];
        if (v->existing) { pack_log("[sysvc] driver pack DelService service=%s package=%s: already deleted", v->service, v->package); continue; }
        struct ndp_deleted_marker *d = &w->marker; memset(d, 0, sizeof(*d));
        memcpy(d->magic, "NDS1", 4); d->version = 1; d->size = sizeof(*d); d->flags = v->flags;
        memcpy(d->by, b->next, sizeof(d->by)); memcpy(d->service, v->service, sizeof(d->service));
        memcpy(d->event_type, v->event_type, sizeof(d->event_type)); memcpy(d->event_name, v->event_name, sizeof(d->event_name));
        memcpy(d->plan_seal, p->seal, 32); pack_files_seal(d, offsetof(struct ndp_deleted_marker, seal), d->seal);
        e = write_new(st, v->package, "deleted.ndp", d, sizeof(*d));
        if (!e) pack_log("[sysvc] driver pack DelService service=%s package=%s by=%s flags=0x%x", v->service, v->package, b->next, v->flags);
    }
    if (!e && (p->count || p->services)) e = pack_barrier(st, "files-applied");
    pack_files_done(w);
    return e;
}
/* Undo a step's new bytes at the target: the next package's copy is
 * deleted; a previous original moves back to <previous>.remove. */
static int undo_ours(struct store *st, struct pack_work *w, const struct pack_step *s, const char *path)
{
    if (s->source_kind != SRC_OLD) return file_remove(&st->t, path);
    int e = old_source(st, s, w->from);
    int there = e ? e : file_present(&st->t, w->from);
    if (there < 0) return there;
    if (there) return file_remove(&st->t, path);
    if (!rel_remote(st, s->path)) return file_move(&st->t, path, w->from);
    e = file_copy(&st->t, path, VFS_DENY_WRITE, &st->t, w->from, s->after_bytes, s->after_hash, st->buffer);
    return e ? e : file_remove(&st->t, path);
}
/* Recovery. Before COMMIT every step is reversed (last first), each by
 * renames it can repeat after an interruption: the new bytes leave the
 * target, then the kept target (beside it, or in the store) moves back. A
 * foreign change is kept; restart records of this plan are withdrawn.
 * After COMMIT nothing remains to do. */
static int pack_files_recover(struct store *st, bool commit, const struct ndp_manifest *next, const struct ndp_manifest *previous)
{
    if (commit) return 0;
    struct pack_work *w = pack_work_new();
    if (!w) return -ENOMEM;
    const struct pack_begin *b = &st->begin;
    int e = plan_read(st, &w->plan);
    if (e == -ENOENT) { pack_files_done(w); return plan_required(next, previous) ? -EILSEQ : 0; }
    struct pack_plan *p = &w->plan;
    if (!e && (p->removing != b->removing || memcmp(p->next_seal, b->next_seal, 32) || memcmp(p->previous_seal, b->previous_seal, 32))) e = -EILSEQ;
    for (unsigned n = p->count; !e && n--;) {
        const struct pack_step *s = &p->step[n];
        bool write = s->action == STEP_WRITE || s->action == STEP_RESTART_WRITE;
        if (s->action == STEP_ADOPT) {
            char name[16]; index_name(name, 'o', s->item);
            e = old_source(st, s, w->from);
            if (!e) e = entry_path(st, b->next, name, w->keep);
            int adopted = e ? e : file_present(&st->t, w->keep), back = adopted > 0 ? file_present(&st->t, w->from) : 0;
            if (adopted < 0 || back < 0) e = adopted < 0 ? adopted : back;
            else if (adopted && !back) e = file_move(&st->t, w->keep, w->from);
            continue;
        }
        e = target_path(st, s->path, w->path);
        if (!e) e = beside_path(w->path, p->seal, n, ".tmp", w->temp);
        if (!e) e = beside_path(w->path, p->seal, n, ".old", w->hold);
        int temp = e ? e : write ? file_present(&st->t, w->temp) : 0;
        if (temp < 0) e = temp;
        else if (temp) e = undo_ours(st, w, s, w->temp);
        if (!e && (s->action == STEP_RESTART_WRITE || s->action == STEP_RESTART_DELETE)) {
            char name[16]; hex8(name, p->seal, n); memcpy(name + 10, ".ndp", 5);
            e = remove_entry(st, PACK_PENDING, name);
            continue;
        }
        if (e) break;
        /* Where the target's previous bytes are now, if anywhere. */
        int held = s->keep ? file_present(&st->t, w->hold) : 0, kept = 0;
        if (held < 0) { e = held; break; }
        /* Round 19: on another volume the aside copy may be one an
         * interrupted restore was writing; only a complete one counts while
         * the store still holds the bytes. */
        if (held && rel_remote(st, s->path)) {
            struct pack_target h;
            e = file_observe(&st->t, w->hold, st->buffer, &h, false);
            if (!e && !target_is(&h, s->before_bytes, s->before_hash)) {
                e = keep_path(st, s, n, w->keep);
                int k = e ? e : file_present(&st->t, w->keep);
                if (k < 0) e = k;
                else if (k) { e = file_remove(&st->t, w->hold); held = 0; }
            }
            if (e) break;
        }
        if (!held && s->keep) {
            e = keep_path(st, s, n, w->keep);
            kept = e ? e : file_present(&st->t, w->keep);
            if (kept < 0) { e = kept; break; }
        }
        struct pack_target t;
        e = file_observe(&st->t, w->path, st->buffer, &t, false);
        if (e) break;
        bool ours = s->action == STEP_WRITE && target_is(&t, s->after_bytes, s->after_hash);
        if (!held && !kept) { if (ours) e = undo_ours(st, w, s, w->path); continue; }
        if (t.exists && !ours) { if (held) e = file_remove(&st->t, w->hold); continue; } /* a foreign change wins */
        if (ours) e = undo_ours(st, w, s, w->path);
        if (!e && !held && rel_remote(st, s->path)) {
            /* Round 19: the store's copy goes back beside the target first
             * (same volume), then renamed over it; the store copy last. */
            e = file_copy(&st->t, w->keep, VFS_DENY_WRITE, &st->t, w->hold, s->before_bytes, s->before_hash, st->buffer);
            if (!e) e = file_move(&st->t, w->hold, w->path);
            if (!e) e = file_remove(&st->t, w->keep);
        } else if (!e) e = file_move(&st->t, held ? w->hold : w->keep, w->path);
    }
    for (unsigned i = p->services; !e && i--;) {
        const struct pack_service *v = &p->service[i];
        if (v->existing) continue;
        int r = read_blob(st, v->package, "deleted.ndp", &w->marker, sizeof(w->marker));
        if (r == -ENOENT || r == -EINVAL) continue; /* absent, or not this plan's record */
        if (r) { e = r; break; }
        if (!memcmp(w->marker.plan_seal, p->seal, 32)) e = remove_entry(st, v->package, "deleted.ndp");
    }
    if (!e && (p->count || p->services)) e = pack_barrier(st, "files-restored");
    pack_files_done(w);
    return e;
}
/* One version-2 restart record. -EILSEQ: unreadable. */
static int pending_read(struct store *st, struct pack_work *w, const char *name)
{
    struct pack_pending *q = &w->pending; uint8_t seal[32];
    int e = read_blob(st, PACK_PENDING, name, q, sizeof(*q));
    if (e == -EINVAL) e = -EILSEQ;
    if (!e) {
        pack_files_seal(q, offsetof(struct pack_pending, seal), seal);
        if (memcmp(q->magic, "NDQ1", 4) || q->version != PACK_RECORD_VERSION || q->size != sizeof(*q) || memcmp(seal, q->seal, 32) ||
            !has_nul(q->path, sizeof(q->path)) || q->keep > 1 || (q->keep && (!q->owned || q->item >= PACK_OWNED_MAX))) e = -EILSEQ;
    }
    if (!e && (!terminated_name(q->owner) || !has_nul(q->temp, sizeof(q->temp)) ||
               (q->action != STEP_RESTART_WRITE && q->action != STEP_RESTART_DELETE))) e = -EILSEQ;
    return e;
}
/* keep: the replaced target becomes the owner's original oNN.ndp when it
 * still holds exactly the recorded original; otherwise it is replaced as
 * Windows replaces it, and logged. */
static int pending_keep(struct store *st, struct pack_work *w, const struct pack_pending *q)
{
    struct pack_target t;
    int e = file_observe(&st->t, w->path, st->buffer, &t, false);
    if (e || !t.exists) return e;
    e = owned_read(st, q->owner, &w->other);
    if (e == -ENOENT || e == -EILSEQ) e = 0;
    else if (!e && q->item < w->other.count && w->other.item[q->item].original &&
             target_is(&t, w->other.item[q->item].original_bytes, w->other.item[q->item].original_hash)) {
        char name[16]; index_name(name, 'o', q->item);
        e = entry_path(st, q->owner, name, w->keep);
        int there = e ? e : file_present(&st->t, w->keep);
        if (there < 0) return there;
        const struct pack_owned *o = &w->other.item[q->item];
        if (rel_remote(st, q->path)) {
            /* Round 19: another volume's original is copied into the store
             * (the restart then replaces the target); an incomplete copy an
             * interrupted boot left is written again. */
            if (there) {
                struct pack_target k;
                e = file_observe(&st->t, w->keep, st->buffer, &k, false);
                if (e || target_is(&k, o->original_bytes, o->original_hash)) return e;
                if ((e = file_remove(&st->t, w->keep))) return e;
            }
            return file_copy(&st->t, w->path, VFS_DENY_WRITE, &st->t, w->keep, o->original_bytes, o->original_hash, st->buffer);
        }
        if (!there) return file_move(&st->t, w->path, w->keep);
    }
    if (!e) pack_log("[sysvc] driver pack restart path=%s: the target changed since installation; replaced without keeping it", q->path);
    return e;
}
/* Restart operations, once per boot, before any driver host starts: those
 * of an owner that is no longer installed (removed or updated since) are
 * dropped with their temporary file; a target still in use waits again. */
static bool pending_consumed;
static int pack_files_pending(struct store *st)
{
    if (pending_consumed) return 0;
    int present = directory_present(st, PACK_PENDING);
    if (present <= 0) { if (!present) pending_consumed = true; return present; }
    struct pack_work *w = pack_work_new();
    if (!w) return -ENOMEM;
    char (*names)[16] = w->names;
    unsigned count = 0, kept = 0;
    int e = entry_path(st, PACK_PENDING, "*.ndp", w->path);
    if (!e) e = vfs_find_first(&st->t, w->path, FAT_ATTR_HIDDEN | FAT_ATTR_SYSTEM, &w->find, &w->entry);
    while (!e) {
        if (!(w->entry.attr & FAT_ATTR_DIR) && strlen(w->entry.name) == 14 && count < PACK_PENDING_MAX)
            memcpy(names[count++], w->entry.name, 15);
        e = vfs_find_next(&st->t, &w->find, &w->entry);
    }
    e = e == -FS_ENOENT || e == -FS_ENOTDIR ? 0 : sysvc_error(e);
    for (unsigned i = 0; !e && i < count; i++) {
        struct pack_pending *q = &w->pending;
        int r = pending_read(st, w, names[i]);
        if (r == -EILSEQ || r == -EINVAL) { pack_log("[sysvc] driver pack restart record %s unreadable; kept", names[i]); kept++; continue; }
        if (r) { e = r; break; }
        bool live = !q->owned;
        if (q->owned) {
            int m = read_record(st, q->owner, "manifest.ndp", &st->observed);
            live = !m && !memcmp(st->observed.m->seal, q->owner_seal, 32);
            if (m && m != -ENOENT && m != -EINVAL) { e = m; break; }
        }
        e = target_path(st, q->path, w->path);
        if (!e) {
            const char *slash = last_slash(w->path); size_t dir = (size_t)(slash - w->path) + 1, n = strlen(q->temp);
            if (dir + n + 1 > FS_PATH_BYTES) e = -ENAMETOOLONG;
            else { memcpy(w->temp, w->path, dir); memcpy(w->temp + dir, q->temp, n + 1); }
        }
        if (e) break;
        if (live) {
            int busy = file_in_use(&st->t, w->path);
            if (busy) { kept++; if (busy < 0) pack_log("[sysvc] driver pack restart target unavailable path=%s result=%d", q->path, busy); continue; }
            struct pack_target t;
            if (q->action == STEP_RESTART_WRITE) {
                e = file_observe(&st->t, w->temp, st->buffer, &t, false);
                if (!e && !target_is(&t, q->after_bytes, q->after_hash)) {
                    pack_log("[sysvc] driver pack restart file changed path=%s; dropped", q->path); live = false;
                }
            }
            if (!e && live && q->keep) e = pending_keep(st, w, q);
            if (!e && live) e = q->action == STEP_RESTART_WRITE ? file_replace(&st->t, w->temp, w->path) : file_remove(&st->t, w->path);
            if (e) break;
            if (live) pack_log("[sysvc] driver pack restart %s path=%s", q->action == STEP_RESTART_WRITE ? "replaced" : "deleted", q->path);
        }
        if (!live) e = file_remove(&st->t, w->temp);
        if (!e) e = remove_entry(st, PACK_PENDING, names[i]);
    }
    if (!e && !kept) {
        e = entry_path(st, PACK_PENDING, 0, w->path);
        if (!e) { e = vfs_rmdir(&st->t, w->path); e = e == -FS_ENOENT || e == -FS_ENOTDIR || e == -FS_ENOTEMPTY ? 0 : sysvc_error(e); }
    }
    if (!e) e = pack_barrier(st, "files-restart");
    if (!e) pending_consumed = true;
    pack_files_done(w);
    return e;
}
#ifdef FS_HOST
/* Host fixtures: the next sysvc_pack_recover behaves as the first of a boot. */
void sysvc_pack_test_reboot(void) { pending_consumed = false; }
#endif
/* Round 12 decision 1: SPSVCINST_STOPSERVICE as SetupAPI's DelService
 * issues it (ControlService SERVICE_CONTROL_STOP, its result not failing
 * the installation), after COMMIT, for each deleted service's adapter. */
static void pack_services_stop(struct store *st, const struct sysvc_pack_ops *ops)
{
    for (unsigned i = 0; i < st->stops; i++) {
        int r = ops && ops->stop ? ops->stop(ops->ctx, &st->stop[i].device) : -ENOSYS;
        pack_log("[sysvc] driver pack DelService service=%s package=%s stop: %s (result=%d)", st->stop[i].service, st->stop[i].package,
                 r == 0 ? "stopped" : r == 1 ? "not active" : "failed", r);
    }
    st->stops = 0;
}
/* ---- end fx-ndis round 11/12 file effects ---- */

/* ---- fx-ndis round 33 (lead decision 2): a network component leaves the
 * running hosts before its files are deleted. Windows removes a network
 * component in this order: the binding engine unbinds it (ProtocolUnbind-
 * Adapter for each binding, NDIS: "Removing a NIC"/"Removing Network
 * Components"), its service is stopped (SERVICE_CONTROL_STOP; INF DelService
 * with SPSVCINST_STOPSERVICE, 0x200: "stop the service before deleting it"),
 * so the driver's ProtocolUnload and DriverUnload run and its image unloads,
 * and only then is its INF's remove section processed (DelFiles, DelReg,
 * DelService) and its keys deleted (INetCfgComponentControl::ApplyRegistry-
 * Changes after INetCfgComponentSetup::Removing). The release therefore runs
 * after the transaction's preparation (nothing durable has changed yet on
 * the direct path; on the registry path after BEGIN and the APPLY checks,
 * before the ownership publication and the first file step) and before any
 * file is deleted. It is runtime state only: a failure before COMMIT, or a
 * crash before it, leaves the package installed and the component is loaded
 * again (the hosts compare their components with the installed packages
 * after the transaction: ndis_installed_release_end; after a crash, at the
 * next start), as Windows' binding engine rebinds a component whose removal
 * did not complete. A refused release (a component in transition) refuses
 * the transaction before any change. The leaving component's last written
 * values (NdisWriteConfiguration, kept on Windows in its service key) are
 * handed back while this transaction holds the store: written to the leaving
 * package's own record (it keeps them if the transaction rolls back) and,
 * for an update, carried to the staged package (round 22 decision 4). ---- */
struct release_keep { struct store *st; const struct ndp_manifest *leaving, *arriving; const char *directory; bool stage; unsigned kept; };
static int release_keep(void *ctx, const void *record, size_t bytes)
{
    struct release_keep *k = ctx; struct store *st = k->st;
    if (!record || !k->leaving || !k->directory || bytes < NDIS_CONFIG_HEADER + 32 || bytes > NDIS_CONFIG_RECORD_MAX ||
        !ndis_config_decode(record, bytes, k->leaving->seal, 0, 0, 0)) return -EINVAL;
    int e = remove_entry(st, k->directory, PACK_CONFIG_NEXT);
    if (!e) e = write_new(st, k->directory, PACK_CONFIG_NEXT, record, bytes);
    if (!e) e = pack_barrier(st, "release-config-written");
    if (!e) {
        char target[FS_PATH_BYTES];
        e = entry_path(st, k->directory, PACK_CONFIG, target);
        if (!e) e = entry_path(st, k->directory, PACK_CONFIG_NEXT, st->path);
        if (!e) e = file_replace(&st->t, st->path, target);
    }
    if (!e && k->arriving && k->stage) {
        uint8_t *copy = fs_contig_alloc(bytes);
        if (!copy) return -ENOMEM;
        memcpy(copy, record, bytes);
        e = ndis_config_reseal(copy, bytes, k->leaving->seal, k->arriving->seal) ? 0 : -EILSEQ;
        if (!e) e = remove_entry(st, st->stage, PACK_CONFIG);
        if (!e) e = write_new(st, st->stage, PACK_CONFIG, copy, bytes);
        fs_contig_free(copy, bytes);
    }
    if (!e) e = pack_barrier(st, "release-config-kept");
    if (!e) k->kept++;
    return e;
}
/* The staged config.ndp (if any) bound from one seal of the staged package
 * to the seal its ownership binding gave it. */
static int stage_config_rebind(struct store *st, const uint8_t from[32], const uint8_t to[32])
{
    struct fat_entry entry;
    int e = entry_path(st, st->stage, PACK_CONFIG, st->path);
    if (!e) e = sysvc_error(vfs_stat(&st->t, st->path, &entry));
    if (e == -FS_ENOENT || e == -FS_ENOTDIR || e == -ENOENT || e == -ENOTDIR) return 0;
    if (e) return e;
    if (entry.size < NDIS_CONFIG_HEADER + 32 || entry.size > NDIS_CONFIG_RECORD_MAX) return -EILSEQ;
    uint8_t *record = fs_contig_alloc(entry.size);
    if (!record) return -ENOMEM;
    size_t bytes = 0;
    e = config_read(st, st->stage, PACK_CONFIG, record, entry.size, &bytes);
    if (!e) e = ndis_config_reseal(record, bytes, from, to) ? 0 : -EILSEQ;
    if (!e) e = remove_entry(st, st->stage, PACK_CONFIG);
    if (!e) e = write_new(st, st->stage, PACK_CONFIG, record, bytes);
    fs_contig_free(record, entry.size);
    return e;
}
/* directory: the leaving package's folder (its name before any rename);
 * stage: the arriving package is staged in st->stage. */
static int component_release(struct store *st, const struct sysvc_pack_ops *ops, const struct ndp_manifest *leaving,
                        const char *directory, const struct ndp_manifest *arriving, bool stage)
{
    if (!ops->release || (!(leaving && ndp_root_kind(leaving->tail.kind)) && !(arriving && ndp_root_kind(arriving->tail.kind))))
        return 0;
    struct release_keep k = { st, leaving, arriving, directory, stage, 0 };
    int r = ops->release(ops->ctx, leaving, arriving, leaving && directory ? release_keep : NULL, &k);
    pack_log("[sysvc] driver pack release leaving=%s arriving=%s result=%d values-kept=%u", leaving ? leaving->package : "-",
             arriving ? arriving->package : "-", r, k.kept);
    return r < 0 ? r : r == SYSVC_PACK_RESTART ? SYSVC_PACK_RESTART : 0;
}

struct pack_source { struct ciuki_file *file;int error; };
static void *pack_alloc(void *ctx,uint32_t bytes)
{ (void)ctx;return fs_contig_alloc(bytes); }
static void pack_release(void *ctx,void *memory,uint32_t bytes)
{ (void)ctx;fs_contig_free(memory,bytes); }
static int pack_read(void *ctx,uint32_t offset,void *data,uint32_t bytes)
{
    struct pack_source *s=ctx;int e=s->file->read?s->file->read(s->file->cookie,offset,data,bytes):-EIO;
    if(e) s->error=e<0?e:-EIO;return e;
}
struct pack_sink { struct store *store;int fd,error;struct sha256_ctx hash; };
static int pack_write(void *ctx,const void *data,uint32_t bytes)
{
    struct pack_sink *s=ctx;size_t done=0;
    int e=sysvc_error(vfs_write(&s->store->t,s->fd,data,bytes,&done));
    if(!e && done!=bytes) e=-EIO;
    if(!e) sha256_update(&s->hash,data,bytes);else s->error=e;
    return e;
}
/* The caller's ordinary/SZDD/KWAJ/CAB source into the stage, hashed as written. */
static int copy_in(struct store *st, const struct sysvc_pack_ops *ops, const char *source, const struct ndp_file *file)
{
    struct ciuki_file in;
    char archive[192];const char *member;
    if(ciuki_pack_source_path(source,archive,&member)<0) return -EINVAL;
    int e = ops->open(ops->ctx, archive, &in);
    if (e) return e < 0 ? e : -EIO;
    struct ciuki_pack_stream *stream=fs_contig_alloc(sizeof(*stream));
    if(!stream) { if(in.close) in.close(in.cookie);return -ENOMEM; }
    struct pack_source input={.file=&in};
    /* Rounds 16/17: no package file has a size bound (ndp_file_limit). */
    if(ciuki_pack_stream_init_limit(stream,in.bytes,pack_read,&input,member,pack_alloc,pack_release,NULL,ndp_file_limit(file->name)) ||
       stream->bytes!=file->bytes) {
        fs_contig_free(stream,sizeof(*stream));if(in.close) in.close(in.cookie);return input.error?input.error:-EINVAL;
    }
    e = entry_path(st, st->stage, file->name, st->path);
    int fd = e ? e : vfs_open(&st->t, st->path, VFS_WRITE | VFS_CREATE | VFS_EXCLUSIVE, VFS_DENY_ALL, 0);
    if (fd < 0) { fs_contig_free(stream,sizeof(*stream));if (in.close) in.close(in.cookie); return sysvc_error(fd); }
    struct pack_sink sink={.store=st,.fd=fd};uint8_t digest[32];sha256_init(&sink.hash);
    e=ciuki_pack_stream_copy(stream,pack_write,&sink)?(input.error?input.error:sink.error?sink.error:-EILSEQ):0;
    fs_contig_free(stream,sizeof(*stream));
    if (in.close) in.close(in.cookie);
    sha256_final(&sink.hash, digest);
    if (!e && memcmp(digest, file->hash, 32)) e = -EILSEQ;
    if (!e) e = sysvc_error(vfs_commit(&st->t, fd));
    int closed = sysvc_error(vfs_close(&st->t, fd));
    return e ? e : closed;
}
static bool source_valid(const char *s)
{
    size_t n = 0;
    while (n < CIUKI_DRIVER_PACK_SOURCE_BYTES && s[n]) n++;
    return n < CIUKI_DRIVER_PACK_SOURCE_BYTES && ndp_source_relative(s); /* round 19: Windows long names */
}
/* fx-ndis round 15 (lead decision 3): a new installation is a native record
 * of the current format; installed records of older versions stay readable
 * (converted by read_record), never installed again. */
static bool pack_current(const struct ndp_manifest *m)
{ return m->version == NDP_VERSION && !m->origin.version; }
static int stage_build(struct store *st, const struct sysvc_pack_ops *ops, const struct ndp_manifest *m,
                       const char (*sources)[192], const char *previous, const struct ndp_manifest *old)
{
    int e = write_new(st, st->stage, "transaction.ndp", m, m->size);
    for (unsigned i = 0; !e && i < m->file_count; i++) e = copy_in(st, ops, sources[i], &m->files[i]);
    /* registry.ndp: the tail's value records and pool (a new package is a
     * native v9 record, pack_current). */
    if (!e) e = write_new(st, st->stage, "registry.ndp",ndp_registry_tail(m),ndp_registry_bytes(m));
    if (!e) e = write_new(st, st->stage, "manifest.ndp", m, m->size);
    if (!e) e = verify_directory(st, st->stage, m);
    /* fx-ndis round 22: an update carries the written configuration. */
    if (!e) e = config_carry(st, previous, old, m);
    return e ? e : pack_barrier(st, "stage-verified");
}
/* The final folder's place: absent, or an empty folder an interrupted
 * removal left (rmdir never removes a file, so any other occupant stays). */
static int final_free(struct store *st)
{
    struct fat_entry entry;
    int e = vfs_stat(&st->t, st->final_path, &entry);
    if (e == -FS_ENOENT || e == -FS_ENOTDIR) return 0;
    if (e) return sysvc_error(e);
    return (entry.attr & FAT_ATTR_DIR) && !vfs_rmdir(&st->t, st->final_path) ? 0 : -EEXIST;
}
/* A stage this service left for the same sealed plan, never published. */
static int stage_free(struct store *st, const struct ndp_manifest *m)
{
    struct fat_entry entry;
    int e = vfs_stat(&st->t, st->stage_path, &entry);
    if (e == -FS_ENOENT || e == -FS_ENOTDIR) return 0;
    if (e) return sysvc_error(e);
    bool same = !read_record(st, st->stage, "transaction.ndp", &st->scratch) && !memcmp(st->scratch.m->seal, m->seal, 32) &&
                !cleanup(st, st->stage, st->scratch.m);
    return same ? 0 : -EBUSY;
}
/* fx-ndis round 32 (agent H, F's decision 1): the busy test of a package:
 * a devnode bus package asks about its devnode alone (sysvc.h busy_devnode). */
static int package_busy(const struct sysvc_pack_ops *ops, const struct ndp_device *d, const struct ndp_manifest *m)
{
    if (ops->busy_devnode && m && ndp_child_bus(m->tail.kind, m->hardware_id)) return ops->busy_devnode(ops->ctx, d, m->hardware_id);
    return ops->busy(ops->ctx, d);
}
int sysvc_pack_install(struct security_subject *s, const struct sysvc_pack_ops *ops, const struct ndp_manifest *m,
                       const char (*sources)[192], char reason[SYSVC_REASON])
{
    const struct ciuki_credential *c = s ? security_subject_credential(s) : 0;
    reason_set(reason, "");
    if (!sysvc_admin(s)) { reason_set(reason, "You must be an administrator to install driver packages."); return -EPERM; }
    if (!ops || !ops->open || !ops->present || !ops->busy || !ops->qualified || !m || !sources ||
        !ndp_manifest_valid(m) || !pack_current(m) || equal(m->package, PACK_JOURNAL) || equal(m->package, PACK_LOCK) ||
        strncmp(m->reason, m->enabled ? NDP_QUALIFIED : NDP_DISABLED, sizeof(m->reason))) {
        reason_set(reason, "Invalid or unauthorized package plan."); return -EINVAL;
    }
    if (!ndp_manifest_local_only(m)) {
        reason_set(reason, "Global registry effects require the SYSTEM registry transaction participant.");
        return -EOPNOTSUPP;
    }
    for (unsigned i = 0; i < m->file_count; i++)
        if (!source_valid(sources[i])) { reason_set(reason, "Unsafe source path in package plan."); return -EINVAL; }
    if (ops->present(ops->ctx, &m->device) != 1) {
        reason_set(reason, "Device changed or is quarantined. Refresh the inventory."); return -EBUSY;
    }
    if (m->enabled && (ops->qualified(ops->ctx, &m->device, m->files[m->binary].hash, m->seal) != 1 ||
                       package_busy(ops, &m->device, m) != 0)) {
        reason_set(reason, "Device eligibility changed or the driver host is busy. Select the package again."); return -EBUSY;
    }
    struct store *st;
    enum found found;
    int e = store_open(&st);
    /* The store lives under /System, which belongs to the installed OS. */
    if (!e) { e = sysvc_error(vfs_mkdir(&st->t, st->root, 0)); if (e == -EEXIST) e = 0; }
    if (e) { reason_set(reason, "The system driver store is unavailable."); goto done; }
    if (!(e = store_lock(st))) e = journal_recover(st);
    if (e) { reason_set(reason, "Driver package recovery must finish before another installation."); goto done; }
    const unsigned group = package_group(m->tail.kind, m->hardware_id);
    e = find_package_group(st, &m->device, group, group_keyed(group) ? m->hardware_id : NULL, &found);
    if (e) { reason_set(reason, "The installed packages could not be read."); goto done; }
    if (found == FOUND_REMOVING && cleanup(st, st->found, st->scratch.m)) {
        reason_set(reason, "An earlier removal needs to finish; remove the package again."); e = -EBUSY; goto done;
    }
    bool replacing = found == FOUND_INSTALLED;
    if(replacing && !ndp_manifest_local_only(st->scratch.m)) {
        reason_set(reason,"Updating owned registry effects requires the SYSTEM registry transaction participant.");
        e=-EOPNOTSUPP;goto done;
    }
    char previous[64] = "", backup[64] = "";
    if (replacing) {
        if (package_busy(ops, &m->device, m) != 0) {
            reason_set(reason, "Disable the adapter before updating its driver."); e = -EBUSY; goto done;
        }
        if ((e = record_set(&st->previous, st->scratch.m))) goto done;
        size_t old = strlen(st->found);
        if (old + 7 >= sizeof(backup)) { e = -ENAMETOOLONG; goto done; }
        memcpy(previous, st->found, old + 1); memcpy(backup, previous, old); memcpy(backup + old, ".remove", 8);
        e = directory_present(st, backup);
        if (e > 0) e = -EEXIST;
        if (e) goto done;
    }
    size_t n = strlen(m->package);
    memcpy(st->stage, m->package, n); memcpy(st->stage + n, ".stage", 7);
    e = entry_path(st, m->package, 0, st->final_path);
    if (!e) e = entry_path(st, st->stage, 0, st->stage_path);
    if (!e && (!replacing || strncmp(previous, m->package, sizeof(previous))) && (e = final_free(st))) { reason_set(reason, "The package directory already exists; no files were replaced."); goto done; }
    if (!e && (e = stage_free(st, m))) { reason_set(reason, "An incomplete staging directory needs review before retry."); goto done; }
    if (!e) e = sysvc_error(vfs_mkdir(&st->t, st->stage_path, 0));
    if (e) { reason_set(reason, "Staging directory is unavailable; no installed package changed."); goto done; }
    e = stage_build(st, ops, m, sources, replacing ? previous : NULL, replacing ? st->previous.m : NULL);
    if (e) {
        if (cleanup(st, st->stage, m)) reason_set(reason, "Install failed; staging cleanup needs retry. No manifest was committed.");
        else reason_set(reason, e == -EILSEQ || e == -EINVAL ? "A package file does not match its manifest; no installed package changed." :
                        "Install failed and was rolled back; no installed package changed.");
        goto done;
    }
    /* Staging can sleep for disk I/O. A legacy catalogue reader might have
     * started just before this request created its first store lock. Recheck
     * observations under that lock before displacing any installed owner. */
    if (ops->present(ops->ctx, &m->device) != 1 ||
        ((replacing || m->enabled) && package_busy(ops, &m->device, m) != 0) ||
        (m->enabled && ops->qualified(ops->ctx, &m->device, m->files[m->binary].hash, m->seal) != 1)) {
        e = -EBUSY;
        (void)cleanup(st, st->stage, m);
        reason_set(reason, "Device or driver host changed during staging; no installed package changed.");
        goto done;
    }
    /* fx-ndis round 11: INF-named destination files are planned, and their
     * before-images and originals saved, before BEGIN. */
    st->subject = s;
    e = pack_files_prepare(st, m, st->stage, replacing ? st->previous.m : NULL, replacing ? previous : NULL, false);
    if (e) {
        int cleared = st->begin_prepared ? journal_clear(st) : 0;
        int cleaned = cleanup(st, st->stage, m);
        reason_set(reason, cleared || cleaned ? "Destination files could not be prepared; cleanup needs retry. No installed package changed." :
                   e == -EINVAL ? "The INF's CopyFiles flags forbid replacing an existing destination file; no installed package changed." :
                   "Destination files could not be prepared; no installed package changed.");
        goto done;
    }
    /* fx-ndis round 33 (lead decision 2): a replaced network component
     * leaves the running hosts before any of its files goes; a new one is
     * checked against an earlier image still held there. */
    const int released = component_release(st, ops, replacing ? st->previous.m : NULL, replacing ? previous : NULL, m, true);
    if (released < 0) {
        e = released;
        int cleared = st->begin_prepared ? journal_clear(st) : 0;
        int cleaned = cleanup(st, st->stage, m);
        reason_set(reason, cleared || cleaned ? "A network component is starting or stopping; cleanup needs retry. No installed package changed." :
                   "A network component is starting or stopping. Try again in a moment.");
        goto done;
    }
    e = journal_begin(st, m, replacing, false);
    if (!e && replacing) e = rename_directory(st, previous, backup);
    if (!e && replacing) e = pack_barrier(st, "previous-detached");
    if (!e) e = rename_directory(st, st->stage, m->package);
    if (!e) e = pack_barrier(st, "next-published");
    if (!e) e = pack_files_apply(st);
    if (!e) e = journal_commit(st);
    if (!e) e = journal_recover(st);
    /* Round 12 decision 1: DelService STOPSERVICE, once the deletion is
     * committed (a rolled-back installation stops nothing). */
    if (!e) pack_services_stop(st, ops);
    st->stops = 0;
    if (e) {
        /* Replay may roll back an uncommitted apply or finish a committed one.
         * On another I/O failure retain every record for the next boot. */
        int recovered = journal_recover(st);
        if (!recovered) recovered = cleanup_owned(st, st->stage, m);
        reason_set(reason, recovered ? "Driver package transaction interrupted; recovery is required before loading adapters." :
                   "Driver package transaction recovered; refresh the installed driver before retrying.");
    } else if (released == SYSVC_PACK_RESTART)
        reason_set(reason, "Network component installed. Restart the computer: its earlier driver image is still in use.");
    else reason_set(reason, replacing ? "Driver updated. Restart the computer to use the new driver." : m->reason);
done:
    store_close(st);
    pack_log("[sysvc] driver pack install uid=%u package=%s result=%d", c ? c->uid : 0, m->package, e);
    return e;
}
int sysvc_pack_remove(struct security_subject *s, const struct sysvc_pack_ops *ops, const struct ndp_device *d,
                      char reason[SYSVC_REASON])
{
    const struct ciuki_credential *c = s ? security_subject_credential(s) : 0;
    reason_set(reason, "");
    if (!sysvc_admin(s)) { reason_set(reason, "You must be an administrator to remove driver packages."); return -EPERM; }
    if (!ops || !ops->present || !ops->busy || !d) return -EINVAL;
    struct store *st;
    enum found found;
    int e = store_open(&st);
    if (e) { reason_set(reason, "The system driver store is unavailable."); goto done; }
    if (!(e = store_lock(st))) e = journal_recover(st);
    if (e) { reason_set(reason, "Driver package recovery must finish before removal."); goto done; }
    e = find_package(st, d, false, &found);   /* round 27: a device's removal is its function's package */
    struct ndp_manifest *m = st->scratch.m;
    if (e) reason_set(reason, "The installed packages could not be read.");
    else if (found == FOUND_NONE) { reason_set(reason, "No removable package found."); e = -ENOENT; }
    else if (found == FOUND_REMOVING) {
        /* manifest.ndp is gone (or the folder is the importer's tombstone):
         * the gate no longer loads it; a qualified host must still be idle. */
        if (suffix(st->found, ".remove") && m->enabled && ops->busy(ops->ctx, d) != 0) {
            reason_set(reason, "An active or quarantined package requires a successful host stop first."); e = -EBUSY;
        } else {
            e = cleanup(st, st->found, m) ? -EIO : 0;
            reason_set(reason, e ? "Removal cleanup needs retry." : "Driver package removed.");
        }
    } else if (!ndp_manifest_local_only(m)) {
        reason_set(reason,"Removing owned registry effects requires the SYSTEM registry transaction participant."); e=-EOPNOTSUPP;
    } else if (ops->present(ops->ctx, d) != 1) {
        reason_set(reason, "Device changed or is quarantined. Refresh the inventory."); e = -EBUSY;
    } else if (m->enabled && ops->busy(ops->ctx, d) != 0) {
        /* A missing or failed observation cannot prove a qualified host inactive. */
        reason_set(reason, "An active or quarantined package requires a successful host stop first."); e = -EBUSY;
    } else {
        char backup[80]; size_t n = strlen(st->found);
        memcpy(backup, st->found, n); memcpy(backup + n, ".remove", 8);
        e = directory_present(st, backup);
        if (e > 0) e = -EEXIST;
        if (!e) e = record_set(&st->previous, m);
        st->subject = s;
        if (!e) {
            e = pack_files_prepare(st, NULL, NULL, st->previous.m, st->found, false);
            if (e && st->begin_prepared) (void)journal_clear(st);
        }
        /* fx-ndis round 33 (lead decision 2): a network component leaves the
         * running hosts before its files and folder go. */
        int released = 0;
        if (!e) {
            released = component_release(st, ops, st->previous.m, st->found, NULL, false);
            if (released < 0) {
                e = released;
                if (st->begin_prepared) (void)journal_clear(st);
            }
        }
        if (!e) e = journal_begin(st, m, true, true);
        if (!e) e = rename_directory(st, st->found, backup);
        if (!e) e = pack_barrier(st, "previous-detached");
        if (!e) e = pack_files_apply(st);
        if (!e) e = journal_commit(st);
        if (!e) e = journal_recover(st);
        if (e && released < 0)
            reason_set(reason, "A network component is starting or stopping. Try again in a moment.");
        else if (e) {
            int recovered = journal_recover(st);
            reason_set(reason, recovered ? "Removal interrupted; driver package recovery is required." :
                       "Removal transaction recovered; refresh the installed driver before retrying.");
        } else if (released == SYSVC_PACK_RESTART)
            reason_set(reason, "Network component removed. Restart the computer: its driver image is still in use.");
        else reason_set(reason, "Driver package removed. Native driver remains the default.");
    }
done:
    store_close(st);
    pack_log("[sysvc] driver pack remove uid=%u result=%d", c ? c->uid : 0, e);
    return e;
}

/* One serialized SYSTEM-store preparation. The store lock excludes every
 * authorized writer. Version-counter pins preserve each frozen identity even
 * when unrelated I/O evicts ordinary change history. Short deny-write reads
 * revalidate that identity before/after I/O; any changed byte invalidates the
 * entire snapshot. Keeping both inventories open would exhaust VFS_NODES (64)
 * before two maximum packages (up to 70 files) fit. No VFS bound is raised. */
#define SNAP_FILES (NDP_FILES+3u)
struct frozen_pack {
    struct vfs_table table;
    struct fat_volume *volume;
    char directory[80];
    bool initialized;
    unsigned count;
    struct { char name[64]; uint32_t bytes;
        struct vfs_file_version version;struct vfs_version_pin pin; } files[SNAP_FILES];
};
struct pack_snapshot {
    struct store *store;
    struct security_subject *service,*initiator;
    uint64_t token;
    unsigned flags;
    bool staged;
    bool journal, recovery, finish_started, recovery_forward, applying, applied;
    uint8_t recovery_begin[32];
    uint32_t checkpoint_bytes,checkpoint_written;
    struct sha256_ctx checkpoint_digest;
    struct pack_record next;   /* fx-ndis round 14: the staged record (NDP v8 length) */
    /* fx-ndis round 33 (agent D): packs 2 and 3 are the companion's staged
     * and installed records (NDS_NEXT2, NDS_OLD2). */
    struct frozen_pack packs[4];
    struct pack_record next2, old2;
    char stage2[80], found2[64];
    bool staged2, has_old2, looked2;
};
static struct pack_snapshot *snapshot;
static uint64_t snapshot_serial;
static bool snapshot_busy;
static bool snapshot_service(const struct security_subject *s)
{
    const struct ciuki_credential *c=security_subject_credential(s);
    return c && !c->uid && !c->session_id && security_subject_live(s) &&
           security_subject_role(s)==CIUKI_SECURITY_ROLE_REGISTRY;
}
static int snapshot_drop(struct pack_snapshot *p)
{
    int e=0;
    for(unsigned i=0;i<4;i++) if(p->packs[i].initialized) {
        for(unsigned j=0;j<p->packs[i].count;j++) vfs_version_unpin(&p->packs[i].files[j].pin);
        vfs_table_destroy(&p->packs[i].table);
    }
    if(p->journal && !p->recovery) e=journal_recover(p->store);
    if(!e && p->staged && !p->recovery) e=cleanup_owned(p->store,p->store->stage,p->next.m);
    if(!e && p->staged2 && !p->recovery) e=cleanup_owned(p->store,p->stage2,p->next2.m);   /* round 33 */
    store_close(p->store);record_release(&p->next);record_release(&p->next2);record_release(&p->old2);
    security_subject_put(p->initiator);security_subject_put(p->service);
    fs_contig_free(p,sizeof(*p));return e;
}
/* Reap only outside an in-flight operation: I/O can yield. The retained dead
 * subjects prevent PID/endpoint reuse from reviving an abandoned snapshot. */
static void sysvc_pack_snapshot_reap(void)
{
    if(snapshot_busy || !snapshot || (security_subject_live(snapshot->service) &&
       (snapshot->recovery || security_subject_live(snapshot->initiator)))) return;
    snapshot_busy=true;
    struct pack_snapshot *p=snapshot;snapshot=0;(void)snapshot_drop(p);
    snapshot_busy=false;
}
static int frozen_add(struct pack_snapshot *p,unsigned which,const char *directory,const char *name,uint32_t bytes)
{
    struct frozen_pack *f=&p->packs[which];
    if(f->count==SNAP_FILES) return -E2BIG;
    int e=entry_path(p->store,directory,name,p->store->path);
    if(e) return e;
    int fd=vfs_open(&f->table,p->store->path,VFS_READ,VFS_DENY_WRITE,0);
    if(fd<0) return sysvc_error(fd);
    struct fat_entry entry;uint64_t at;
    e=sysvc_error(vfs_handle_stat(&f->table,fd,&entry,&at));
    if(!e && ((entry.attr&FAT_ATTR_DIR) || entry.size!=bytes)) e=-EILSEQ;
    if(!e) e=sysvc_error(vfs_handle_version(&f->table,fd,&f->files[f->count].version));
    if(!e) e=sysvc_error(vfs_version_pin(&f->table,fd,&f->files[f->count].version,&f->files[f->count].pin));
    int closed=sysvc_error(vfs_close(&f->table,fd));if(!e) e=closed;
    if(e) { vfs_version_unpin(&f->files[f->count].pin);return e; }
    memcpy(f->files[f->count].name,name,strlen(name)+1);f->files[f->count++].bytes=bytes;return 0;
}
static int frozen_open(struct pack_snapshot *p,unsigned which,const char *directory,const struct ndp_manifest *m)
{
    struct frozen_pack *f=&p->packs[which];unsigned drive;
    int e=sysvc_table(&f->table,0,&drive);if(e) return e;f->initialized=true;
    if(drive!=p->store->drive) return -ESTALE;
    f->volume=f->table.vfs->volumes[drive];memcpy(f->directory,directory,strlen(directory)+1);
    e=frozen_add(p,which,directory,"manifest.ndp",ndp_disk_manifest_bytes(m));
    if(!e) e=frozen_add(p,which,directory,"registry.ndp",(uint32_t)ndp_disk_registry_bytes(m));
    for(unsigned i=0;!e && i<m->file_count;i++) e=frozen_add(p,which,directory,m->files[i].name,m->files[i].bytes);
    uint8_t zero[32]={0};
    if(!e && memcmp(m->ownership_hash,zero,32)) e=frozen_add(p,which,directory,"ownership.ndp",m->ownership_bytes);
    return e?e:verify_directory(p->store,directory,m);
}
static int snapshot_match(struct security_subject *service,struct security_subject *initiator,const struct nds_request *r)
{
    if(!snapshot_service(service)) return -EPERM;
    if(!snapshot || snapshot->service!=service || snapshot->token!=((uint64_t)r->token_hi<<32|r->token_lo)) return -ESTALE;
    if(snapshot->recovery) return initiator?-EACCES:0;
    int e=security_subject_same_link(snapshot->initiator,initiator);
    if(e!=1) return e<0?e:-EACCES;
    return 0;
}
static int snapshot_current(const struct pack_snapshot *p)
{
    for(unsigned i=0;i<4;i++) {
        const struct frozen_pack *f=&p->packs[i];
        for(unsigned j=0;j<f->count;j++)
            if(!vfs_version_current(f->table.vfs,f->volume,&f->files[j].version)) return -ESTALE;
    }
    return 0;
}
/* fx-ndis round 30 (stage (b)): a component's removal names the all-zero
 * device (it has none); any other kind names a device. */
static bool removal_device_valid(const struct ndp_removal *removal)
{
    static const struct ndp_device none;
    return ndp_root_kind(removal->kind) == !memcmp(&removal->device, &none, sizeof(none));
}
/* fx-ndis round 32: the request as the kernel binding normalised it: a v2
 * record naming the package (NDP_REMOVAL_VERSION), or a v1 record carried
 * with version 1 and both names empty. A v2 package name is a store
 * component name; a v2 ID names the package's own group (a devnode's bus
 * package by its devnode ID, a component by its component ID). */
static bool removal_valid(const struct ndp_removal_v2 *removal)
{
    if (!removal || removal->size != sizeof(*removal) || !ndp_removal_kind(removal->devnode.kind) ||
        !removal_device_valid(&removal->devnode)) return false;
    if (removal->version == 1) return !removal->package[0] && !removal->hardware_id[0];
    return ndp_removal_v2_valid(removal) && ndp_component(removal->package) &&
           !suffix(removal->package, ".remove") && !suffix(removal->package, ".stage") &&
           (!ndp_root_kind(removal->devnode.kind) || ndp_component_id(removal->hardware_id)) &&
           (removal->devnode.kind != NDP_KIND_CHILD || ndp_child_id(removal->hardware_id));
}
int sysvc_pack_snapshot_open(struct security_subject *service,struct security_subject *initiator,
                             const struct sysvc_pack_ops *ops,const struct ndp_manifest *m,
                             const struct ndp_removal_v2 *removal,const char (*sources)[192],struct nds_request *r)
{
    if(!snapshot_service(service) || !sysvc_admin(initiator) ||
       security_subject_check(initiator,(CIUKI_SECURITY_SERVICE_REGISTRY<<16)|1,0)) return -EPERM;
    if(!r || (r->flags!=0 && r->flags!=NDS_REMOVE) || !ops || !ops->present || !ops->busy || !ops->qualified ||
       (!r->flags && (!m || !sources || !ops->open || !ndp_manifest_valid(m))) ||
       (r->flags && !removal_valid(removal))) return -EINVAL;
    sysvc_pack_snapshot_reap();
    if(snapshot_busy || snapshot) return -EBUSY;
    if(snapshot_serial==UINT64_MAX) return -EOVERFLOW;
    snapshot_busy=true;
    struct pack_snapshot *p=fs_contig_alloc(sizeof(*p));
    int e=p?0:-ENOMEM;
    if(!p) goto out;
    memset(p,0,sizeof(*p));
    e=security_subject_get(service);if(e) goto fail;
    p->service=service;e=security_subject_get(initiator);if(e) goto fail;p->initiator=initiator;
    const struct ndp_device *d=m?&m->device:&removal->devnode.device;
    if(ops->present(ops->ctx,d)!=1 || package_busy(ops,d,m)!=0) { e=-EBUSY;goto fail; }
    if(m) {
        uint8_t zero[32]={0};
        if(!pack_current(m) || equal(m->package,PACK_JOURNAL) || equal(m->package,PACK_LOCK) || memcmp(m->ownership_hash,zero,32) ||
           strncmp(m->reason,m->enabled?NDP_QUALIFIED:NDP_DISABLED,sizeof(m->reason))) { e=-EINVAL;goto fail; }
        for(unsigned i=0;i<m->file_count;i++) if(!source_valid(sources[i])) { e=-EINVAL;goto fail; }
    }
    e=store_open(&p->store);if(e) goto fail;
    struct store *st=p->store;
    e=sysvc_error(vfs_mkdir(&st->t,st->root,0));if(e==-EEXIST) e=0;
    if(!e) e=store_lock(st);
    if(!e) e=journal_recover(st);
    enum found found=FOUND_NONE;
    /* fx-ndis round 28 (lead decision 1): a removal selects its devnode's
     * package by kind, and the installed package must be of that kind.
     * Round 32: a v2 removal selects exactly the package it names, of its
     * group and ID (several components of one kind, the function's bus
     * package beside the bus packages of its devnodes). */
    const bool named=!m && removal->version==NDP_REMOVAL_VERSION;
    const unsigned group=m?package_group(m->tail.kind,m->hardware_id):
                           package_group(removal->devnode.kind,named?removal->hardware_id:NULL);
    if(!e) e=find_package_named(st,d,group,!group_keyed(group)?NULL:m?m->hardware_id:named?removal->hardware_id:NULL,
                                named?removal->package:NULL,&found);
    if(!e && found==FOUND_REMOVING) e=-EBUSY;
    if(!e && !m && found==FOUND_INSTALLED && (st->scratch.m->tail.kind!=removal->devnode.kind ||
       (named && (strncmp(st->scratch.m->package,removal->package,sizeof(removal->package)) ||
                  !group_id_equal(group,st->scratch.m->hardware_id,removal->hardware_id,sizeof(removal->hardware_id)))))) e=-ENOENT;
    if(e) goto fail;
    if(found==FOUND_INSTALLED) {
        e=record_set(&st->previous,st->scratch.m);if(e) goto fail;
        e=frozen_open(p,1,st->found,st->previous.m);if(e) goto fail;p->flags|=NDS_OLD;
    } else if(!m) { e=-ENOENT;goto fail; }
    if(m) {
        e=record_set(&p->next,m);if(e) goto fail;
        size_t n=strlen(m->package);memcpy(st->stage,m->package,n);memcpy(st->stage+n,".stage",7);
        e=entry_path(st,st->stage,0,st->stage_path);
        if(!e) e=stage_free(st,m);
        if(!e) e=sysvc_error(vfs_mkdir(&st->t,st->stage_path,0));
        if(e) goto fail;
        p->staged=true;
        char previous[64]="";
        if(found==FOUND_INSTALLED) { size_t old=strlen(st->found);if(old>=sizeof(previous)) { e=-ENAMETOOLONG;goto fail; }memcpy(previous,st->found,old+1); }
        e=stage_build(st,ops,m,sources,found==FOUND_INSTALLED?previous:NULL,found==FOUND_INSTALLED?st->previous.m:NULL);if(e) goto fail;
        e=frozen_open(p,0,st->stage,m);if(e) goto fail;p->flags|=NDS_NEXT;
    }
    if(!snapshot_service(service) || !sysvc_admin(initiator) || ops->present(ops->ctx,d)!=1 ||
       package_busy(ops,d,m)!=0 || (m && m->enabled && ops->qualified(ops->ctx,d,m->files[m->binary].hash,m->seal)!=1)) {
        e=-ESTALE;goto fail;
    }
    e=snapshot_current(p);if(e) goto fail;
    p->token=++snapshot_serial;snapshot=p;
    r->token_lo=(uint32_t)p->token;r->token_hi=(uint32_t)(p->token>>32);r->flags=p->flags;
    r->uid=security_subject_credential(initiator)->uid;goto out;
fail:
    (void)snapshot_drop(p);
out:
    snapshot_busy=false;return e;
}
int sysvc_pack_snapshot_read(struct security_subject *service,struct security_subject *initiator,struct nds_request *r,void *out)
{
    if(snapshot_busy) return -EBUSY;
    int e=snapshot_match(service,initiator,r);if(e) return e;
    e=snapshot_current(snapshot);if(e) return e;
    /* Round 33: which 2 and 3, the companion's staged and installed records. */
    static const unsigned which_flag[4]={NDS_NEXT,NDS_OLD,NDS_NEXT2,NDS_OLD2};
    if(snapshot->recovery || snapshot->applying || r->which>3 || !terminated_name(r->name) || !ndp_component(r->name) ||
       !out || !r->bytes || r->bytes>NDS_PAGE || !(snapshot->flags&which_flag[r->which])) return -EINVAL;
    struct frozen_pack *f=&snapshot->packs[r->which];unsigned i=0;
    while(i<f->count && !equal(f->files[i].name,r->name)) i++;
    if(i==f->count) return -ENOENT;
    if(r->offset>f->files[i].bytes) return -EINVAL;
    snapshot_busy=true;uint64_t position;size_t got=0;uint32_t want=r->bytes;
    if(want>f->files[i].bytes-r->offset) want=f->files[i].bytes-r->offset;
    e=entry_path(snapshot->store,f->directory,f->files[i].name,snapshot->store->path);
    int fd=e?e:vfs_open(&f->table,snapshot->store->path,VFS_READ,VFS_DENY_WRITE,0);
    if(fd<0) e=sysvc_error(fd);
    struct vfs_file_version version;
    if(!e) e=sysvc_error(vfs_handle_version(&f->table,fd,&version));
    if(!e && !vfs_file_version_equal(&version,&f->files[i].version)) e=-ESTALE;
    if(!e) e=sysvc_error(vfs_seek(&f->table,fd,r->offset,VFS_SEEK_SET,&position));
    if(!e && want) e=sysvc_error(vfs_read(&f->table,fd,out,want,&got));
    if(!e && got!=want) e=-EIO;
    if(!e) e=snapshot_match(service,initiator,r);
    if(!e) e=snapshot_current(snapshot);
    if(fd>=0) { int closed=sysvc_error(vfs_close(&f->table,fd));if(!e) e=closed; }
    r->bytes=e?0:(uint32_t)got;snapshot_busy=false;return e;
}
int sysvc_pack_snapshot_close(struct security_subject *service,struct security_subject *initiator,const struct nds_request *r)
{
    if(snapshot_busy) return -EBUSY;
    int e=snapshot_match(service,initiator,r);if(e) return e;
    snapshot_busy=true;struct pack_snapshot *p=snapshot;snapshot=0;e=snapshot_drop(p);snapshot_busy=false;return e;
}

static uint32_t checkpoint_u32(const uint8_t *p)
{ return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
/* ---- fx-ndis round 33 (agent D, lead decision 5): the companion package ----
 * A network component's installation (or reconfiguration) whose notify
 * object raised another installed component's property pages
 * (INetCfgComponent::RaisePropertyUi) records the settings that object wrote
 * under their owner, as Windows keeps them under that component's own keys:
 * the SYSTEM transaction then replaces two package records at once, the
 * initiator's package (next/previous) and the other component's package
 * (next2/previous2, its reconfiguration: the same package re-staged with the
 * changed configuration). A component chosen through Have Disk inside
 * SelectAndInstall is installed the same way, as the companion of the
 * transaction of the component whose notify object asked for it (Microsoft
 * "INetCfgClassSetup::SelectAndInstall": the selected component is
 * installed in the same INetCfg write session, applied with it).
 * Both records change or neither: one BEGIN (version 3) binds the checkpoint
 * (NDJ2, which carries the companion's two manifests and its registry plan
 * after the initiator's), APPLY binds both ownership ledgers and switches
 * both namespaces, one COMMIT decides both, recovery rolls both back or
 * finishes both. The companion has no destination-file step of its own: a
 * reconfiguration has exactly the files and destinations of the installed
 * package (its owned-file record and originals are carried into the stage
 * at SEAL), a fresh companion has no file effects (a component with
 * CopyFiles destinations is installed by its own transaction). ---- */
#define COMPANION_NOT_CARRIED (-EXDEV)
static bool same_text(const char *a, const char *b, size_t n) { return !strncmp(a, b, n); }
static bool same_file_effects(const struct ndp_manifest *a, const struct ndp_manifest *b)
{
    if (a->file_count != b->file_count || a->file_count > NDP_FILES || a->delete_count != b->delete_count ||
        a->delete_count > NDP_DELETES || a->service_delete_count != b->service_delete_count ||
        a->service_delete_count > NDP_SERVICE_DELETES || ndp_setup_count(a) != ndp_setup_count(b)) return false;
    for (unsigned i = 0; i < a->file_count; i++) {
        const struct ndp_file *x = &a->files[i], *y = &b->files[i];
        const struct ndp_destination *u = &a->destinations[i], *v = &b->destinations[i];
        if (!same_text(x->name, y->name, sizeof(x->name)) || x->bytes != y->bytes || memcmp(x->hash, y->hash, 32) ||
            u->dirid != v->dirid || u->flags != v->flags || !same_text(u->subdir, v->subdir, sizeof(u->subdir)) ||
            !same_text(a->destination_names[i], b->destination_names[i], sizeof(a->destination_names[i]))) return false;
    }
    for (unsigned i = 0; i < a->delete_count; i++) {
        const struct ndp_delete *x = &a->deletes[i], *y = &b->deletes[i];
        if (x->dirid != y->dirid || x->flags != y->flags || !same_text(x->subdir, y->subdir, sizeof(x->subdir)) ||
            !same_text(x->name, y->name, sizeof(x->name))) return false;
    }
    if (a->service_delete_count && memcmp(a->service_deletes, b->service_deletes, a->service_delete_count * sizeof(a->service_deletes[0])))
        return false;
    for (unsigned i = 0; i < ndp_setup_count(a); i++) {
        struct ndp_setup_view x, y;
        if (!ndp_setup_at(a, i, &x) || !ndp_setup_at(b, i, &y) || x.kind != y.kind || x.flags != y.flags || x.dirid != y.dirid ||
            x.fields != y.fields || !same_text(x.subdir, y.subdir, 64) || !same_text(x.name, y.name, 64)) return false;
        for (unsigned k = 0; k < x.fields; k++) if (!same_text(x.field[k], y.field[k], NDP_SETUP_FIELD_MAX)) return false;
    }
    return true;
}
static void companion_stage_name(const struct ndp_manifest *m, char out[80])
{ size_t n = strlen(m->package); memcpy(out, m->package, n); memcpy(out + n, ".stage", 7); }
static void companion_backup_name(const char *package, char out[80])
{ size_t n = strlen(package); memcpy(out, package, n); memcpy(out + n, ".remove", 8); }
/* Run fn with st->stage (and its path) naming the companion's stage. */
static int with_stage(struct store *st, const char stage[80], int (*fn)(struct store *, void *), void *ctx)
{
    char saved[80], saved_path[FS_PATH_BYTES];
    memcpy(saved, st->stage, sizeof(saved)); memcpy(saved_path, st->stage_path, sizeof(saved_path));
    memcpy(st->stage, stage, sizeof(st->stage));
    int e = entry_path(st, st->stage, 0, st->stage_path);
    if (!e) e = fn(st, ctx);
    memcpy(st->stage, saved, sizeof(saved)); memcpy(st->stage_path, saved_path, sizeof(saved_path));
    return e;
}
/* The owned-file record and the originals of an installed package, copied
 * byte-exact (verified against the record) into another folder: a
 * reconfiguration keeps owning exactly the destination files it owned. */
static int companion_owned_carry(struct store *st, const char *from, const char *to)
{
    /* The record and both paths on the heap: kernel frames stay small. */
    struct carry { struct pack_owned_file o; char a[FS_PATH_BYTES], b[FS_PATH_BYTES]; } *c = fs_contig_alloc(sizeof(*c));
    if (!c) return -ENOMEM;
    struct pack_owned_file *o = &c->o; char *a = c->a, *b = c->b;
    int e = owned_read(st, from, o);
    if (e == -ENOENT) { fs_contig_free(c, sizeof(*c)); return 0; }
    for (unsigned i = 0; !e && i < o->count; i++) {
        const struct pack_owned *it = &o->item[i];
        char name[16];
        if (it->kind == OWN_INI) index_name(name, 'u', i);
        else if (it->original) index_name(name, 'o', i);
        else continue;
        e = entry_path(st, from, name, a);
        if (!e) e = entry_path(st, to, name, b);
        int there = e ? e : file_present(&st->t, a);
        if (there < 0) { e = there; break; }
        if (!there) { if (it->deferred && it->kind != OWN_INI) continue; e = -EILSEQ; break; }  /* a restart original appears later */
        e = file_copy(&st->t, a, VFS_DENY_WRITE, &st->t, b, it->original_bytes, it->original_hash, st->buffer);
    }
    if (!e) e = write_new(st, to, "files.ndp", o, sizeof(*o));
    fs_contig_free(c, sizeof(*c));
    return e;
}
/* The checkpoint's layout (NDJ1, or NDJ2 with a companion). */
struct ndj_layout { bool two; uint32_t flags, next, old, plan, next2, old2, plan2; };
static int checkpoint_layout(struct store *st, const char *name, struct ndj_layout *l)
{
    uint8_t h[64];
    int e = checkpoint_read(st, name, 0, h, sizeof(h));
    if (e) return e;
    memset(l, 0, sizeof(*l));
    l->two = !memcmp(h, "NDJ2", 4);
    if ((!l->two && memcmp(h, "NDJ1", 4)) || checkpoint_u32(h + 4) != (l->two ? 2u : 1u) || checkpoint_u32(h + 8) != 64) return -EILSEQ;
    l->flags = checkpoint_u32(h + 16); l->next = checkpoint_u32(h + 24); l->old = checkpoint_u32(h + 28); l->plan = checkpoint_u32(h + 32);
    if (l->two) { l->next2 = checkpoint_u32(h + 44); l->old2 = checkpoint_u32(h + 48); l->plan2 = checkpoint_u32(h + 52); }
    for (unsigned i = l->two ? 56 : 44; i < 64; i++) if (h[i]) return -EILSEQ;
    if (l->two && (!(l->flags & NDS_NEXT2) || !l->next2 || !l->plan2 || ((l->flags & NDS_OLD2) != 0) != (l->old2 != 0))) return -EILSEQ;
    if (!l->two && (l->flags & (NDS_NEXT2 | NDS_OLD2))) return -EILSEQ;
    return 0;
}
/* The companion's two manifests from a durable checkpoint (recovery). */
static int companion_load(struct store *st)
{
    struct ndj_layout l;
    st->companion = st->companion_has_old = false;
    int e = checkpoint_layout(st, "checkpoint.ndp", &l);
    if (e || !l.two) return e;
    uint64_t at = 424ull + l.next + l.old + l.plan;
    if (at + l.next2 + l.old2 > st->begin.checkpoint_bytes || !ndp_manifest_extent(l.next2) || (l.old2 && !ndp_manifest_extent(l.old2))) return -EILSEQ;
    e = record_reserve(&st->companion_next, l.next2);
    if (!e) { memset(st->companion_next.m, 0, sizeof(*st->companion_next.m)); e = checkpoint_read(st, "checkpoint.ndp", (uint32_t)at, st->companion_next.m, l.next2); }
    if (!e && (st->companion_next.m->size != l.next2 || !ndp_manifest_valid(st->companion_next.m))) e = -EILSEQ;
    if (!e && l.old2) {
        e = record_reserve(&st->companion_old, l.old2);
        if (!e) { memset(st->companion_old.m, 0, sizeof(*st->companion_old.m)); e = checkpoint_read(st, "checkpoint.ndp", (uint32_t)(at + l.next2), st->companion_old.m, l.old2); }
        if (!e && (st->companion_old.m->size != l.old2 || !ndp_manifest_valid(st->companion_old.m))) e = -EILSEQ;
    }
    if (!e) { st->companion = true; st->companion_has_old = l.old2 != 0; }
    return e;
}
/* The companion's ledger and bound manifest from the checkpoint (as
 * journal_bound for the initiator's): m is bound in place. */
static int companion_bound(struct store *st, struct ndp_manifest *m, struct ndp_reg_ledger **out)
{
    *out = 0;
    if (ndp_rules(m) == 1) return m->effect_count ? -EILSEQ : 0;
    struct ndj_layout l;uint8_t uid[4] = {0};
    int e = checkpoint_layout(st, "checkpoint.ndp", &l);
    if (!e && (!l.two || l.next2 != m->size)) e = -EILSEQ;
    if (!e) e = checkpoint_read(st, "checkpoint.ndp", 64, uid, sizeof(uid));
    uint64_t plan_at = 424ull + l.next + l.old + l.plan + l.next2 + l.old2;
    if (!e && (l.plan2 < sizeof(struct ndp_reg_plan) + NDP_REG_LEDGER_EMPTY + 32u || l.plan2 > NDP_REG_RECORD_MAX ||
               plan_at + l.plan2 > st->begin.checkpoint_bytes)) e = -EILSEQ;
    struct ndp_reg_plan head; memset(&head, 0, sizeof(head));
    if (!e) e = checkpoint_read(st, "checkpoint.ndp", (uint32_t)plan_at, &head, sizeof(head));
    if (!e && (head.size != l.plan2 || head.ledger < sizeof(head) || head.ledger > l.plan2 - 32u - NDP_REG_LEDGER_EMPTY)) e = -EILSEQ;
    uint8_t lh[8] = {0};
    if (!e) e = checkpoint_read(st, "checkpoint.ndp", (uint32_t)(plan_at + head.ledger), lh, sizeof(lh));
    uint32_t bytes = checkpoint_u32(lh + 4);
    if (!e && (bytes < NDP_REG_LEDGER_EMPTY || bytes > l.plan2 - 32u - head.ledger)) e = -EILSEQ;
    struct ndp_reg_ledger *ledger = e ? 0 : fs_contig_alloc(bytes);
    if (!e && !ledger) e = -ENOMEM;
    if (!e) e = checkpoint_read(st, "checkpoint.ndp", (uint32_t)(plan_at + head.ledger), ledger, bytes);
    if (!e && (ledger->size != bytes || !ndp_reg_ledger_valid(ledger) || ledger->uid != checkpoint_u32(uid))) e = -EILSEQ;
    if (!e) e = ndp_reg_bind(m, ledger);
    if (e) { if (ledger) fs_contig_free(ledger, bytes); } else *out = ledger;
    return e;
}
/* The companion's folder, bound or not yet bound (either seal), cleaned up
 * as cleanup_bound does for the initiator's. */
static int companion_cleanup(struct store *st, const char *directory, const struct ndp_manifest *staged, const struct ndp_manifest *bound)
{
    int e = directory_present(st, directory);
    if (e <= 0) return e;
    e = record_matches(st, directory, staged->seal);
    if (e == -EILSEQ && bound && !memcmp(st->observed.m->seal, bound->seal, 32)) e = 0;
    if (e && e != -ENOENT) return e;
    /* The bound record lists ownership.ndp too (written before the switch). */
    return cleanup(st, directory, bound ? bound : staged);
}
/* Recovery of the companion's namespace, after the initiator's (BEGIN v3
 * with an NDJ2 checkpoint): COMMIT finishes it, its absence rolls it back. */
static int companion_recover(struct store *st, bool commit)
{
    if (!st->companion) return 0;
    const struct ndp_manifest *next = st->companion_next.m, *old = st->companion_has_old ? st->companion_old.m : NULL;
    char stage[80], backup[80];
    companion_stage_name(next, stage);
    if (old) companion_backup_name(old->package, backup);
    /* The bound record (ownership ledger hash) the APPLY published. */
    struct pack_record bound = {0};
    struct ndp_reg_ledger *ledger = 0;
    int e = record_set(&bound, next);
    if (!e) e = companion_bound(st, bound.m, &ledger);
    ledger_release(ledger);
    if (e) { record_release(&bound); return e; }
    if (commit) {
        e = record_matches(st, next->package, bound.m->seal);
        if (!e) e = verify_directory(st, next->package, bound.m);
        if (!e) e = remove_entry(st, next->package, "transaction.ndp");
        if (!e && old) e = cleanup_owned(st, backup, old);
    } else {
        int saved = old ? directory_present(st, backup) : 0;
        if (saved < 0) e = saved;
        if (!e && saved) e = record_matches(st, backup, old->seal);
        if (!e && (!old || saved || !equal(next->package, old->package))) e = companion_cleanup(st, next->package, next, bound.m);
        if (!e && saved) e = rename_directory(st, backup, old->package);
        else if (!e && old) e = record_matches(st, old->package, old->seal);
        if (!e) e = companion_cleanup(st, stage, next, bound.m);
    }
    record_release(&bound);
    return e ? e : pack_barrier(st, commit ? "companion-recovered-commit" : "companion-recovered-rollback");
}
/* NDS_COMPANION: the companion package staged into the open snapshot. */
struct companion_stage_ctx { struct pack_snapshot *p; const struct sysvc_pack_ops *ops; const char (*sources)[192]; };
static int companion_stage(struct store *st, void *ctx)
{
    struct companion_stage_ctx *c = ctx; struct pack_snapshot *p = c->p;
    int e = stage_free(st, p->next2.m);
    if (!e) e = sysvc_error(vfs_mkdir(&st->t, st->stage_path, 0));
    if (e) return e;
    p->staged2 = true;
    e = stage_build(st, c->ops, p->next2.m, c->sources, p->has_old2 ? p->found2 : NULL, p->has_old2 ? p->old2.m : NULL);
    if (!e) e = frozen_open(p, 2, st->stage, p->next2.m);
    return e;
}
int sysvc_pack_snapshot_companion(struct security_subject *service, struct security_subject *initiator,
                                  const struct sysvc_pack_ops *ops, const struct ndp_manifest *m, const char (*sources)[192],
                                  struct nds_request *r)
{
    if (snapshot_busy) return -EBUSY;
    int e = snapshot_match(service, initiator, r);
    if (e) return e;
    struct pack_snapshot *p = snapshot; struct store *st = p->store;
    uint8_t zero[32] = {0};
    /* flags NDS_OLD2: only find and freeze the companion's installed record
     * (the broker builds its captured part from it); 0: stage the companion. */
    const bool lookup = r->flags == NDS_OLD2;
    if ((r->flags && !lookup) || (lookup && p->looked2) ||
        p->recovery || p->journal || p->staged2 || !(p->flags & NDS_NEXT) || !ops || !ops->open || !ops->present || !ops->busy ||
        !m || !sources || !ndp_manifest_valid(m) || !pack_current(m) || !ndp_root_kind(m->tail.kind) ||
        equal(m->package, PACK_JOURNAL) || equal(m->package, PACK_LOCK) || memcmp(m->ownership_hash, zero, 32) ||
        strncmp(m->reason, m->enabled ? NDP_QUALIFIED : NDP_DISABLED, sizeof(m->reason)) || equal(m->package, p->next.m->package) ||
        ((p->flags & NDS_OLD) && equal(m->package, st->previous.m->package))) return -EINVAL;
    for (unsigned i = 0; i < m->file_count; i++) if (!source_valid(sources[i])) return -EINVAL;
    if (!sysvc_admin(initiator)) return -EPERM;
    if (ops->present(ops->ctx, &m->device) != 1 || package_busy(ops, &m->device, m) != 0) return -EBUSY;
    snapshot_busy = true;
    char saved[64]; memcpy(saved, st->found, sizeof(saved));
    enum found found = FOUND_NONE; const unsigned group = package_group(m->tail.kind, m->hardware_id);
    e = find_package_named(st, &m->device, group, group_keyed(group) ? m->hardware_id : NULL, NULL, &found);
    if (!e && found == FOUND_REMOVING) e = -EBUSY;
    if (!e && p->looked2) {
        /* The record the lookup froze, unchanged. */
        if ((found == FOUND_INSTALLED) != p->has_old2 ||
            (p->has_old2 && (!equal(st->found, p->found2) || memcmp(st->scratch.m->seal, p->old2.m->seal, 32)))) e = -ESTALE;
    } else if (!e && found == FOUND_INSTALLED) {
        memcpy(p->found2, st->found, sizeof(p->found2));
        e = record_set(&p->old2, st->scratch.m);
        if (!e) p->has_old2 = true;
        /* The initiator's own package cannot also be its companion. */
        if (!e && (equal(p->found2, p->next.m->package) || ((p->flags & NDS_OLD) && equal(p->found2, st->previous.m->package)))) e = -EINVAL;
        if (!e) e = frozen_open(p, 3, p->found2, p->old2.m);
    }
    /* A reconfiguration: the very files at the very destinations; a fresh
     * companion has none. */
    if (!e && !lookup && (p->has_old2 ? !same_file_effects(m, p->old2.m) : ndp_manifest_file_effects(m) != 0)) e = COMPANION_NOT_CARRIED;
    memcpy(st->found, saved, sizeof(saved));
    if (!e && lookup) {
        p->looked2 = true;
        if (p->has_old2) p->flags |= NDS_OLD2;
        r->flags = p->flags;
        snapshot_busy = false;
        return 0;
    }
    if (!e) e = record_set(&p->next2, m);
    if (!e) {
        companion_stage_name(m, p->stage2);
        struct companion_stage_ctx c = { p, ops, sources };
        e = with_stage(st, p->stage2, companion_stage, &c);
    }
    if (!e && (!snapshot_service(service) || !sysvc_admin(initiator) || ops->present(ops->ctx, &m->device) != 1 ||
               package_busy(ops, &m->device, m) != 0)) e = -ESTALE;
    if (!e) e = snapshot_current(p);
    if (!e) { p->flags |= NDS_NEXT2 | (p->has_old2 ? NDS_OLD2 : 0u); r->flags = p->flags; }
    /* A refused companion leaves the snapshot for the caller to close
     * (snapshot_drop removes a staged companion). */
    snapshot_busy = false;
    pack_log("[sysvc] driver pack companion package=%s with=%s result=%d", m->package, p->next.m->package, e);
    return e;
}
/* SEAL: the companion's folders are free, and a reconfiguration's owned
 * destination files go with it. */
static int companion_seal(struct store *st, struct pack_snapshot *p)
{
    char backup[80];
    int e = 0;
    if (!p->has_old2 || !equal(p->next2.m->package, p->old2.m->package)) { e = directory_present(st, p->next2.m->package); if (e > 0) e = -EEXIST; }
    if (!e && p->has_old2) { companion_backup_name(p->old2.m->package, backup); e = directory_present(st, backup); if (e > 0) e = -EEXIST; }
    if (!e && p->has_old2) e = companion_owned_carry(st, p->found2, p->stage2);
    return e;
}
struct companion_rebind { const uint8_t *from, *to; };
static int companion_rebind_config(struct store *st, void *ctx)
{ struct companion_rebind *c = ctx; return stage_config_rebind(st, c->from, c->to); }
/* APPLY, after the initiator's ownership binding: the companion's own. */
static int companion_apply_bind(struct store *st, struct pack_snapshot *p)
{
    struct ndp_reg_ledger *ledger = 0;
    int e = verify_directory(st, p->stage2, p->next2.m);
    if (!e && p->has_old2) e = verify_directory(st, p->found2, p->old2.m);
    if (!e) e = record_set(&st->companion_next, p->next2.m);
    if (!e) e = companion_bound(st, st->companion_next.m, &ledger);
    /* The rename's two paths: the store's own scratch paths (the snapshot
     * holds the store; no find or install runs meanwhile). */
    char *a = st->pattern, *b = st->final_path;
    if (!e && ledger) e = write_new(st, p->stage2, "ownership.ndp", ledger, ledger->size);
    if (!e && ledger) e = write_new(st, PACK_JOURNAL, "bound2.ndp", st->companion_next.m, st->companion_next.m->size);
    if (!e && ledger) e = pack_barrier(st, "companion-ownership-prepared");
    if (!e && ledger) e = remove_entry(st, p->stage2, "manifest.ndp");
    if (!e && ledger) e = pack_barrier(st, "companion-ownership-unlinked");
    if (!e && ledger) e = entry_path(st, PACK_JOURNAL, "bound2.ndp", a);
    if (!e && ledger) e = entry_path(st, p->stage2, "manifest.ndp", b);
    if (!e && ledger) e = sysvc_error(vfs_rename(&st->t, a, b));
    if (!e && ledger) e = pack_barrier(st, "companion-ownership-published");
    if (!e) e = verify_directory(st, p->stage2, st->companion_next.m);
    if (!e && memcmp(st->companion_next.m->seal, p->next2.m->seal, 32)) {
        struct companion_rebind c = { p->next2.m->seal, st->companion_next.m->seal };
        e = with_stage(st, p->stage2, companion_rebind_config, &c);
    }
    ledger_release(ledger);
    return e;
}
/* APPLY, after the initiator's namespace switch. */
static int companion_publish(struct store *st, struct pack_snapshot *p)
{
    int e = 0;
    if (p->has_old2) {
        char backup[80]; companion_backup_name(p->old2.m->package, backup);
        e = rename_directory(st, p->found2, backup);
        if (!e) e = pack_barrier(st, "companion-previous-detached");
    }
    if (!e) e = rename_directory(st, p->stage2, p->next2.m->package);
    return e ? e : pack_barrier(st, "companion-published");
}
/* COMMIT's checks of the companion's published and detached folders. */
static int companion_commit_check(struct store *st, struct pack_snapshot *p)
{
    struct ndp_reg_ledger *ledger = 0;
    int e = record_set(&st->companion_next, p->next2.m);
    if (!e) e = companion_bound(st, st->companion_next.m, &ledger);
    ledger_release(ledger);
    if (!e) e = record_matches(st, p->next2.m->package, st->companion_next.m->seal);
    if (!e) e = verify_directory(st, p->next2.m->package, st->companion_next.m);
    if (!e && p->has_old2) {
        char backup[80]; companion_backup_name(p->old2.m->package, backup);
        e = record_matches(st, backup, p->old2.m->seal);
        if (!e) e = verify_directory(st, backup, p->old2.m);
    }
    return e;
}

static int checkpoint_read(struct store *st,const char *name,uint32_t offset,void *out,size_t bytes)
{
    int e=entry_path(st,PACK_JOURNAL,name,st->path);
    int fd=e?e:vfs_open(&st->t,st->path,VFS_READ,VFS_DENY_WRITE,0);
    if(fd<0) return sysvc_error(fd);
    uint64_t position;size_t got=0;
    e=sysvc_error(vfs_seek(&st->t,fd,offset,VFS_SEEK_SET,&position));
    if(!e) e=sysvc_error(vfs_read(&st->t,fd,out,bytes,&got));
    if(!e && got!=bytes) e=-EIO;
    int closed=sysvc_error(vfs_close(&st->t,fd));return e?e:closed;
}
/* Bind the trusted broker's NDJ1 envelope to this exact kernel selection.
 * The broker validates all nested plan/CRG/account semantics before SEAL and
 * again before recovery. The kernel never grants an uploaded plan authority. */
static int checkpoint_selection(struct pack_snapshot *p)
{
    struct store *st=p->store;uint8_t h[64],digest[32],saved[32];
    int e=checkpoint_read(st,"checkpoint.tmp",0,h,sizeof(h));if(e) return e;
    uint32_t next=p->flags&NDS_NEXT?p->next.m->size:0,old=p->flags&NDS_OLD?st->previous.m->size:0;
    /* fx-ndis round 33 (agent D): NDJ2 adds the companion's two manifests
     * and its plan (words 44, 48, 52) after the initiator's plan. */
    const bool two=(p->flags&NDS_NEXT2)!=0;
    uint32_t next2=two?p->next2.m->size:0,old2=(p->flags&NDS_OLD2)?p->old2.m->size:0,plan2=two?checkpoint_u32(h+52):0;
    uint32_t count=checkpoint_u32(h+20),bytes=p->checkpoint_bytes,plan=checkpoint_u32(h+32);
    /* fx-ndis round 15 (lead decision 4): the plan is a v3 record of its own
     * size (word 32), between the smallest one (header, empty ledger, seal)
     * and NDP_REG_RECORD_MAX; the broker validates its contents. */
    if(plan<sizeof(struct ndp_reg_plan)+NDP_REG_LEDGER_EMPTY+32u || plan>NDP_REG_RECORD_MAX || (plan&3) ||
       (two && (plan2<sizeof(struct ndp_reg_plan)+NDP_REG_LEDGER_EMPTY+32u || plan2>NDP_REG_RECORD_MAX || (plan2&3))) ||
       (uint64_t)bytes<64ull+360u+next+old+plan+(uint64_t)next2+old2+plan2+64u+40u+32u ||
       memcmp(h,two?"NDJ2":"NDJ1",4) || checkpoint_u32(h+4)!=(two?2u:1u) || checkpoint_u32(h+8)!=64 ||
       checkpoint_u32(h+12)!=bytes || checkpoint_u32(h+16)!=p->flags || !count || count>3 ||
       checkpoint_u32(h+24)!=next || checkpoint_u32(h+28)!=old ||
       checkpoint_u32(h+36)!=180 || checkpoint_u32(h+40)!=64 ||
       (two && (checkpoint_u32(h+44)!=next2 || checkpoint_u32(h+48)!=old2))) return -EILSEQ;
    for(unsigned i=two?56:44;i<64;i++) if(h[i]) return -EILSEQ;
    e=checkpoint_read(st,"checkpoint.tmp",64,h,4);if(e) return e;
    if(checkpoint_u32(h)!=security_subject_credential(p->initiator)->uid) return -ESTALE;
    const struct ndp_manifest *ms[4]={p->next.m,(p->flags&NDS_OLD)?st->previous.m:NULL,two?p->next2.m:NULL,(p->flags&NDS_OLD2)?p->old2.m:NULL};
    const uint32_t ns[4]={next,old,next2,old2};
    uint32_t offset=424;
    for(unsigned which=0;which<4;which++) {
        const struct ndp_manifest *m=ms[which];uint32_t n=ns[which];
        if(which==2) offset+=plan;                  /* the companion's records follow the initiator's plan */
        for(uint32_t at=0;at<n;) {
            size_t take=n-at;if(take>sizeof(st->buffer)) take=sizeof(st->buffer);
            e=checkpoint_read(st,"checkpoint.tmp",offset+at,st->buffer,take);if(e) return e;
            if(memcmp(st->buffer,(const uint8_t *)m+at,take)) return -ESTALE;
            at+=(uint32_t)take;
        }
        offset+=n;
    }
    /* Verify NDJ1's own trailing digest independently of the outer BEGIN hash. */
    struct sha256_ctx hash;sha256_init(&hash);
    for(uint32_t at=0;at<bytes-32;) {
        size_t take=bytes-32-at;if(take>sizeof(st->buffer)) take=sizeof(st->buffer);
        e=checkpoint_read(st,"checkpoint.tmp",at,st->buffer,take);if(e) return e;
        sha256_update(&hash,st->buffer,take);at+=(uint32_t)take;
    }
    sha256_final(&hash,digest);
    e=checkpoint_read(st,"checkpoint.tmp",bytes-32,saved,32);
    return e?e:memcmp(saved,digest,32)?-EILSEQ:0;
}
int sysvc_pack_checkpoint(struct security_subject *service,struct security_subject *initiator,
                           struct nds_request *r,const void *data)
{
    if(snapshot_busy) return -EBUSY;
    int e=snapshot_match(service,initiator,r);if(e) return e;
    struct pack_snapshot *p=snapshot;struct store *st=p->store;
    if(p->recovery || !data || !r->bytes || r->bytes>NDS_PAGE || !r->manifest_bytes ||
       r->manifest_bytes>NDS_CHECKPOINT_MAX || r->offset!=p->checkpoint_written ||
       r->offset>r->manifest_bytes || r->bytes>r->manifest_bytes-r->offset ||
       (p->checkpoint_bytes && p->checkpoint_bytes!=r->manifest_bytes)) return -EINVAL;
    e=snapshot_current(p);if(e) return e;
    /* A failed append/flush is terminal for this upload. It cannot silently
     * resume at an uncertain offset or replace a published BEGIN. */
    if(p->journal && !p->checkpoint_bytes) return -ESTALE;
    snapshot_busy=true;
    if(!p->journal) {
        e=entry_path(st,PACK_JOURNAL,0,st->path);
        if(!e) e=sysvc_error(vfs_mkdir(&st->t,st->path,0));
        if(!e) {
            p->journal=true;p->checkpoint_bytes=r->manifest_bytes;
            sha256_init(&p->checkpoint_digest);
            if(p->flags&NDS_NEXT) e=write_new(st,PACK_JOURNAL,"new.ndp",p->next.m,p->next.m->size);
            if(!e && (p->flags&NDS_OLD)) e=write_new(st,PACK_JOURNAL,"old.ndp",st->previous.m,st->previous.m->size);
            /* Round 33: the companion's records, so a stage left before BEGIN is found. */
            if(!e && (p->flags&NDS_NEXT2)) e=write_new(st,PACK_JOURNAL,"new2.ndp",p->next2.m,p->next2.m->size);
            if(!e && (p->flags&NDS_OLD2)) e=write_new(st,PACK_JOURNAL,"old2.ndp",p->old2.m,p->old2.m->size);
        }
    }
    if(!e) e=entry_path(st,PACK_JOURNAL,"checkpoint.tmp",st->path);
    int fd=e?e:vfs_open(&st->t,st->path,VFS_WRITE|(r->offset?0:VFS_CREATE|VFS_EXCLUSIVE),VFS_DENY_ALL,0);
    if(fd<0) e=sysvc_error(fd);
    uint64_t position;size_t done=0;
    if(!e) e=sysvc_error(vfs_seek(&st->t,fd,r->offset,VFS_SEEK_SET,&position));
    if(!e) e=sysvc_error(vfs_write(&st->t,fd,data,r->bytes,&done));
    if(!e && done!=r->bytes) e=-EIO;
    if(!e) e=sysvc_error(vfs_commit(&st->t,fd));
    if(fd>=0) { int closed=sysvc_error(vfs_close(&st->t,fd));if(!e) e=closed; }
    if(!e) e=snapshot_match(service,initiator,r);
    if(!e) e=snapshot_current(p);
    if(!e) { sha256_update(&p->checkpoint_digest,data,r->bytes);p->checkpoint_written+=r->bytes; }
    else if(p->journal) p->checkpoint_bytes=0;
    snapshot_busy=false;return e;
}
int sysvc_pack_checkpoint_seal(struct security_subject *service,struct security_subject *initiator,struct nds_request *r)
{
    if(snapshot_busy) return -EBUSY;
    int e=snapshot_match(service,initiator,r);if(e) return e;
    struct pack_snapshot *p=snapshot;struct store *st=p->store;
    if((r->flags&~(NDS_LIVE|NDS_CLASS)) || p->recovery || !p->journal || !p->checkpoint_bytes ||
       p->checkpoint_written!=p->checkpoint_bytes) return -EINVAL;
    e=snapshot_current(p);if(e) return e;
    snapshot_busy=true;e=checkpoint_selection(p);
    /* BEGIN reserves only the selected package namespace. Without this
     * check, rollback of a not-yet-published fresh install could mistake an
     * existing unrelated directory without a manifest for partial cleanup. */
    if(!e && (p->flags&NDS_NEXT) && (!(p->flags&NDS_OLD) || !equal(p->next.m->package,st->previous.m->package))) {
        e=directory_present(st,p->next.m->package);if(e>0) e=-EEXIST;
    }
    if(!e && (p->flags&NDS_OLD)) {
        char backup[80];size_t n=strlen(st->previous.m->package);
        memcpy(backup,st->previous.m->package,n);memcpy(backup+n,".remove",8);
        e=directory_present(st,backup);if(e>0) e=-EEXIST;
    }
    char a[FS_PATH_BYTES],b[FS_PATH_BYTES];
    if(!e) e=entry_path(st,PACK_JOURNAL,"checkpoint.tmp",a);
    if(!e) e=entry_path(st,PACK_JOURNAL,"checkpoint.ndp",b);
    if(!e) e=sysvc_error(vfs_rename(&st->t,a,b));
    struct pack_begin *begin=&st->begin;
    if(!e) {
        memset(begin,0,sizeof(*begin));begin->version=(r->flags&NDS_LIVE)?3:2;begin->size=sizeof(*begin);
        begin->removing=!(p->flags&NDS_NEXT);begin->checkpoint_bytes=p->checkpoint_bytes;
        sha256_final(&p->checkpoint_digest,begin->checkpoint_hash);
        uint8_t actual[32];e=checkpoint_hash(st,p->checkpoint_bytes,actual);
        if(!e && memcmp(actual,begin->checkpoint_hash,32)) e=-ESTALE;
        if(p->flags&NDS_NEXT) { memcpy(begin->next,p->next.m->package,64);memcpy(begin->next_seal,p->next.m->seal,32); }
        if(p->flags&NDS_OLD) { memcpy(begin->previous,st->previous.m->package,64);memcpy(begin->previous_seal,st->previous.m->seal,32); }
        begin_hash(begin,begin->seal);
    }
    /* fx-ndis round 11: the destination-file plan before BEGIN. */
    if(!e) {
        st->subject=p->initiator;
        e=pack_files_prepare(st,(p->flags&NDS_NEXT)?p->next.m:NULL,st->stage,(p->flags&NDS_OLD)?st->previous.m:NULL,
                             (p->flags&NDS_OLD)?st->previous.m->package:NULL,(r->flags&NDS_CLASS) && (p->flags&NDS_NEXT));
    }
    /* Round 33 (agent D): the companion's folders, and its carried files. */
    if(!e && (p->flags&NDS_NEXT2)) e=companion_seal(st,p);
    if(!e) e=write_new(st,PACK_JOURNAL,"begin.tmp",begin,sizeof(*begin));
    if(!e) e=pack_barrier(st,"checkpoint-prepared");
    if(!e) e=snapshot_match(service,initiator,r);
    if(!e && !sysvc_admin(initiator)) e=-EPERM;
    if(!e) e=snapshot_current(p);
    if(!e) {
        uint8_t actual[32];e=checkpoint_hash(st,begin->checkpoint_bytes,actual);
        if(!e && memcmp(actual,begin->checkpoint_hash,32)) e=-ESTALE;
    }
    if(!e) e=entry_path(st,PACK_JOURNAL,"begin.tmp",a);
    if(!e) e=entry_path(st,PACK_JOURNAL,"begin.ndp",b);
    if(!e) e=sysvc_error(vfs_rename(&st->t,a,b));
    if(!e) e=pack_barrier(st,"checkpoint-durable");
    if(!e) memcpy(p->recovery_begin,begin->seal,32);
    /* Repeated SEAL/append must never rewrite immutable durable input. */
    p->checkpoint_bytes=0;snapshot_busy=false;return e;
}
static int live_eligible(const struct pack_snapshot *p,const struct sysvc_pack_ops *ops)
{
    const struct ndp_manifest *m=(p->flags&NDS_NEXT)?p->next.m:p->store->previous.m;
    return ops->present(ops->ctx,&m->device)==1 && ops->busy(ops->ctx,&m->device)==0 &&
        (!(p->flags&NDS_NEXT) || !m->enabled ||
         ops->qualified(ops->ctx,&m->device,m->files[m->binary].hash,m->seal)==1)?0:-EBUSY;
}
/* These calls are available only to the retained SYSTEM REGISTRY participant.
 * No ownership bytes/manifest/decision are accepted from its client. */
int sysvc_pack_live(struct security_subject *service,struct security_subject *initiator,
                    const struct sysvc_pack_ops *ops,struct nds_request *r)
{
    if(snapshot_busy) return -EBUSY;
    int e=snapshot_match(service,initiator,r);if(e) return e;
    struct pack_snapshot *p=snapshot;struct store *st=p->store;
    if(p->recovery || !p->journal || !ops || !ops->present || !ops->busy || !ops->qualified ||
       (r->action!=NDS_APPLY && r->action!=NDS_COMMIT && r->action!=NDS_FINISH)) return -EINVAL;
    if(r->action==NDS_APPLY?p->applying:!p->applied) return -ESTALE;
    if(!sysvc_admin(initiator)) return -EPERM;
    snapshot_busy=true;
    e=read_begin(st);
    if(!e && (st->begin.version!=3 || memcmp(st->begin.seal,p->recovery_begin,32))) e=-ESTALE;
    if(!e) {
        e=journal_recover(st);
        if(e==-EAGAIN && st->registry_pending) e=0;
    }
    if(!e && (st->registry_forward!=(r->action==NDS_FINISH))) e=-ESTALE;
    if(!e && r->action!=NDS_FINISH) e=live_eligible(p,ops);
    if(!e && r->action==NDS_APPLY) {
        e=snapshot_current(p);
        if(!e && (p->flags&NDS_NEXT)) e=verify_directory(st,st->stage,p->next.m);
        if(!e && (p->flags&NDS_OLD)) e=verify_directory(st,st->previous.m->package,st->previous.m);
        /* fx-ndis round 33 (lead decision 2): a removed or replaced network
         * component leaves the running hosts before the first file step;
         * refused (a component in transition) before any APPLY mutation. */
        if(!e) {
            const int released=component_release(st,ops,(p->flags&NDS_OLD)?st->previous.m:NULL,(p->flags&NDS_OLD)?st->previous.m->package:NULL,
                                            (p->flags&NDS_NEXT)?p->next.m:NULL,(p->flags&NDS_NEXT)!=0);
            if(released<0) e=released;
        }
        /* Any mutation makes this a recovery-only attempt on failure. Version
         * watches intentionally cannot certify the manifests we now replace. */
        if(!e) p->applying=true;
        struct ndp_reg_ledger *ledger=0;
        if(!e && (p->flags&NDS_NEXT)) {
            e=record_set(&st->scratch,p->next.m);if(!e) e=journal_bound(st,st->scratch.m,&ledger);
            if(!e && ledger) e=write_new(st,st->stage,"ownership.ndp",ledger,ledger->size);
            if(!e && ledger) e=write_new(st,PACK_JOURNAL,"bound.ndp",st->scratch.m,st->scratch.m->size);
            if(!e && ledger) e=pack_barrier(st,"ownership-prepared");
            if(!e && ledger) e=remove_entry(st,st->stage,"manifest.ndp");
            if(!e && ledger) e=pack_barrier(st,"ownership-unlinked");
            char a[FS_PATH_BYTES],b[FS_PATH_BYTES];
            if(!e && ledger) e=entry_path(st,PACK_JOURNAL,"bound.ndp",a);
            if(!e && ledger) e=entry_path(st,st->stage,"manifest.ndp",b);
            if(!e && ledger) e=sysvc_error(vfs_rename(&st->t,a,b));
            if(!e && ledger) e=pack_barrier(st,"ownership-published");
            if(!e) e=verify_directory(st,st->stage,st->scratch.m);
            /* fx-ndis round 33: binding the ownership ledger re-sealed the
             * staged record; the written values carried to the stage (round 22
             * config_carry, round 33 release_keep) follow that seal. */
            if(!e && memcmp(st->scratch.m->seal,p->next.m->seal,32)) e=stage_config_rebind(st,p->next.m->seal,st->scratch.m->seal);
        }
        ledger_release(ledger);
        /* Round 33 (agent D): the companion's ownership binding. */
        if(!e && (p->flags&NDS_NEXT2)) e=companion_apply_bind(st,p);
        if(!e) e=snapshot_match(service,initiator,r);
        if(!e && !sysvc_admin(initiator)) e=-EPERM;
        if(!e) e=live_eligible(p,ops);
        if(!e && (p->flags&NDS_OLD)) {
            char backup[80];size_t n=strlen(st->previous.m->package);
            memcpy(backup,st->previous.m->package,n);memcpy(backup+n,".remove",8);
            e=rename_directory(st,st->previous.m->package,backup);
            if(!e) e=pack_barrier(st,"previous-detached");
        }
        if(!e && (p->flags&NDS_NEXT)) e=rename_directory(st,st->stage,p->next.m->package);
        if(!e) e=pack_barrier(st,"next-published");
        if(!e && (p->flags&NDS_NEXT2)) e=companion_publish(st,p);   /* round 33 */
        if(!e) { st->subject=p->initiator;e=pack_files_apply(st); }
        if(!e) p->applied=true;
    } else if(!e && r->action==NDS_COMMIT) {
        if(p->flags&NDS_NEXT) {
            e=record_set(&st->scratch,p->next.m);struct ndp_reg_ledger *ledger=0;
            e=journal_bound(st,st->scratch.m,&ledger);ledger_release(ledger);
            if(!e) e=record_matches(st,p->next.m->package,st->scratch.m->seal);
            if(!e) e=verify_directory(st,p->next.m->package,st->scratch.m);
        }
        if(!e && (p->flags&NDS_OLD)) {
            char backup[80];size_t n=strlen(st->previous.m->package);
            memcpy(backup,st->previous.m->package,n);memcpy(backup+n,".remove",8);
            e=record_matches(st,backup,st->previous.m->seal);
            if(!e) e=verify_directory(st,backup,st->previous.m);
        }
        if(!e && (p->flags&NDS_NEXT2)) e=companion_commit_check(st,p);   /* round 33 */
        if(!e) e=snapshot_match(service,initiator,r);
        if(!e && !sysvc_admin(initiator)) e=-EPERM;
        if(!e) e=live_eligible(p,ops);
        /* The trusted broker calls COMMIT only after its exact hive flushes. */
        if(!e) e=journal_commit(st);
    } else if(!e) {
        st->registry_ready=true;e=journal_recover(st);st->registry_ready=false;
        if(!e) { p->journal=false;p->staged=false;p->staged2=false; }
        /* Round 12 decision 1: the committed DelService STOPSERVICE requests. */
        if(!e) pack_services_stop(st,ops);
    }
    snapshot_busy=false;return e;
}
int sysvc_pack_registry_recovery(struct security_subject *service,struct nds_request *r,void *out)
{
    if(!snapshot_service(service)) return -EPERM;
    if(snapshot_busy) return -EBUSY;
    sysvc_pack_snapshot_reap();
    int e=0;
    if(r->action==NDS_RECOVER_OPEN) {
        if(snapshot) return -EBUSY;
        if(snapshot_serial==UINT64_MAX) return -EOVERFLOW;
        snapshot_busy=true;
        struct pack_snapshot *p=fs_contig_alloc(sizeof(*p));
        if(!p) { snapshot_busy=false;return -ENOMEM; }
        memset(p,0,sizeof(*p));p->recovery=true;
        e=security_subject_get(service);if(!e) p->service=service;
        if(!e) e=store_open(&p->store);
        if(!e) {
            int present=directory_present(p->store,PACK_JOURNAL);
            if(present<=0) e=present?present:-ENOENT;
        }
        if(!e) e=store_lock(p->store);
        if(!e) e=journal_recover(p->store);
        if(e==-EAGAIN && p->store && p->store->registry_pending) {
            p->token=++snapshot_serial;snapshot=p;
            r->token_lo=(uint32_t)p->token;r->token_hi=(uint32_t)(p->token>>32);
            r->manifest_bytes=p->store->begin.checkpoint_bytes;
            p->checkpoint_bytes=r->manifest_bytes;p->recovery_forward=p->store->registry_forward;
            memcpy(p->recovery_begin,p->store->begin.seal,32);
            memset(r->name,0,sizeof(r->name));memcpy(r->name,p->store->begin.checkpoint_hash,32);
            r->flags=p->store->registry_forward?NDS_RECOVER_COMMITTED:0;e=0;
        } else { if(!e) e=-ENOENT;(void)snapshot_drop(p); }
        snapshot_busy=false;return e;
    }
    e=snapshot_match(service,0,r);if(e) return e;
    struct pack_snapshot *p=snapshot;
    if(!p->recovery) return -EACCES;
    snapshot_busy=true;
    if(r->action==NDS_RECOVER_READ) {
        uint32_t total=p->checkpoint_bytes;
        if(!out || !r->bytes || r->bytes>NDS_PAGE || r->offset>total) e=-EINVAL;
        else {
            if(r->bytes>total-r->offset) r->bytes=total-r->offset;
            e=checkpoint_read(p->store,"checkpoint.ndp",r->offset,out,r->bytes);
        }
    } else if(r->action==NDS_RECOVER_FINISH) {
        /* The acknowledgement belongs to the exact decision returned at OPEN.
         * A changed/removed COMMIT or replaced BEGIN cannot select a different
         * filesystem outcome after the broker already replayed its hives. */
        e=read_begin(p->store);
        if(e==-ENOENT && p->finish_started) e=0; /* our interrupted retirement */
        else if(!e) {
            if(memcmp(p->store->begin.seal,p->recovery_begin,32)) e=-ESTALE;
            uint8_t decision[32];
            if(!e) {
                int found=read_blob(p->store,PACK_JOURNAL,"commit.ndp",decision,32);
                if(found && found!=-ENOENT) e=found;
                else if(p->recovery_forward?(found || memcmp(decision,p->recovery_begin,32)):!found) e=-ESTALE;
            }
        }
        if(!e) {
            p->finish_started=true;p->store->registry_ready=true;
            e=journal_recover(p->store);p->store->registry_ready=false;
        }
        /* FINISH failure retains all inputs and the exclusive handle for
         * retry; CLOSE merely releases it and never retires recovery. */
        if(!e) { snapshot=0;e=snapshot_drop(p); }
    } else if(r->action==NDS_RECOVER_CLOSE) { snapshot=0;e=snapshot_drop(p); }
    else e=-EINVAL;
    snapshot_busy=false;return e;
}
