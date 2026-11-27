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
#include "../ndis/reg_effects.h"
#include "../../../sdk/private/ndis_store.h"
#include "../../../sdk/private/pack_stream.h"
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
_Static_assert(sizeof(struct ndp_manifest) == CIUKI_DRIVER_PACK_MANIFEST_BYTES, "driver pack manifest ABI");
_Static_assert(NDP_FILES == CIUKI_DRIVER_PACK_FILES, "driver pack file bound");
_Static_assert(NDS_CHECKPOINT_MAX==3u*(4u*1024u*1024u+40u)+2u*sizeof(struct ndp_manifest)+sizeof(struct ndp_reg_plan)+1024u,
               "private checkpoint extent bound");
#define COPY_BYTES 4096u
#define PACK_JOURNAL "_ndp.transaction"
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

/* One heap area per request (a vfs_table alone is about 20 KiB). path is the
 * helpers' scratch; callers keep their own paths in stage/final/pattern. */
struct store {
    struct vfs_table t;
    unsigned drive;
    bool table;
    int lock;
    char root[FS_PATH_BYTES], path[FS_PATH_BYTES], pattern[FS_PATH_BYTES];
    char stage_path[FS_PATH_BYTES], final_path[FS_PATH_BYTES];
    char stage[80], found[64], removing[64];
    struct vfs_find find;
    struct fat_entry entry;
    struct ndp_manifest scratch;
    struct ndp_manifest previous;
    struct ndp_manifest observed;
    uint8_t buffer[COPY_BYTES];
    struct pack_begin begin;
    bool registry_ready;
    bool registry_forward;
    bool registry_pending;
};
static void sysvc_pack_snapshot_reap(void);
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
    int e = sysvc_table(&st->t, 0, &st->drive);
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
/* One whole record: a valid manifest image (manifest, remove, transaction). */
static int read_record(struct store *st, const char *directory, const char *name, struct ndp_manifest *m)
{
    int e = entry_path(st, directory, name, st->path);
    int fd = e ? e : vfs_open(&st->t, st->path, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return fd == -FS_ENOTDIR ? -ENOENT : sysvc_error(fd);
    struct fat_entry entry; uint64_t position; size_t at = 0;
    memset(m, 0, sizeof(*m));
    e = sysvc_error(vfs_handle_stat(&st->t, fd, &entry, &position));
    if (!e && !ndp_manifest_extent(entry.size)) e = -EINVAL;
    while (!e && at < entry.size) {
        size_t got = 0;
        e = sysvc_error(vfs_read(&st->t, fd, (uint8_t *)m + at, entry.size - at, &got));
        if (!e && !got) e = -EIO;
        at += got;
    }
    int closed = sysvc_error(vfs_close(&st->t, fd));
    if (!e) e = closed;
    return e ? e : entry.size == m->size && ndp_manifest_valid(m) ? 0 : -EINVAL;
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
    uint8_t zero[32]={0};
    if (!r && memcmp(m->ownership_hash,zero,32)) r=remove_entry(st,directory,"ownership.ndp");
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
    return e ? e : memcmp(st->observed.seal, seal, 32) ? -EILSEQ : 0;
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
    const char *files[] = { "begin.tmp", "commit.tmp", "commit.ndp", "new.ndp", "old.ndp", "checkpoint.tmp", "checkpoint.ndp", "bound.ndp" };
    for (unsigned i = 0; !e && i < sizeof(files)/sizeof(files[0]); i++) e = remove_entry(st, PACK_JOURNAL, files[i]);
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
static int journal_bound(struct store *st,struct ndp_manifest *m,struct ndp_reg_ledger **out)
{
    *out=0;
    if(m->version==1) return m->effect_count?-EILSEQ:0;
    uint8_t h[64]={0},uid[4]={0};
    int e=checkpoint_read(st,"checkpoint.ndp",0,h,sizeof(h));
    if(!e) e=checkpoint_read(st,"checkpoint.ndp",64,uid,sizeof(uid));
    uint32_t next=checkpoint_u32(h+24),old=checkpoint_u32(h+28);
    uint64_t offset=424ull+next+old+offsetof(struct ndp_reg_plan,owned);
    if(!e && (memcmp(h,"NDJ1",4) || checkpoint_u32(h+4)!=1 || checkpoint_u32(h+8)!=64 ||
       next!=m->size || checkpoint_u32(h+32)!=sizeof(struct ndp_reg_plan) ||
       offset+sizeof(struct ndp_reg_ledger)>st->begin.checkpoint_bytes)) e=-EILSEQ;
    struct ndp_reg_ledger *l=e?0:fs_contig_alloc(sizeof(*l));
    if(!e && !l) e=-ENOMEM;
    if(!e) e=checkpoint_read(st,"checkpoint.ndp",(uint32_t)offset,l,sizeof(*l));
    if(!e && (!ndp_reg_ledger_valid(l) || l->uid!=checkpoint_u32(uid))) e=-EILSEQ;
    if(!e) e=ndp_reg_bind(m,l);
    if(e) fs_contig_free(l,sizeof(*l));else *out=l;
    return e;
}
/* Rollback may encounter either side of the manifest switch. The checkpoint
 * derives both identities; no filename or missing manifest grants a new claim. */
static int cleanup_bound(struct store *st,const char *directory,const struct ndp_manifest *m)
{
    int e=directory_present(st,directory);if(e<=0) return e;
    e=record_matches(st,directory,m->seal);
    if(e==-EILSEQ && !memcmp(st->observed.seal,st->begin.next_seal,32)) e=0;
    if(e && e!=-ENOENT) return e;
    return cleanup(st,directory,m);
}
/* Idempotent rollback before COMMIT, cleanup after it. All inventory comes
 * from sealed, SYSTEM-only immutable records, never a directory scan. */
static int journal_recover(struct store *st)
{
    st->registry_pending=false;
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
            char staged[80]; size_t n = strlen(st->scratch.package);
            memcpy(staged, st->scratch.package, n); memcpy(staged + n, ".stage", 7);
            int exists = directory_present(st, staged);
            if (exists < 0) return exists;
            if (exists) {
                e = read_record(st, staged, "transaction.ndp", &st->observed);
                if (e || memcmp(st->observed.seal, st->scratch.seal, 32)) return e ? e : -EILSEQ;
                if ((e = cleanup_owned(st, staged, &st->scratch))) return e;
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
        if (e || strncmp(st->scratch.package, b->next, sizeof(b->next)) || memcmp(st->scratch.seal, b->next_seal, 32)) return e ? e : -EILSEQ;
    }
    if (old) {
        e = read_record(st, PACK_JOURNAL, "old.ndp", &st->previous);
        if (e || strncmp(st->previous.package, b->previous, sizeof(b->previous)) || memcmp(st->previous.seal, b->previous_seal, 32)) return e ? e : -EILSEQ;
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
        struct ndp_reg_ledger *ledger=0;e=journal_bound(st,&st->scratch,&ledger);
        fs_contig_free(ledger,sizeof(*ledger));if(e) return e;
    }
    if (commit) {
        if (!b->removing && (e = record_matches(st, b->next, st->scratch.seal))) return e;
        if (!b->removing && (e = verify_directory(st, b->next, &st->scratch))) return e;
        if (!b->removing && (e = remove_entry(st, b->next, "transaction.ndp"))) return e;
        if (old && (e = cleanup_owned(st, backup, &st->previous))) return e;
    } else {
        int saved = old ? directory_present(st, backup) : 0;
        if (saved < 0) return saved;
        if (saved && (e = record_matches(st, backup, b->previous_seal))) return e;
        if (!b->removing && (!old || saved || !equal(b->next, b->previous))) {
            e = b->version==3?cleanup_bound(st,b->next,&st->scratch):cleanup_owned(st, b->next, &st->scratch);
            if (e) return e;
        }
        if (saved) {
            if ((e = rename_directory(st, backup, b->previous))) return e;
        } else if (old && (e = record_matches(st, b->previous, b->previous_seal))) return e;
        if (!b->removing && (e = b->version==3?cleanup_bound(st,stage,&st->scratch):cleanup_owned(st, stage, &st->scratch))) return e;
    }
    e = pack_barrier(st, commit ? "recovered-commit" : "recovered-rollback");
    return e ? e : journal_clear(st);
}
static int journal_begin(struct store *st, const struct ndp_manifest *m, bool replacing, bool removing)
{
    struct pack_begin *b = &st->begin;
    memset(b, 0, sizeof(*b)); b->version = 1; b->size = PACK_BEGIN_V1; b->removing = removing;
    if (!removing) { memcpy(b->next, m->package, sizeof(b->next)); memcpy(b->next_seal, m->seal, 32); }
    if (replacing) { memcpy(b->previous, st->previous.package, sizeof(b->previous)); memcpy(b->previous_seal, st->previous.seal, 32); }
    sha256(b, offsetof(struct pack_begin, seal), b->seal);
    int e = entry_path(st, PACK_JOURNAL, 0, st->path);
    if (!e) e = sysvc_error(vfs_mkdir(&st->t, st->path, 0));
    if (!e && !removing) e = write_new(st, PACK_JOURNAL, "new.ndp", m, m->size);
    if (!e && replacing) e = write_new(st, PACK_JOURNAL, "old.ndp", &st->previous, st->previous.size);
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
    }
    reason_set(reason, e ? "Driver package recovery must finish before loading adapters." : "");
    store_close(st);
    return e;
}

enum found { FOUND_NONE, FOUND_INSTALLED, FOUND_REMOVING };
/* The device's package folder (st->found): installed (manifest.ndp), or an
 * interrupted removal (remove.ndp, or the importer's older <package>.remove
 * folder). An installed package wins over a removal of the same device; two
 * installed packages for one device are contradictory (EEXIST). The found
 * record is left in st->scratch. */
static int find_package(struct store *st, const struct ndp_device *d, enum found *found)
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
            if (kind != FOUND_NONE && !memcmp(&st->scratch.device, d, sizeof(*d))) {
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
    if(ciuki_pack_stream_init_alloc(stream,in.bytes,pack_read,&input,member,pack_alloc,pack_release,NULL) || stream->bytes!=file->bytes) {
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
    return n < CIUKI_DRIVER_PACK_SOURCE_BYTES && ndp_relative(s);
}
static int stage_build(struct store *st, const struct sysvc_pack_ops *ops, const struct ndp_manifest *m,
                       const char (*sources)[192])
{
    int e = write_new(st, st->stage, "transaction.ndp", m, m->size);
    for (unsigned i = 0; !e && i < m->file_count; i++) e = copy_in(st, ops, sources[i], &m->files[i]);
    size_t head=ndp_registry_head_bytes(m),tail=m->parameter_count*sizeof(struct ndp_parameter)-head;
    if (!e) e = write_new_pair(st, st->stage, "registry.ndp",m->parameters,head,m->extra_parameters,tail);
    if (!e) e = write_new(st, st->stage, "manifest.ndp", m, m->size);
    if (!e) e = verify_directory(st, st->stage, m);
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
    bool same = !read_record(st, st->stage, "transaction.ndp", &st->scratch) && !memcmp(st->scratch.seal, m->seal, 32) &&
                !cleanup(st, st->stage, &st->scratch);
    return same ? 0 : -EBUSY;
}
int sysvc_pack_install(struct security_subject *s, const struct sysvc_pack_ops *ops, const struct ndp_manifest *m,
                       const char (*sources)[192], char reason[SYSVC_REASON])
{
    const struct ciuki_credential *c = s ? security_subject_credential(s) : 0;
    reason_set(reason, "");
    if (!sysvc_admin(s)) { reason_set(reason, "You must be an administrator to install driver packages."); return -EPERM; }
    if (!ops || !ops->open || !ops->present || !ops->busy || !ops->qualified || !m || !sources ||
        !ndp_manifest_valid(m) || equal(m->package, PACK_JOURNAL) || equal(m->package, PACK_LOCK) ||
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
                       ops->busy(ops->ctx, &m->device) != 0)) {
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
    e = find_package(st, &m->device, &found);
    if (e) { reason_set(reason, "The installed packages could not be read."); goto done; }
    if (found == FOUND_REMOVING && cleanup(st, st->found, &st->scratch)) {
        reason_set(reason, "An earlier removal needs to finish; remove the package again."); e = -EBUSY; goto done;
    }
    bool replacing = found == FOUND_INSTALLED;
    if(replacing && !ndp_manifest_local_only(&st->scratch)) {
        reason_set(reason,"Updating owned registry effects requires the SYSTEM registry transaction participant.");
        e=-EOPNOTSUPP;goto done;
    }
    char previous[64] = "", backup[64] = "";
    if (replacing) {
        if (ops->busy(ops->ctx, &m->device) != 0) {
            reason_set(reason, "Disable the adapter before updating its driver."); e = -EBUSY; goto done;
        }
        st->previous = st->scratch;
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
    e = stage_build(st, ops, m, sources);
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
        ((replacing || m->enabled) && ops->busy(ops->ctx, &m->device) != 0) ||
        (m->enabled && ops->qualified(ops->ctx, &m->device, m->files[m->binary].hash, m->seal) != 1)) {
        e = -EBUSY;
        (void)cleanup(st, st->stage, m);
        reason_set(reason, "Device or driver host changed during staging; no installed package changed.");
        goto done;
    }
    e = journal_begin(st, m, replacing, false);
    if (!e && replacing) e = rename_directory(st, previous, backup);
    if (!e && replacing) e = pack_barrier(st, "previous-detached");
    if (!e) e = rename_directory(st, st->stage, m->package);
    if (!e) e = pack_barrier(st, "next-published");
    if (!e) e = journal_commit(st);
    if (!e) e = journal_recover(st);
    if (e) {
        /* Replay may roll back an uncommitted apply or finish a committed one.
         * On another I/O failure retain every record for the next boot. */
        int recovered = journal_recover(st);
        if (!recovered) recovered = cleanup_owned(st, st->stage, m);
        reason_set(reason, recovered ? "Driver package transaction interrupted; recovery is required before loading adapters." :
                   "Driver package transaction recovered; refresh the installed driver before retrying.");
    } else reason_set(reason, replacing ? "Driver updated. Restart the computer to use the new driver." : m->reason);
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
    e = find_package(st, d, &found);
    struct ndp_manifest *m = &st->scratch;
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
        st->previous = *m;
        if (!e) e = journal_begin(st, m, true, true);
        if (!e) e = rename_directory(st, st->found, backup);
        if (!e) e = pack_barrier(st, "previous-detached");
        if (!e) e = journal_commit(st);
        if (!e) e = journal_recover(st);
        if (e) {
            int recovered = journal_recover(st);
            reason_set(reason, recovered ? "Removal interrupted; driver package recovery is required." :
                       "Removal transaction recovered; refresh the installed driver before retrying.");
        } else reason_set(reason, "Driver package removed. Native driver remains the default.");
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
    struct ndp_manifest next;
    struct frozen_pack packs[2];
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
    for(unsigned i=0;i<2;i++) if(p->packs[i].initialized) {
        for(unsigned j=0;j<p->packs[i].count;j++) vfs_version_unpin(&p->packs[i].files[j].pin);
        vfs_table_destroy(&p->packs[i].table);
    }
    if(p->journal && !p->recovery) e=journal_recover(p->store);
    if(!e && p->staged && !p->recovery) e=cleanup_owned(p->store,p->store->stage,&p->next);
    store_close(p->store);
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
    e=frozen_add(p,which,directory,"manifest.ndp",m->size);
    if(!e) e=frozen_add(p,which,directory,"registry.ndp",m->parameter_count*sizeof(m->parameters[0]));
    for(unsigned i=0;!e && i<m->file_count;i++) e=frozen_add(p,which,directory,m->files[i].name,m->files[i].bytes);
    uint8_t zero[32]={0};
    if(!e && memcmp(m->ownership_hash,zero,32)) e=frozen_add(p,which,directory,"ownership.ndp",sizeof(struct ndp_reg_ledger));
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
    for(unsigned i=0;i<2;i++) {
        const struct frozen_pack *f=&p->packs[i];
        for(unsigned j=0;j<f->count;j++)
            if(!vfs_version_current(f->table.vfs,f->volume,&f->files[j].version)) return -ESTALE;
    }
    return 0;
}
int sysvc_pack_snapshot_open(struct security_subject *service,struct security_subject *initiator,
                             const struct sysvc_pack_ops *ops,const struct ndp_manifest *m,
                             const struct ndp_device *device,const char (*sources)[192],struct nds_request *r)
{
    if(!snapshot_service(service) || !sysvc_admin(initiator) ||
       security_subject_check(initiator,(CIUKI_SECURITY_SERVICE_REGISTRY<<16)|1,0)) return -EPERM;
    if(!r || (r->flags!=0 && r->flags!=NDS_REMOVE) || !ops || !ops->present || !ops->busy || !ops->qualified ||
       (!r->flags && (!m || !sources || !ops->open || !ndp_manifest_valid(m))) || (r->flags && !device)) return -EINVAL;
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
    const struct ndp_device *d=m?&m->device:device;
    if(ops->present(ops->ctx,d)!=1 || ops->busy(ops->ctx,d)!=0) { e=-EBUSY;goto fail; }
    if(m) {
        uint8_t zero[32]={0};
        if(equal(m->package,PACK_JOURNAL) || equal(m->package,PACK_LOCK) || memcmp(m->ownership_hash,zero,32) ||
           strncmp(m->reason,m->enabled?NDP_QUALIFIED:NDP_DISABLED,sizeof(m->reason))) { e=-EINVAL;goto fail; }
        for(unsigned i=0;i<m->file_count;i++) if(!source_valid(sources[i])) { e=-EINVAL;goto fail; }
    }
    e=store_open(&p->store);if(e) goto fail;
    struct store *st=p->store;
    e=sysvc_error(vfs_mkdir(&st->t,st->root,0));if(e==-EEXIST) e=0;
    if(!e) e=store_lock(st);
    if(!e) e=journal_recover(st);
    enum found found=FOUND_NONE;
    if(!e) e=find_package(st,d,&found);
    if(!e && found==FOUND_REMOVING) e=-EBUSY;
    if(e) goto fail;
    if(found==FOUND_INSTALLED) {
        st->previous=st->scratch;
        e=frozen_open(p,1,st->found,&st->previous);if(e) goto fail;p->flags|=NDS_OLD;
    } else if(!m) { e=-ENOENT;goto fail; }
    if(m) {
        p->next=*m;
        size_t n=strlen(m->package);memcpy(st->stage,m->package,n);memcpy(st->stage+n,".stage",7);
        e=entry_path(st,st->stage,0,st->stage_path);
        if(!e) e=stage_free(st,m);
        if(!e) e=sysvc_error(vfs_mkdir(&st->t,st->stage_path,0));
        if(e) goto fail;
        p->staged=true;
        e=stage_build(st,ops,m,sources);if(e) goto fail;
        e=frozen_open(p,0,st->stage,m);if(e) goto fail;p->flags|=NDS_NEXT;
    }
    if(!snapshot_service(service) || !sysvc_admin(initiator) || ops->present(ops->ctx,d)!=1 ||
       ops->busy(ops->ctx,d)!=0 || (m && m->enabled && ops->qualified(ops->ctx,d,m->files[m->binary].hash,m->seal)!=1)) {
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
    if(snapshot->recovery || snapshot->applying || r->which>1 || !terminated_name(r->name) || !ndp_component(r->name) ||
       !out || !r->bytes || r->bytes>NDS_PAGE || !(snapshot->flags&(r->which?NDS_OLD:NDS_NEXT))) return -EINVAL;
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
    uint32_t next=p->flags&NDS_NEXT?p->next.size:0,old=p->flags&NDS_OLD?st->previous.size:0;
    uint32_t count=checkpoint_u32(h+20),bytes=p->checkpoint_bytes;
    if(bytes<64u+360u+next+old+308860u+64u+40u+32u ||
       memcmp(h,"NDJ1",4) || checkpoint_u32(h+4)!=1 || checkpoint_u32(h+8)!=64 ||
       checkpoint_u32(h+12)!=bytes || checkpoint_u32(h+16)!=p->flags || !count || count>3 ||
       checkpoint_u32(h+24)!=next || checkpoint_u32(h+28)!=old || checkpoint_u32(h+32)!=308860 ||
       checkpoint_u32(h+36)!=180 || checkpoint_u32(h+40)!=64) return -EILSEQ;
    for(unsigned i=44;i<64;i++) if(h[i]) return -EILSEQ;
    e=checkpoint_read(st,"checkpoint.tmp",64,h,4);if(e) return e;
    if(checkpoint_u32(h)!=security_subject_credential(p->initiator)->uid) return -ESTALE;
    uint32_t offset=424;
    for(unsigned which=0;which<2;which++) {
        const struct ndp_manifest *m=which?&st->previous:&p->next;uint32_t n=which?old:next;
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
            if(p->flags&NDS_NEXT) e=write_new(st,PACK_JOURNAL,"new.ndp",&p->next,p->next.size);
            if(!e && (p->flags&NDS_OLD)) e=write_new(st,PACK_JOURNAL,"old.ndp",&st->previous,st->previous.size);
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
    if((r->flags && r->flags!=NDS_LIVE) || p->recovery || !p->journal || !p->checkpoint_bytes ||
       p->checkpoint_written!=p->checkpoint_bytes) return -EINVAL;
    e=snapshot_current(p);if(e) return e;
    snapshot_busy=true;e=checkpoint_selection(p);
    /* BEGIN reserves only the selected package namespace. Without this
     * check, rollback of a not-yet-published fresh install could mistake an
     * existing unrelated directory without a manifest for partial cleanup. */
    if(!e && (p->flags&NDS_NEXT) && (!(p->flags&NDS_OLD) || !equal(p->next.package,st->previous.package))) {
        e=directory_present(st,p->next.package);if(e>0) e=-EEXIST;
    }
    if(!e && (p->flags&NDS_OLD)) {
        char backup[80];size_t n=strlen(st->previous.package);
        memcpy(backup,st->previous.package,n);memcpy(backup+n,".remove",8);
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
        if(p->flags&NDS_NEXT) { memcpy(begin->next,p->next.package,64);memcpy(begin->next_seal,p->next.seal,32); }
        if(p->flags&NDS_OLD) { memcpy(begin->previous,st->previous.package,64);memcpy(begin->previous_seal,st->previous.seal,32); }
        begin_hash(begin,begin->seal);
    }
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
    const struct ndp_manifest *m=(p->flags&NDS_NEXT)?&p->next:&p->store->previous;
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
        if(!e && (p->flags&NDS_NEXT)) e=verify_directory(st,st->stage,&p->next);
        if(!e && (p->flags&NDS_OLD)) e=verify_directory(st,st->previous.package,&st->previous);
        /* Any mutation makes this a recovery-only attempt on failure. Version
         * watches intentionally cannot certify the manifests we now replace. */
        if(!e) p->applying=true;
        struct ndp_reg_ledger *ledger=0;
        if(!e && (p->flags&NDS_NEXT)) {
            st->scratch=p->next;e=journal_bound(st,&st->scratch,&ledger);
            if(!e && ledger) e=write_new(st,st->stage,"ownership.ndp",ledger,sizeof(*ledger));
            if(!e && ledger) e=write_new(st,PACK_JOURNAL,"bound.ndp",&st->scratch,st->scratch.size);
            if(!e && ledger) e=pack_barrier(st,"ownership-prepared");
            if(!e && ledger) e=remove_entry(st,st->stage,"manifest.ndp");
            if(!e && ledger) e=pack_barrier(st,"ownership-unlinked");
            char a[FS_PATH_BYTES],b[FS_PATH_BYTES];
            if(!e && ledger) e=entry_path(st,PACK_JOURNAL,"bound.ndp",a);
            if(!e && ledger) e=entry_path(st,st->stage,"manifest.ndp",b);
            if(!e && ledger) e=sysvc_error(vfs_rename(&st->t,a,b));
            if(!e && ledger) e=pack_barrier(st,"ownership-published");
            if(!e) e=verify_directory(st,st->stage,&st->scratch);
        }
        fs_contig_free(ledger,sizeof(*ledger));
        if(!e) e=snapshot_match(service,initiator,r);
        if(!e && !sysvc_admin(initiator)) e=-EPERM;
        if(!e) e=live_eligible(p,ops);
        if(!e && (p->flags&NDS_OLD)) {
            char backup[80];size_t n=strlen(st->previous.package);
            memcpy(backup,st->previous.package,n);memcpy(backup+n,".remove",8);
            e=rename_directory(st,st->previous.package,backup);
            if(!e) e=pack_barrier(st,"previous-detached");
        }
        if(!e && (p->flags&NDS_NEXT)) e=rename_directory(st,st->stage,p->next.package);
        if(!e) e=pack_barrier(st,"next-published");
        if(!e) p->applied=true;
    } else if(!e && r->action==NDS_COMMIT) {
        if(p->flags&NDS_NEXT) {
            st->scratch=p->next;struct ndp_reg_ledger *ledger=0;
            e=journal_bound(st,&st->scratch,&ledger);fs_contig_free(ledger,sizeof(*ledger));
            if(!e) e=record_matches(st,p->next.package,st->scratch.seal);
            if(!e) e=verify_directory(st,p->next.package,&st->scratch);
        }
        if(!e && (p->flags&NDS_OLD)) {
            char backup[80];size_t n=strlen(st->previous.package);
            memcpy(backup,st->previous.package,n);memcpy(backup+n,".remove",8);
            e=record_matches(st,backup,st->previous.seal);
            if(!e) e=verify_directory(st,backup,&st->previous);
        }
        if(!e) e=snapshot_match(service,initiator,r);
        if(!e && !sysvc_admin(initiator)) e=-EPERM;
        if(!e) e=live_eligible(p,ops);
        /* The trusted broker calls COMMIT only after its exact hive flushes. */
        if(!e) e=journal_commit(st);
    } else if(!e) {
        st->registry_ready=true;e=journal_recover(st);st->registry_ready=false;
        if(!e) { p->journal=false;p->staged=false; }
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
