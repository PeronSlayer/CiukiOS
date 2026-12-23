#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
/* POSIX names over F1's drive namespace. Node changes share the short
 * namespace lock; filesystem work uses VFS_IO and drive reservations.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/vfs_hooks.h>
#include <ciuki/security.h>
#include "../fs/network_native.h"
#include "../fs/owner.h"
#include "../fs/native_namespace.h"
#pragma weak native_layout_views /* harnesses without the layout-1 view table */
#pragma weak nl_namespace_join
#pragma weak native_layout_map
#pragma weak nl_namespace_child_view
#pragma weak nl_namespace_entry_kind
#pragma weak nl_namespace_child_hidden
#pragma weak nl_namespace_root_view
#pragma weak nl_namespace_root_target
#pragma weak nl_namespace_root_hidden
/* Standalone legacy harnesses do not link the new policy engine. Its
 * subject-aware entry points still deny when the engine is unavailable. */
#pragma weak policy_epoch
#pragma weak policy_root
#pragma weak policy_child
#pragma weak policy_check
#pragma weak owner_object_proof
#include <ciuki/clock.h>
extern int32_t timezone_offset_at(int64_t) __attribute__((weak));
#include <ciuki/fat_native.h>
#include <ciuki/audio.h>
#include <ciuki/com.h>
#pragma weak com_device_open
#pragma weak com_snapshot
#include <ciuki/lpt.h>
#pragma weak lpt_device_open
#pragma weak lpt_snapshot
#pragma weak audio_device_open
#pragma weak vfs_fat_transaction_locked /* older standalone personality models */
#pragma weak vfs_dir_step_locked
#pragma weak vfs_dir_walk_locked
#pragma weak vfs_chain_clusters_locked
#pragma weak cache_lookup_version /* legacy fake-FAT models have no block cache */

static struct px_namespace *spaces;
/* fx-is5hl: native/Win32 walks do not use vfs.c's legacy name cache.
 * Keep only successful discoveries, with the same conservative publication
 * fencing. No authority is cached: resolve_once checks each component again.
 * Rows borrow pointers under the namespace lock; node_forget retires them. */
#define PX_LOOKUP_ROWS 32u
struct px_lookup_row {
    struct px_node *parent, *node;
    uint64_t sequence, epoch, accepted;
    uint32_t media, cache_epoch;
};
struct px_lookup_cache { struct px_lookup_row rows[PX_LOOKUP_ROWS]; unsigned next; };
static bool lookup_version(struct fat_volume *v, uint64_t *accepted, uint32_t *epoch)
{
    /* Direct cache writes (including an LFN corruption injection) need not
     * publish a FAT transaction. Their acceptance frontier also retires a
     * hint. This query does no transport. Logical providers keep their
     * original resolver, without a second cache/coherency protocol. */
    return cache_lookup_version && v->cache && v->dev && !v->dev->logical &&
        cache_lookup_version(v->cache,v->dev,accepted,epoch);
}
/* fx-dllcache2: negative lookups of the executable image search (a Win32
 * DLL search order candidate, a CreateProcess search-path candidate; only
 * resolutions flagged image_probe use them). A row says "no entry named
 * NAME in directory PARENT": it caches no authority (the walk checks every
 * component's TRAVERSE before it reaches the row, as before) and no node.
 * It is valid while the directory's change generation is unchanged
 * (vfs_directory_generation: every create, rename in or out, unlink or write
 * of an entry there advances it) and nothing re-published the namespace
 * (lookup epoch, media and block-cache epoch, drive attachment). FAT
 * namespace changes run under the drive's writer turn and record their
 * change before they finish; a transaction records it before its entry is
 * visible. So a row is taken only when no writer turn or mutation guard is
 * held on the drive (every finished change is in the generation), and used
 * only then (a change in flight is never hidden). Windows 98's loader does
 * not probe a failed path again within a load either; here the row lasts
 * until the directory changes. Rows borrow the parent pointer under the
 * namespace lock; node_forget retires them. Read-only, network and logical
 * volumes keep resolving every time. */
#pragma weak vfs_directory_generation
static bool node_available(const struct px_node *n);
#define PX_NEGATIVE_ROWS 64u
#define PX_NEGATIVE_NAME 64u
struct px_negative_row {
    struct px_namespace *space;
    struct px_node *parent;
    struct fat_volume *volume;
    uint64_t generation, epoch;
    uint32_t first, media, cache_epoch, drive_generation;
    char name[PX_NEGATIVE_NAME];
};
struct px_negative_fence { uint64_t generation; uint32_t cache_epoch; };
static struct px_negative_row *px_negative;
int negative_cache_reserve(void)
{
    if (px_negative) return 0;
    px_negative=kpages_alloc(PX_NEGATIVE_ROWS*sizeof(*px_negative));
    return px_negative ? 0 : -ENOMEM;
}
static unsigned px_negative_next;
struct px_negative_stats { uint64_t hits, stores; };
static struct px_negative_stats px_negative_stats;
/* The fence of directory p now, or false when p's lookups are not cached. */
static bool negative_fence(struct px_node *p, struct px_negative_fence *f)
{
    struct vfs *v = p->space->vfs;
    struct fat_volume *vol = p->volume;
    uint64_t accepted = 0;
    if (!vfs_directory_generation || !vol || p->ro || p->network || p->kind != PX_DIRECTORY || p->stale ||
        p->namespace_busy || p->drive >= 26 || !node_available(p) || vol->layout_recovery ||
        vol->layout_probe_pending || !vol->dev || vol->dev->quarantined ||
        (v->mutating & (1u << p->drive)) || v->turn_owner[p->drive] ||
        v->turn_depth[p->drive] || !lookup_version(vol, &accepted, &f->cache_epoch))
        return false;
    f->generation = vfs_directory_generation(v, vol, p->entry.first);
    return true;
}
static bool negative_hit(struct px_namespace *s, struct px_node *p, const char *name)
{
    if (!px_negative) return false;
    struct px_negative_fence f;
    size_t n = strlen(name);
    if (n >= PX_NEGATIVE_NAME) return false;
    bool fenced = false;
    for (unsigned i = 0; i < PX_NEGATIVE_ROWS; i++) {
        struct px_negative_row *r = &px_negative[i];
        if (r->space != s || r->parent != p || !path_equal(r->name, name)) continue;
        if (!fenced && !(fenced = negative_fence(p, &f))) return false;
        if (r->volume == p->volume && r->first == p->entry.first && r->epoch == s->vfs->lookup_epoch &&
            r->media == p->volume->dev->media_generation && r->cache_epoch == f.cache_epoch &&
            r->drive_generation == s->vfs->generation[p->drive] && r->generation == f.generation) {
            px_negative_stats.hits++;
            return true;
        }
        *r = (struct px_negative_row){0}; /* stale: the directory changed */
    }
    return false;
}
static void negative_store(struct px_namespace *s, struct px_node *p, const char *name,
                           const struct px_negative_fence *f)
{
    if (!px_negative) return;
    size_t n = strlen(name);
    if (n >= PX_NEGATIVE_NAME) return;
    struct px_negative_row *r = &px_negative[px_negative_next++ % PX_NEGATIVE_ROWS];
    *r = (struct px_negative_row){ .space = s, .parent = p, .volume = p->volume, .generation = f->generation,
        .epoch = s->vfs->lookup_epoch, .first = p->entry.first, .media = p->volume->dev->media_generation,
        .cache_epoch = f->cache_epoch, .drive_generation = s->vfs->generation[p->drive] };
    memcpy(r->name, name, n + 1);
    px_negative_stats.stores++;
}
static void negative_forget(struct px_namespace *s, struct px_node *n)
{
    if (!px_negative) return;
    for (unsigned i = 0; i < PX_NEGATIVE_ROWS; i++)
        if (px_negative[i].space == s && (!n || px_negative[i].parent == n))
            px_negative[i] = (struct px_negative_row){0};
}
static void lookup_forget(struct px_namespace *s, struct px_node *n)
{
    negative_forget(s, n);
    if (!s->lookup) return;
    for (unsigned i=0;i<PX_LOOKUP_ROWS;i++)
        if (s->lookup->rows[i].node==n || s->lookup->rows[i].parent==n)
            s->lookup->rows[i]=(struct px_lookup_row){0};
}
/* A UNC name (network provider) starts with exactly two separators; POSIX
 * leaves exactly two leading slashes implementation-defined but requires
 * three or more to resolve as a single slash (XBD 4.13 Pathname
 * Resolution), so "///" and "///dir" stay local paths. */
static bool px_unc_prefix(const char *p)
{
    return p && (p[0]=='/' || p[0]=='\\') && (p[1]=='/' || p[1]=='\\') && p[2]!='/' && p[2]!='\\';
}
static void policy_namespace_changed(struct vfs *v,unsigned drive)
{
    if(drive>=26 || !v->policy[drive]) return;
    struct policy_volume *p=v->policy[drive];
    if(p->epoch==UINT64_MAX) p->ready=false; else p->epoch++;
}

static uint32_t mount_aliases(struct px_namespace *s,uint32_t mask)
{
    /* FAT dispatch selects the first drive naming the same mounted object. */
    for(unsigned i=0;i<26;i++) if(mask&(1u<<i))
        for(unsigned j=0;j<26;j++) if((s->vfs->volumes[i] && s->vfs->volumes[i]==s->vfs->volumes[j]) ||
            (s->vfs->ro_volumes[i] && s->vfs->ro_volumes[i]==s->vfs->ro_volumes[j])) mask|=1u<<j;
    return mask;
}
/* No symlinks: the synthetic /mnt/<letter> transitions and cached cwd
 * ancestry determine every drive a path can visit, without filesystem I/O.
 * Preserve intermediate components (including those before '..') so invalid
 * paths still have their normal lookup/error semantics. */
static uint32_t path_drives(struct px_namespace *s,struct px_node *cwd,const char *path)
{
    uint8_t kinds[CIUKI_PATH_MAX/2+2]; unsigned depth=0;
    /* 0=/mnt, 1=/dev (no drive), 2+d=drive d (C root is 4). fx-17b: A:/B:
     * floppies (d 0/1) sit under /mnt like every other letter but C:. */
    kinds[0]=2+2;
    if (path[0]!='/' && cwd) {
        struct px_node *n=cwd; unsigned count=0;
        while (n!=s->root && count<CIUKI_PATH_MAX/2) {
            kinds[++count]=n==s->mnt ? 0 : n==s->dev || (!n->volume && !n->ro) ? 1 : 2+n->drive;
            n=n->parent;
        }
        depth=count;
        for (unsigned i=1;i<=count/2;i++) { unsigned k=kinds[i]; kinds[i]=kinds[count+1-i]; kinds[count+1-i]=k; }
    }
    uint32_t mask=path[0]!='/' && cwd && (cwd->ro || (cwd->volume && !cwd->mountpoint)) ? vfs_drive_mask(cwd->drive) : 0;
    const char *p=path;
    while (*p) {
        while (*p=='/') p++;
        if (!*p) break;
        const char *start=p; while (*p && *p!='/') p++;
        unsigned len=(unsigned)(p-start), kind=kinds[depth];
        if (len==1 && start[0]=='.') continue;
        if (len==2 && start[0]=='.' && start[1]=='.') { if (depth) depth--; continue; }
        if (!depth && len==3 && path_upper(start[0])=='M' && path_upper(start[1])=='N' && path_upper(start[2])=='T') kind=0;
        else if (!depth && len==3 && path_upper(start[0])=='D' && path_upper(start[1])=='E' && path_upper(start[2])=='V') kind=1;
        else if (kind==0) { unsigned d=len==1 ? (unsigned)(path_upper(start[0])-'A') : 26; if (d==2 || d>=26) kind=1; else { kind=2+d; mask|=1u<<d; } }
        else if (kind>=2) mask|=vfs_drive_mask(kind-2);
        if (depth+1<sizeof(kinds)/sizeof(*kinds)) kinds[++depth]=kind;
    }
    mask|=kinds[depth]>=2 ? vfs_drive_mask(kinds[depth]-2) : 0;
    /* The common FAT engine selects the first drive of a mounted object.
     * A second /mnt spelling must reserve that canonical drive as well as
     * its alias; otherwise a valid alias lookup loses its I/O reservation. */
    return mount_aliases(s,mask);
}
static void reserve_paths(struct px_namespace *s,struct px_node *cwd,const char *a,const char *b)
{
    uint32_t mask=path_drives(s,cwd,a) | (b ? path_drives(s,cwd,b) : 0);
    bool nested=s->vfs->active!=0;
    for (;;) {
        vfs_reserve_locked(s->vfs,mask);
        uint32_t now=path_drives(s,cwd,a) | (b ? path_drives(s,cwd,b) : 0);
        if (!(now & ~s->vfs->active)) return;
        /* Cwd ancestry may have moved while initial admission slept. No
         * resolved identities have been borrowed yet; retry the growing set. */
        if (nested) fs_panic("incomplete path reservation");
        mask|=now; vfs_unlock(s->vfs); vfs_lock(s->vfs,0);
    }
}

int px_error(int e)
{
    if (e == -FS_EQUARANTINED || e == -FS_EUCLEAN || e == -FS_ELOOP) return -EIO;
    if (e == -FS_ELINKS) return -ELOOP; /* fx-ntfsreparse */
    return e;
}

static bool directory(const struct px_node *n)
{
    return n->kind == PX_DIRECTORY || n->kind == PX_MNT || n->kind == PX_DEV;
}
/* A cwd retains its identity after detach, but cannot resolve through an
 * expired mount, including . and ... Synthetic nodes belong to the lifetime
 * of the system root without being volume-backed open descriptions. */
static bool node_available(const struct px_node *n)
{
    if (!n || !n->linked) return false;
    if(n->network) return n->space->vfs->network!=0;
    if (n->ro) return !px_ro_check_locked((struct px_node *)n);
    if (!n->volume) n = n->space->root;
    return n && n->linked && n->volume && n->volume->mounted &&
        n->space->vfs->volumes[n->drive] == n->volume &&
        n->space->vfs->generation[n->drive] == n->generation;
}
int px_ro_check_locked(struct px_node *n)
{
    struct vfs *v=n->space->vfs;
    if (n->volume || n->ro) vfs_reserve_locked(v,vfs_drive_mask(n->drive));
    if (!n->ro) {
        if (!n->volume) return 0;
        return n->drive<26 && n->volume->mounted && !n->volume->dev->quarantined &&
            v->volumes[n->drive]==n->volume && v->generation[n->drive]==n->generation ? 0 : -EIO;
    }
    if (!n->linked || n->drive>=26 || v->generation[n->drive]!=n->generation || v->ro_volumes[n->drive]!=n->ro) return -EIO;
    return px_error(vfs_ro_check_locked(v,n->drive));
}
static uint32_t volume_root(const struct fat_volume *v) { return v->type == 32 ? v->root : 0; }
static struct px_namespace *space_find(struct vfs *v)
{
    for (struct px_namespace *s = spaces; s; s = s->next) if (s->vfs == v) return s;
    return 0;
}
struct px_namespace *files_namespace_locked(struct vfs *v) { return space_find(v); }
static struct px_node *node_new(struct px_namespace *s, struct px_node *parent, enum px_kind kind)
{
    if (s->next_ino == UINT64_MAX) return 0;
    struct px_node *n = kzalloc(sizeof(*n));
    if (!n) return 0;
    n->space = s; n->parent = parent; n->kind = kind; n->linked = true;
    n->ino = ++s->next_ino; n->next = s->nodes; s->nodes = n;
    return n;
}
/* Cached discovery only; late PnP ports appear without probing from lookup. */
static int px_lpt_refresh_locked(struct px_namespace *s)
{
    if (!lpt_snapshot) return 0;
    for (unsigned i=0;i<CIUKI_LPT_MAX;i++) if (!s->lpt[i]) {
        struct ciuki_lpt_status status;
        if (!lpt_snapshot(i,&status,0)) continue;
        struct px_node *n=node_new(s,s->dev,PX_LPT);
        if (!n) return -ENOMEM;
        s->lpt[i]=n; n->drive=i;
        ksnprintf(n->entry.name,sizeof(n->entry.name),"lpt%u",i+1);
    }
    return 0;
}
/* fx-chainwalk: shared runs and their checkpoint table go with the node. */
static void node_runs_free(struct px_node *n)
{
    if (n->runs) kfree(n->runs->points);
    kfree(n->runs); n->runs = 0;
    fs_contig_free(n->network,sizeof(*n->network)); n->network=0;
}
/* Named identities survive close until mount teardown. Removed identities
 * need only their monotonically allocated number, not a permanent heap node.
 * Keep a removed parent while an open-unlinked child still points to it. */
static void node_forget(struct px_node *n)
{
    while (n && !n->linked && !n->refs && !n->legacy && !n->mountpoint) {
        struct px_namespace *s = n->space;
        for (struct px_node *child = s->nodes; child; child = child->next)
            if (child != n && child->parent == n) return;
        struct px_node **at = &s->nodes;
        while (*at && *at != n) at = &(*at)->next;
        if (*at) *at = n->next;
        struct px_node *parent = n->parent;
        lookup_forget(s,n);
        node_runs_free(n); kfree(n); n = parent;
    }
}
#include "network_native.inc"

static bool entry_same(const struct fat_entry *a, const struct fat_entry *b)
{
    return a->parent == b->parent && a->index == b->index;
}
static struct px_node *node_find(struct px_namespace *s, struct fat_volume *v, const struct fat_entry *entry)
{
    for (struct px_node *n = s->nodes; n; n = n->next)
        if (n->linked && n->volume == v && entry_same(&n->entry, entry)) return n;
    return 0;
}
/* fx-chainwalk round 3: a stale node takes the lookup's fresh decode (fresh
 * chain generation), or the open legacy node's copy as a new node would, and
 * drops its shared runs. Never under a px operation that owns the entry. */
static void node_refresh(struct px_node *n, const struct fat_entry *entry)
{
    if (n->writing || n->namespace_busy) return;
    node_runs_free(n); n->entry = *entry; n->stale = false;
    for (unsigned i = 0; i < VFS_NODES; i++) {
        struct vfs_node *old = &n->space->vfs->nodes[i];
        if (old->refs && old->volume == n->volume && entry_same(&old->entry, entry)) {
            n->legacy = old; n->entry = old->entry; break;
        }
    }
}
static struct px_node *node_entry(struct px_namespace *s, struct px_node *parent, const struct fat_entry *entry)
{
    struct px_node *n = node_find(s, parent->volume, entry);
    if (n) { n->parent = parent; if (n->stale) node_refresh(n, entry); return n; }
    n = node_new(s, parent, entry->attr & FAT_ATTR_DIR ? PX_DIRECTORY : PX_FILE);
    if (!n) return 0;
    n->volume = parent->volume; n->drive = parent->drive; n->generation = parent->generation;
    n->entry = *entry;
    for (unsigned i = 0; i < VFS_NODES; i++) {
        struct vfs_node *old = &s->vfs->nodes[i];
        if (old->refs && old->volume == n->volume && entry_same(&old->entry, entry)) {
            n->legacy = old; n->entry = old->entry; break;
        }
    }
    clock_fat_utc(n->entry.times.write_date, n->entry.times.write_time, &n->ctime.tv_sec);
    return n;
}
/* Provider UTC times as the local FAT fields the Win32 relay reports
 * (fx-bc-ntfsw: NTFS files written here get real times). */
static void ro_entry_times(struct px_node *n, const struct fs_ro_node *e)
{
    uint8_t tenths, unused; uint16_t time;
    fs_filetime_dos(e->create_time,&n->entry.times.create_date,&n->entry.times.create_time,&tenths);
    n->entry.times.create_tenths=tenths;
    fs_filetime_dos(e->access_time,&n->entry.times.access_date,&time,&unused);
    fs_filetime_dos(e->write_time,&n->entry.times.write_date,&n->entry.times.write_time,&unused);
}
static struct px_node *ro_node_entry(struct px_namespace *s, struct px_node *parent, const struct fs_ro_node *entry)
{
    for (struct px_node *n=s->nodes; n; n=n->next)
        if (n->linked && n->ro==parent->ro && n->generation==parent->generation && n->ro_id==entry->id) return n;
    struct px_node *n=node_new(s,parent,entry->attr&FS_RO_DIRECTORY ? PX_DIRECTORY : PX_FILE);
    if (!n) return 0;
    n->ro=parent->ro; n->ro_id=entry->id; n->ro_size=entry->size;
    n->drive=parent->drive; n->generation=parent->generation;
    memcpy(n->entry.name,entry->name,sizeof(n->entry.name)); memcpy(n->entry.alias,entry->alias,sizeof(n->entry.alias));
    n->entry.attr=entry->attr; n->entry.provider_ext=(uint8_t)(entry->ext & FS_RO_EXT_FILE_ATTRIBUTES);
    ro_entry_times(n,entry); return n;
}
/* ---- fx-bc-ntfsw: writable fs_ro volumes (NTFS) ------------------------ */
static int ro_mutable(struct px_node *n)
{ return n && n->ro ? px_error(VFS_IO(n->space->vfs,fs_ro_writable(n->ro))) : -EROFS; }
static bool ro_legacy_open(struct px_node *n)
{
    for (unsigned i = 0; i < VFS_NODES; i++) {
        struct vfs_node *o = &n->space->vfs->nodes[i];
        if (o->refs && o->ro == n->ro && o->ro_id == n->ro_id) return true;
    }
    return false;
}
/* fx-bc-ntfsw round 3: the VFS (DOS) side changed a file; refresh every
 * native node naming it. Namespace lock held. */
static void ro_node_update(struct px_node *n);
void px_ro_changed(struct vfs *v, struct fs_ro_volume *ro, uint64_t id)
{
    struct px_namespace *s = space_find(v); if (!s) return;
    for (struct px_node *n = s->nodes; n; n = n->next)
        if (n->ro == ro && n->ro_id == id && n->linked) {
            uint64_t size = n->ro_size; uint32_t attr = n->entry.attr; struct fat_times t = n->entry.times;
            ro_node_update(n);
            if (size != n->ro_size || attr != n->entry.attr || memcmp(&t, &n->entry.times, sizeof(t)))
                file_clock_now(CLOCK_REALTIME, 0, &n->ctime);
        }
}
/* Fresh size, attributes and alias of a node after a change; fx-ntfsreparse
 * (review L9): an entry whose content is not opened too (fs_ro_refresh_entry). */
static void ro_node_update(struct px_node *n)
{
    struct fs_ro_node fresh;
    if (VFS_IO(n->space->vfs,fs_ro_refresh_entry(n->ro,n->ro_id,&fresh))) return;
    n->ro_size=fresh.size; n->entry.size=fresh.size>UINT32_MAX ? UINT32_MAX : (uint32_t)fresh.size;
    n->entry.attr=fresh.attr; n->entry.provider_ext=(uint8_t)(fresh.ext & FS_RO_EXT_FILE_ATTRIBUTES);
    ro_entry_times(n,&fresh);
}
static int64_t ro_unix(uint64_t ft, uint32_t *ms)
{
    if (ms) *ms = (uint32_t)(ft / 10000u % 1000u);
    return (int64_t)(ft / 10000000u) - 11644473600LL;
}
static uint64_t ro_filetime(int64_t seconds, uint32_t ms)
{ return seconds < -11644473600LL ? 0 : (uint64_t)(seconds + 11644473600LL) * 10000000u + (uint64_t)ms * 10000u; }
static struct px_node *mount_root(struct px_namespace *s, unsigned drive)
{
    struct fs_ro_volume *ro=s->vfs->ro_volumes[drive];
    if (ro) {
        if (vfs_ro_check_locked(s->vfs,drive)) return 0;
        for (struct px_node *n=s->nodes; n; n=n->next)
            if (n->linked && n->mountpoint && n->ro==ro && n->drive==drive && n->generation==s->vfs->generation[drive]) return n;
        struct fs_ro_node entry; if (VFS_IO(s->vfs,ro->ops->root(ro,&entry))) return 0;
        struct px_node *n=node_new(s,s->mnt,PX_DIRECTORY); if (!n) return 0;
        n->ro=ro; n->ro_id=entry.id; n->ro_size=entry.size; n->drive=drive; n->generation=s->vfs->generation[drive];
        n->mountpoint=true; n->entry.attr=FS_RO_DIRECTORY|(ro->writable ? 0 : FS_RO_READONLY); n->entry.name[0]=(char)('a'+drive);
        return n;
    }
    struct fat_volume *v = s->vfs->volumes[drive];
    if (!v) return 0;
    for (struct px_node *n = s->nodes; n; n = n->next)
        if (n->linked && n->mountpoint && n->drive == drive && n->volume == v &&
            n->generation == s->vfs->generation[drive]) return n;
    struct px_node *n = node_new(s, drive == 2 ? 0 : s->mnt, PX_DIRECTORY);
    if (!n) return 0;
    n->volume = v; n->drive = drive; n->generation = s->vfs->generation[drive];
    n->mountpoint = true; n->entry.attr = FAT_ATTR_DIR; n->entry.index = UINT32_MAX;
    n->entry.first = volume_root(v); n->entry.name[0] = drive == 2 ? '/' : (char)('a' + drive);
    if (drive == 2) { n->parent = n; s->root = n; }
    return n;
}

int files_attach(struct vfs *v, struct px_namespace **out)
{
    vfs_lock(v,0);
    struct px_namespace *s = space_find(v);
    int err = 0;
    if (!s) {
        s = kzalloc(sizeof(*s));
        if (!s) { vfs_unlock(v); return -ENOMEM; }
        s->vfs = v; s->next = spaces; spaces = s;
        if (!v->volumes[2]) err = -ENOENT;
        if (!err && !mount_root(s, 2)) err = -ENOMEM;
        if (!err) {
            s->mnt = node_new(s, s->root, PX_MNT);
            s->dev = node_new(s, s->root, PX_DEV);
            if (!s->mnt || !s->dev) err = -ENOMEM;
        }
        if (!err) {
            memcpy(s->mnt->entry.name, "mnt", 4); memcpy(s->dev->entry.name, "dev", 4);
            s->null = node_new(s, s->dev, PX_NULL);
            s->console = node_new(s, s->dev, PX_CONSOLE);
            s->audio = node_new(s, s->dev, PX_AUDIO);
            s->mixer = node_new(s, s->dev, PX_MIXER);
            s->net = node_new(s, s->dev, PX_NET);
            s->media = node_new(s, s->dev, PX_MEDIA);
            s->session = node_new(s, s->dev, PX_SESSION);   /* fx-idlework2 */
            s->dri = node_new(s, s->dev, PX_DEV);
            if(s->dri) s->drm = node_new(s,s->dri,PX_DRM);
            if(!s->dri || !s->drm) err=-ENOMEM;
            if (!s->null || !s->console || !s->audio || !s->mixer || !s->net || !s->media || !s->session) err = -ENOMEM;
            for (unsigned i = 0; !err && i < CIUKI_DISK_SLOTS; i++) {
                s->disks[i] = node_new(s, s->dev, PX_DISK);
                if (!s->disks[i]) err = -ENOMEM;
                else { ksnprintf(s->disks[i]->entry.name, sizeof(s->disks[i]->entry.name), "ata%u", i); s->disks[i]->drive = i; }
            }
        }
        if (!err) {
            memcpy(s->null->entry.name, "null", 5); memcpy(s->console->entry.name, "console", 8);
            memcpy(s->audio->entry.name, "audio", 6); memcpy(s->mixer->entry.name, "mixer", 6);
            memcpy(s->net->entry.name, "net", 4);
            memcpy(s->media->entry.name, "media", 6);
            memcpy(s->session->entry.name, "session", 8);
            memcpy(s->dri->entry.name,"dri",4); memcpy(s->drm->entry.name,"card0",6);
            if (com_snapshot) for (unsigned i=0;i<CIUKI_COM_MAX;i++) {
                struct ciuki_com_status info;
                if (!com_snapshot(i,&info,0)) continue;
                struct px_node *com=node_new(s,s->dev,PX_COM);
                if (!com) { err=-ENOMEM; break; }
                s->com[i]=com;
                com->drive=i;
                ksnprintf(com->entry.name,sizeof(com->entry.name),"com%u",i+1);
            }
        }
        if (!err) err=px_lpt_refresh_locked(s);
        if (err) files_detach(v);
    }
    if (!err && !v->volumes[2]) err = -ENOENT;
    if (!err && (!s->root->linked || s->root->generation != v->generation[2])) {
        if (!mount_root(s, 2)) err = -ENOMEM;
        else { s->dev->parent = s->root; s->mnt->parent = s->root; }
    }
    if (!err) *out = s;
    vfs_unlock(v);
    return err;
}

void files_detach(struct vfs *v)
{
    struct px_namespace **at = &spaces;
    while (*at && (*at)->vfs != v) at = &(*at)->next;
    if (!*at) return;
    struct px_namespace *s = *at;
    if (s->descriptions) panic("files: live descriptions at detach");
    *at = s->next;
    while (s->nodes) {
        struct px_node *n = s->nodes; s->nodes = n->next;
        if (n->refs) panic("files: pinned namespace at detach");
        node_runs_free(n); kfree(n);
    }
    negative_forget(s, 0);
    kfree(s->lookup); kfree(s);
}
void files_snapshot(struct px_namespace *s, struct file_ledger *out)
{
    memset(out, 0, sizeof(*out));
    vfs_lock(s->vfs,0);
    for (struct px_node *n = s->nodes; n; n = n->next) { out->nodes++; out->pins += n->refs; }
    for (struct file_description *d = s->descriptions; d; d = d->next) out->descriptions++;
    vfs_unlock(s->vfs);
}
void px_retain(void *node) { if (node) __atomic_add_fetch(&((struct px_node *)node)->refs,1,__ATOMIC_RELAXED); }
void px_release(void *node) { if (node) __atomic_sub_fetch(&((struct px_node *)node)->refs,1,__ATOMIC_RELAXED); }

struct px_transaction { struct px_node *node,*parent,*replacement; bool naming;
    struct fat_entry *entry,*replacement_entry; };
static void px_transaction_visible(void *arg,const struct fat_entry *entry) {
    struct px_transaction *t=arg;
    if (t->naming) {
        t->node->entry=*entry; t->node->parent=t->parent; t->node->linked=true;
    }
}
static void px_transaction_unlinked(void *arg,bool replacement) {
    struct px_transaction *t=arg;
    struct px_node *n=replacement ? t->replacement : t->node;
    struct fat_entry *entry=replacement ? t->replacement_entry : t->entry;
    if (n) { n->linked=false; n->entry.index=UINT32_MAX; if (entry) n->entry.identity=entry->identity; }
}
int px_fat_transaction_locked(struct px_node *n,struct px_node *parent,struct px_node *replacement,
                               struct fat_transaction_args a) {
    struct vfs *v=n->space->vfs;
    bool namespace_op=a.op==FAT_TX_CREATE || a.op==FAT_TX_REMOVE || a.op==FAT_TX_RENAME || a.op==FAT_TX_RENAME_REPLACE;
    if(namespace_op && vfs_update_blocked())return -FS_EBUSY;
    if (namespace_op && (n->namespace_busy || (replacement && replacement->namespace_busy))) return -FS_EAGAIN;
    if(namespace_op) policy_namespace_changed(v,n->drive);
    struct px_node *old_parent=n->parent;
    px_retain(n); px_retain(parent); px_retain(replacement); px_retain(old_parent);
    if (namespace_op) { n->namespace_busy=true; if (replacement) replacement->namespace_busy=true; }
    struct px_transaction ctx={n,parent,replacement,namespace_op && a.op!=FAT_TX_REMOVE,a.entry,a.replacement};
    a.visible=px_transaction_visible; a.unlinked=px_transaction_unlinked; a.visible_ctx=&ctx;
    int e;
    if (vfs_fat_transaction_locked) e=vfs_fat_transaction_locked(v,n->volume,a);
    else {
        /* Link-only compatibility for the existing fake-FAT personality
         * models. The kernel and production FS harness link the real API. */
        switch (a.op) {
        case FAT_TX_LOOKUP: e=VFS_IO(v,fat_lookup(n->volume,a.directory,a.name,a.entry)); break;
        case FAT_TX_CREATE: e=VFS_IO(v,fat_create(n->volume,a.directory,a.name,a.attr,a.entry)); break;
        case FAT_TX_WRITE: e=VFS_IO(v,fat_write_cursor(n->volume,a.entry,a.cursor,a.position,a.data,a.size,a.done)); break;
        case FAT_TX_EXTEND: e=VFS_IO(v,fat_truncate(n->volume,a.entry,a.capacity)); break;
        case FAT_TX_TRUNCATE: e=VFS_IO(v,fat_truncate(n->volume,a.entry,a.position)); break;
        case FAT_TX_NEXT: e=VFS_IO(v,fat_next(n->volume,a.directory,a.directory_cursor,a.entry)); break;
        case FAT_TX_REMOVE: e=VFS_IO(v,fat_remove(n->volume,a.entry,a.flag)); break;
        case FAT_TX_RENAME: e=VFS_IO(v,fat_rename(n->volume,a.entry,a.directory,a.name)); break;
        case FAT_TX_RENAME_REPLACE: e=VFS_IO(v,fat_rename_replace(n->volume,a.entry,a.replacement,a.directory,a.name,a.flag)); break;
        case FAT_TX_COMMIT: e=VFS_IO(v,fat_commit(n->volume)); break;
        case FAT_TX_SET_METADATA: e=VFS_IO(v,fat_set_metadata(n->volume,a.entry,a.attr,a.times)); break;
        default: e=-FS_EOPNOTSUPP; break;
        }
    }
    if (namespace_op) {
        n->namespace_busy=false; if (replacement) replacement->namespace_busy=false;
        fs_event_wake(&v->volume_changed); /* resolvers waiting on this node */
    }
    px_release(old_parent); px_release(replacement); px_release(parent); px_release(n);
    return e;
}

int px_validate(const char *path)
{
    unsigned bytes = 0;
    while (bytes < CIUKI_PATH_MAX && path[bytes]) bytes++;
    if (bytes == CIUKI_PATH_MAX) return -ENAMETOOLONG;
    if (!bytes) return -ENOENT;
    if(px_unc_prefix(path))
        return bytes>2 && path[2]!='?' && path[2]!='.' ? 0 : -EINVAL;
    const char *s = path;
    while (*s) {
        if (*s == '/') { s++; continue; }
        const char *start = s; unsigned units = 0; uint16_t last = 0;
        while (*s && *s != '/') {
            uint16_t c; int err = path_decode(&s, &c);
            if (err) return px_error(err);
            if (++units > FS_NAME_CHARS) return -ENAMETOOLONG;
            if (c < 32 || c == 127 || c == '"' || c == '*' || c == ':' || c == '<' ||
                c == '>' || c == '?' || c == '\\' || c == '|') return -EINVAL;
            last = c;
        }
        unsigned n = (unsigned)(s - start);
        bool dot = (n == 1 && start[0] == '.') || (n == 2 && start[0] == '.' && start[1] == '.');
        if (!dot && (last == '.' || last == ' ')) return -EINVAL;
    }
    return 0;
}

static int path_units(struct px_node *parent, const char *leaf)
{
    if (!parent->volume && !parent->ro) return 0;
    unsigned units = 3; /* drive letter, colon, root slash */
    const char *s = leaf;
    for (;;) {
        while (*s) { uint16_t c; int e = path_decode(&s, &c); if (e) return px_error(e); units++; }
        if (units > FS_PATH_CHARS) return -ENAMETOOLONG;
        if (parent->mountpoint) return 0;
        units++; s = parent->entry.name; parent = parent->parent;
    }
}

static int child_lookup_namespace(struct px_node *p, const char *name, struct px_node **out, bool guarded, bool native)
{
    struct px_namespace *s = p->space;
    vfs_tag_locked(s->vfs,"lookup"); vfs_site_locked(s->vfs,"native");
    if (native && p == s->root && path_equal(name, "mnt")) { *out = s->mnt; return 0; }
    if (native && p == s->root && path_equal(name, "dev")) { *out = s->dev; return 0; }
    if (p==s->dri) { if(!path_equal(name,"card0")) return -ENOENT; *out=s->drm; return 0; }
    if (p == s->dev) {
        int e=px_lpt_refresh_locked(s); if (e) return e;
        if (path_equal(name, "null")) *out = s->null;
        else if (path_equal(name, "console")) *out = s->console;
        else if (path_equal(name, "audio")) *out = s->audio;
        else if (path_equal(name, "mixer")) *out = s->mixer;
        else if (path_equal(name, "net")) *out = s->net;
        else if (path_equal(name, "media")) *out = s->media;
        else if (path_equal(name, "session")) *out = s->session;
        else if (path_equal(name,"dri")) *out=s->dri;
        else {
            for (unsigned i=0;i<CIUKI_DISK_SLOTS;i++)
                if (s->disks[i] && path_equal(name,s->disks[i]->entry.name)) { *out=s->disks[i];return 0; }
            for (unsigned i=0;i<CIUKI_COM_MAX;i++) {
                struct px_node *n=s->com[i];
                if (n && n->linked && path_equal(name,n->entry.name)) { *out=n; return 0; }
            }
            for (unsigned i=0;i<CIUKI_LPT_MAX;i++) {
                struct px_node *n=s->lpt[i];
                if (n && n->linked && path_equal(name,n->entry.name)) { *out=n; return 0; }
            }
            return -ENOENT;
        }
        return 0;
    }
    if (p == s->mnt) {
        unsigned d = (unsigned)(path_upper((uint8_t)name[0]) - 'A');
        if (name[1] || d == 2 || d >= 26) return -ENOENT;
        /* fx-emptydrive: the letter of an empty CD-ROM or floppy drive
         * exists but is not ready (Win32 ERROR_NOT_READY). */
        if (!vfs_drive_present(s->vfs,d)) return vfs_drive_slot(s->vfs,d) ? -ENXIO : -ENOENT;
        *out = mount_root(s, d); return *out ? 0 : -ENOMEM;
    }
    if (p->ro) {
        int err=px_ro_check_locked(p); if (err) return err;
        struct fs_ro_node entry; err=VFS_IO(s->vfs,fs_ro_lookup(p->ro,p->ro_id,name,&entry));
        if (err) { px_ro_check_locked(p); return px_error(err); }
        *out=ro_node_entry(s,p,&entry); return *out ? 0 : -ENOMEM;
    }
    struct fat_entry entry;
    uint64_t accepted=0; uint32_t cache_epoch=0;
    bool cacheable=lookup_version(p->volume,&accepted,&cache_epoch);
    if (cacheable && s->lookup) for (unsigned i=0;i<PX_LOOKUP_ROWS;i++) {
        const struct px_lookup_row *r=&s->lookup->rows[i];
        struct px_node *n=r->node;
        if (r->parent==p && n && n->parent==p && !n->stale && !n->namespace_busy &&
            n->volume==p->volume && node_available(n) && !p->volume->dev->quarantined &&
            r->sequence==p->volume->mutation_sequence && r->epoch==s->vfs->lookup_epoch && r->accepted==accepted && r->cache_epoch==cache_epoch &&
            r->media==p->volume->dev->media_generation &&
            (path_equal(name,n->entry.name) || (n->entry.alias[0] && path_equal(name,n->entry.alias)))) {
            *out=n; s->vfs->name_cache_hits++; return 0;
        }
    }
    uint64_t sequence=p->volume->mutation_sequence, epoch=s->vfs->lookup_epoch;
    uint32_t media=p->volume->dev ? p->volume->dev->media_generation : 0;
    int err = px_fat_transaction_locked(p,p->parent,0,(struct fat_transaction_args){.op=FAT_TX_LOOKUP,.directory=p->entry.first,.name=name,.entry=&entry,.guarded=guarded,
        .depend=!p->mountpoint,.depend_parent=p->entry.parent,.depend_index=p->entry.index});
    if (err) return px_error(err);
    *out = node_entry(s, p, &entry);
    /* The caller waits for the namespace operation, then restarts. */
    if (*out && (*out)->namespace_busy) return -EINPROGRESS;
    uint64_t after=0; uint32_t after_epoch=0;
    /* A direct slot edit may leave a retained node's spelling stale. Do
     * not turn that old spelling into a new, authoritative lookup hint. */
    if (*out && cacheable && sequence==p->volume->mutation_sequence && epoch==s->vfs->lookup_epoch &&
        media==p->volume->dev->media_generation && lookup_version(p->volume,&after,&after_epoch) && accepted==after && cache_epoch==after_epoch &&
        path_equal(entry.name,(*out)->entry.name) && path_equal(entry.alias,(*out)->entry.alias)) {
        if (!s->lookup) s->lookup=kzalloc(sizeof(*s->lookup));
        if (s->lookup) {
            unsigned slot=s->lookup->next++%PX_LOOKUP_ROWS;
            s->lookup->rows[slot]=(struct px_lookup_row){.parent=p,.node=*out,.sequence=sequence,.epoch=epoch,.accepted=accepted,.media=media,.cache_epoch=cache_epoch};
        }
    }
    return *out ? 0 : -ENOMEM;
}
static int child_lookup(struct px_node *p,const char *name,struct px_node **out,bool guarded)
{ return child_lookup_namespace(p,name,out,guarded,true); }
/* fx-ntfsbeta: the entry of a name operation's last component on an fs_ro
 * volume, found even when its content is not opened (fs_ro_lookup_entry). */
static int ro_entry_lookup(struct px_node *p,const char *name,struct px_node **out)
{
    struct px_namespace *s=p->space;
    int err=px_ro_check_locked(p); if (err) return err;
    struct fs_ro_node entry; err=VFS_IO(s->vfs,fs_ro_lookup_entry(p->ro,p->ro_id,name,&entry));
    if (err) { px_ro_check_locked(p); return px_error(err); }
    *out=ro_node_entry(s,p,&entry); return *out ? 0 : -ENOMEM;
}

/* ---- fx-ntfsreparse: junctions and symbolic links -----------------------
 * Windows' I/O manager reparses a name each time the file system answers
 * STATUS_REPARSE for a junction or symbolic link (IO_REPARSE_TAG_MOUNT_POINT,
 * IO_REPARSE_TAG_SYMLINK), from the start of the new name, at most 63
 * times (fs_ro.h). The walk does the same: a link met in the middle of a
 * path, or at its end unless the caller names the entry itself
 * (px_resolve_entry_as_locked: FILE_FLAG_OPEN_REPARSE_POINT, attributes,
 * delete, rename), ends this walk with PX_EREPARSE and its target; the walk
 * continues there with the components after the link, on the target's
 * letter (a drive, a Volume{GUID} through the volume table, the root of the
 * link's volume) or from the link's folder (a relative symbolic link). The
 * subject's checks apply along the target path as along any path, and the
 * target volume keeps its own read-only state. A letter the walk does not
 * hold yet is taken without waiting while other letters are held; a walk
 * that started holding none (outer) may release everything and take the
 * union in order, as reserve_paths does. */
#define PX_EREPARSE (-4097)
struct px_hop {
    struct fs_ro_link *link;
    char *text;               /* the walk's next path, native form */
    struct px_node *base;     /* a relative link's folder (retained) */
    unsigned drive, count;
    bool outer;
};
static __attribute__((noinline)) int hop_prepare(struct px_namespace *s,struct px_node *dir,uint64_t id,
                                                  const char *after,bool trailing,struct px_hop *h)
{
    if(!h->link && !(h->link=kzalloc(sizeof(*h->link)))) return -ENOMEM;
    if(!h->text && !(h->text=kzalloc(CIUKI_PATH_MAX))) return -ENOMEM;
    unsigned target=26;
    int err=vfs_link_locked(s->vfs,dir->drive,id,h->link,&target);
    /* A target volume that is not mounted (a letter, an unknown volume
     * name) is a hop that fails in hops_follow: path not found, counted. */
    if(err==-FS_ENOENT) { target=26; err=0; }
    if(err) { px_ro_check_locked(dir); return err==-FS_EOPNOTSUPP ? -EOPNOTSUPP : px_error(err); }
    const char *t=h->link->path; size_t k=strlen(t), r=strlen(after), used=0;
    if(k==1 && t[0]=='/' && r) k=0;
    size_t sep=r && (!k || t[k-1]!='/') ? 1 : 0;
    if(k+r+3>CIUKI_PATH_MAX) return -ENAMETOOLONG;
    /* From the second hop on, after lies in h->text itself (the walk's
     * current text): move it into place before the target is written. */
    if(r) memmove(h->text+k+sep,after,r);
    memcpy(h->text,t,k); if(sep) h->text[k]='/';
    used=k+sep+r;
    if(trailing && (!used || h->text[used-1]!='/')) h->text[used++]='/';
    h->text[used]=0;
    if(h->base) { px_release(h->base); h->base=0; }
    if(h->link->kind==FS_RO_LINK_RELATIVE) { h->base=dir; px_retain(dir); }
    h->drive=target;
    return PX_EREPARSE;
}

/* f1-89: unguarded lookups report EAGAIN when a publication overlapped
 * them; the walk restarts from its start because any earlier component may
 * be stale. The last attempt looks up under the short guard (cache warm).
 * A component whose namespace operation is still in flight is waited for
 * (its node stays retained), which does not consume an attempt. */
#define PX_RESOLVE_UNGUARDED 2u
#define PX_RESOLVE_GUARDED 64u /* cache-warming restarts (f1-89 A1 item 5) */
static int resolve_once(struct px_namespace *s, struct px_node *cwd, const char *path,
                        bool missing_leaf, struct px_path *out, bool guarded, struct px_node **busy,
                        const struct security_subject *subject,struct px_node *root);
/* resolve_subject_common modes: an executable image search candidate
 * (fx-dllcache2), a name operation's entry leaf (fx-ntfsbeta). */
#define PX_RESOLVE_IMAGE 1u
#define PX_RESOLVE_ENTRY 2u
static int resolve_subject_common(struct px_namespace *,struct px_node *,const char *,bool,
                                  const struct security_subject *,struct px_path *,struct px_node *,unsigned);
static int resolve_walk(struct px_namespace *,struct px_node *,const char *,bool,
                        const struct security_subject *,struct px_path *,struct px_node *);
int px_resolve_locked(struct px_namespace *s, struct px_node *cwd, const char *path,
                      bool missing_leaf, struct px_path *out)
{ return resolve_subject_common(s,cwd,path,missing_leaf,0,out,0,0); }
int px_resolve_subject_locked(struct px_namespace *s,struct px_node *cwd,const char *path,
                              bool missing_leaf,const struct security_subject *subject,struct px_path *out)
{
    if(!subject) return -EACCES;
    return resolve_subject_common(s,cwd,path,missing_leaf,subject,out,0,0);
}
/* fx-layout R3-2/R3-3: on a layout-1 system volume a logical spelling
 * (C:\WINDOWS, /System/Settings, /Documents) is a view onto a physical
 * directory. The logical path is made absolute on the text ('.' and '..'
 * collapse as Windows does), the longest view is substituted, and the
 * physical result is walked from the volume root with the usual per-component
 * policy checks. No view applies: the caller's path is walked unchanged.
 * Returns 0 (unchanged), 1 (*physical is a kmalloc'd absolute path) or -errno.
 * noinline: keeps the 1 KiB path buffer out of the resolver's frame. */
static __attribute__((noinline)) int layout_view(struct px_namespace *s,struct px_node *cwd,const char *path,
    const struct security_subject *subject,struct px_node *root,char **physical,bool *dot,bool *view)
{
    if(!native_layout_views || !nl_namespace_join || !native_layout_map) return 0;
    struct px_node *start=*path=='/' ? (root ? root : s->root) : cwd ? cwd : s->root;
    if(!start || (!start->volume && !start->ro) || start->drive>=26) return 0;
    const struct nl_namespace *views=native_layout_views(s->vfs,start->drive);
    if(!views) return 0;
    if(!root && *path=='/') {
        /* /mnt and /dev are synthetic children of the native root. */
        const char *p=path; while(*p=='/') p++;
        size_t k=0; while(p[k] && p[k]!='/') k++;
        char first[4]={0}; if(k==3) memcpy(first,p,3);
        if(k==3 && (path_equal(first,"mnt") || path_equal(first,"dev"))) return 0;
    }
    char *logical=kzalloc(CIUKI_PATH_MAX); if(!logical) return -ENOMEM;
    char *mapped=kzalloc(CIUKI_PATH_MAX); if(!mapped) { kfree(logical); return -ENOMEM; }
    int e=0; size_t used=0;
    if(*path!='/') {
        /* The cwd is a physical object; its physical path is a logical one. */
        struct px_node *chain[FS_PATH_CHARS+1]; unsigned count=0;
        for(struct px_node *at=start;!at->mountpoint;at=at->parent) {
            if(count==FS_PATH_CHARS || !at->linked || !at->parent) { e=-EIO; break; }
            chain[count++]=at;
        }
        while(!e && count) {
            const char *name=chain[--count]->entry.name; size_t k=strlen(name);
            if(used+k+2>=CIUKI_PATH_MAX) { e=-ENAMETOOLONG; break; }
            mapped[used++]='/'; memcpy(mapped+used,name,k); used+=k;
        }
    }
    if(!used) mapped[used++]='/';
    mapped[used]=0;
    if(!e) e=nl_namespace_join(mapped,path,logical,CIUKI_PATH_MAX,dot);
    if(!e) {
        /* One byte is kept for a trailing separator. */
        e=native_layout_map(views,subject==PX_KERNEL?0:subject,logical,mapped,CIUKI_PATH_MAX-1);
    }
    if(e>0) {
        /* A mapped ancestor is ordinary traversal. Only substitution at the
         * final component is a view, including an explicitly selected root. */
        char *leaf=logical; for(char *p=logical;*p;p++) if(*p=='/') leaf=p;
        char *parent=kzalloc(CIUKI_PATH_MAX);
        if(!parent) e=-ENOMEM;
        else if(leaf && leaf[1]) {
            char saved=*leaf; *leaf=0;
            int pe=native_layout_map(views,subject==PX_KERNEL?0:subject,
                leaf==logical ? "/" : logical,parent,CIUKI_PATH_MAX);
            *leaf=saved;
            if(pe<0) e=pe;
            else {
                size_t a=strlen(parent),b=strlen(leaf+1);
                if(a+b+2>=CIUKI_PATH_MAX) e=-ENAMETOOLONG;
                else { if(a>1) parent[a++]='/'; memcpy(parent+a,leaf+1,b+1); *view=!path_equal(parent,mapped); }
            }
        }
        kfree(parent);
    }
    kfree(logical);
    if(!e) {
        /* No view applies. A '..' may still have left one ("/Windows/.."):
         * then the collapsed text is the path; otherwise walk as given. */
        for(const char *p=path;*p && !e;) {
            while(*p=='/') p++;
            if(p[0]=='.' && p[1]=='.' && (!p[2] || p[2]=='/')) e=1;
            while(*p && *p!='/') p++;
        }
    }
    if(e<=0) { kfree(mapped); return e; }
    size_t n=strlen(mapped),in=strlen(path);
    if(in && path[in-1]=='/' && mapped[n-1]!='/') { mapped[n++]='/'; mapped[n]=0; }
    *physical=mapped;
    return 1;
}
static int resolve_subject_once(struct px_namespace *,struct px_node *,const char *,bool,
                                const struct security_subject *,struct px_path *,struct px_node *,unsigned);
/* fx-ntfsreparse (px_hop): the letters of the next hop, held now or taken
 * without waiting; an outer walk may release everything and take the
 * union in order (nothing is borrowed but the retained base). */
static int hop_letters(struct px_namespace *s,struct px_hop *h)
{
    uint32_t want=mount_aliases(s,vfs_drive_mask(h->drive));
    if(!(want&~s->vfs->active) || !vfs_reserve_try_locked(s->vfs,want)) return 0;
    if(!h->outer) return -EBUSY;
    uint32_t held=s->vfs->active;
    vfs_unlock(s->vfs); vfs_lock(s->vfs,0); vfs_reserve_locked(s->vfs,held|want);
    return want&~s->vfs->active ? -EAGAIN : 0;
}
static int hops_follow(struct px_namespace *s,int err,bool missing,const struct security_subject *subject,
                       unsigned mode,struct px_path *out)
{
    struct px_hop *h=out->hop;
    while(err==PX_EREPARSE) {
        if(++h->count>FS_RO_LINK_HOPS) { err=-ELOOP; break; }
        if(h->drive>=26 || !vfs_drive_present(s->vfs,h->drive)) { err=-ENOENT; break; }
        if((err=hop_letters(s,h))) break;
        struct px_node *base=h->base; h->base=0;
        struct px_node *root=mount_root(s,h->drive);
        if(!root) err=-ENOENT;
        else if(base && !node_available(base)) err=-ENOENT;
        /* Scoped to the target volume: '..' stops at its root, as on Windows. */
        else err=resolve_subject_once(s,base ? base : root,h->text,missing,subject,out,root,mode);
        if(base) px_release(base);
    }
    return err;
}
static int hop_end(struct px_hop *h,struct px_path *out,int err)
{
    if(h->base) px_release(h->base);
    if(h->link) kfree(h->link);
    if(h->text) kfree(h->text);
    out->hop=0; out->reparsed=(uint8_t)(h->count>255 ? 255 : h->count);
    return err==PX_EREPARSE ? -EIO : err;
}
static int resolve_volume_once(struct px_namespace *,unsigned,struct px_node *,const char *,bool,bool,
                               const struct security_subject *,unsigned,struct px_path *);
static int resolve_subject_common(struct px_namespace *s,struct px_node *cwd,const char *path,
                              bool missing_leaf,const struct security_subject *subject,struct px_path *out,struct px_node *root,
                              unsigned mode)
{
    struct px_hop hop={0}; hop.outer=!s->vfs->active;
    out->hop=&hop; out->reparsed=0;
    int err=resolve_subject_once(s,cwd,path,missing_leaf,subject,out,root,mode);
    err=hops_follow(s,err,missing_leaf,subject,mode,out);
    return hop_end(&hop,out,err);
}
static int resolve_subject_once(struct px_namespace *s,struct px_node *cwd,const char *path,
                              bool missing_leaf,const struct security_subject *subject,struct px_path *out,struct px_node *root,
                              unsigned mode)
{
    out->image_probe=(mode&PX_RESOLVE_IMAGE) && !root; /* kept by resolve_once's reset */
    out->entry_leaf=(mode&PX_RESOLVE_ENTRY)!=0;        /* likewise */
    if(!s->vfs->network && px_unc_prefix(path)) return -ENETUNREACH;
    if(!root) { int handled=0; int net=pn_resolve(s,cwd,path,missing_leaf,subject ? subject : PX_KERNEL,out,&handled); if(handled) return net; }
    int err = px_validate(path);
    if (err) return err;
    char *physical=0; bool dot=false,view=false;
    err=layout_view(s,cwd,path,subject,root,&physical,&dot,&view);
    if(err<0) return err;
    if(err) {
        err=resolve_walk(s,0,physical,missing_leaf,subject,out,root);
        if(!err) out->view=view;
        kfree(physical);
        /* A final '.' or '..' named a directory, never a creatable leaf. */
        if(!err && dot) { out->dot=true; if(!out->node) err=-ENOENT; }
        return err;
    }
    return resolve_walk(s,cwd,path,missing_leaf,subject,out,root);
}
static int resolve_walk(struct px_namespace *s,struct px_node *cwd,const char *path,
                        bool missing_leaf,const struct security_subject *subject,struct px_path *out,struct px_node *root)
{
    int err;
    for (unsigned attempt=0;;) {
        struct px_node *busy=0;
        err=resolve_once(s,cwd,path,missing_leaf,out,attempt>=PX_RESOLVE_UNGUARDED,&busy,subject,root);
        if (err==-EINPROGRESS && busy) {
            px_retain(busy);
            int waited=px_error(vfs_file_wait_locked(s->vfs,&busy->namespace_busy));
            px_release(busy); node_forget(busy); /* a failed create retired meanwhile */
            if (waited) return waited;
            continue;
        }
        if (err!=-EAGAIN || ++attempt>=PX_RESOLVE_UNGUARDED+PX_RESOLVE_GUARDED) return err==-EINPROGRESS ? -EAGAIN : err;
        s->vfs->lookup_restarts++; if (attempt>=PX_RESOLVE_UNGUARDED) s->vfs->lookup_guarded++;
    }
}
static int resolve_once(struct px_namespace *s, struct px_node *cwd, const char *path,
                        bool missing_leaf, struct px_path *out, bool guarded, struct px_node **busy,
                        const struct security_subject *subject,struct px_node *root)
{
    int err;
    if(!root) reserve_paths(s,cwd,path,0); /* scoped walks reserved their mount before selecting root */
    bool probe = out->image_probe, entry_leaf = out->entry_leaf;
    struct px_hop *hop = out->hop; uint8_t reparsed = out->reparsed;
    memset(out, 0, sizeof(*out));
    out->image_probe = probe; out->entry_leaf = entry_leaf; out->hop = hop; out->reparsed = reparsed;
    struct px_node *n = *path == '/' ? (root ? root : s->root) : cwd ? cwd : s->root;
    if (!node_available(n)) return -ENOENT;
    /* NULL is the legacy internal resolver only. New subject-aware callers
     * must use a non-NULL retained subject; k03 changes public syscall routes. */
    if(subject && (err=px_policy_check_locked(n,subject,POLICY_TRAVERSE))) return err;
    const char *p = path;
    out->trailing = path[strlen(path) - 1] == '/';
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        if (!directory(n)) return -ENOTDIR;
        if(subject && (err=px_policy_check_locked(n,subject,POLICY_TRAVERSE))) return err;
        const char *start = p;
        while (*p && *p != '/') p++;
        unsigned count = (unsigned)(p - start);
        memcpy(out->name, start, count); out->name[count] = 0;
        const char *next = p; while (*next == '/') next++;
        out->dot = path_equal(out->name, ".") || path_equal(out->name, "..");
        out->parent = n;
        if (out->dot) {
            if (out->name[1]) n = root && n->mountpoint ? root : n->parent;
        } else {
            if ((err = path_units(n, out->name))) return err;
            /* fx-dllcache2: an image search candidate known missing in an
             * unchanged directory is not looked up again (negative_hit). */
            struct px_negative_fence fence;
            bool fenced = false;
            if (probe && negative_hit(s, n, out->name)) err = -ENOENT;
            else {
                struct px_node *dir = n;
                fenced = probe && negative_fence(dir, &fence);
                err = root ? child_lookup_namespace(n,out->name,&n,guarded,false) : child_lookup(n,out->name,&n,guarded);
                if (err == -ENOENT && fenced) negative_store(s, dir, out->name, &fence);
                /* fx-ntfsbeta: a name operation's last component may be an
                 * entry whose content is not opened; never a traversed one.
                 * fx-ntfsreparse: a junction or symbolic link anywhere else
                 * is followed (px_hop). */
                if (err == -EOPNOTSUPP && dir->ro) {
                    struct px_node *entry = 0;
                    int found = ro_entry_lookup(dir, out->name, &entry);
                    bool link = !found && (entry->entry.provider_ext & FS_RO_EXT_REPARSE);
                    if (link && hop && (*next || !entry_leaf)) {
                        err = hop_prepare(s, dir, entry->ro_id, next, !*next && *p == '/', hop);
                        if (err == PX_EREPARSE) return err;
                        if (err != -EOPNOTSUPP || *next) return err;
                    }
                    if (err == -EOPNOTSUPP && entry_leaf && !*next) { err = found; if (!found) n = entry; }
                }
            }
            if (err == -EINPROGRESS) { *busy = n; return err; }
            if (err) {
                if (err == -ENOENT && !*next && missing_leaf && (out->parent->volume || out->parent->ro)) return 0;
                return err;
            }
        }
        if (!node_available(n)) return -ENOENT;
        if(subject && (err=px_policy_check_locked(n,subject,*next?POLICY_TRAVERSE:POLICY_READ))) return err;
    }
    if (out->trailing && !directory(n)) return -ENOTDIR;
    out->node = n;
    if (!out->parent) out->parent = n->parent;
    return 0;
}

static bool px_child_of_root(const struct px_node *n,const char *name)
{ return n && n->drive==2 && n->parent && n->parent!=n && n->parent->mountpoint && path_equal(n->entry.name,name); }
static bool px_native_volume(const struct px_node *n)
{ return n && n->drive<26 && native_layout_views && native_layout_views(n->space->vfs,n->drive); }
bool px_system_directory(const struct px_node *n)
{
    if(!px_native_volume(n)) return px_child_of_root(n,"System");
    return n->drive==2 && n->parent && path_equal(n->entry.name,"System") && px_child_of_root(n->parent,"CiukiOS");
}
/* fx-updatedist round 3: n lies inside the update download cache
 * (C:\System\Update\Cache, on layout 1 C:\CiukiOS\System\Update\Cache), by
 * resolved objects: any spelling, case, "." or ".." of the path resolves to
 * the same nodes. Op UPDATE STAGE refuses such a package; only op
 * UPDATE_CACHE STAGE stages the download, after its feed admission.
 * Round 8 (the class of review r7 finding 1): the physical update folder is
 * C:\System\Update on both layouts (layout 1 pins /System/Update and
 * /CiukiOS/System/Update onto it), so its cache is matched under the
 * root-level System in both; C:\CiukiOS\System\Update\Cache stays matched
 * on layout 1 (px_system_directory). */
bool px_update_cache_member(const struct px_node *n)
{
    for(const struct px_node *a=n ? n->parent : 0;a && a->parent && a->parent!=a;a=a->parent)
        if(a->drive==2 && path_equal(a->entry.name,"Cache") && path_equal(a->parent->entry.name,"Update") &&
           (px_system_directory(a->parent->parent) || px_child_of_root(a->parent->parent,"System"))) return true;
    return false;
}
bool px_windows_directory(const struct px_node *n)
{
    if(!px_native_volume(n)) return px_child_of_root(n,"WINDOWS");
    return n->drive==2 && n->parent && path_equal(n->entry.name,"Windows") && n->parent->parent &&
        path_equal(n->parent->entry.name,"Compat") && px_system_directory(n->parent->parent);
}
int px_object_proof_locked(struct px_node *n,uint8_t proof[32])
{
    if(!n || !proof || !owner_object_proof || !node_available(n) || !n->volume || n->mountpoint) return -EIO;
    owner_object_proof(n->volume,&n->entry,proof); return 0;
}
int px_policy_label_locked(struct px_node *n,struct policy_label *out)
{
    if(!n || !out || !node_available(n) || !policy_root || !policy_child || !policy_epoch) return -EACCES;
    if(n->namespace_busy) return -EBUSY;
    struct vfs *v=n->space->vfs;
    if(!n->volume && !n->ro) {
        /* /mnt and /dev are synthetic namespace traversal only. Device
         * authority is separate (k04); no synthetic node acquires a volume. */
        n=n->space->root;
    }
    if(n->drive>=26) return -EACCES;
    struct policy_volume *p=v->policy[n->drive];
    if(!p || !p->ready || n->generation!=v->generation[n->drive]) return -EACCES;
    if(n->policy.mount==p->mount && n->policy.epoch==policy_epoch(p) && n->policy.object==n->ino) { *out=n->policy; return 0; }
    struct px_node *chain[FS_PATH_CHARS+1]; unsigned count=0; struct px_node *at=n;
    while(!at->mountpoint) {
        if(count==FS_PATH_CHARS || !node_available(at) || at->volume!=n->volume || at->ro!=n->ro) return -EIO;
        if(at->namespace_busy) return -EBUSY;
        chain[count++]=at; at=at->parent;
    }
    struct policy_label l; int e=policy_root(p,at->ino,&l); if(e) return e;
    at->policy=l;
    while(count) {
        struct px_node *child=chain[--count]; uint64_t locator=0;
        struct owner_store *s=p->owners;
        if((l.kind==POLICY_PROFILES || l.kind==POLICY_ROOT) && s) {
            /* sec-own: an owner transaction in flight keeps committed records
             * readable; its own names are fenced below (pending, root intent). */
            if(!s->ready) return -EIO;
            unsigned total=l.kind==POLICY_PROFILES?s->profile_count:s->root_count;
            for(unsigned i=0;i<total;i++) {
                const struct owner_record *r=l.kind==POLICY_PROFILES?&s->profiles[i]:&s->roots[i];
                const char *leaf=r->binding.path; for(const char *q=leaf;*q;q++) if(*q=='/') leaf=q+1;
                if(!path_equal(leaf,child->entry.name)) continue;
                uint8_t proof[32]; if(r->pending || px_object_proof_locked(child,proof) || memcmp(proof,r->proof,32)) return -EIO;
                locator=r->binding.locator; break;
            }
            if(s->active && l.kind==POLICY_PROFILES) for(unsigned i=0;i<OWNER_PROFILES;i++) {
                const char *leaf=s->pending[i].binding.path;
                if(!s->pending[i].binding.locator) break;
                for(const char *q=leaf;*q;q++) if(*q=='/') leaf=q+1;
                if(path_equal(leaf,child->entry.name)) return -EIO;
            }
            if(l.kind==POLICY_ROOT && s->root_key &&
               ((s->root_old[0] && path_equal(child->entry.name,s->root_old+1)) ||
                (s->root_new[0] && path_equal(child->entry.name,s->root_new+1)))) return -EIO;
        }
        e=policy_child(p,&l,child->entry.name,child->ino,locator,&l); if(e) return e;
        child->policy=l;
    }
    *out=l; return 0;
}
/* sec-k03: one decision for every native, Win32 and legacy-table frontend.
 * Devices carry no file policy (k04 owns device authority) but still need a
 * live subject. A drive without a policy binding is an unmanaged volume:
 * everyone live reads, SYSTEM/administrators modify, Guest never modifies,
 * Standard users modify removable media only (a fixed volume that is not yet
 * provisioned is public-readable, administrator-writable; contract
 * user-security-kernel.md "Identity and evaluation" and rule table). */
const char px_kernel_actor;
/* Standalone storage/font/DOS harnesses link no credential implementation
 * (proc/security.c). There a process has no identity at all and its calls
 * remain kernel work, as before. The kernel always links security.c, so a
 * process without a retained subject is denied (K4), never SYSTEM. */
#pragma weak security_subject_live
extern bool optical_image_visible(struct vfs *, unsigned, const struct security_subject *) __attribute__((weak));
#pragma weak security_subject_credential
#pragma weak security_subject_get
#pragma weak security_process_live
const struct security_subject *px_process_subject(const struct process *p)
{
    if (p && p->subject) return p->subject;
    return security_subject_live ? 0 : PX_KERNEL;
}
static bool px_device_node(const struct px_node *n)
{
    return n->kind!=PX_FILE && n->kind!=PX_DIRECTORY && n->kind!=PX_MNT && n->kind!=PX_DEV;
}
static bool credential_has(const struct ciuki_credential *c,uint32_t gid)
{
    for(unsigned i=0;i<c->group_count && i<CIUKI_SECURITY_GROUP_MAX;i++) if(c->groups[i]==gid) return true;
    return false;
}
static bool credential_admin(const struct ciuki_credential *c)
{ return !c->uid || credential_has(c,CIUKI_GID_ADMINISTRATORS); }
static bool credential_guest(const struct ciuki_credential *c)
{ return c->uid==CIUKI_UID_GUEST || credential_has(c,CIUKI_GID_GUESTS); }
static int unmanaged_check(struct px_node *volume,const struct ciuki_credential *c,unsigned access)
{
    if(!(access&POLICY_MUTATE) || credential_admin(c)) return 0;
    if((volume->ro && !volume->ro->writable) || (volume->volume && volume->volume->readonly)) return -EROFS;
    if(credential_guest(c)) return -EACCES;
    unsigned d=volume->drive;
    return d<26 && (volume->space->vfs->drive_flags[d]&VFS_DRIVE_REMOVABLE) ? 0 : -EACCES;
}
int px_policy_check_locked(struct px_node *n,const struct security_subject *subject,unsigned access)
{
    if(n && n->network) {
        struct np_identity id; int e=pn_identity(subject,&id); if(e) return e;
        return id.uid==n->network->id.uid && id.session==n->network->id.session ? 0 : -EACCES;
    }
    if(subject==PX_KERNEL) return 0;
    if(!subject || !n || !access || (access&~POLICY_ALL)) return -EACCES;
    if(!security_subject_live || !security_subject_credential) return -EACCES;
    /* A stopping process or a closing session gets no fresh authority. */
    if(!security_subject_live(subject)) return -EACCES;
    const struct ciuki_credential *c=security_subject_credential(subject);
    if(!c || c->group_count>CIUKI_SECURITY_GROUP_MAX) return -EACCES;
    if(optical_image_visible && !optical_image_visible(n->space->vfs,n->drive,subject)) return -EACCES;
    if(px_device_node(n)) return 0;
    struct px_node *volume=(!n->volume && !n->ro)?n->space->root:n;
    if(!volume || volume->drive>=26) return -EACCES;
    struct policy_volume *p=volume->space->vfs->policy[volume->drive];
    if(!p) return unmanaged_check(volume,c,access);
    if(!policy_check) return -EACCES;
    struct policy_label l; int e=px_policy_label_locked(n,&l); if(e) return e;
    e=policy_check(p,&l,subject,access);
    return e==-ESRCH?-EACCES:e;
}
/* ---- sec-k03 resolved-object enforcement helpers (one block) ----------- */
#pragma weak owner_root_reserve
#pragma weak owner_root_change
#pragma weak owner_root_finish
bool owner_vfs_reserved(const struct owner_vfs *, const char *); /* fs/owner_vfs.h */
#pragma weak owner_vfs_reserved
static bool legacy_open(struct px_node *n);
/* fx-dllcache2: px_resolve_as_locked for an executable image search
 * candidate (missing_leaf false): the same walk and checks, with the
 * negative rows above. */
int px_resolve_image_as_locked(struct px_namespace *s,struct px_node *cwd,const char *path,
                               const struct security_subject *subject,struct px_path *out)
{
    if(!subject) return -EACCES;
    return resolve_subject_common(s,cwd,path,false,subject==PX_KERNEL ? 0 : subject,out,0,PX_RESOLVE_IMAGE);
}
int px_resolve_entry_as_locked(struct px_namespace *s,struct px_node *cwd,const char *path,
                               bool missing_leaf,const struct security_subject *subject,struct px_path *out)
{
    if(!subject) return -EACCES;
    return resolve_subject_common(s,cwd,path,missing_leaf,subject==PX_KERNEL ? 0 : subject,out,0,PX_RESOLVE_ENTRY);
}
int px_resolve_as_locked(struct px_namespace *s,struct px_node *cwd,const char *path,
                         bool missing_leaf,const struct security_subject *subject,struct px_path *out)
{
    if(subject==PX_KERNEL) return px_resolve_locked(s,cwd,path,missing_leaf,out);
    if(!subject) return -EACCES;
    return px_resolve_subject_locked(s,cwd,path,missing_leaf,subject,out);
}
static bool subject_admin(const struct security_subject *s)
{
    if(s==PX_KERNEL) return true;
    const struct ciuki_credential *c=s && security_subject_credential?security_subject_credential(s):0;
    return c && credential_admin(c);
}
/* Owner transactions need a real retained subject (never PX_KERNEL). */
static const struct security_subject *owner_actor(const struct security_subject *s)
{ return s==PX_KERNEL ? 0 : s; }
static struct policy_volume *px_policy_of(const struct px_node *n)
{
    if(!n || n->drive>=26 || (!n->volume && !n->ro)) return 0;
    return n->space->vfs->policy[n->drive];
}
/* Within-volume canonical path of n (resolved long names), plus an optional
 * leaf. Used for OWNER lease and creator-root names; never authority. */
static int px_volume_path_locked(struct px_node *n,const char *leaf,char out[CIUKI_PATH_MAX])
{
    char back[CIUKI_PATH_MAX]; unsigned used=0,count=0;
    if(leaf) {
        unsigned k=(unsigned)strlen(leaf); if(k+1>=sizeof(back)) return -ENAMETOOLONG;
        for(unsigned i=k;i;i--) back[used++]=leaf[i-1];
        back[used++]='/';
    }
    while(!n->mountpoint) {
        if(++count>FS_PATH_CHARS || !n->parent) return -EIO;
        unsigned k=(unsigned)strlen(n->entry.name);
        if(used+k+1>=sizeof(back)) return -ENAMETOOLONG;
        for(unsigned i=k;i;i--) back[used++]=n->entry.name[i-1];
        back[used++]='/'; n=n->parent;
    }
    if(!used) back[used++]='/';
    for(unsigned i=0;i<used;i++) out[i]=back[used-i-1];
    out[used]=0; return 0;
}
/* OWNER batch lease: fences every attributed namespace mutation of the
 * destination manifest, roots and ancestors (owner_vfs.h). */
static int lease_check(struct px_node *n,const char *leaf,const struct security_subject *s)
{
    struct policy_volume *p=px_policy_of(n);
    if(s==PX_KERNEL || !p || !p->lease) return 0;
    if(!owner_vfs_reserved) return -EBUSY;
    char path[CIUKI_PATH_MAX]; int e=px_volume_path_locked(n,leaf,path); if(e) return e;
    return owner_vfs_reserved(p->lease,path)?-EBUSY:0;
}
/* Names recorded by OWNER at a volume root (live, retired tombstones, a
 * pending creator intent, or an in-flight profile batch) cannot be created
 * again by anyone; the in-memory map only, never storage I/O under lock. */
static bool root_name_reserved(const struct owner_store *o,const char *name)
{
    if(!o) return false;
    char root[72]; size_t n=strlen(name); if(n+2>sizeof(root)) return true;
    root[0]='/'; memcpy(root+1,name,n+1);
    if(o->root_key && ((o->root_old[0] && path_equal(root,o->root_old)) || (o->root_new[0] && path_equal(root,o->root_new)))) return true;
    for(unsigned i=0;i<o->root_count && i<OWNER_ROOTS;i++) if(path_equal(root,o->roots[i].binding.path)) return true;
    for(unsigned i=0;i<o->profile_count && i<OWNER_PROFILES;i++) if(path_equal(root,o->profiles[i].binding.path)) return true;
    if(o->active) for(unsigned i=0;i<OWNER_PROFILES && o->pending[i].binding.locator;i++)
        if(path_equal(root,o->pending[i].binding.path)) return true;
    return false;
}
/* Label of the object `name` would get under parent (no object exists). */
static int prospective_label(struct policy_volume *p,struct px_node *parent,const char *name,
                             uint64_t object,struct policy_label *parent_label,struct policy_label *out)
{
    int e=px_policy_label_locked(parent,parent_label); if(e) return e;
    if(!policy_child) return -EACCES;
    return policy_child(p,parent_label,name,object?object:UINT64_MAX,0,out);
}
/* ADD on the actual parent, then the destination name's own rule: reserved,
 * sealed, hive and service-only names need the right to write that rule.
 * 0 = create directly, 1 = creator-owned root entry (reserve first). */
static int create_authorize(struct px_node *parent,const char *name,const struct security_subject *s,bool is_directory)
{
    if(s==PX_KERNEL) return 0;
    int e=px_policy_check_locked(parent,s,POLICY_ADD); if(e) return e;
    if((e=lease_check(parent,name,s))) return e;
    struct policy_volume *p=px_policy_of(parent);
    if(!p) return 0;
    struct policy_label pl,cl; e=prospective_label(p,parent,name,0,&pl,&cl); if(e) return e;
    if ((cl.kind==POLICY_RECYCLERS || (cl.kind==POLICY_RECYCLE && cl.anchor)) && !is_directory) return -EACCES;
    if(cl.kind==POLICY_RECYCLERS) return policy_check(p,&cl,s,POLICY_ADD);
    if(pl.kind==POLICY_ROOT) {
        if(root_name_reserved(p->owners,name)) return -EEXIST;
        if(cl.trie==UINT16_MAX && cl.kind==POLICY_PUBLIC) return subject_admin(s)?0:1;
    } else if(cl.kind==pl.kind && !cl.anchor) return 0;
    e=policy_check(p,&cl,s,POLICY_WRITE|POLICY_ADD);
    return e==-ESRCH?-EACCES:e;
}
/* Release/reacquire the namespace around OWNER storage work: OWNER methods
 * run without a namespace mutex (owner.h). The caller keeps its writer turn,
 * so no other mutator changes this drive meanwhile. */
struct px_unlocked { struct vfs *v; uint32_t active; unsigned default_drive; };
static struct px_unlocked px_unlock(struct vfs *v)
{ struct px_unlocked u={v,v->active,v->default_drive}; vfs_unlock(v); return u; }
static void px_relock(struct px_unlocked u)
{ vfs_lock(u.v,u.active); u.v->default_drive=u.default_drive; }
struct px_creator { struct owner_store *owners; uint64_t key; uint8_t proof[32]; bool pending; };
/* A creator-root intent left by an interrupted operation (crash, power cut,
 * failed finish) blocks every later root and account batch. Every creator
 * operation holds the volume's writer turn from reserve/change to finish, so
 * an intent seen by a turn holder is stale: reconcile it from the actual
 * namespace evidence (owner.h: "the mutator must reconcile"). create: the
 * new name exists -> publish its proof, else abort (retire); rename: exactly
 * one of old/new exists -> finish/abort; delete: old gone -> retire, else
 * abort. Contradictory evidence keeps the intent (deny-labelled) and EIO. */
int px_creator_reconcile_locked(struct px_namespace *s, unsigned drive)
{
    struct vfs *v=s->vfs;
    struct policy_volume *p=drive<26 ? v->policy[drive] : 0;
    struct owner_store *o=p ? p->owners : 0;
    if(!o || !o->ready) return -EIO;
    if(!o->root_key) return 0;
    if(o->busy || !owner_root_finish || !vfs_turn_held_locked(v,vfs_drive_mask(drive))) return -EBUSY;
    struct px_node *root=mount_root(s,drive); if(!root) return -EIO;
    struct px_node *old=0,*fresh=0; int e;
    /* Physical entries only: never the native synthetic /mnt or /dev. */
    if(o->root_old[0] && (e=child_lookup_namespace(root,o->root_old+1,&old,true,false)) && e!=-ENOENT) return e;
    if(o->root_new[0] && (e=child_lookup_namespace(root,o->root_new+1,&fresh,true,false)) && e!=-ENOENT) return e;
    if(old && !old->linked) old=0;
    if(fresh && !fresh->linked) fresh=0;
    uint64_t key=o->root_key; unsigned op=o->root_operation; bool abort; struct px_node *evidence=0;
    uint8_t proof[32]; memset(proof,0,sizeof(proof));
    if(op==1) { abort=!fresh; evidence=fresh; }
    else if(op==2) { if(fresh && !old) { abort=false; evidence=fresh; } else if(old && !fresh) abort=true; else return -EIO; }
    else if(op==3) {
        abort=old!=0;
        for(unsigned i=0;i<o->root_count && i<OWNER_ROOTS;i++) if(o->roots[i].binding.key==key) memcpy(proof,o->roots[i].proof,32);
    } else return -EIO;
    if(!abort && evidence && (e=px_object_proof_locked(evidence,proof))) return e;
    if(evidence) px_retain(evidence);
    struct px_unlocked u=px_unlock(v);
    e=owner_root_finish(o,key,proof,abort);
    px_relock(u); if(evidence) px_release(evidence);
    return e;
}
static int creator_reserve(struct px_node *parent,const char *name,const struct security_subject *s,struct px_creator *c)
{
    struct policy_volume *p=px_policy_of(parent);
    memset(c,0,sizeof(*c));
    if(!p || !p->owners || !owner_root_reserve || !owner_root_finish) return -EIO;
    char root[72]; size_t n=strlen(name); if(n+2>64) return -ENAMETOOLONG;
    root[0]='/'; memcpy(root+1,name,n+1);
    /* Placeholder evidence: the slot does not exist yet. owner_root_finish
     * publishes the created object's real proof; until then the name is
     * deny-labelled for everyone (px_policy_label_locked). */
    uint8_t pending[32]; memset(pending,0xa5,sizeof(pending));
    struct owner_record record; int e;
    for(unsigned attempt=0;;attempt++) {
        px_retain(parent);
        struct px_unlocked u=px_unlock(parent->space->vfs);
        e=owner_root_reserve(p->owners,owner_actor(s),root,pending,&record);
        px_relock(u); px_release(parent);
        if(e!=-EBUSY || attempt || !p->owners->root_key) break;
        if((e=px_creator_reconcile_locked(parent->space,parent->drive))) break;
        if(root_name_reserved(p->owners,name)) return -EEXIST;
    }
    if(e) return e==-ESRCH?-EACCES:e;
    c->owners=p->owners; c->key=record.binding.key; c->pending=true;
    /* Revalidate: same mounted parent, name still free under our turn. */
    struct px_node *found=0;
    if(!node_available(parent)) e=-ENOENT;
    else { e=child_lookup(parent,name,&found,true); e=e==-ENOENT?0:e?e:-EEXIST; }
    return e;
}
static int creator_finish(struct px_creator *c,struct px_node *n,struct vfs *v,bool abort)
{
    if(!c->pending) return 0;
    uint8_t proof[32]; int e=0;
    if(!abort && n) e=px_object_proof_locked(n,proof);
    if(abort || e) memset(proof,0,sizeof(proof));
    if(n) px_retain(n);
    struct px_unlocked u=px_unlock(v);
    int f=owner_root_finish(c->owners,c->key,proof,abort || e);
    px_relock(u); if(n) px_release(n);
    c->pending=false;
    return e?e:f;
}
/* The creator-owned root entry itself (descendants share its label). */
static bool creator_root_entry(struct px_node *n,struct policy_label *l)
{
    struct policy_volume *p=px_policy_of(n);
    return p && p->owners && n->parent && n->parent->mountpoint && n->volume && !n->mountpoint &&
        !px_policy_label_locked(n,l) && l->kind==POLICY_CREATOR && l->owner_key;
}
static int creator_change(struct px_node *n,const struct policy_label *l,const char *new_name,
                          const struct security_subject *s,struct px_creator *c)
{
    struct policy_volume *p=px_policy_of(n);
    memset(c,0,sizeof(*c));
    if(!owner_root_change || !owner_root_finish) return -EIO;
    int e=px_object_proof_locked(n,c->proof); if(e) return e;
    char root[72]; if(new_name) {
        size_t k=strlen(new_name); if(k+2>64) return -ENAMETOOLONG;
        root[0]='/'; memcpy(root+1,new_name,k+1);
    }
    for(unsigned attempt=0;;attempt++) {
        px_retain(n);
        struct px_unlocked u=px_unlock(n->space->vfs);
        e=owner_root_change(p->owners,owner_actor(s),l->owner_key,new_name?root:0,c->proof);
        px_relock(u); px_release(n);
        if(e!=-EBUSY || attempt || !p->owners->root_key) break;
        if((e=px_creator_reconcile_locked(n->space,n->drive))) break;
        if(!node_available(n)) return -ENOENT;
    }
    if(e) return e==-ESRCH?-EACCES:e;
    c->owners=p->owners; c->key=l->owner_key; c->pending=true;
    return node_available(n)?0:-ENOENT;
}
/* Delete keeps the recorded evidence; rename publishes the new slot. */
static int creator_change_finish(struct px_creator *c,struct px_node *n,bool deleted,bool abort)
{
    if(!c->pending) return 0;
    uint8_t proof[32]; memcpy(proof,c->proof,32); int e=0;
    if(!abort && !deleted) e=px_object_proof_locked(n,proof);
    struct vfs *v=n->space->vfs; px_retain(n);
    struct px_unlocked u=px_unlock(v);
    int f=owner_root_finish(c->owners,c->key,proof,abort || e);
    px_relock(u); px_release(n);
    c->pending=false;
    return e?e:f;
}
/* Any live reference inside top's subtree: descriptions and cwd pin px
 * nodes; legacy descriptions are mapped to px nodes or, without a native
 * identity, located on disk.
 * fx-inuse: Windows refuses to move a folder only while a file inside is
 * open or a current directory lies inside (fastfat FatSetRenameInfo:
 * "We cannot rename a directory if there are any open files below it",
 * FatIsHandleCountZero; Windows 98 Resource Kit: open files and a DOS
 * session's current directory keep a folder in use). Two over-broad answers
 * were removed: an open legacy-table node without a native identity (the
 * boot log, the pagefile, a DOS program's file opened through the kernel
 * table) used to make every directory of its volume busy; it is now located
 * through its owning directory's on-disk ".." chain (vfs_directory_contains,
 * the legacy busy() walk). And a directory description armed only as a change
 * notification (CIUKI_DIR_WATCH, Win32 FindFirstChangeNotification) no longer
 * holds the folder: Windows 98's notifications hold no open file, so
 * Explorer's own folder watches never block a rename. The watch follows the
 * moved directory (it is keyed by the directory's first cluster); its re-arm
 * and any listing re-authorize against the new label
 * (file_description_authorize_locked), so no retained right survives.
 * The first holder found is described in *h when h is not NULL. */
static struct px_node *node_find(struct px_namespace *, struct fat_volume *, const struct fat_entry *);
static bool px_below(const struct px_node *n,const struct px_node *top)
{
    for(unsigned depth=0;n && depth<=FS_PATH_CHARS;depth++) {
        if(n==top) return true;
        if(n->mountpoint || !n->parent || n->parent==n) return false;
        n=n->parent;
    }
    return true;
}
/* proc/process.c; absent from namespace-only harnesses. Host harnesses
 * link no log sink. */
#pragma weak proc_cwd_holder
#pragma weak klog
struct px_holder {
    unsigned kind, owner; uint32_t pid; bool subject_known;
    const struct security_subject *subject;
    char process[32], object[48];
};
static void inuse_text(char *out, size_t bytes, const char *s)
{
    size_t n = 0;
    while (s && s[n] && n + 1 < bytes) { char c = s[n]; out[n] = c >= 32 && c < 127 && c != ' ' ? c : '_'; n++; }
    out[n] = 0;
}
static bool watch_only(const struct file_description *d)
{ return d->dir_watch && d->node && d->node->kind == PX_DIRECTORY; }
static void holder_set(struct px_holder *h, unsigned kind, unsigned owner, const char *object)
{
    if (!h) return;
    memset(h, 0, sizeof(*h)); h->kind = kind; h->owner = owner;
    inuse_text(h->object, sizeof(h->object), object && object[0] ? object : "(root)");
}
/* A native px node's own references: descriptions (one reference each),
 * then a process's current directory, else an operation in flight. */
static bool node_holder(struct px_node *n, struct px_holder *h)
{
    if (n->delete_pending) { holder_set(h, CIUKI_HOLDER_DELETE, CIUKI_HOLDER_OWNER_UNKNOWN, n->entry.name); return true; }
    unsigned described = 0;
    for (struct file_description *d = n->space->descriptions; d; d = d->next) {
        if (!d->references || d->node != n) continue;
        described++;
        if (watch_only(d)) continue;
        holder_set(h, CIUKI_HOLDER_OPEN, d->win32 ? CIUKI_HOLDER_OWNER_WIN32 : d->subject ? CIUKI_HOLDER_OWNER_NATIVE :
                   CIUKI_HOLDER_OWNER_KERNEL, n->entry.name);
        if (h) {
            h->subject = d->subject; h->subject_known = true;
            if (proc_object_holder) proc_object_holder(&d->object, d->win32 ? (uint32_t)d->lock_owner.id : 0, &h->pid, h->process);
        }
        return true;
    }
    if (n->refs <= described) return false;  /* only change notifications */
    struct process *p = &proc_cwd_holder ? proc_cwd_holder(n) : 0;
    holder_set(h, p ? CIUKI_HOLDER_CWD : CIUKI_HOLDER_REFERENCE, p ? CIUKI_HOLDER_OWNER_NATIVE : CIUKI_HOLDER_OWNER_UNKNOWN, n->entry.name);
    if (h && p) { h->pid = p->pid; inuse_text(h->process, sizeof(h->process), p->name); h->subject = p->subject; h->subject_known = true; }
    return true;
}
static unsigned legacy_owner(enum vfs_owner_type type, const struct security_subject *subject)
{
    return type == VFS_OWNER_DOS ? CIUKI_HOLDER_OWNER_DOS : type == VFS_OWNER_WIN32 ? CIUKI_HOLDER_OWNER_WIN32 :
           subject ? CIUKI_HOLDER_OWNER_NATIVE : CIUKI_HOLDER_OWNER_KERNEL;
}
static void legacy_holder(struct vfs *v, const struct vfs_node *o, struct px_holder *h)
{
    holder_set(h, CIUKI_HOLDER_LEGACY, CIUKI_HOLDER_OWNER_KERNEL, o->entry.name);
    if (!h) return;
    for (unsigned i = 0; i < VFS_DESCRIPTIONS; i++) {
        const struct vfs_description *d = &v->descriptions[i];
        if (!d->refs || d->node != o) continue;
        h->owner = d->owner_type == VFS_OWNER_DOS ? CIUKI_HOLDER_OWNER_DOS : d->owner_type == VFS_OWNER_WIN32 ?
                   CIUKI_HOLDER_OWNER_WIN32 : d->granted ? CIUKI_HOLDER_OWNER_NATIVE : CIUKI_HOLDER_OWNER_KERNEL;
        if (d->owner_type == VFS_OWNER_WIN32 && d->owner && proc_object_holder)
            proc_object_holder(0, (uint32_t)d->owner, &h->pid, h->process);
        break;
    }
    if (!h->process[0]) inuse_text(h->process, sizeof(h->process), h->owner == CIUKI_HOLDER_OWNER_DOS ? "DOS" : "kernel");
}
static bool subtree_holder(struct px_node *top, struct px_holder *h)
{
    struct px_namespace *s=top->space; struct vfs *v=s->vfs;
    for(struct px_node *n=s->nodes;n;n=n->next)
        if((n->refs || n->delete_pending) && px_below(n,top) && node_holder(n,h)) return true;
    for(unsigned i=0;i<VFS_NODES;i++) {
        struct vfs_node *o=&v->nodes[i];
        if(!o->refs || o->volume!=top->volume) continue;
        struct px_node *n=node_find(s,o->volume,&o->entry);
        bool inside;
        if(n) inside=px_below(n,top);
        else if(o->entry.parent==top->entry.parent && o->entry.index==top->entry.index) inside=true;
        else if(!top->volume) inside=directory(top);   /* fs_ro provider: no on-disk walk, stay conservative */
        else if(!directory(top)) inside=false;
        else {
            int e=vfs_directory_contains(v,top->volume,top->entry.first,o->entry.parent);
            if(e<0) { holder_set(h,CIUKI_HOLDER_ERROR,CIUKI_HOLDER_OWNER_UNKNOWN,o->entry.name); return true; }
            inside=e>0;
        }
        if(inside) { legacy_holder(v,o,h); return true; }
    }
    if(directory(top) && top->volume)
        for(unsigned i=0;i<VFS_TABLES;i++) {
            struct vfs_table *t=v->tables[i]; if(!t) continue;
            for(unsigned d=0;d<26;d++) if(v->volumes[d]==top->volume) {
                int e=t->cwd_cluster[d] ? vfs_directory_contains(v,top->volume,top->entry.first,t->cwd_cluster[d]) : 0;
                if(!e) continue;
                holder_set(h,e<0?CIUKI_HOLDER_ERROR:CIUKI_HOLDER_LEGACY_CWD,legacy_owner(t->owner_type,t->subject),top->entry.name);
                if(h && e>0) {
                    h->subject=t->subject; h->subject_known=true;
                    if(t->owner_type==VFS_OWNER_WIN32 && t->owner && proc_object_holder) proc_object_holder(0,(uint32_t)t->owner,&h->pid,h->process);
                    if(!h->process[0]) inuse_text(h->process,sizeof(h->process),t->owner_type==VFS_OWNER_DOS ? "DOS" : t->subject ? "program" : "kernel");
                }
                return true;
            }
        }
    return false;
}
static const char *holder_kind_text(unsigned kind)
{
    static const char *const names[]={"none","open","cwd","legacy","legacy-cwd","delete","reference","pin","error"};
    return kind<sizeof(names)/sizeof(*names) ? names[kind] : "unknown";
}
static const char *holder_owner_text(unsigned owner)
{
    static const char *const names[]={"unknown","native","win32","dos","kernel"};
    return owner<sizeof(names)/sizeof(*names) ? names[owner] : "unknown";
}
/* The refusal names its holder in the kernel log as well (the trial
 * machine's serial/net log), whatever frontend asked for the move. */
static bool subtree_busy(struct px_node *top)
{
    struct px_holder h;
    if(!subtree_holder(top,&h)) return false;
    if (klog) klog("[files] rename busy holder=%u/%s/%s owner=%s object=%s source=%s",
         h.pid,h.process[0]?h.process:"-",holder_kind_text(h.kind),holder_owner_text(h.owner),h.object,
         top->entry.name[0]?top->entry.name:"(root)");
    return true;
}
/* Legacy VFS tables (vfs_hooks.h). Same resolver/decision as native calls;
 * the returned identity is compared by vfs.c with its own lookup. Creator-
 * owned root entries are created/renamed/deleted only through the native and
 * Win32 frontends, whose OWNER transaction this frontend cannot carry. A vfs
 * without the native namespace is a VM-private provider space (unified DOS
 * C:): no host policy applies there, but the subject must still be live. */
static int rename_authorize(struct px_path *, struct px_path *, const struct security_subject *,
                            struct px_creator *, bool *);
static int vfs_resolve_mode_locked(struct vfs_table *,const struct security_subject *,const char *,bool,bool,unsigned,
                                   struct px_path *);
/* fx-ntfsbeta: entry (true) for a name operation's target, as
 * px_resolve_entry_as_locked. */
static int table_resolve(struct vfs_table *t,const char *path,bool missing,bool entry,struct px_path *r)
{
    return vfs_resolve_mode_locked(t,t->subject,path,false,missing,entry ? PX_RESOLVE_ENTRY : 0,r);
}
static void table_target(struct px_node *n,struct px_node *parent,struct vfs_policy_target *out)
{
    struct px_node *at=n?n:parent;
    out->exists=n!=0; out->ro=at->ro!=0; out->volume=at->volume;
    if(n) { out->parent=n->entry.parent; out->index=n->entry.index; }
    out->directory=at->entry.first;
}
int px_table_authorize_locked(struct vfs_table *t,const char *path,unsigned flags,unsigned access,
                              struct vfs_policy_target *out)
{
    memset(out,0,sizeof(*out));
    if(!t || !t->subject || !path || !security_subject_live) return -EACCES;
    const struct security_subject *s=t->subject;
    if(!security_subject_live(s)) return -EACCES;
    const unsigned all=POLICY_READ|POLICY_EXEC|POLICY_TRAVERSE|POLICY_WRITE|POLICY_META;
    if(!files_namespace_locked(t->vfs)) { out->granted=all; out->ro=true; return 0; }
    char parent[FS_PATH_BYTES]; const char *target=path;
    if(flags&VFS_POLICY_DIRECTORY) {
        size_t n=strlen(path); if(n>=sizeof(parent)) return -ENAMETOOLONG;
        memcpy(parent,path,n+1); char *leaf=parent;
        for(char *a=parent;*a;a++) if(*a=='/' || *a=='\\' || *a==':') leaf=a+1;
        if(leaf==parent) memcpy(parent,".",2);
        else if(leaf[-1]==':') { leaf[0]='.'; leaf[1]=0; }
        else if(leaf-1==parent || (leaf-1==parent+2 && parent[1]==':')) *leaf=0;
        else leaf[-1]=0;
        target=parent;
    }
    /* fx-ntfsbeta: a name operation (VFS_POLICY_ENTRY: stat, delete) names
     * an entry (an EFS file or a reparse point is reported and deleted
     * without opening it); every other access resolves as usual. */
    bool entry=(flags&VFS_POLICY_ENTRY) && !(flags&VFS_POLICY_DIRECTORY);
    struct px_path r; int e=table_resolve(t,target,(flags&VFS_POLICY_MISSING)!=0,entry,&r);
    if(e) return e;
    if(r.node) {
        if((flags&VFS_POLICY_DIRECTORY) && !directory(r.node)) return -ENOTDIR;
        unsigned want=access?access:POLICY_READ;
        if (flags&VFS_POLICY_DIRECTORY) {
            struct policy_label enumeration;
            if(!px_policy_label_locked(r.node,&enumeration) && enumeration.kind==POLICY_RECYCLERS) want|=POLICY_EXEC;
        }
        if((e=px_policy_check_locked(r.node,s,want))) return e;
        struct policy_label l;
        if((want&(POLICY_REMOVE|POLICY_RENAME)) && creator_root_entry(r.node,&l)) return -EACCES;
        if((want&(POLICY_REMOVE|POLICY_RENAME)) && (e=lease_check(r.node,0,s))) return e;
        table_target(r.node,0,out);
        out->granted=POLICY_READ|POLICY_EXEC|POLICY_TRAVERSE|(want&(POLICY_WRITE|POLICY_META));
        /* DOS/Win32 set handle times without write access when the object's
         * metadata may be modified; decided now, frozen with the handle. */
        if(!(out->granted&POLICY_META) && !px_policy_check_locked(r.node,s,POLICY_META)) out->granted|=POLICY_META;
        return 0;
    }
    int c=create_authorize(r.parent,r.name,s,(flags&VFS_POLICY_CREATE_DIR)!=0);
    if(c<0) return c;
    if(c) return -EACCES;
    table_target(0,r.parent,out);
    out->granted=all;
    return 0;
}
int px_table_rename_locked(struct vfs_table *t,const char *from,const char *to,
                           struct vfs_policy_target *source,struct vfs_policy_target *target)
{
    memset(source,0,sizeof(*source)); memset(target,0,sizeof(*target));
    if(!t || !t->subject || !from || !to || !security_subject_live) return -EACCES;
    if(!security_subject_live(t->subject)) return -EACCES;
    if(!files_namespace_locked(t->vfs)) { source->ro=target->ro=true; return 0; }
    struct px_path a,b; int e=table_resolve(t,from,false,true,&a);
    if(!e) { px_retain(a.node); px_retain(a.parent); e=table_resolve(t,to,true,true,&b); px_release(a.parent); px_release(a.node); }
    if(e) return e;
    if(!a.node->volume || a.node->mountpoint || !b.parent->volume) return a.node->ro || b.parent->ro?-EROFS:-EACCES;
    struct policy_label l;
    if(creator_root_entry(a.node,&l) || (b.node && b.node!=a.node && creator_root_entry(b.node,&l))) return -EACCES;
    struct px_creator c; bool retire;
    if((e=rename_authorize(&a,&b,t->subject,&c,&retire))) return e;
    table_target(a.node,0,source); table_target(b.node,b.parent,target);
    return 0;
}
/* ---- end sec-k03 helpers ------------------------------------------------ */
static int resolve_volume_mode(struct px_namespace *s,unsigned drive,struct px_node *cwd,
    const char *input,bool win32,bool missing,const struct security_subject *subject,unsigned mode,struct px_path *out)
{
    struct px_hop hop={0}; hop.outer=!s->vfs->active;
    out->hop=&hop; out->reparsed=0;
    int err=resolve_volume_once(s,drive,cwd,input,win32,missing,subject,mode,out);
    err=hops_follow(s,err,missing,subject,mode,out);
    return hop_end(&hop,out,err);
}
static int resolve_volume_once(struct px_namespace *s,unsigned drive,struct px_node *cwd,
    const char *input,bool win32,bool missing,const struct security_subject *subject,unsigned mode,struct px_path *out)
{
    if(!s || !input || !subject || drive>=26) return -EACCES;
    const char *p=input; size_t length=0; while(length<CIUKI_PATH_MAX && p[length]) length++;
    if(length==CIUKI_PATH_MAX) return -ENAMETOOLONG;
    if(p[0] && p[1]==':') p+=2; /* drive map already selected by the caller */
    bool absolute=*p=='/' || *p=='\\';
    char native[CIUKI_PATH_MAX]; size_t used=0;
    vfs_reserve_locked(s->vfs,mount_aliases(s,vfs_drive_mask(drive)));
    /* An alias attached during admission needs a fresh caller attempt, before
     * any object is borrowed. Do not acquire late reservations after lookup. */
    if(mount_aliases(s,vfs_drive_mask(drive))&~s->vfs->active) return -EAGAIN;
    struct px_node *root=mount_root(s,drive); if(!root) return -ENOENT;
    if(absolute) native[used++]='/';
    else if(!cwd || (!cwd->volume && !cwd->ro) || cwd->volume!=root->volume || cwd->ro!=root->ro) return -EACCES;
    while(*p) {
        while(*p=='/' || *p=='\\') p++;
        if(!*p) break;
        const char *start=p; while(*p && *p!='/' && *p!='\\') p++;
        size_t n=(size_t)(p-start);
        if(win32) {
            while(n && start[n-1]==' ') n--;
            bool dot=(n==1 && start[0]=='.') || (n==2 && start[0]=='.' && start[1]=='.');
            if(!dot) while(n && (start[n-1]=='.' || start[n-1]==' ')) n--;
        }
        if(!n) return -EINVAL;
        if(used && native[used-1]!='/') { if(used+1>=sizeof(native)) return -ENAMETOOLONG; native[used++]='/'; }
        if(n>=sizeof(native)-used) return -ENAMETOOLONG;
        memcpy(native+used,start,n); used+=n;
    }
    if(!used) native[used++]='.';
    /* A terminal separator still requires a directory after conversion. */
    if(length && (input[length-1]=='/' || input[length-1]=='\\') && native[used-1]!='/') {
        if(used+1>=sizeof(native)) return -ENAMETOOLONG;
        native[used++]='/';
    }
    native[used]=0;
    return resolve_subject_once(s,cwd,native,missing,subject,out,root,mode);
}
int px_resolve_volume_subject_locked(struct px_namespace *s,unsigned drive,struct px_node *cwd,
    const char *input,bool win32,bool missing,const struct security_subject *subject,struct px_path *out)
{ return resolve_volume_mode(s,drive,cwd,input,win32,missing,subject,0,out); }

/* Shared VFS/native resolved identity adapter (k02, moved by sec-k03). */
int vfs_resolve_subject_locked(struct vfs_table *t,const struct security_subject *subject,const char *path,
    bool win32,bool missing,struct px_path *out)
{ return vfs_resolve_mode_locked(t,subject,path,win32,missing,0,out); }
static int vfs_resolve_mode_locked(struct vfs_table *t,const struct security_subject *subject,const char *path,
    bool win32,bool missing,unsigned mode,struct px_path *out)
{
    if(!t || !subject || !path || !out) return -EACCES;
    struct px_namespace *s=files_namespace_locked(t->vfs); if(!s) return -EIO;
    unsigned drive=t->drive;
    if(path[0] && path[1]==':') { drive=(unsigned)(path_upper((uint8_t)path[0])-'A'); path+=2; }
    /* sec-k03: an unbound drive is resolved too; px_policy_check_locked
     * applies the unmanaged-volume rule to it, never an implicit SYSTEM. */
    if(drive>=26) return -EACCES;
    /* fx-emptydrive: an owned letter without media is not a missing path.
     * Report readiness before resolving/authorizing a directory on it. */
    if(!vfs_drive_present(t->vfs,drive)) return vfs_drive_slot(t->vfs,drive)?-ENXIO:-ENOENT;
    /* Resolve the actual cwd before relative components. Never pre-normalize
     * input strings: that would erase an unauthorized intermediate directory. */
    struct px_node *start=s->root;
    if(path[0]!='/' && path[0]!='\\') {
        struct px_path cwd;
        int e=px_resolve_volume_subject_locked(s,drive,s->root,t->cwd[drive],false,false,subject,&cwd);
        if(e) return e;
        uint32_t cluster=t->cwd_cluster[drive];
        if(!cluster && cwd.node->volume && cwd.node->volume->type==32) cluster=cwd.node->volume->root;
        if(cwd.node->volume && cwd.node->entry.first!=cluster) return -EIO;
        start=cwd.node;
        /* fx-layout R3-3: a table keeps its LOGICAL cwd text (C:\WINDOWS);
         * on a layout-1 volume '..' leaves a view by that text, exactly as
         * vfs.c normalizes the same request. */
        if(native_layout_views && nl_namespace_join && native_layout_views(t->vfs,drive)) {
            char *absolute=kzalloc(CIUKI_PATH_MAX); if(!absolute) return -ENOMEM;
            bool dot=false; size_t n=strlen(path);
            e=nl_namespace_join(t->cwd[drive][0]?t->cwd[drive]:"/",path,absolute,CIUKI_PATH_MAX-1,&dot);
            if(!e) {
                size_t k=strlen(absolute);
                if(n && (path[n-1]=='/' || path[n-1]=='\\') && absolute[k-1]!='/') { absolute[k++]='/'; absolute[k]=0; }
                e=resolve_volume_mode(s,drive,s->root,absolute,win32,missing,subject,mode,out);
                if(!e && dot) { out->dot=true; if(!out->node) e=-ENOENT; }
            }
            kfree(absolute); return e;
        }
    }
    return resolve_volume_mode(s,drive,start,path,win32,missing,subject,mode,out);
}
int px_getcwd_locked(struct px_node *n, char out[CIUKI_PATH_MAX])
{
    if(n && n->network) {
        const char *p=n->network->display; size_t k=strlen(p); if(k>=CIUKI_PATH_MAX) return -ENAMETOOLONG;
        memcpy(out,p,k+1); for(size_t i=0;i<k;i++) if(out[i]=='\\') out[i]='/'; return 0;
    }
    if (!node_available(n)) return -ENOENT;
    if (n->volume || n->ro) {
        vfs_reserve_locked(n->space->vfs,vfs_drive_mask(n->drive));
        if (!node_available(n)) return -ENOENT;
    }
    char backwards[CIUKI_PATH_MAX]; unsigned used = 0, count = 0;
    while (n != n->space->root) {
        if (++count > FS_PATH_CHARS || !n->linked) return -EIO;
        unsigned length = (unsigned)strlen(n->entry.name);
        if (used + length + 1 >= sizeof(backwards)) return -ENAMETOOLONG;
        for (unsigned i = length; i; i--) backwards[used++] = n->entry.name[i - 1];
        backwards[used++] = '/'; n = n->parent;
        if (!node_available(n)) return -ENOENT;
    }
    if (!used) backwards[used++] = '/';
    for (unsigned i = 0; i < used; i++) out[i] = backwards[used - i - 1];
    out[used] = 0;
    return 0;
}
int px_chdir(struct process *p, const char *path)
{
    struct px_node *cwd = p->cwd;
    if (!cwd) return -ENOENT;
    px_retain(cwd);
    struct px_namespace *s = cwd->space;
    vfs_lock(s->vfs,0);
    struct px_path result;
    /* sec-k03: the process's retained subject must traverse every component,
     * including the new cwd itself. */
    const struct security_subject *subject = px_process_subject(p);
    int err = px_resolve_as_locked(s, cwd, path, false, subject, &result);
    if (!err && !directory(result.node)) err = -ENOTDIR;
    if (!err) err = px_policy_check_locked(result.node, subject, POLICY_TRAVERSE);
    if (!err) {
        px_retain(result.node); px_release(p->cwd); p->cwd = result.node;
        p->cwd_retain = px_retain; p->cwd_release = px_release;
    }
    vfs_unlock(s->vfs);
    px_release(cwd);
    return err;
}
/* fx-instacc round 4: the walk of call 101 CIUKI_SECURITY_PATH_CHECK (abi.h,
 * proc/security.c path_check_call): `path` resolved from the namespace root
 * as `as` (a transient subject: the account the REGISTRY broker acts for,
 * with its committed profile since round 5), then `access` on the object
 * and `parent_access` on its parent with the production policy. The
 * decision goes to r->result; 0 is returned once the walk ran.
 * Identities: the OWNER object proof (volume serial, partition, a
 * directory's first cluster or a file's namespace slot) with the first
 * cluster, the creation stamp and the directory bit folded in. Not a
 * credential: equality only (no hash library in every harness).
 * fx-instacc round 5: D4 decision only (no metadata unless granted, no
 * privileged fallback walk); D2 a missing proof fails closed (EIO); D1 the
 * physical path walked, verified to name the same object as the account
 * and as the caller; D2 restart pins (below). */
static int px_identity_locked(struct px_node *n,uint8_t out[32])
{
    memset(out,0,32);
    if(!n) return 0;
    if(n->mountpoint) {
        /* a volume root is never removed or replaced: its drive and volume serial */
        uint32_t serial=n->volume?n->volume->volume_serial:0;
        out[0]='R'; out[1]='O'; out[2]='O'; out[3]='T'; out[4]=(uint8_t)n->drive;
        out[5]=(uint8_t)serial; out[6]=(uint8_t)(serial>>8); out[7]=(uint8_t)(serial>>16); out[8]=(uint8_t)(serial>>24);
        return 0;
    }
    if(px_object_proof_locked(n,out)) { memset(out,0,32); return -EIO; }
    uint32_t first=n->entry.first,serial=n->volume?n->volume->volume_serial:0;
    uint8_t mix[14]={(uint8_t)first,(uint8_t)(first>>8),(uint8_t)(first>>16),(uint8_t)(first>>24),
        (uint8_t)n->entry.times.create_date,(uint8_t)(n->entry.times.create_date>>8),
        (uint8_t)n->entry.times.create_time,(uint8_t)(n->entry.times.create_time>>8),
        n->entry.times.create_tenths,(uint8_t)(directory(n)?1:0),
        (uint8_t)serial,(uint8_t)(serial>>8),(uint8_t)(serial>>16),(uint8_t)(serial>>24)};
    for(unsigned i=0;i<sizeof(mix);i++) out[16+i]^=mix[i];
    return 0;
}

/* ---- fx-instacc round 5 (D2): restart pins ---------------------------------
 * FAT keeps no per-object generation: a namespace slot, a first cluster and
 * a creation stamp can all come back after a delete-and-create. The REGISTRY
 * broker therefore pins the objects of pending restart file work: while a
 * slot is pinned only the REGISTRY service (or kernel work outside any
 * process) may remove, rename or replace it (vfs_pin_fence, called by
 * vfs_fat_transaction_locked for every such transaction); REGISTRY's own
 * change of a pinned slot releases the pin. The touched set records every
 * slot removed or renamed since boot (a slot's three bits; false positives
 * only make the broker cancel), so a pin re-established after a restart can
 * prove that nothing replaced its object before the broker's boot step.
 * Marking generations (CIUKI_SECURITY_PATH_PINS) release pins the broker no
 * longer marks. All state is under the namespace's vfs lock.
 * fx-inuse round 2: a pin is keyed on the object, not on the slot alone. It
 * records the object's first cluster, creation stamp and directory bit (the
 * fields px_identity_locked folds into the object identity) and holds only
 * while the slot still names that object: a pin left on a slot that now
 * holds another entry blocks nothing, and any allowed change of that slot
 * drops it.
 * fx-inuse round 3 (lead decisions 2026-11-29): defragmentation leaves
 * pinned objects where they are (fat.c defrag_pinned_file/_dir: a pinned
 * file, and every directory tree holding a pinned folder or the folder of
 * a pinned entry), so the identity the broker bound survives it; the
 * native layout migration carries the pin of an object it relocates to
 * the object's new slot (native_executor.c relocate, fat_pin_moved). Both
 * read the record px_volume_relocating makes under the namespace lock
 * around each step or migration turn; its end applies the moved slots. */
struct px_pin { struct fat_volume *volume; uint32_t parent, index, first, generation;
                uint16_t create_date, create_time; uint8_t create_tenths; bool dir, used; };
static struct px_pin px_pins[CIUKI_PATH_PINS_MAX];
static uint32_t px_pin_generation=1;
static uint8_t px_touched_bits[8192];
#pragma weak security_role
#pragma weak security_system
static bool px_pin_owner(void)
{
    struct process *p=proc_current();
    if(!p || p==proc_supervisor() || !security_system || !security_role) return true;   /* kernel work, no credential engine */
    return security_system(p) && security_role(p)==CIUKI_SECURITY_ROLE_REGISTRY;
}
static uint32_t px_touch_bit(const struct fat_volume *v,uint32_t parent,uint32_t index,unsigned k)
{
    uint32_t h=(v?v->volume_serial:0)*0x9e3779b1u ^ parent*0x85ebca6bu ^ index*0xc2b2ae35u ^ (k+1u)*0x27d4eb2fu;
    h^=h>>15; h*=0x2c1b3c6du; h^=h>>12; h*=0x297a2d39u; h^=h>>15;
    return h&0xffffu;
}
static void px_touch(const struct fat_volume *v,const struct fat_entry *e)
{
    if(!e || e->index==UINT32_MAX) return;
    for(unsigned k=0;k<3;k++) { uint32_t b=px_touch_bit(v,e->parent,e->index,k); px_touched_bits[b>>3]|=(uint8_t)(1u<<(b&7)); }
}
static bool px_touched(const struct px_node *n)
{
    if(!n || n->mountpoint || !n->volume) return false;
    for(unsigned k=0;k<3;k++) { uint32_t b=px_touch_bit(n->volume,n->entry.parent,n->entry.index,k); if(!(px_touched_bits[b>>3]&(1u<<(b&7)))) return false; }
    return true;
}
static struct px_pin *px_pin_slot(const struct fat_volume *v,uint32_t parent,uint32_t index)
{
    if(index==UINT32_MAX) return 0;
    for(unsigned i=0;i<CIUKI_PATH_PINS_MAX;i++)
        if(px_pins[i].used && px_pins[i].volume==v && px_pins[i].parent==parent && px_pins[i].index==index) return &px_pins[i];
    return 0;
}
/* fx-inuse round 2: the pin of this slot, only while the slot still names
 * the object the pin recorded (first cluster, creation stamp, directory). */
static bool px_pin_same(const struct px_pin *pin,const struct fat_entry *e,bool dir)
{
    return pin->first==e->first && pin->dir==dir && pin->create_date==e->times.create_date &&
           pin->create_time==e->times.create_time && pin->create_tenths==e->times.create_tenths;
}
static struct px_pin *px_pin_object(const struct fat_volume *v,const struct fat_entry *e,bool dir)
{
    struct px_pin *pin=e ? px_pin_slot(v,e->parent,e->index) : 0;
    return pin && px_pin_same(pin,e,dir) ? pin : 0;
}
static bool px_entry_dir(const struct fat_entry *e) { return (e->attr&FAT_ATTR_DIR)!=0; }
/* End of a defragmentation step or a migration turn: every pin whose object
 * a relocation published at another slot (fat_pin_moved) is re-keyed to it,
 * with its marking generation; a pin left on that slot (necessarily stale:
 * the slot now names the carried object) goes. Namespace lock held. */
static void px_pins_carried(struct fat_volume *vol)
{
    if(!vol || !vol->pin_slots) return;
    for(unsigned k=0;k<vol->pin_slot_count;k++) {
        const struct fat_pin_slot *r=&vol->pin_slots[k];
        if(!r->moved) continue;
        struct px_pin *pin=px_pin_slot(vol,r->parent,r->index);
        if(!pin || pin->first!=r->first || pin->dir!=r->dir || pin->create_date!=r->create_date ||
           pin->create_time!=r->create_time || pin->create_tenths!=r->create_tenths) continue;
        struct px_pin *there=px_pin_slot(vol,r->moved_parent,r->moved_index);
        if(there && there!=pin) memset(there,0,sizeof(*there));
        pin->parent=r->moved_parent; pin->index=r->moved_index;
    }
    kfree(vol->pin_slots); vol->pin_slots=0; vol->pin_slot_count=0;
}
bool px_volume_relocating(struct vfs *v,struct fat_volume *vol,bool begin)
{
    (void)v;
    if(!vol) return true;
    px_pins_carried(vol);   /* end; and a begin never inherits a stale record */
    if(!begin) return true;
    unsigned count=0;
    for(unsigned i=0;i<CIUKI_PATH_PINS_MAX;i++) count+=px_pins[i].used && px_pins[i].volume==vol;
    if(!count) return true;
    vol->pin_slots=kzalloc(count*sizeof(*vol->pin_slots));
    if(!vol->pin_slots) return false;
    for(unsigned i=0;i<CIUKI_PATH_PINS_MAX;i++) if(px_pins[i].used && px_pins[i].volume==vol) {
        const struct px_pin *pin=&px_pins[i];
        vol->pin_slots[vol->pin_slot_count++]=(struct fat_pin_slot){.parent=pin->parent,.index=pin->index,.first=pin->first,
            .create_date=pin->create_date,.create_time=pin->create_time,.create_tenths=pin->create_tenths,.dir=pin->dir};
    }
    return true;
}
/* vfs_fat_transaction_locked: a REMOVE, RENAME or RENAME_REPLACE of a pinned
 * slot is EBUSY unless REGISTRY (or the kernel) changes it, which releases
 * the pin. Every allowed removal/rename marks its slots touched. */
/* fx-inuse round 2: the object a transaction's slot names. A native file's
 * name removal passes a copy without its first cluster (remove_node: the
 * chain stays with the node); the node's own entry is the object then. */
static const struct fat_entry *px_fence_object(const struct fat_transaction_args *a,unsigned i,const struct fat_entry *slot)
{
    if(a->visible==px_transaction_visible && a->visible_ctx) {
        const struct px_transaction *t=a->visible_ctx;
        const struct px_node *n=i ? t->replacement : t->node;
        if(n && n->entry.parent==slot->parent && n->entry.index==slot->index) return &n->entry;
    }
    return slot;
}
int vfs_pin_fence(struct fat_volume *vol,const struct fat_transaction_args *a)
{
    if(!vol || !a || (a->op!=FAT_TX_REMOVE && a->op!=FAT_TX_RENAME && a->op!=FAT_TX_RENAME_REPLACE)) return 0;
    const struct fat_entry *slots[2]={a->entry,a->op==FAT_TX_RENAME_REPLACE?a->replacement:0};
    for(unsigned i=0;i<2;i++) {   /* the caller is looked at only for a pinned object (fx-inuse round 2) */
        if(!slots[i]) continue;
        const struct fat_entry *object=px_fence_object(a,i,slots[i]);
        if(px_pin_object(vol,object,px_entry_dir(object)) && !px_pin_owner()) return -FS_EBUSY;
    }
    for(unsigned i=0;i<2;i++) {
        if(!slots[i]) continue;
        px_touch(vol,slots[i]);
        /* REGISTRY's change releases its pin; a stale pin of the slot (another
         * object's) goes with any allowed change */
        struct px_pin *pin=px_pin_slot(vol,slots[i]->parent,slots[i]->index);
        if(pin) memset(pin,0,sizeof(*pin));
    }
    return 0;
}
static bool px_pinned(const struct px_node *n)
{ return n && !n->mountpoint && n->volume && px_pin_object(n->volume,&n->entry,directory(n)); }
/* Marks n in the current generation: 1 pinned before, 0 newly pinned,
 * -ENOSPC when the table is full, -EINVAL for an object that cannot be
 * pinned (not a FAT namespace slot). A volume root is never removed: it
 * counts as continuously pinned. */
static int px_pin_mark(struct px_node *n)
{
    if(!n) return -EINVAL;
    if(n->mountpoint) return 1;
    if(!n->volume || n->ro || n->entry.index==UINT32_MAX || !n->linked) return -EINVAL;
    struct px_pin *pin=px_pin_slot(n->volume,n->entry.parent,n->entry.index);
    if(pin && px_pin_same(pin,&n->entry,directory(n))) { pin->generation=px_pin_generation; return 1; }
    if(!pin) for(unsigned i=0;i<CIUKI_PATH_PINS_MAX && !pin;i++) if(!px_pins[i].used) pin=&px_pins[i];
    if(!pin) return -ENOSPC;
    /* a stale pin of the slot (another object's) is replaced in place */
    *pin=(struct px_pin){n->volume,n->entry.parent,n->entry.index,n->entry.first,px_pin_generation,
                         n->entry.times.create_date,n->entry.times.create_time,n->entry.times.create_tenths,directory(n),true};
    return 0;
}
/* fx-instacc round 6 (third review, items 1 and 3): the pins one check
 * asks for are installed together or not at all. An absent object (a
 * MISSING leaf: a new rename destination, a recovery source already
 * removed) has nothing to pin; its parent still is. Every object is
 * validated and the free entries counted before anything is marked, so a
 * refused or failed check leaves the table (entries and generations)
 * exactly as it was. 0, -EINVAL (an object that cannot be pinned, or
 * PIN_PARENT without a parent), -ENOSPC (too few free entries). */
static int px_pin_probe(const struct px_node *n,bool *needs_entry)
{
    *needs_entry=false;
    if(n->mountpoint) return 0;
    if(!n->volume || n->ro || n->entry.index==UINT32_MAX || !n->linked) return -EINVAL;
    /* a pin of the same slot (current or stale) is reused in place */
    *needs_entry=!px_pin_slot(n->volume,n->entry.parent,n->entry.index);
    return 0;
}
static int px_pin_marks(struct px_node *object,bool pin_object,struct px_node *parent,bool pin_parent)
{
    struct px_node *nodes[2]={pin_object?object:0,pin_parent?parent:0};
    if(pin_parent && !parent) return -EINVAL;
    unsigned need=0,free_entries=0;
    for(unsigned i=0;i<2;i++) {
        bool entry=false; if(!nodes[i]) continue;
        int e=px_pin_probe(nodes[i],&entry); if(e) return e;
        need+=entry;
    }
    for(unsigned i=0;i<CIUKI_PATH_PINS_MAX && free_entries<need;i++) free_entries+=!px_pins[i].used;
    if(free_entries<need) return -ENOSPC;
    for(unsigned i=0;i<2;i++) if(nodes[i] && px_pin_mark(nodes[i])<0) return -EIO;   /* cannot happen after the probe */
    return 0;
}
int px_path_pins(uint32_t action,uint32_t *count)
{
    struct px_node *start=proc_supervisor()->cwd;
    if(!start || !count) return -ENOENT;
    struct vfs *v=start->space->vfs;
    vfs_lock(v,0);
    if(action==CIUKI_SECURITY_PATH_PINS_BEGIN) { if(++px_pin_generation==0) px_pin_generation=1; }
    else for(unsigned i=0;i<CIUKI_PATH_PINS_MAX;i++)
        if(px_pins[i].used && px_pins[i].generation!=px_pin_generation) memset(&px_pins[i],0,sizeof(px_pins[i]));
    unsigned held=0; for(unsigned i=0;i<CIUKI_PATH_PINS_MAX;i++) held+=px_pins[i].used;
    *count=held;
    vfs_unlock(v);
    return 0;
}
/* The physical path of n (or of the missing leaf `leaf` in `parent`): the
 * entry names from the volume root, as the walk met them. */
static int px_physical_locked(struct px_node *n,struct px_node *parent,const char *leaf,char *out,size_t cap)
{
    struct px_node *at=n?n:parent; const char *names[FS_PATH_CHARS+1]; unsigned count=0;
    if(!at) return -ENOENT;
    for(;!at->mountpoint;at=at->parent) {
        if(count==FS_PATH_CHARS || !at->linked || !at->parent) return -ESTALE;
        names[count++]=at->entry.name;
    }
    size_t used=0;
    while(count) {
        const char *name=names[--count]; size_t k=strlen(name);
        if(used+k+2>cap) return -ENAMETOOLONG;
        out[used++]='/'; memcpy(out+used,name,k); used+=k;
    }
    if(!n) {
        size_t k=strlen(leaf);
        if(!k || used+k+2>cap) return -ENAMETOOLONG;
        out[used++]='/'; memcpy(out+used,leaf,k); used+=k;
    }
    if(!used) out[used++]='/';
    out[used]=0;
    return 0;
}
/* The physical path names the same object (or the same parent and leaf) for
 * the subject `who`: 0, or ESTALE. */
static int px_physical_same_locked(struct px_namespace *s,struct px_node *root,const char *physical,bool missing,
                                   const struct security_subject *who,const uint8_t object[32],const uint8_t parent[32])
{
    struct px_path again; uint8_t a[32],b[32];
    int e=px_resolve_as_locked(s,root,physical,missing,who,&again);
    if(e || again.dot) return -ESTALE;
    struct px_node *n=again.node,*p=n ? (n->mountpoint ? 0 : n->parent) : again.parent;
    if(px_identity_locked(n,a) || px_identity_locked(p,b)) return -ESTALE;
    return memcmp(a,object,32) || memcmp(b,parent,32) ? -ESTALE : 0;
}
int px_path_check(struct process *p, const char *path, const struct security_subject *as,
                  struct ciuki_security_path_check *r)
{
    if(!p || !path || !as || !r || path[0]!='/') return -EINVAL;
    struct px_node *start = p->cwd ? p->cwd : proc_supervisor()->cwd;
    if(!start) return -ENOENT;
    struct px_node *root = start->space->root;
    char *physical = kzalloc(CIUKI_PATH_MAX);
    if(!physical) return -ENOMEM;
    px_retain(root);
    struct px_namespace *s = root->space;
    vfs_lock(s->vfs,0);
    bool missing = (r->flags & CIUKI_SECURITY_PATH_CHECK_MISSING) != 0;
    struct px_path res;
    uint8_t object[32],parent_id[32]; uint32_t state=0,profile=CIUKI_UID_INVALID;
    memset(object,0,32); memset(parent_id,0,32);
    struct px_node *n=0,*parent=0;
    int e = px_validate(path);
    if(!e) e = px_resolve_as_locked(s, root, path, missing, as, &res);
    if(!e && !res.node && !missing) e = -ENOENT;
    if(!e && res.dot) e = -EINVAL;
    if(!e) {
        n = res.node; parent = n ? (n->mountpoint ? 0 : n->parent) : res.parent;
        if(n && r->access) e = px_policy_check_locked(n, as, r->access);
        if(!e && r->parent_access) e = parent ? px_policy_check_locked(parent, as, r->parent_access) : -EACCES;
    }
    if(!e && (px_identity_locked(n,object) || px_identity_locked(parent,parent_id))) e = -EIO;
    if(!e) e = px_physical_locked(n, parent, res.name, physical, CIUKI_PATH_MAX);
    if(!e && strlen(physical) >= sizeof(r->physical)) e = -ENAMETOOLONG;
    if(!e) e = px_physical_same_locked(s, root, physical, missing, as, object, parent_id);
    if(!e) e = px_physical_same_locked(s, root, physical, missing, px_process_subject(p), object, parent_id);
    if(!e) {
        struct policy_label l;
        if(!px_policy_label_locked(n ? n : parent, &l) && l.kind==POLICY_PROFILE) profile = l.uid;
        if(px_pinned(n) || (n && n->mountpoint)) state |= CIUKI_PATH_STATE_OBJECT_PINNED;
        if(px_pinned(parent) || (parent && parent->mountpoint)) state |= CIUKI_PATH_STATE_PARENT_PINNED;
        if(px_touched(n)) state |= CIUKI_PATH_STATE_OBJECT_TOUCHED;
        if(px_touched(parent)) state |= CIUKI_PATH_STATE_PARENT_TOUCHED;
    }
    /* the pins last: a refused or failed check pins nothing (round 6: both
     * or neither; an absent MISSING object has nothing to pin) */
    if(!e && (r->flags & (CIUKI_SECURITY_PATH_CHECK_PIN | CIUKI_SECURITY_PATH_CHECK_PIN_PARENT)))
        e = px_pin_marks(n, (r->flags & CIUKI_SECURITY_PATH_CHECK_PIN) && n, parent,
                         (r->flags & CIUKI_SECURITY_PATH_CHECK_PIN_PARENT) != 0);
    r->kind=CIUKI_PATH_KIND_ABSENT; r->result=e; r->profile_uid=CIUKI_UID_INVALID; r->state=0;
    memset(r->object,0,32); memset(r->parent,0,32); memset(r->physical,0,sizeof(r->physical));
    if(!e) {   /* D4: decision only unless granted */
        if(n) r->kind = directory(n) ? CIUKI_PATH_KIND_DIRECTORY : CIUKI_PATH_KIND_FILE;
        r->profile_uid=profile; r->state=state;
        memcpy(r->object,object,32); memcpy(r->parent,parent_id,32);
        memcpy(r->physical,physical,strlen(physical)+1);
    }
    vfs_unlock(s->vfs);
    px_release(root);
    kfree(physical);
    return 0;
}
int px_security_cwd(struct process *p, const char *path)
{
    if (!p || p->published || p->state != PROC_PREPARING || p->cwd || !path || path[0] != '/') return -EINVAL;
    struct px_node *boot = proc_supervisor()->cwd;
    if (!boot) return -ENOENT;
    struct px_node *root = boot->space->root;
    px_retain(root);
    vfs_lock(root->space->vfs, 0);
    struct px_path result;
    /* sec-k03: resolved as the unpublished child, never as its SYSTEM parent. */
    int err = px_resolve_as_locked(root->space, root, path, false, px_process_subject(p), &result);
    if (!err && (!security_process_live || !security_process_live(p))) err = -EACCES;
    if (!err && directory(result.node)) err = px_policy_check_locked(result.node, px_process_subject(p), POLICY_TRAVERSE);
    if (!err && !directory(result.node)) err = -ENOTDIR;
    if (!err) {
        px_retain(result.node);
        p->cwd = result.node;
        p->cwd_retain = px_retain;
        p->cwd_release = px_release;
    }
    vfs_unlock(root->space->vfs);
    px_release(root);
    return err;
}

void px_changed_locked(struct px_node *n)
{
    lookup_forget(n->space,n);
    file_clock_now(CLOCK_REALTIME, 0, &n->ctime);
    for (unsigned i = 0; i < VFS_NODES; i++) {
        struct vfs_node *old = &n->space->vfs->nodes[i];
        if (old->refs && old->volume == n->volume &&
            (old == n->legacy || (n->linked && entry_same(&old->entry, &n->entry)))) {
            old->entry = n->entry; n->legacy = old;
        }
    }
}

static bool legacy_open(struct px_node *n)
{
    if (n->ro) return ro_legacy_open(n); /* fx-bc-ntfsw: by MFT reference */
    if (n->legacy && n->legacy->refs && n->legacy->volume == n->volume) return true;
    if (!n->linked) return false;
    for (unsigned i = 0; i < VFS_NODES; i++) {
        struct vfs_node *old = &n->space->vfs->nodes[i];
        if (old->refs && old->volume == n->volume && entry_same(&old->entry, &n->entry)) {
            n->legacy = old; return true;
        }
    }
    return false;
}

/* fx-hlacc3: a running program's file or a loaded DLL (imagecache.c
 * w32_image_entry_mapped) refuses delete and write access as an open handle
 * that denies them would: Windows 98 keeps it open while it is mapped.
 * Weak for the harnesses that link this file without the personality. */
#pragma weak w32_image_entry_mapped
/* fx-peimage: a paged image's file (fdtable.c) from its keyed open, through
 * every cache reference and mapped view, as a mapped view's is. */
#pragma weak file_image_backing_mapped
static bool image_mapped(struct vfs *v, struct fat_volume *vol, const struct fat_entry *e)
{
    if (!v || !vol || !e || (e->attr & FAT_ATTR_DIR)) return false;
    return (w32_image_entry_mapped && w32_image_entry_mapped(v, vol, e->parent, e->index, e->first)) ||
           (file_image_backing_mapped && file_image_backing_mapped(v, vol, e->parent, e->index, e->first));
}
/* fx-hlacc3 round 2: the Win32 frontend tells this refusal from a share-mode
 * conflict. Round 3 (lead decision, the NT FAT driver fastfat): delete of a
 * running image ERROR_ACCESS_DENIED (5), an open for writing
 * ERROR_SHARING_VIOLATION (32), a rename of the image itself allowed and
 * refused only when it is the target being replaced. */
bool px_image_in_use_locked(const struct px_node *n)
{
    return n && !n->ro && n->volume && n->linked && n->kind == PX_FILE &&
           image_mapped(n->space->vfs, n->volume, &n->entry);
}
/* fx-hlacc3 round 3: the legacy table (DOS, Win16 DOS3Call) asks this apart
 * from px_legacy_busy: a delete answers access denied, a rename of the image
 * itself proceeds (fastfat FatSetDispositionInfo / FatSetRenameInfo). */
bool px_legacy_image(struct vfs *v, struct fat_volume *vol, const struct fat_entry *e)
{
    return image_mapped(v, vol, e);
}
int px_share_locked(struct px_node *n, uint32_t access, uint32_t deny)
{
    bool rename_source = access & PX_SHARE_RENAME_SOURCE;
    access &= ~PX_SHARE_RENAME_SOURCE;
    if ((access & (VFS_WRITE | 4u)) && !rename_source && px_image_in_use_locked(n))
        return -EACCES;
    for (struct file_description *d = n->space->descriptions; d; d = d->next) {
        unsigned a = (d->flags & O_ACCMODE) == O_RDONLY ? VFS_READ :
                     (d->flags & O_ACCMODE) == O_WRONLY ? VFS_WRITE : VFS_READ | VFS_WRITE;
        if (d->win32) a=d->share_access;
        if (d->references && d->node == n && ((d->deny & access) || (deny & a))) return -EACCES;
    }
    for (unsigned i = 0; i < VFS_DESCRIPTIONS; i++) {
        struct vfs_description *d = &n->space->vfs->descriptions[i];
        if (d->refs && (n->ro ? d->node->ro==n->ro && d->node->ro_id==n->ro_id && d->node->generation==n->generation :
            d->node->volume == n->volume && (n->linked ? entry_same(&d->node->entry, &n->entry) : d->node == n->legacy)) &&
            ((d->deny & access) || (deny & d->access) || (d->image_mount && (access&4u)))) return -EACCES;
    }
    return 0;
}
/* Both APIs use F1-84's common lock identities. A native open has no lock
 * exemption; Win32 exemption requires this description AND the current PID. */
int px_description_range_locked(struct file_description *d,uint64_t start,uint64_t length,bool write)
{
    struct px_node *n=d->node;
    if (!n->space->vfs->range_lock_limit && length<=UINT64_MAX-start) return 0;
    struct vfs_node key={.volume=n->volume,.entry=n->entry,.ro=n->ro,.ro_id=n->ro_id,
        .generation=n->generation,.drive=n->drive,.identity=d->identity};
    struct vfs_lock_owner owner=d->lock_owner;
    struct proc_thread *t=proc_thread_for(g_current);
    if (d->win32 && t) owner.id=t->process->pid;
    int e=vfs_description_io_locked(n->space->vfs,&key,&d->lock_description,owner,start,length,write);
    return e ? (d->win32 ? e : -EACCES) : 0;
}
int px_range_locked(struct px_node *n,uint64_t start,uint64_t length)
{
    struct vfs_node key={.volume=n->volume,.entry=n->entry,.ro=n->ro,.ro_id=n->ro_id,
        .generation=n->generation,.drive=n->drive};
    return vfs_description_io_locked(n->space->vfs,&key,0,(struct vfs_lock_owner){0},start,length,true) ? -EACCES : 0;
}

/* Clusters of a FAT chain for st_blocks. f1-93: one FAT sector per sector
 * visited and never a cold device read under the volume reservation (the
 * walk can release and readmit it); before, one guarded VFS_IO per cluster
 * held the drive for a 128 MiB image's whole 32768-cluster walk. */
static int px_stat_fill(struct px_node *, struct ciuki_stat *, uint32_t chain);
static int chain_clusters(struct px_node *n, uint32_t first, uint32_t *count)
{
    if (vfs_chain_clusters_locked) return px_error(vfs_chain_clusters_locked(n->space->vfs,n->volume,first,count));
    uint32_t c = first; *count = 0; /* standalone personality models */
    while (c) {
        if (c < 2 || c >= n->volume->clusters + 2 || ++*count > n->volume->clusters) return -EIO;
        uint32_t next; int err = VFS_IO(n->space->vfs,fat_get_cluster(n->volume, c, &next));
        if (err) return px_error(err);
        uint32_t end = n->volume->type == 12 ? 0xff8 : n->volume->type == 16 ? 0xfff8 : 0x0ffffff8;
        if (next >= end) break;
        c = next;
        if (!c) return -EIO;
    }
    return 0;
}
int px_stat_locked(struct px_node *n, struct ciuki_stat *out)
{
    vfs_tag_locked(n->space->vfs,"stat"); vfs_site_locked(n->space->vfs,"native");
    int live=px_ro_check_locked(n); if (live) return live;
    uint32_t chain = 0;
    if (n->volume && n->entry.first) {
        /* The walk may release the reservation: keep the node (and an
         * unlinked file's chain) alive; a chain replaced meanwhile is
         * walked again so st_blocks matches the entry reported. */
        px_retain(n);
        int err = 0;
        for (unsigned tries = 0;; tries++) {
            uint32_t first = n->entry.first;
            err = first ? chain_clusters(n, first, &chain) : 0;
            if (!first) chain = 0;
            if (err || n->entry.first == first || tries == 2) break;
        }
        if (!err) err = px_stat_fill(n, out, chain);
        int drop = px_drop_locked(n);
        return err ? err : drop;
    }
    return px_stat_fill(n, out, 0);
}
static int px_stat_fill(struct px_node *n, struct ciuki_stat *out, uint32_t chain)
{
    int live=px_ro_check_locked(n); if (live) return live;
    memset(out, 0, sizeof(*out));
    out->st_ino = n->ino; out->st_nlink = n->linked ? 1 : 0;
    out->st_mode = directory(n) ? S_IFDIR | 0777 : n->kind == PX_FILE ?
        S_IFREG | (n->entry.attr & FAT_ATTR_RO ? 0444 : 0666) : S_IFCHR | ((n->kind == PX_NET || n->kind == PX_SESSION) ? 0444 :
        n->kind == PX_DISK ? 0644 : 0666);
    out->st_blksize = 4096;
    /* Unknown ownership must not look like SYSTEM ownership. Managed roots
     * expose uid 0; private labels expose their authenticated OWNER uid.
     * Shells use root st_uid to distinguish managed and ownerless volumes. */
    out->st_uid = CIUKI_UID_INVALID;
    struct policy_volume *policy=px_policy_of(n);
    if (policy && !policy->removable && policy->owners) {
        if (!policy->ready || !policy->owners->ready) return -EIO;
        struct policy_label label; int e=px_policy_label_locked(n,&label); if(e) return e;
        if (n->mountpoint) out->st_uid=0;
        else if (label.kind==POLICY_PROFILE || label.kind==POLICY_CREATOR || label.kind==POLICY_RECYCLE)
            out->st_uid=label.uid;
    }
    if(n->network) {
        out->st_dev=0x80000000u|n->network->id.session; out->st_size=(int64_t)n->network->info.size;
        out->st_blocks=(int64_t)((n->network->info.allocated+511)/512);
        out->st_mtim.tv_sec=n->network->info.modified; out->st_ctim=out->st_mtim; return 0;
    }
    if (n->ro) {
        out->st_dev=n->drive+1; out->st_size=n->kind==PX_FILE ? (int64_t)n->ro_size : 0;
        out->st_blksize=n->ro->dev->sector_size; out->st_blocks=(n->ro_size+511)/512;
        bool rw=n->ro->writable;
        out->st_mode=directory(n) ? S_IFDIR|(rw ? 0777 : 0555) : S_IFREG|(rw && !(n->entry.attr&FS_RO_READONLY) ? 0666 : 0444);
        return 0;
    }
    if (!n->volume) {
        /* Disjoint character-device numbers: fixed nodes 1..6 (session 7), COM1..8
         * 16..23, LPT1..8 24..31, ATA0..15 32..47. COM and ATA keep their
         * merged values; LPT moved from 32 + slot, which overlapped ATA. */
        _Static_assert(7 < 16, "fixed and COM device numbers overlap");
        _Static_assert(16 + CIUKI_COM_MAX <= 24, "COM and LPT device numbers overlap");
        _Static_assert(24 + CIUKI_LPT_MAX <= 32, "LPT and ATA device numbers overlap");
        _Static_assert(32 + CIUKI_DISK_SLOTS <= 64, "ATA and DRM device numbers overlap");
        out->st_rdev = n->kind == PX_NULL ? 1 : n->kind == PX_CONSOLE ? 2 :
            n->kind == PX_AUDIO ? 3 : n->kind == PX_MIXER ? 4 :
            n->kind == PX_NET ? 5 : n->kind == PX_MEDIA ? 6 : n->kind == PX_SESSION ? 7 :
            n->kind == PX_COM ? 16 + n->drive : n->kind == PX_LPT ? 24 + n->drive :
            n->kind == PX_DISK ? 32 + n->drive : n->kind==PX_DRM ? 64 : 0;
        return 0;
    }
    out->st_dev = n->drive + 1;
    out->st_size = n->kind == PX_FILE ? n->entry.size : 0;
    out->st_blksize = n->volume->spc * 512;
    if (!n->entry.first && n->mountpoint && n->volume->type != 32)
        out->st_blocks = ((uint32_t)n->volume->root_entries * 32 + 511) / 512;
    else out->st_blocks = (int64_t)chain * n->volume->spc;
    clock_fat_utc(n->entry.times.access_date, 0, &out->st_atim.tv_sec);
    clock_fat_utc(n->entry.times.write_date, n->entry.times.write_time, &out->st_mtim.tv_sec);
    out->st_ctim = n->ctime;
    return 0;
}

/* G6: FAT attributes, the three FAT times and the 8.3 alias of one node
 * (Microsoft FAT 1.03 pp. 23-25; "File Times"). Size and size on disk come
 * from stat (one bounded chain walk). Read-only media report their objects
 * read-only, as Windows 98 shows a CD-ROM's files. */
int px_file_info_get_locked(struct px_node *n, struct ciuki_file_info *out)
{
    struct ciuki_stat st;
    int err = px_stat_locked(n, &st);
    if (err) return err;
    uint32_t version = out->version, size = out->size;
    memset(out, 0, sizeof(*out));
    out->version = version; out->size = size; out->operation = CIUKI_FILE_INFO_GET;
    out->file_size = (uint64_t)st.st_size;
    if(n->network) { out->attributes=n->network->info.attributes; out->allocated=n->network->info.allocated;
        out->modified=n->network->info.modified; out->mask=CIUKI_FILE_INFO_ATTRIBUTES|CIUKI_FILE_INFO_ALLOCATED|CIUKI_FILE_INFO_MODIFIED; return 0; }
    if (n->ro && n->ro->writable) {
        /* fx-bc-ntfsw: the node's own attributes and UTC times. */
        /* fx-ntfsbeta: an entry whose node is not opened (an EFS file, a
         * reparse point; px_resolve_entry_as_locked) reports its own
         * attributes; fx-ntfsreparse (review L9): and its times and size,
         * from its record (fs_ro_refresh_entry), as Windows does. */
        struct fs_ro_node fresh; int e = px_error(VFS_IO(n->space->vfs,fs_ro_refresh_entry(n->ro,n->ro_id,&fresh)));
        if (e == -EOPNOTSUPP) {
            memset(&fresh, 0, sizeof(fresh));
            fresh.attr = n->entry.attr; fresh.ext = n->entry.provider_ext; e = 0;
        }
        if (e) return e;
        out->mask = CIUKI_FILE_INFO_ATTRIBUTES | CIUKI_FILE_INFO_ALLOCATED;
        out->attributes = (fresh.attr & CIUKI_ATTR_SETTABLE) | (directory(n) ? CIUKI_ATTR_DIRECTORY : 0) |
                          (fresh.ext & FS_RO_EXT_COMPRESSED ? CIUKI_ATTR_COMPRESSED : 0) |
                          (fresh.ext & FS_RO_EXT_REPARSE ? CIUKI_FILE_ATTRIBUTE_REPARSE_POINT : 0);
        out->flags = (n->mountpoint ? CIUKI_FILE_INFO_VOLUME_ROOT : 0) |
                     (fresh.ext & FS_RO_EXT_COMPRESSIBLE && !n->mountpoint ? CIUKI_FILE_INFO_COMPRESSIBLE : 0);
        /* fx-ntfswrite round 3: the provider's size on disk (a compressed
         * or sparse file's real clusters, as Windows' Properties shows). */
        out->allocated = fresh.ext & FS_RO_EXT_ALLOCATED ? fresh.allocated : (uint64_t)st.st_blocks * 512u;
        if (fresh.create_time) { out->created = ro_unix(fresh.create_time, &out->created_ms); out->mask |= CIUKI_FILE_INFO_CREATED; }
        if (fresh.access_time) { out->accessed = ro_unix(fresh.access_time, 0); out->mask |= CIUKI_FILE_INFO_ACCESSED; }
        if (fresh.write_time) { out->modified = ro_unix(fresh.write_time, 0); out->mask |= CIUKI_FILE_INFO_MODIFIED; }
        if (n->entry.alias[0] && strlen(n->entry.alias) < sizeof(out->short_name)) {
            memcpy(out->short_name, n->entry.alias, strlen(n->entry.alias) + 1); out->mask |= CIUKI_FILE_INFO_SHORT_NAME;
        }
        return 0;
    }
    if (n->ro) {
        out->mask = CIUKI_FILE_INFO_ATTRIBUTES | CIUKI_FILE_INFO_ALLOCATED;
        out->attributes = CIUKI_ATTR_READONLY | (directory(n) ? CIUKI_ATTR_DIRECTORY : 0) |
                          (n->entry.provider_ext & FS_RO_EXT_REPARSE ? CIUKI_FILE_ATTRIBUTE_REPARSE_POINT : 0); /* fx-ntfsbeta */
        out->flags = CIUKI_FILE_INFO_READ_ONLY_MEDIUM | (n->mountpoint ? CIUKI_FILE_INFO_VOLUME_ROOT : 0);
        out->allocated = (uint64_t)st.st_blocks * 512u;
        /* Read-only providers own stable 8.3 aliases too (CDFS/Joliet,
         * NTFS). DOS_RUN and GetShortPathName must see the same alias that
         * directory lookup accepts; never manufacture one here. */
        if (n->entry.alias[0] && strlen(n->entry.alias) < sizeof(out->short_name)) {
            memcpy(out->short_name, n->entry.alias, strlen(n->entry.alias) + 1);
            out->mask |= CIUKI_FILE_INFO_SHORT_NAME;
        }
        return 0;
    }
    if (!n->volume) {
        /* Synthetic directories and devices: a type, no FAT entry. */
        out->attributes = directory(n) ? CIUKI_ATTR_DIRECTORY : 0;
        out->mask = CIUKI_FILE_INFO_ATTRIBUTES;
        return 0;
    }
    if (n->volume->readonly || px_write_denied(n)) out->flags |= CIUKI_FILE_INFO_READ_ONLY_MEDIUM;
    out->mask = CIUKI_FILE_INFO_ATTRIBUTES | CIUKI_FILE_INFO_ALLOCATED;
    out->allocated = (uint64_t)st.st_blocks * 512u;
    if (n->mountpoint) {
        /* A volume root has no directory entry: no times, no alias. */
        out->attributes = CIUKI_ATTR_DIRECTORY; out->flags |= CIUKI_FILE_INFO_VOLUME_ROOT;
        return 0;
    }
    const struct fat_times *t = &n->entry.times;
    out->attributes = n->entry.attr & (CIUKI_ATTR_SETTABLE | CIUKI_ATTR_DIRECTORY);
    if (clock_fat_utc(t->create_date, t->create_time, &out->created)) {
        unsigned tenths = t->create_tenths < 200 ? t->create_tenths : 0;
        out->created += tenths / 100; out->created_ms = (tenths % 100) * 10;
        out->mask |= CIUKI_FILE_INFO_CREATED;
    }
    if (clock_fat_utc(t->access_date, 0, &out->accessed)) out->mask |= CIUKI_FILE_INFO_ACCESSED;
    if (clock_fat_utc(t->write_date, t->write_time, &out->modified)) out->mask |= CIUKI_FILE_INFO_MODIFIED;
    if (n->entry.alias[0]) {
        size_t k = strlen(n->entry.alias);
        if (k < sizeof(out->short_name)) { memcpy(out->short_name, n->entry.alias, k + 1); out->mask |= CIUKI_FILE_INFO_SHORT_NAME; }
    }
    return 0;
}

int px_file_info_check(const struct ciuki_file_info *in)
{
    if (in->version != CIUKI_FILE_INFO_VERSION) return -EINVAL;
    if (in->size != sizeof(*in) || in->reserved) return -EINVAL;
    if (in->operation == CIUKI_FILE_INFO_GET) return 0;
    if (in->operation == CIUKI_FILE_INFO_CHECK_REMOVE) {
        struct ciuki_file_info valid = {.version=CIUKI_FILE_INFO_VERSION,
            .size=sizeof(valid), .operation=CIUKI_FILE_INFO_CHECK_REMOVE};
        return memcmp(in,&valid,sizeof(valid)) ? -EINVAL : 0;
    }
    if (in->operation != CIUKI_FILE_INFO_SET) return -EINVAL;
    if (!in->mask || (in->mask & ~(CIUKI_FILE_INFO_SETTABLE | CIUKI_FILE_INFO_COMPRESSION | CIUKI_FILE_INFO_COMPRESSION_FORCE))) return -EINVAL;
    /* fx-ntfswrite round 3: CIUKI_ATTR_COMPRESSED is accepted (and ignored
     * by ATTRIBUTES, as SetFileAttributes ignores it): COMPRESSION changes
     * it; FORCE only with COMPRESSION. */
    if ((in->mask & (CIUKI_FILE_INFO_ATTRIBUTES | CIUKI_FILE_INFO_COMPRESSION)) &&
        (in->attributes & ~(CIUKI_ATTR_SETTABLE | CIUKI_ATTR_DIRECTORY | CIUKI_ATTR_COMPRESSED))) return -EINVAL;
    if ((in->mask & CIUKI_FILE_INFO_COMPRESSION_FORCE) && !(in->mask & CIUKI_FILE_INFO_COMPRESSION)) return -EINVAL;
    if ((in->mask & CIUKI_FILE_INFO_CREATED) && in->created_ms > 999) return -EINVAL;
    return 0;
}

/* fx-bc-ntfsw: attributes and the three times on a writable NTFS volume. */
static int ro_info_set(struct px_node *n, const struct ciuki_file_info *in)
{
    int err = ro_mutable(n); if (err) return err;
    if (n->mountpoint) return -EINVAL;
    bool dir = directory(n);
    if (in->mask & CIUKI_FILE_INFO_ATTRIBUTES) {
        if ((in->attributes & CIUKI_ATTR_DIRECTORY) && !dir) return -EINVAL;
        err = px_error(VFS_IO(n->space->vfs,fs_ro_set_attr(n->ro,n->ro_id,(uint8_t)(in->attributes & CIUKI_ATTR_SETTABLE))));
        if (err) return err;
    }
    if (in->mask & CIUKI_FILE_INFO_COMPRESSION) {
        /* fx-ntfswrite round 3: FSCTL_SET_COMPRESSION (COMPACT, the Compress
         * attribute): in place, safely; EOPNOTSUPP where the provider has
         * no compression (exFAT) or cannot compress this object. */
        err = px_error(VFS_IO(n->space->vfs,fs_ro_set_compression(n->ro,n->ro_id,(in->attributes & CIUKI_ATTR_COMPRESSED) != 0,
                                                                   (in->mask & CIUKI_FILE_INFO_COMPRESSION_FORCE) != 0,0)));
        vfs_ro_changed_locked(n->space->vfs, n->ro, n->ro_id);
        if (err) return err;
    }
    uint64_t c = in->mask & CIUKI_FILE_INFO_CREATED ? ro_filetime(in->created, in->created_ms) : 0;
    uint64_t a = in->mask & CIUKI_FILE_INFO_ACCESSED ? ro_filetime(in->accessed, 0) : 0;
    uint64_t w = in->mask & CIUKI_FILE_INFO_MODIFIED ? ro_filetime(in->modified, 0) : 0;
    if (c || a || w) err = px_error(VFS_IO(n->space->vfs,fs_ro_set_times(n->ro,n->ro_id,c,a,w)));
    vfs_ro_changed_locked(n->space->vfs, n->ro, n->ro_id); if (!err) px_changed_locked(n);
    return err;
}
static int file_info_set_inner(struct px_node *n, const struct ciuki_file_info *in)
{
    if(n->network) {
        /* fx-bc-nw4: only the named fields reach the server (creation and
         * access times too, MS-CIFS SMB_SET_FILE_BASIC_INFO/SMB_INFO_STANDARD). */
        if(in->mask&CIUKI_FILE_INFO_COMPRESSION) return -EOPNOTSUPP; /* fx-ntfswrite round 3 */
        struct np_info info=n->network->info; info.set=0;
        if(in->mask&CIUKI_FILE_INFO_ATTRIBUTES) { info.attributes=(info.attributes&16)|(in->attributes&CIUKI_ATTR_SETTABLE); info.set|=NP_SET_ATTRIBUTES; }
        if(in->mask&CIUKI_FILE_INFO_CREATED) {
            if(in->created_ms>999) return -EINVAL;
            info.created=in->created; info.created_ms=in->created_ms; info.set|=NP_SET_CREATED;
        }
        if(in->mask&CIUKI_FILE_INFO_ACCESSED) { info.accessed=in->accessed; info.set|=NP_SET_ACCESSED; }
        if(in->mask&CIUKI_FILE_INFO_MODIFIED) { info.modified=in->modified; info.set|=NP_SET_MODIFIED; }
        if(!info.set) return 0;
        return px_network_metadata_locked(n,&info);
    }
    if (n->ro) return ro_info_set(n, in);
    if (!n->volume) return -EOPNOTSUPP;
    int err = px_ro_check_locked(n); if (err) return err;
    if (n->volume->readonly || px_write_denied(n)) return -EROFS;
    if (n->mountpoint) return -EINVAL;
    /* fx-ntfswrite round 3: FAT has no compression (ERROR_INVALID_FUNCTION). */
    if (in->mask & CIUKI_FILE_INFO_COMPRESSION) return -EOPNOTSUPP;
    bool dir = directory(n);
    uint8_t attr = n->entry.attr;
    if (in->mask & CIUKI_FILE_INFO_ATTRIBUTES) {
        if ((in->attributes & CIUKI_ATTR_DIRECTORY) && !dir) return -EINVAL;
        attr = (uint8_t)((attr & FAT_ATTR_DIR) | (in->attributes & CIUKI_ATTR_SETTABLE));
    }
    struct fat_times times = n->entry.times;
    uint16_t unused;
    if (in->mask & CIUKI_FILE_INFO_CREATED) {
        if (!clock_utc_fat(in->created, &times.create_date, &times.create_time)) return -EINVAL;
        int32_t offset=timezone_offset_at ? timezone_offset_at(in->created) : 0;
        times.create_tenths = (uint8_t)(((in->created + offset) & 1) * 100 + in->created_ms / 10);
    }
    if ((in->mask & CIUKI_FILE_INFO_ACCESSED) && !clock_utc_fat(in->accessed, &times.access_date, &unused)) return -EINVAL;
    if ((in->mask & CIUKI_FILE_INFO_MODIFIED) && !clock_utc_fat(in->modified, &times.write_date, &times.write_time)) return -EINVAL;
    vfs_tag_locked(n->space->vfs, "attributes"); vfs_site_locked(n->space->vfs, "native");
    err = px_error(px_fat_transaction_locked(n, n->parent, 0,
        (struct fat_transaction_args){.op = FAT_TX_SET_METADATA, .entry = &n->entry, .attr = attr, .times = &times}));
    if (!err) px_changed_locked(n);
    return err == -FS_EROFS ? -EROFS : err;
}

/* The writer turn precedes resolution (f1-89 Amendment 1 item 2), as the
 * Win32 W32_F_ATTR path takes it. */
int px_file_info_set_locked(struct px_namespace *s, struct px_node *cwd, const char *path,
                            const struct ciuki_file_info *in)
{ return px_file_info_set_as_locked(s,cwd,path,in,PX_KERNEL); }
/* sec-k03: MODIFY_METADATA on the resolved object, including FAT readonly
 * clear and creation time; FAT readonly is an extra check, not authority. */
int px_file_info_set_as_locked(struct px_namespace *s, struct px_node *cwd, const char *path,
                               const struct ciuki_file_info *in, const struct security_subject *subject)
{
    int err = px_file_info_check(in);
    if (err) return err;
    if (!subject) return -EACCES;
    uint32_t turn = 0;
    err = px_turn_take_path_locked(s, cwd, path, &turn);
    struct px_path r;
    /* fx-ntfsreparse (review L9): attributes and times of the name itself:
     * an EFS file, a junction or a symbolic link (SetFileAttributes acts on
     * the link, Microsoft Learn "Symbolic Link Effects on File Systems
     * Functions"); compression still converts the object a path leads to. */
    if (!err) err = in->mask & CIUKI_FILE_INFO_COMPRESSION ? px_resolve_as_locked(s, cwd, path, false, subject, &r)
                                                          : px_resolve_entry_as_locked(s, cwd, path, false, subject, &r);
    if (!err && r.node->volume && !r.node->mountpoint) err = px_policy_check_locked(r.node, subject, POLICY_META);
    /* fx-ntfswrite round 3: FSCTL_SET_COMPRESSION needs read and write data
     * access on Windows; here the write right on the object. */
    if (!err && (in->mask & CIUKI_FILE_INFO_COMPRESSION) && r.node->volume && !r.node->mountpoint)
        err = px_policy_check_locked(r.node, subject, POLICY_WRITE);
    if (!err) err = file_info_set_inner(r.node, in);
    vfs_turn_drop_locked(s->vfs, turn);
    return err;
}

/* fx-ntfswrite round 4: one bounded step of FSCTL_SET_COMPRESSION on a
 * resolved node. Only a provider with compression (NTFS) converts: FAT,
 * devices, network shares, exFAT and CDs answer EOPNOTSUPP (Windows:
 * STATUS_INVALID_DEVICE_REQUEST, ERROR_INVALID_FUNCTION; MS-FSA
 * 2.1.5.10.30), a read-only NTFS mount EROFS, a volume root EINVAL (as
 * SET). The namespace lock is held for this step only. */
int px_compression_step_node_locked(struct px_node *n, struct ciuki_compression_step *step)
{
    if (!n->ro || !n->ro->ops || !n->ro->ops->write || !n->ro->ops->write->set_compression) return -EOPNOTSUPP;
    int err = ro_mutable(n); if (err) return err;
    if (n->mountpoint) return -EINVAL;
    uint32_t units = step->units ? step->units : CIUKI_COMPRESSION_STEP_UNITS;
    if (units > CIUKI_COMPRESSION_STEP_UNITS_MAX) units = CIUKI_COMPRESSION_STEP_UNITS_MAX;
    struct fs_ro_cstep st = { .position = step->position, .units = units };
    err = px_error(VFS_IO(n->space->vfs,fs_ro_set_compression(n->ro,n->ro_id,(step->flags & CIUKI_COMPRESSION_STEP_COMPRESS) != 0,
                                                               (step->flags & CIUKI_COMPRESSION_STEP_FORCE) != 0,&st)));
    vfs_ro_changed_locked(n->space->vfs, n->ro, n->ro_id);
    if (!err) px_changed_locked(n);
    step->position = st.position; step->total = st.total; step->state = st.done ? CIUKI_COMPRESSION_STEP_DONE : 0;
    return err;
}
/* The rights of SET with CIUKI_FILE_INFO_COMPRESSION (round 3): metadata
 * and write on a FAT object; the writer turn precedes resolution. */
int px_compression_step_as_locked(struct px_namespace *s, struct px_node *cwd, const char *path,
                                  struct ciuki_compression_step *step, const struct security_subject *subject)
{
    if (!subject) return -EACCES;
    uint32_t turn = 0;
    int err = px_turn_take_path_locked(s, cwd, path, &turn);
    struct px_path r;
    if (!err) err = px_resolve_as_locked(s, cwd, path, false, subject, &r);
    if (!err && r.node->volume && !r.node->mountpoint) err = px_policy_check_locked(r.node, subject, POLICY_META);
    if (!err && r.node->volume && !r.node->mountpoint) err = px_policy_check_locked(r.node, subject, POLICY_WRITE);
    if (!err) err = px_compression_step_node_locked(r.node, step);
    vfs_turn_drop_locked(s->vfs, turn);
    return err;
}

/* f1-89: native FAT mutations take the drive's writer turn before they
 * resolve or borrow anything (see vfs_turn_take_locked). Lookups-only
 * opens never take it. */
int px_turn_take_path_locked(struct px_namespace *s, struct px_node *cwd, const char *path, uint32_t *turn)
{
    *turn = 0;
    int err = px_validate(path); if (err) return err;
    if(px_unc_prefix(path) ||
       (cwd && cwd->network && path[0]!='/' && path[0]!='\\' && path[1]!=':')) return 0;
    return px_error(vfs_turn_take_locked(s->vfs, path_drives(s, cwd, path), turn));
}
static int open_inner(struct px_namespace *, struct px_node *, const char *, uint32_t, struct file_description *,
                      const struct security_subject *);
int px_open_locked(struct px_namespace *s, struct px_node *cwd, const char *path,
                   uint32_t flags, struct file_description *d)
{ return px_open_as_locked(s,cwd,path,flags,d,PX_KERNEL); }
int px_open_as_locked(struct px_namespace *s, struct px_node *cwd, const char *path,
                      uint32_t flags, struct file_description *d, const struct security_subject *subject)
{
    if (!subject) return -EACCES;
    if (vfs_update_blocked()) return -EBUSY;
    int handled=0,net=pn_open(s,cwd,path,flags,d,subject,&handled); if(handled) return net;
    if (!(flags & (O_CREAT | O_TRUNC)) || px_validate(path)) return open_inner(s, cwd, path, flags, d, subject);
    uint32_t turn; int err = px_error(vfs_turn_take_locked(s->vfs, path_drives(s, cwd, path), &turn));
    if (!err) err = open_inner(s, cwd, path, flags, d, subject);
    vfs_turn_drop_locked(s->vfs, turn);
    return err;
}
/* sec-k03: rights granted to a description at open. They only shrink: the
 * resolver checked READ on the leaf; WRITE/META only with write access or
 * O_TRUNC; REMOVE/RENAME only with Win32 DELETE access (delete-on-close). */
static unsigned open_rights(uint32_t flags, const struct file_description *d)
{
    unsigned rights = POLICY_READ | POLICY_EXEC | POLICY_TRAVERSE;
    if ((flags & O_ACCMODE) != O_RDONLY || (flags & O_TRUNC)) rights |= POLICY_WRITE | POLICY_META;
    if (d->win32 && (d->share_access & 4)) rights |= POLICY_REMOVE | POLICY_RENAME;
    /* fx-w32files item 1: a Win32 handle with FILE_WRITE_ATTRIBUTES,
     * FILE_WRITE_EA, WRITE_DAC or WRITE_OWNER and no data write access
     * (PX_O_META, kernel-internal) changes the object's metadata only. */
    if (flags & PX_O_META) rights |= POLICY_META;
    return rights;
}
static int open_inner(struct px_namespace *s, struct px_node *cwd, const char *path,
                   uint32_t flags, struct file_description *d, const struct security_subject *subject)
{
    vfs_tag_locked(s->vfs,flags&O_TRUNC ? "truncate" : flags&O_CREAT ? "create" : "open");
    vfs_site_locked(s->vfs,"native");
    struct px_path r;
    bool made = false; /* fx-dosclose: this open created or truncated a FAT file */
    int err;
    if (flags & PX_O_ENTRY) {
        err = px_resolve_entry_as_locked(s, cwd, path, !!(flags & O_CREAT), subject, &r);
        bool link = !err && r.node && r.node->ro && (r.node->entry.provider_ext & FS_RO_EXT_REPARSE);
        /* fx-w32files item 1 (ntfsreparse review F9): the Win32 relay asks
         * for the entry of an EFS-encrypted file only for a handle without
         * data access (Microsoft Learn CreateFileW: access 0 "can query
         * certain metadata ... without accessing that file"); its content is
         * never read (ntfs_ro node_info_into answers EOPNOTSUPP for it). */
        bool sealed = !err && r.node && r.node->ro && !directory(r.node) &&
                      (r.node->entry.provider_ext & FS_RO_EXT_ENCRYPTED);
        if (!err && !link && !sealed) flags &= ~PX_O_ENTRY; /* an ordinary object: an ordinary open */
        else if ((link || sealed) && ((flags & O_ACCMODE) != O_RDONLY || (flags & O_TRUNC))) return -EACCES;
    }
    if (!(flags & PX_O_ENTRY)) err = px_resolve_as_locked(s, cwd, path, !!(flags & O_CREAT), subject, &r);
    if (err) return err;
    if (vfs_update_blocked()) return -EBUSY;
    /* Retained before any side effect; file_description_close releases it. */
    if (subject != PX_KERNEL && !d->subject) {
        if (!security_subject_get) return -EACCES;
        if ((err = security_subject_get((struct security_subject *)subject))) return err;
        d->subject = (struct security_subject *)subject;
    }
    unsigned ro_access = (flags & O_ACCMODE) == O_RDONLY ? VFS_READ :
                         (flags & O_ACCMODE) == O_WRONLY ? VFS_WRITE : VFS_READ | VFS_WRITE;
    /* fx-redsd D1: O_CREAT without O_EXCL on an existing name opens it (Linux
     * lookup_open, NT CDFS FILE_OPEN_IF), so a read-only open of an existing
     * file on a read-only volume succeeds; write access, O_TRUNC, O_EXCL and
     * a create of a missing name still need a writable volume. */
    /* fx-w32files item 1: PX_O_META needs a writable volume as data writes
     * do (Microsoft cdfs CdIllegalFcbAccess refuses FILE_WRITE_ATTRIBUTES
     * and FILE_WRITE_EA), not a file without the read-only attribute
     * (fastfat FatCheckFileAccess allows FILE_WRITE_ATTRIBUTES on it). */
    if (((r.node && r.node->ro) || (!r.node && r.parent && r.parent->ro)) &&
        ((flags&O_ACCMODE)!=O_RDONLY || (flags&O_TRUNC) || (r.node && (flags&PX_O_META)) ||
         (r.node ? (flags&(O_CREAT|O_EXCL))==(O_CREAT|O_EXCL) : (flags&O_CREAT)!=0))) {
        /* fx-bc-ntfsw: a writable NTFS volume; a read-only file refuses. */
        if ((err = ro_mutable(r.node ? r.node : r.parent))) return err;
        if (r.node && !directory(r.node) && (r.node->entry.attr & FS_RO_READONLY) &&
            ((flags&O_ACCMODE)!=O_RDONLY || (flags&O_TRUNC))) return -EACCES;
    }
    if (r.node && r.node->delete_pending) return -EACCES;
    if (r.node && r.node->ro && (err=px_share_locked(r.node,d->win32 ? d->share_access : ro_access,d->deny))) return err;
    if (r.node && (r.node->kind == PX_NULL || r.node->kind == PX_CONSOLE || r.node->kind == PX_AUDIO || r.node->kind == PX_MIXER || r.node->kind == PX_NET || r.node->kind == PX_MEDIA || r.node->kind == PX_SESSION || r.node->kind == PX_COM || r.node->kind == PX_LPT || r.node->kind == PX_DISK || r.node->kind==PX_DRM)) {
        if ((err = device_open(r.node->kind, flags))) return err;
        if (r.node->kind == PX_DISK) {
            err = disk_node_open_locked ? disk_node_open_locked(r.node->drive, subject) : -ENXIO;
            if (err) return err;
        }
    } else if (r.node && directory(r.node)) {
        if ((flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC))) return -EISDIR;
    } else if (flags & O_DIRECTORY) return -ENOTDIR;
    if (r.node && (flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL)) return -EEXIST;
    if (!r.node && r.trailing) return -ENOENT;
    if (r.node && r.node->volume) {
        unsigned access = (flags & O_ACCMODE) == O_RDONLY ? VFS_READ :
                          (flags & O_ACCMODE) == O_WRONLY ? VFS_WRITE : VFS_READ | VFS_WRITE;
        if ((err = px_share_locked(r.node, d->win32 ? d->share_access : access, d->deny))) return err;
        if ((access & VFS_WRITE) || (flags & PX_O_META)) {
            if (r.node->volume->readonly || px_write_denied(r.node)) return -EROFS;
            if ((access & VFS_WRITE) && (r.node->entry.attr & FAT_ATTR_RO)) return -EACCES;
        }
    }
    if (!r.node && px_write_denied(r.parent)) return -EROFS;
    if (r.node && (flags & O_TRUNC) && px_write_denied(r.node)) return -EROFS;
    /* sec-k03: authorize the actual object/parent before any side effect.
     * O_TRUNC needs WRITE before data is cleared; create needs ADD on the
     * real parent plus the destination name's own rule. */
    struct px_creator creator = { 0 };
    int creating = 0;
    if (r.node && !px_device_node(r.node)) {
        unsigned rights = open_rights(flags, d);
        err = px_policy_check_locked(r.node, subject, rights & (POLICY_READ | POLICY_WRITE | POLICY_REMOVE |
                                                                 (flags & PX_O_META ? POLICY_META : 0u)));
        if (!err && (rights & POLICY_REMOVE) && subject != PX_KERNEL) {
            struct policy_label root_label;
            /* Delete-on-close cannot defer an OWNER record transaction to a
             * final close inside another frontend's teardown. */
            if (creator_root_entry(r.node, &root_label)) err = -EACCES;
        }
        if (err) return err;
    } else if (!r.node) {
        creating = create_authorize(r.parent, r.name, subject,false);
        if (creating < 0) return creating;
    }
    if (!r.node && r.parent->ro) {
        if (creating && (err = creator_reserve(r.parent, r.name, subject, &creator))) {
            creator_finish(&creator, 0, s->vfs, true); return err;
        }
        vfs_tag_locked(s->vfs,"create");
        struct fs_ro_node entry;
        /* New files carry the archive bit, as on Windows. */
        err = px_error(VFS_IO(s->vfs,fs_ro_create(r.parent->ro,r.parent->ro_id,r.name,FAT_ATTR_ARCHIVE,false,&entry)));
        if (!err && !(r.node = ro_node_entry(s,r.parent,&entry))) err = -ENOMEM;
        if (err) { creator_finish(&creator, 0, s->vfs, true); return err; }
        px_changed_locked(r.node); px_changed_locked(r.parent);
        if ((err = creator_finish(&creator, r.node, s->vfs, false))) return err;
    } else if (!r.node) {
        /* Reserve metadata BEFORE FAT create; allocation failure is pure. */
        struct px_node *n = node_new(s, r.parent, PX_FILE);
        if (!n) return -ENOMEM;
        n->linked = false; n->volume=r.parent->volume; n->drive=r.parent->drive;
        if (creating && (err = creator_reserve(r.parent, r.name, subject, &creator))) {
            creator_finish(&creator, 0, s->vfs, true); node_forget(n); return err;
        }
        vfs_tag_locked(s->vfs,"create");
        vfs_site_locked(s->vfs,"native");
        n->generation=r.parent->generation;
        /* fx-cfgloss round 2: a new file carries the archive bit, as the ro
         * providers' create above gives it (Windows fastfat FatCommonCreate:
         * "Force setting the archive bit ... to follow OS/2, & DOS
         * semantics"; ReactOS VfatCreateFile; Linux vfat_build_slots
         * ATTR_ARCH). Round 1's truncate stamp of a just-created file set
         * it for CREATE_ALWAYS only; that stamp is gone (review r1 #3). */
        err = px_fat_transaction_locked(n,r.parent,0,(struct fat_transaction_args){.op=FAT_TX_CREATE,.directory=r.parent->entry.first,.name=r.name,.entry=&n->entry,.attr=FAT_ATTR_ARCHIVE});
        if (err) { creator_finish(&creator, 0, s->vfs, true); node_forget(n); return px_error(err); }
        n->linked = true; n->volume = r.parent->volume; n->drive = r.parent->drive;
        n->generation = r.parent->generation; r.node = n;
        px_changed_locked(n); px_changed_locked(r.parent);
        if ((err = creator_finish(&creator, n, s->vfs, false))) return err;
        made = true;
    }
    if ((flags & O_TRUNC) && r.node->ro) {
        if ((err=px_range_locked(r.node,0,r.node->ro_size))) return err;
        vfs_tag_locked(s->vfs,"truncate");
        err = px_error(VFS_IO(s->vfs,fs_ro_resize(r.node->ro,r.node->ro_id,0)));
        vfs_ro_changed_locked(s->vfs, r.node->ro, r.node->ro_id); px_changed_locked(r.node);
        if (err) return err;
    } else if ((flags & O_TRUNC) && !made) {
        if ((err=px_range_locked(r.node,0,r.node->entry.size))) return err;
        vfs_tag_locked(s->vfs,"truncate");
        vfs_site_locked(s->vfs,"native");
        /* fx-cfgloss round 2: a file this open has just created is new and
         * empty, stamped by FAT_TX_CREATE: no second rewrite (review r1 #3).
         * fx-cfgloss: an open that truncates an existing file rewrites it
         * even when it is already empty: a new last-write time and the
         * archive bit (POSIX open O_TRUNC "shall mark for update the last
         * data modification and last file status change timestamps";
         * fastfat FatSupersedeOrOverwriteFile for every overwrite). The
         * same-size shortcut of fat_truncate stays for ftruncate/SetEndOfFile.
         * fat_recreate keeps the attributes it is given (FAT_TX_TRUNCATE flag). */
        err = px_fat_transaction_locked(r.node,r.node->parent,0,(struct fat_transaction_args){.op=FAT_TX_TRUNCATE,
            .entry=&r.node->entry,.flag=1,.attr=(uint8_t)(r.node->entry.attr&0x27u)});
        px_changed_locked(r.node);
        if (err) return px_error(err);
        made = true;
    }
    /* fx-dosclose: a created or truncated file is this opener's change; its
     * close learns a later lazy-write failure of it. */
    if (made && r.node->volume && !r.node->ro)
        vfs_description_changed_locked(s->vfs, &d->lock_description, r.node->volume);
    if (vfs_update_blocked()) return -EBUSY;
    d->node = r.node;
    if (r.node->kind==PX_LPT) {
        err=lpt_device_open ? lpt_device_open(d,flags) : -ENODEV;
        if (err) { d->node=0; return err; }
    }
    if (r.node->kind==PX_COM) {
        err=com_device_open ? com_device_open(d,flags) : -ENODEV;
        if (err) { d->node=0; return err; }
    }
    if (r.node->kind == PX_AUDIO || r.node->kind == PX_MIXER) {
        err = audio_device_open ? audio_device_open(d, flags) : r.node->kind == PX_AUDIO ? -ENODEV : 0;
        if (err) { d->node = 0; return err; }
    }
    px_retain(r.node);
    /* sec-k03: the description retains its opener's subject and rights. */
    d->granted = px_device_node(r.node) ? 0 : open_rights(flags, d);
    d->next = s->descriptions; s->descriptions = d;
    return 0;
}

static int mkdir_inner(struct px_namespace *, struct px_node *, const char *, uint32_t, const struct security_subject *);
int px_mkdir_locked(struct px_namespace *s, struct px_node *cwd, const char *path, uint32_t mode)
{ return px_mkdir_as_locked(s,cwd,path,mode,PX_KERNEL); }
int px_mkdir_as_locked(struct px_namespace *s, struct px_node *cwd, const char *path, uint32_t mode,
                       const struct security_subject *subject)
{
    if (!subject) return -EACCES;
    int handled=0,net=pn_mutate(s,cwd,path,0,0,0,subject,&handled); if(handled) return net;
    if (px_validate(path)) return mkdir_inner(s, cwd, path, mode, subject);
    uint32_t turn; int err = px_error(vfs_turn_take_locked(s->vfs, path_drives(s, cwd, path), &turn));
    if (!err) err = mkdir_inner(s, cwd, path, mode, subject);
    vfs_turn_drop_locked(s->vfs, turn);
    return err;
}
static int create_inner(struct px_namespace *s, struct px_node *cwd, const char *path, uint32_t mode,
                        uint8_t attr,unsigned hint,const struct security_subject *subject)
{
    vfs_tag_locked(s->vfs,attr&FAT_ATTR_DIR ? "mkdir" : "create");
    vfs_site_locked(s->vfs,"native");
    if (mode & ~0777u) return -EINVAL;
    /* fx-ntfsbeta: an existing EFS file or reparse point is an existing name. */
    struct px_path r; int err = px_resolve_entry_as_locked(s, cwd, path, true, subject, &r);
    if (err) return err;
    if (r.node && r.node->ro) return r.node->ro->writable ? -EEXIST : -EROFS;
    if (!r.node && r.parent && r.parent->ro) {
        /* fx-bc-ntfsw: a directory on a writable NTFS volume. */
        if ((err = ro_mutable(r.parent))) return err;
        int creating = create_authorize(r.parent, r.name, subject,!!(attr&FAT_ATTR_DIR));
        if (creating < 0) return creating;
        struct px_creator creator = { 0 };
        if (creating && (err = creator_reserve(r.parent, r.name, subject, &creator))) {
            creator_finish(&creator, 0, s->vfs, true); return err;
        }
        struct fs_ro_node entry; struct px_node *n = 0;
        err = px_error(VFS_IO(s->vfs,fs_ro_create(r.parent->ro,r.parent->ro_id,r.name,0,true,&entry)));
        if (!err && !(n = ro_node_entry(s,r.parent,&entry))) err = -ENOMEM;
        if (err) { creator_finish(&creator, 0, s->vfs, true); return err; }
        px_changed_locked(n); px_changed_locked(r.parent);
        return creator_finish(&creator, n, s->vfs, false);
    }
    if (r.node) return -EEXIST;
    if (px_write_denied(r.parent)) return -EROFS;
    int creating = create_authorize(r.parent, r.name, subject,!!(attr&FAT_ATTR_DIR)); /* sec-k03 */
    if (creating < 0) return creating;
    struct px_node *n = node_new(s, r.parent, attr&FAT_ATTR_DIR ? PX_DIRECTORY : PX_FILE);
    if (!n) return -ENOMEM;
    n->linked = false; n->volume=r.parent->volume; n->drive=r.parent->drive;
    struct px_creator creator = { 0 };
    if (creating && (err = creator_reserve(r.parent, r.name, subject, &creator))) {
        creator_finish(&creator, 0, s->vfs, true); node_forget(n); return err;
    }
    vfs_tag_locked(s->vfs,attr&FAT_ATTR_DIR ? "mkdir" : "create");
    vfs_site_locked(s->vfs,"native");
    n->generation=r.parent->generation;
    err = px_fat_transaction_locked(n,r.parent,0,(struct fat_transaction_args){.op=FAT_TX_CREATE,.directory=r.parent->entry.first,.name=r.name,.attr=attr,.alias_hint=hint,.entry=&n->entry});
    if (err) { creator_finish(&creator, 0, s->vfs, true); node_forget(n); return px_error(err); }
    n->linked = true; n->volume = r.parent->volume; n->drive = r.parent->drive;
    n->generation = r.parent->generation;
    px_changed_locked(n); px_changed_locked(r.parent);
    return creator_finish(&creator, n, s->vfs, false);
}

static int mkdir_inner(struct px_namespace *s, struct px_node *cwd, const char *path, uint32_t mode,
                       const struct security_subject *subject)
{ return create_inner(s,cwd,path,mode,FAT_ATTR_DIR,0,subject); }
int px_create_hint_as_locked(struct px_namespace *s,struct px_node *parent,const char *name,uint8_t attr,
                             unsigned hint,const struct security_subject *subject)
{
    if (!subject) return -EACCES;
    if (!parent || !parent->volume || parent->kind!=PX_DIRECTORY) return -ENOTDIR;
    if (vfs_update_blocked()) return -EBUSY;
    /* Boot Setup holds the mutation turn and volume reservation. Use the
     * normal creator policy/OWNER transaction, never a direct FAT bypass. */
    return create_inner(s,parent,name,0777,attr,hint,subject);
}

/* FAT integration: a detached regular entry uses index UINT32_MAX. FAT must
 * skip owning-entry updates and release only its chain at the final close.
 * This is distinct from a root DIRECTORY entry with the same sentinel. */
static int remove_node(struct px_node *n)
{
    if (n->ro) {
        /* fx-bc-ntfsw: names and clusters go at once (no open file, checked). */
        vfs_tag_locked(n->space->vfs,"unlink");
        int err = px_error(VFS_IO(n->space->vfs,fs_ro_remove(n->parent->ro,n->parent->ro_id,n->entry.name)));
        if (err) return err;
        n->linked = false; px_changed_locked(n); px_changed_locked(n->parent); node_forget(n);
        return 0;
    }
    bool legacy = n->kind == PX_FILE && legacy_open(n);
    /* Detach first. An open admitted before the tombstone owns its chain
     * even when there were no opens at initial planning. */
    bool retain = n->kind == PX_FILE;
    if (retain && (!fat_native_ready || !fat_native_ready())) return -EIO;
    struct fat_entry entry = n->entry;
    if (retain) entry.first = 0; /* durable name removal, no chain release */
    vfs_tag_locked(n->space->vfs,"unlink");
    vfs_site_locked(n->space->vfs,"native");
    int err = px_fat_transaction_locked(n,n->parent,0,(struct fat_transaction_args){.op=FAT_TX_REMOVE,.entry=&entry,.flag=directory(n)});
    if (err) return px_error(err);
    n->linked = false;
    if (retain) n->entry.index = UINT32_MAX;
    else { n->entry.first = 0; n->entry.size = 0; }
    if (retain && !n->refs && !legacy && n->entry.first) {
        err=px_fat_transaction_locked(n,n->parent,0,(struct fat_transaction_args){.op=FAT_TX_REMOVE,.entry=&n->entry});
        if (err) return px_error(err);
        n->entry.first=0; n->entry.size=0;
    }
    px_changed_locked(n); px_changed_locked(n->parent);
    node_forget(n);
    return 0;
}
int px_delete_finish_locked(struct px_node *n)
{
    if (!n->delete_pending || !n->linked) return 0;
    for (struct file_description *d=n->space->descriptions;d;d=d->next)
        if (d->node==n && d->references) return 0;
    if (legacy_open(n)) return 0;
    return remove_node(n);
}
int px_drop_locked(struct px_node *n)
{
    if (n->volume || n->ro) vfs_reserve_locked(n->space->vfs,vfs_drive_mask(n->drive));
    px_release(n);
    if (!n->ro && !n->refs && !n->linked && n->kind == PX_FILE && !legacy_open(n) && n->entry.first) {
        /* Detached media names are not open-unlinked files on a live FAT.
         * Closing an expired description must never release its old chain. */
        if (n->drive>=26 || n->space->vfs->generation[n->drive]!=n->generation ||
            n->space->vfs->volumes[n->drive]!=n->volume) { node_forget(n); return 0; }
        vfs_tag_locked(n->space->vfs,"unlink");
        vfs_site_locked(n->space->vfs,"native");
        int err = px_fat_transaction_locked(n,n->parent,0,(struct fat_transaction_args){.op=FAT_TX_REMOVE,.entry=&n->entry});
        n->entry.first = 0; n->entry.size = 0;
        node_forget(n);
        return px_error(err);
    }
    node_forget(n);
    return 0;
}
/* sec-k03: REMOVE on the child (labels inherit the parent's ownership, and
 * anchors refuse removal), the OWNER lease, then the creator-owned root
 * record transaction when the child is such a root entry. An open creator
 * root entry is EBUSY: its record cannot be retired by a deferred close. */
static int remove_as_checked(struct px_node *n, const struct security_subject *subject, bool idle)
{
    int err = px_policy_check_locked(n, subject, POLICY_REMOVE);
    if (!err) err = lease_check(n, 0, subject);
    if (err) return err;
    struct policy_label l;
    bool creator = subject != PX_KERNEL && creator_root_entry(n,&l);
    /* Policy/label resolution can release the physical namespace lock.
     * Recheck after it, immediately before the namespace transaction excludes
     * new read-only opens (which do not need the volume writer turn). */
    if (idle && (n->refs || legacy_open(n) || n->delete_pending)) return -EBUSY;
    /* Kernel-internal (PX_KERNEL) maintenance is unattributed raw work and
     * carries no OWNER transaction; a stale record then denies (H02). */
    if (!creator) return remove_node(n);
    if (n->refs || legacy_open(n) || n->delete_pending) return -EBUSY;
    struct px_creator c;
    err = creator_change(n, &l, 0, subject, &c);
    if (!err && (n->refs || legacy_open(n) || !n->linked)) err = -EBUSY;
    /* Pin the identity across removal and the record's retirement; the
     * final drop releases a file's chain exactly as an unlinked close. */
    px_retain(n);
    if (!err) err = remove_node(n);
    int f = creator_change_finish(&c, n, true, err != 0);
    int drop = px_drop_locked(n);
    return err ? err : f ? f : drop;
}
static int remove_as(struct px_node *n, const struct security_subject *subject)
{ return remove_as_checked(n,subject,false); }
/* Win32 DeleteFile: authorized intent first; the deletion may be deferred
 * to the last close of the same node identity (no later path lookup). */
int px_delete_as_locked(struct px_node *n, const struct security_subject *subject)
{
    if (!subject || !n) return -EACCES;
    /* fx-instacc round 5 (D2): a pinned restart object is refused now, not
     * at a deferred last close (its name would stay delete-pending). */
    if (px_pinned(n) && !px_pin_owner()) return -EBUSY;
    struct policy_label l;
    if (creator_root_entry(n, &l)) return remove_as(n, subject);
    int err = px_policy_check_locked(n, subject, POLICY_REMOVE);
    if (!err) err = lease_check(n, 0, subject);
    if (err) return err;
    n->delete_pending = true;
    return px_delete_finish_locked(n);
}
static int remove_inner(struct px_namespace *, struct px_node *, const char *, bool, const struct security_subject *);
int px_remove_locked(struct px_namespace *s, struct px_node *cwd, const char *path, bool dir)
{ return px_remove_as_locked(s,cwd,path,dir,PX_KERNEL); }
int px_remove_as_locked(struct px_namespace *s, struct px_node *cwd, const char *path, bool dir,
                        const struct security_subject *subject)
{
    if (!subject) return -EACCES;
    int handled=0,net=pn_mutate(s,cwd,path,0,dir ? 2 : 1,0,subject,&handled); if(handled) return net;
    if (px_validate(path)) return remove_inner(s, cwd, path, dir, subject);
    uint32_t turn; int err = px_error(vfs_turn_take_locked(s->vfs, path_drives(s, cwd, path), &turn));
    if (!err) err = remove_inner(s, cwd, path, dir, subject);
    vfs_turn_drop_locked(s->vfs, turn);
    return err;
}
static int remove_check(struct px_namespace *s, struct px_node *cwd, const char *path, bool dir,
                        const struct security_subject *subject, struct px_path *r)
{
    /* fx-ntfsbeta: an entry is removed by name (an EFS file, a reparse point). */
    int err = px_resolve_entry_as_locked(s, cwd, path, false, subject, r);
    if (err) return err;
    if (r->node->ro) {
        /* fx-bc-ntfsw: writable NTFS; open objects and current directories are busy. */
        if ((err = ro_mutable(r->node))) return err;
        if (dir && r->dot) return -EINVAL;
        if (!dir && directory(r->node)) return -EISDIR;
        if (dir && !directory(r->node)) return -ENOTDIR;
        if (r->node->mountpoint) return -EBUSY;
        if (r->node->entry.attr & FS_RO_READONLY) return -EACCES;
        if (px_share_locked(r->node,4,0)) return -EACCES;
        if (r->node->refs || ro_legacy_open(r->node) || r->node->delete_pending) return -EBUSY;
        err = px_policy_check_locked(r->node, subject, POLICY_REMOVE);
        if (!err) err = lease_check(r->node, 0, subject);
        return err;
    }
    if (r->node->ro || px_write_denied(r->node)) return -EROFS;
    if (dir && r->dot) return -EINVAL;
    if (!dir && directory(r->node)) return -EISDIR;
    if (dir && !directory(r->node)) return -ENOTDIR;
    if (!r->node->volume || r->node->mountpoint) return -EBUSY;
    if (r->node->volume->readonly) return -EROFS;
    if (r->node->entry.attr & FAT_ATTR_RO) return -EACCES;
    if (px_share_locked(r->node,4,0)) return -EACCES;
    if (dir && (r->node->refs || legacy_open(r->node))) return -EBUSY;
    if (dir) {
        err = vfs_directory_pinned(s->vfs, r->node->volume, r->node->entry.first);
        if (err) return err < 0 ? px_error(err) : -EBUSY;
    }
    err = px_policy_check_locked(r->node, subject, POLICY_REMOVE);
    if (!err) err = lease_check(r->node, 0, subject);
    struct policy_label l;
    if (!err && subject != PX_KERNEL && creator_root_entry(r->node,&l) &&
        (r->node->refs || legacy_open(r->node) || r->node->delete_pending)) err=-EBUSY;
    return err;
}
int px_remove_check_as_locked(struct px_namespace *s, struct px_node *cwd, const char *path, bool dir,
                              const struct security_subject *subject)
{
    if (!subject) return -EACCES;
    struct px_path r;
    return remove_check(s,cwd,path,dir,subject,&r);
}
/* The volume turn survives transaction safe points. Comparing a stat then
 * calling ordinary unlink would reopen the race, including POSIX open files
 * which are otherwise allowed to survive unlink. */
int px_remove_match_as_locked(struct px_namespace *s, struct px_node *cwd, const char *path,
                              const struct ciuki_file_remove *match, const struct security_subject *subject)
{
    if (!subject || !match) return -EACCES;
    if (px_validate(path)) return -EINVAL;
    uint32_t turn = 0;
    int err = px_error(vfs_turn_take_locked(s->vfs,path_drives(s,cwd,path),&turn));
    struct px_path r;
    if (!err) err = remove_check(s,cwd,path,(match->mode & S_IFMT)==S_IFDIR,subject,&r);
    struct ciuki_stat st;
    if (!err) err = px_stat_locked(r.node,&st);
    if (!err && (st.st_dev != match->device || st.st_ino != match->inode ||
        st.st_mode != match->mode || (uint64_t)st.st_size != match->file_size ||
        st.st_mtim.tv_sec != match->modified ||
        (r.node->entry.attr & (CIUKI_ATTR_SETTABLE | CIUKI_ATTR_DIRECTORY)) != match->attributes)) err = -EAGAIN;
    if (!err && (r.node->refs || legacy_open(r.node) || r.node->delete_pending)) err = -EBUSY;
    if (!err && (r.node->entry.attr & (FAT_ATTR_RO | FAT_ATTR_SYSTEM))) err = -EACCES;
    if (!err) {
        vfs_tag_locked(s->vfs,"cleanup"); vfs_site_locked(s->vfs,"native");
        err = remove_as_checked(r.node,subject,true);
    }
    vfs_turn_drop_locked(s->vfs,turn);
    return err;
}
static int remove_inner(struct px_namespace *s, struct px_node *cwd, const char *path, bool dir,
                        const struct security_subject *subject)
{
    vfs_tag_locked(s->vfs,"unlink");
    vfs_site_locked(s->vfs,"native");
    struct px_path r; int err=remove_check(s,cwd,path,dir,subject,&r);
    if (err) return err;
    return remove_as(r.node, subject);
}
static int empty_directory(struct px_node *n)
{
    struct fat_entry child; uint32_t cursor = 0; int err;
    while (!(err = px_fat_transaction_locked(n,n->parent,0,(struct fat_transaction_args){.op=FAT_TX_NEXT,.directory=n->entry.first,.directory_cursor=&cursor,.entry=&child})))
        if (!path_equal(child.name, ".") && !path_equal(child.name, "..")) return -ENOTEMPTY;
    return err == -FS_ENOENT ? 0 : px_error(err);
}
/* sec-k03 rename endpoints: RENAME on the source object, ADD on the actual
 * destination parent, REMOVE on a replaced object, the destination name's
 * own rule, both OWNER lease names. Moving across an ownership/policy
 * boundary is administrator/SYSTEM only and EBUSY while anything in the
 * moved subtree is open, mapped or a cwd (labels are recomputed from the
 * destination; no retained handle keeps the old rights). The creator-owned
 * root entry rename is the explicit OWNER transaction. */
static int rename_authorize(struct px_path *a, struct px_path *b, const struct security_subject *s,
                            struct px_creator *c, bool *retire)
{
    memset(c, 0, sizeof(*c)); *retire = false;
    int e = px_policy_check_locked(a->node, s, POLICY_RENAME);
    if (!e) e = px_policy_check_locked(b->parent, s, POLICY_ADD);
    if (!e && b->node && b->node != a->node) e = px_policy_check_locked(b->node, s, POLICY_REMOVE);
    if (!e) e = lease_check(a->node, 0, s);
    if (!e) e = lease_check(b->parent, b->name, s);
    if (e) return e;
    struct policy_volume *p = px_policy_of(a->node);
    struct policy_label sl, pl, dl, root;
    if (!p || s == PX_KERNEL) return 0;
    if (b->node && b->node != a->node && creator_root_entry(b->node, &root)) return -EBUSY;
    bool source_root = creator_root_entry(a->node, &root);
    if (!policy_check) return -EACCES;
    if ((e = px_policy_label_locked(a->node, &sl)) ||
        (e = prospective_label(p, b->parent, b->name, a->node->ino, &pl, &dl))) return e;
    bool to_root = pl.kind == POLICY_ROOT;
    bool plain_root = to_root && dl.trie == UINT16_MAX && dl.kind == POLICY_PUBLIC;
    if (to_root && root_name_reserved(p->owners, b->name)) return -EEXIST;
    bool recycle_to = dl.kind==POLICY_RECYCLE && !dl.anchor;
    bool recycle_from = sl.kind==POLICY_RECYCLE && !sl.anchor;
    const struct ciuki_credential *credential=security_subject_credential(s);
    /* The destination must already be writable and both private endpoints
     * must belong to this user. Do not relax arbitrary profile crossings. */
    bool recycle_move = credential &&
        ((recycle_to && dl.uid==credential->uid &&
          (sl.kind==POLICY_SHARED || ((sl.kind==POLICY_PROFILE || sl.kind==POLICY_CREATOR) && sl.uid==dl.uid))) ||
         (recycle_from && sl.uid==credential->uid &&
          (dl.kind==POLICY_SHARED || ((dl.kind==POLICY_PROFILE || dl.kind==POLICY_CREATOR) && dl.uid==sl.uid))));
    if (source_root) {
        if (plain_root) return creator_change(a->node, &root, b->name, s, c);
        if (!subject_admin(s) && !recycle_move) return -EACCES;
        if (subtree_busy(a->node)) return -EBUSY;
        *retire = true;
        e = creator_change(a->node, &root, 0, s, c);
        return !e && subtree_busy(a->node) ? -EBUSY : e;
    }
    if (plain_root) { if (!subject_admin(s)) return -EACCES; }
    else if (dl.kind != pl.kind || dl.anchor) {
        e = policy_check(p, &dl, s, POLICY_WRITE | POLICY_ADD);
        if (e) return e == -ESRCH ? -EACCES : e;
    }
    if (sl.kind == dl.kind && sl.uid == dl.uid && sl.owner_key == dl.owner_key) return 0;
    if (recycle_move) return subtree_busy(a->node) ? -EBUSY : 0;
    if (!subject_admin(s)) return -EACCES;
    return subtree_busy(a->node) ? -EBUSY : 0;
}
static int rename_inner(struct px_namespace *, struct px_node *, const char *, const char *, const struct security_subject *);
static int rename_commit(struct px_namespace *, struct px_path *, struct px_path *);
int px_rename_locked(struct px_namespace *s, struct px_node *cwd, const char *from, const char *to)
{ return px_rename_as_locked(s,cwd,from,to,PX_KERNEL); }
int px_rename_as_locked(struct px_namespace *s, struct px_node *cwd, const char *from, const char *to,
                        const struct security_subject *subject)
{
    if (!subject) return -EACCES;
    int handled=0,net=pn_mutate(s,cwd,from,to,3,0,subject,&handled); if(handled) return net;
    if (px_validate(from) || px_validate(to)) return rename_inner(s, cwd, from, to, subject);
    uint32_t turn; int err = px_error(vfs_turn_take_locked(s->vfs, path_drives(s, cwd, from) | path_drives(s, cwd, to), &turn));
    if (!err) err = rename_inner(s, cwd, from, to, subject);
    vfs_turn_drop_locked(s->vfs, turn);
    return err;
}
/* fx-bc-ntfsw: rename on a writable NTFS volume. NTFS keeps the MFT
 * reference, so open descriptions stay valid; a replaced target is removed
 * first (POSIX rename semantics; not atomic without a journal). */
static int ro_rename_inner(struct px_namespace *s, struct px_path *pa, struct px_path *pb,
                           const struct security_subject *subject)
{
    struct px_path a = *pa, b = *pb; int err;
    if (!a.node->ro || !b.parent || b.parent->ro != a.node->ro) return -EXDEV;
    if ((err = ro_mutable(a.node))) return err;
    if (a.dot || b.dot) return -EINVAL;
    if (a.node->delete_pending || (b.node && b.node->delete_pending)) return -EACCES;
    if (px_share_locked(a.node,4,0) || (b.node && px_share_locked(b.node,4,0))) return -EACCES;
    if (a.node->mountpoint) return -EBUSY;
    if (a.node == b.node) {
        if (!strncmp(a.node->entry.name, b.name, FS_NAME_BYTES)) return 0;
    } else {
        if (b.trailing && !b.node) return -ENOENT;
        if (b.node && b.node->mountpoint) return -EBUSY;
        if (b.node && directory(b.node) != directory(a.node)) return directory(a.node) ? -ENOTDIR : -EISDIR;
        if (directory(a.node))
            for (struct px_node *p = b.parent; p && !p->mountpoint; p = p->parent) if (p == a.node) return -EINVAL;
        if (b.node && (b.node->refs || ro_legacy_open(b.node))) return -EBUSY;
        if (b.node && (b.node->entry.attr & FS_RO_READONLY)) return -EACCES;
    }
    if (a.node->entry.attr & FS_RO_READONLY) return -EACCES;
    struct px_creator creator; bool retire;
    if ((err = rename_authorize(&a, &b, subject, &creator, &retire))) {
        creator_change_finish(&creator, a.node, retire, true); return err;
    }
    vfs_tag_locked(s->vfs,"rename");
    struct px_node *parent = a.node->parent;
    if (b.node && b.node != a.node) {
        err = px_error(VFS_IO(s->vfs,fs_ro_remove(b.parent->ro,b.parent->ro_id,b.node->entry.name)));
        if (!err) { b.node->linked = false; px_changed_locked(b.node); node_forget(b.node); }
    }
    if (!err) err = px_error(VFS_IO(s->vfs,fs_ro_rename(parent->ro,parent->ro_id,a.node->entry.name,b.parent->ro_id,b.name)));
    if (!err) {
        a.node->parent = b.parent;
        size_t k = strlen(b.name); if (k >= sizeof(a.node->entry.name)) k = sizeof(a.node->entry.name) - 1;
        memcpy(a.node->entry.name, b.name, k); a.node->entry.name[k] = 0; a.node->entry.alias[0] = 0;
        px_changed_locked(a.node); px_changed_locked(parent); px_changed_locked(b.parent);
    }
    int finish = creator_change_finish(&creator, a.node, retire, err != 0);
    return err ? err : finish;
}
static int rename_inner(struct px_namespace *s, struct px_node *cwd, const char *from, const char *to,
                        const struct security_subject *subject)
{
    vfs_tag_locked(s->vfs,"rename");
    vfs_site_locked(s->vfs,"native");
    int valid=px_validate(from); if (!valid) valid=px_validate(to); if (valid) return valid;
    reserve_paths(s,cwd,from,to);
    struct px_path a, b;
    /* fx-ntfsbeta: both names are entries (an EFS file, a reparse point is
     * renamed, or found as an existing target, without opening it). */
    int err = px_resolve_entry_as_locked(s, cwd, from, false, subject, &a);
    if (!err) {
        /* Destination lookup drops namespace while fetching cold metadata.
         * Keep the already-resolved source alive and reject a changed view. */
        px_retain(a.node); px_retain(a.parent);
        uint64_t sequence=a.node->volume ? a.node->volume->mutation_sequence : 0;
        err=px_resolve_entry_as_locked(s,cwd,to,true,subject,&b);
        if (!err && a.node->volume && a.node->volume->mutation_sequence!=sequence) err=-EAGAIN;
        px_release(a.parent); px_release(a.node);
    }
    if (err) return err;
    if (a.node->ro || (b.parent && b.parent->ro)) return ro_rename_inner(s, &a, &b, subject);
    if (px_write_denied(a.node) || px_write_denied(b.parent)) return -EROFS;
    if (a.dot || b.dot) return -EINVAL;
    if (a.node->delete_pending || (b.node && b.node->delete_pending)) return -EACCES;
    /* fx-hlacc3 round 3: a running image may be renamed (fastfat
     * FatSetRenameInfo); a replaced target that is mapped is refused. */
    if (px_share_locked(a.node,4|PX_SHARE_RENAME_SOURCE,0) ||
        (b.node && b.node != a.node && px_share_locked(b.node,4,0))) return -EACCES;
    if (a.node == b.node) {
        if (!a.node->volume || a.node->mountpoint || !path_equal(a.node->entry.name, b.name) ||
            !strncmp(a.node->entry.name, b.name, FS_NAME_BYTES)) return 0;
    } else {
        if (!a.node->volume || a.node->mountpoint || (b.node && (!b.node->volume || b.node->mountpoint))) return -EBUSY;
        if (a.node->volume != b.parent->volume) return -EXDEV;
        if (b.trailing && !b.node) return -ENOENT;
        if (b.node && directory(b.node) != directory(a.node)) return directory(a.node) ? -ENOTDIR : -EISDIR;
        if (directory(a.node)) {
            struct px_node *p = b.parent;
            for (;;) {
                if (p == a.node) return -EINVAL;
                if (p->mountpoint || !p->volume) break;
                p = p->parent;
            }
        }
        if (b.node && directory(b.node)) {
            if (b.node->refs || legacy_open(b.node)) return -EBUSY;
            err = vfs_directory_pinned(s->vfs, b.node->volume, b.node->entry.first);
            if (err) return err < 0 ? px_error(err) : -EBUSY;
            if ((err = empty_directory(b.node))) return err;
        }
    }
    if (a.node->volume->readonly) return -EROFS;
    if ((a.node->entry.attr & FAT_ATTR_RO) || (b.node && (b.node->entry.attr & FAT_ATTR_RO))) return -EACCES;
    struct px_creator creator; bool retire;
    if ((err = rename_authorize(&a, &b, subject, &creator, &retire))) {
        creator_change_finish(&creator, a.node, retire, true);
        return err;
    }
    err = rename_commit(s, &a, &b);
    int finish = creator_change_finish(&creator, a.node, retire, err != 0);
    return err ? err : finish;
}
static int rename_commit(struct px_namespace *s, struct px_path *pa, struct px_path *pb)
{
    struct px_path a = *pa, b = *pb; int err;
    legacy_open(a.node); /* preserve the legacy node across a new owning-entry index */
    struct px_node *parent = a.node->parent;
    if (b.node && b.node != a.node) {
        if (!fat_rename_replace || !fat_native_ready || !fat_native_ready()) return -EIO;
        bool legacy = b.node->kind == PX_FILE && legacy_open(b.node);
        bool retain = b.node->kind == PX_FILE;
        vfs_tag_locked(s->vfs,"rename");
        vfs_site_locked(s->vfs,"native");
        err = px_fat_transaction_locked(a.node,b.parent,b.node,(struct fat_transaction_args){.op=FAT_TX_RENAME_REPLACE,
            .entry=&a.node->entry,.replacement=&b.node->entry,.directory=b.parent->entry.first,.name=b.name,.flag=retain});
        if (b.node->entry.index == UINT32_MAX) {
            b.node->linked = false;
            if (!err && retain && !b.node->refs && !legacy && b.node->entry.first) {
                err=px_fat_transaction_locked(b.node,b.parent,0,(struct fat_transaction_args){.op=FAT_TX_REMOVE,.entry=&b.node->entry});
                if (!err) { b.node->entry.first=0; b.node->entry.size=0; }
            }
            px_changed_locked(b.node); node_forget(b.node);
        }
    } else if (fat_rename_replace) {
        vfs_tag_locked(s->vfs,"rename");
        vfs_site_locked(s->vfs,"native");
        err = px_fat_transaction_locked(a.node,b.parent,0,(struct fat_transaction_args){.op=FAT_TX_RENAME_REPLACE,
            .entry=&a.node->entry,.directory=b.parent->entry.first,.name=b.name});
    } else {
        vfs_tag_locked(s->vfs,"rename");
        vfs_site_locked(s->vfs,"native");
        err = px_fat_transaction_locked(a.node,b.parent,0,(struct fat_transaction_args){.op=FAT_TX_RENAME,
            .entry=&a.node->entry,.directory=b.parent->entry.first,.name=b.name});
    }
    if (!err) {
        a.node->parent = b.parent;
        /* fat_rename publishes UCS-2 bytes but its F1 result retains old name. */
        memcpy(a.node->entry.name, b.name, strlen(b.name) + 1);
        px_changed_locked(a.node); px_changed_locked(parent); px_changed_locked(b.parent);
    }
    return px_error(err);
}

/* img53L: a layout-1 directory also lists the nested machine views of its
 * logical name (/Programs/<bundled entry> onto /CiukiOS/System/Applications,
 * a native command out of /Windows/COMMAND): the names that open, stat and
 * spawn of "<folder>/<name>" already resolve. Cursor values from
 * PX_VIEW_CURSOR index those views after the physical entries. */
#define PX_VIEW_CURSOR 0xffff0000u
static __attribute__((noinline)) char *listing_views(struct px_node *dir,const struct nl_namespace **views)
{
    *views=0;
    if(!nl_namespace_child_view || !nl_namespace_child_hidden || !px_native_volume(dir) || !dir->volume || dir->ro) return 0;
    const struct nl_namespace *table=native_layout_views(dir->space->vfs,dir->drive);
    if(!table) return 0;
    struct px_node *chain[FS_PATH_CHARS+1]; unsigned count=0;
    struct px_node *at=dir;
    for(;!at->mountpoint;at=at->parent) {
        if(count==FS_PATH_CHARS || !at->linked || !at->parent) return 0;
        chain[count++]=at;
    }
    if(at!=dir->space->root) return 0; /* the views name paths below the native root */
    char *path=kzalloc(CIUKI_PATH_MAX); if(!path) return 0;
    size_t used=0;
    while(count) {
        const char *name=chain[--count]->entry.name; size_t k=strlen(name);
        if(used+k+2>=CIUKI_PATH_MAX) { kfree(path); return 0; }
        path[used++]='/'; memcpy(path+used,name,k); used+=k;
    }
    if(!used) path[used++]='/';
    path[used]=0; *views=table;
    return path;
}
static int view_node(struct px_namespace *s,const char *target,struct px_node **out)
{
    for(unsigned attempt=0;attempt<2;attempt++) {
        struct px_node *n=s->root; const char *p=target; int e=0;
        while(*p && !e) {
            while(*p=='/') p++;
            if(!*p) break;
            char name[FS_NAME_BYTES]; size_t k=0;
            while(p[k] && p[k]!='/') k++;
            if(k>=sizeof(name)) return -ENAMETOOLONG;
            memcpy(name,p,k); name[k]=0; p+=k;
            if(!directory(n)) return -ENOTDIR;
            e=child_lookup(n,name,&n,attempt>0);
            if(!e && !node_available(n)) e=-ENOENT;
        }
        if(e==-EINPROGRESS) e=-EAGAIN;
        if(e!=-EAGAIN) { if(!e) *out=n; return e; }
    }
    return -EAGAIN;
}
int px_getdents_locked(struct file_description *d, struct ciuki_dirent *out)
{
    /* A RECYCLER root is traversable/stat-able so mkdir on an existing root
     * works. Listing it requires the stronger enumeration right. */
    struct policy_label enumeration;
    if (!px_policy_label_locked(d->node,&enumeration) && enumeration.kind==POLICY_RECYCLERS) {
        /* Check the current reader too: an inherited administrator-opened
         * description must not disclose uid names to a standard user. */
        int e=file_description_authorize_locked(d,POLICY_READ|POLICY_EXEC); if(e) return e;
    }
    if(d->node->network) return d->node->kind==PX_DIRECTORY ? pn_getdents(d,out) : -ENOTDIR;
    struct px_node *dir = d->node, *n = 0;
    vfs_tag_locked(dir->space->vfs,"readdir"); vfs_site_locked(dir->space->vfs,"native");
    uint64_t listed_size = 0; int64_t listed_mtime = 0; uint8_t listed_type = 0, listed_attr = 0, listed_flags = 0;
    if (dir==dir->space->mnt) {
        uint32_t mask=0; for (unsigned i=3;i<26;i++) if (dir->space->vfs->ro_volumes[i]) mask|=1u<<i;
        vfs_reserve_locked(dir->space->vfs,mask);
    }
    int live=px_ro_check_locked(dir); if (live) return live;
    if (!directory(dir)) return -ENOTDIR;
    const char *name;
    uint32_t cursor = d->cursor;
    if (d->position < 2) { name = d->position ? ".." : "."; n = d->position ? dir->parent : dir; }
    else if (dir == dir->space->dev) {
        int e=px_lpt_refresh_locked(dir->space); if (e) return e;
        /* Stable order: fixed nodes, ata0..15, linked COM, then linked LPT. */
        struct px_node *devices[] = { dir->space->null, dir->space->console, dir->space->audio, dir->space->mixer, dir->space->net, dir->space->media,
                                      dir->space->session /* fx-idlework2 */ };
        const unsigned first_disk = 2 + sizeof(devices) / sizeof(devices[0]);
        const unsigned first_port = first_disk + CIUKI_DISK_SLOTS;
        if (d->position < first_disk) n = devices[d->position - 2];
        else if (d->position < first_port) n = dir->space->disks[d->position - first_disk];
        else {
            unsigned index=0;
            for (unsigned port=0;port<CIUKI_COM_MAX;port++) {
                struct px_node *com=dir->space->com[port];
                if (com && com->linked && index++ == d->position - first_port) { n = com; break; }
            }
            for (unsigned port=0;!n && port<CIUKI_LPT_MAX;port++) {
                struct px_node *lpt=dir->space->lpt[port];
                if (lpt && lpt->linked && index++ == d->position - first_port) { n = lpt; break; }
            }
            if(!n && index==d->position-first_port) n=dir->space->dri;
        }
        if (!n) return 0;
        name = n->entry.name;
    } else if (dir == dir->space->dri) {
        if(d->position!=2) return 0;
        n=dir->space->drm; name=n->entry.name;
    } else if (dir == dir->space->mnt) {
        /* cursor: next drive index + 1 (fx-17b: A:/B: first, never C:). */
        unsigned drive = cursor ? cursor - 1 : 0;
        while (drive < 26 && (drive == 2 || !vfs_drive_present(dir->space->vfs,drive) ||
            (optical_image_visible && !optical_image_visible(dir->space->vfs,drive,px_process_subject(proc_current()))))) drive++;
        if (drive >= 26) return 0;
        n = mount_root(dir->space, drive); if (!n) return -ENOMEM;
        cursor = drive + 2;
        name = n->entry.name;
    } else if (dir == dir->space->root && d->position < 4) {
        n = d->position == 2 ? dir->space->mnt : dir->space->dev; name = n->entry.name;
    } else if (dir->ro) {
        struct fs_ro_node entry; int err=VFS_IO(dir->space->vfs,fs_ro_next(dir->ro,dir->ro_id,&cursor,&entry));
        if (err) { px_ro_check_locked(dir); return err==-FS_ENOENT ? 0 : px_error(err); }
        n=ro_node_entry(dir->space,dir,&entry); if (!n) return -ENOMEM; name=n->entry.name;
        /* fx-ntfswrite round 4: compressed and encrypted NTFS entries (Files
         * draws them in colour, as Windows XP's Explorer); fx-ntfsbeta:
         * reparse points (never entered). */
        listed_flags = (uint8_t)((entry.ext & FS_RO_EXT_COMPRESSED ? CIUKI_DIRENT_COMPRESSED : 0) |
                                 (entry.ext & FS_RO_EXT_ENCRYPTED ? CIUKI_DIRENT_ENCRYPTED : 0) |
                                 (entry.ext & FS_RO_EXT_REPARSE ? CIUKI_DIRENT_REPARSE : 0));
    } else {
        struct fat_entry entry; int err=0;
        const struct nl_namespace *views; char *logical=listing_views(dir,&views);
        while (cursor < PX_VIEW_CURSOR) {
            /* f1-93: never a cold directory sector under the reservation.
             * f1-93b: nor a preemption point; the description keeps the
             * walk position so a step does not walk the chain from its start. */
            err = vfs_dir_walk_locked ? vfs_dir_walk_locked(dir->space->vfs, dir->volume, dir->entry.first, 0, &cursor, &entry, false, &d->dir_hint) :
                vfs_dir_step_locked ? vfs_dir_step_locked(dir->space->vfs, dir->volume, dir->entry.first, 0, &cursor, &entry, false) :
                VFS_IO(dir->space->vfs,fat_next(dir->volume, dir->entry.first, &cursor, &entry));
            if (err == -FS_ENOENT && views) { err = 0; cursor = PX_VIEW_CURSOR; break; }
            if (err) { kfree(logical); return err == -FS_ENOENT ? 0 : px_error(err); }
            if (path_equal(entry.name, ".") || path_equal(entry.name, "..")) continue;
            if (dir == dir->space->root && (path_equal(entry.name, "mnt") || path_equal(entry.name, "dev"))) continue;
            /* img53L: a physical name behind a nested view is listed as the view. */
            if (views && (!logical[1] && nl_namespace_root_hidden ? nl_namespace_root_hidden(views,entry.name) :
                          nl_namespace_child_hidden(views,logical,entry.name))) continue;
            break;
        }
        if (cursor >= PX_VIEW_CURSOR) {
            if (!views) { kfree(logical); return 0; }
            for (;;) {
                const char *target = 0;
                const char *leaf = 0;
                if (cursor != UINT32_MAX) {
                    unsigned index=cursor-PX_VIEW_CURSOR;
                    if (!logical[1] && nl_namespace_root_view && nl_namespace_root_target) {
                        leaf=nl_namespace_root_view(views,index); target=nl_namespace_root_target(views,index);
                    } else leaf=nl_namespace_child_view(views,logical,index,&target);
                }
                if (!leaf) { kfree(logical); return 0; }
                cursor++;
                err = view_node(dir->space, target, &n);
                if (err == -ENOENT || err == -ENOTDIR) continue; /* a view without its target is not listed */
                if (err) { kfree(logical); return px_error(err); }
                name = leaf; /* the view's logical name; the table outlives the listing */
                listed_flags = CIUKI_DIRENT_VIEW;
                break;
            }
            kfree(logical);
        } else {
            if (views && nl_namespace_entry_kind && nl_namespace_entry_kind(views,logical,entry.name))
                listed_flags = CIUKI_DIRENT_VIEW;
            kfree(logical);
            n = node_entry(dir->space, dir, &entry); if (!n) return -ENOMEM;
            name = n->entry.name;
            listed_type = entry.attr & FAT_ATTR_DIR ? DT_DIR : DT_REG;
            listed_attr = entry.attr & (CIUKI_ATTR_SETTABLE | CIUKI_ATTR_DIRECTORY);
            listed_size = entry.attr & FAT_ATTR_DIR ? 0 : entry.size;
            clock_fat_utc(entry.times.write_date, entry.times.write_time, &listed_mtime);
        }
    }
    if (d->position == INT64_MAX) return -EIO;
    memset(out, 0, sizeof(*out));
    out->d_ino = n->ino; out->d_off = (int64_t)++d->position;
    out->d_reclen = sizeof(*out); out->d_namlen = (uint16_t)strlen(name);
    out->d_type = directory(n) ? DT_DIR : n->kind == PX_FILE ? DT_REG : DT_CHR;
    out->d_flags = listed_flags;
    if (listed_type) {
        out->d_type = listed_type; out->d_size = listed_size; out->d_mtime = listed_mtime;
        out->d_attributes = listed_attr;
    } else if (n->ro) {
        out->d_size = n->kind == PX_FILE ? n->ro_size : 0;
        out->d_attributes = CIUKI_ATTR_READONLY | (directory(n) ? CIUKI_ATTR_DIRECTORY : 0);
    } else if (n->volume) {
        out->d_size = n->kind == PX_FILE ? n->entry.size : 0;
        out->d_attributes = n->mountpoint ? CIUKI_ATTR_DIRECTORY : n->entry.attr & (CIUKI_ATTR_SETTABLE | CIUKI_ATTR_DIRECTORY);
        clock_fat_utc(n->entry.times.write_date, n->entry.times.write_time, &out->d_mtime);
    }
    if (!out->d_attributes && directory(n)) out->d_attributes = CIUKI_ATTR_DIRECTORY;
    memcpy(out->d_name, name, out->d_namlen); d->cursor = cursor;
    return sizeof(*out);
}

static int native_share(struct px_node *n,unsigned access,unsigned deny,unsigned mode,uint64_t owner)
{
    /* The VFS caller checks its own descriptions, including DOS compatibility
     * ownership. This observer contributes native descriptions only. */
    for (struct file_description *d=n->space->descriptions;d;d=d->next) {
        unsigned a=(d->flags&O_ACCMODE)==O_RDONLY ? VFS_READ :
                   (d->flags&O_ACCMODE)==O_WRONLY ? VFS_WRITE : VFS_READ|VFS_WRITE;
        if (!d->references || d->node!=n) continue;
        if (d->win32) a=d->share_access;
        if (mode==255) { if ((d->deny&access) || (deny&a)) return -EACCES; }
        else {
            unsigned denied=d->deny&3;
            unsigned old=denied==3 ? 1 : denied==2 ? 2 : denied==1 ? 3 : 4;
            a&=3;
            int e=vfs_dos_share(old,a,0,mode,access,owner,n->ro || (n->entry.attr&FAT_ATTR_RO));
            if (e) return e;
        }
    }
    return 0;
}
int px_legacy_share(struct vfs *v, struct fat_volume *vol, const struct fat_entry *e, unsigned access, unsigned deny,unsigned mode,uint64_t owner)
{
    /* fx-hlacc3 round 3: writing a running image is a sharing violation
     * (DOS error 32), as fastfat FatOpenExistingFcb answers. */
    if ((access & VFS_WRITE) && image_mapped(v, vol, e)) return -FS_EBUSY;
    struct px_namespace *s=space_find(v); if (!s) return 0;
    struct px_node *n=node_find(s,vol,e);
    return n && n->delete_pending ? -EACCES : n ? native_share(n,access,deny,mode,owner) : 0;
}

void px_update_holder(struct vfs *v,struct fat_volume *vol,const struct fat_entry *e,char name[32])
{
    struct px_namespace *s=space_find(v); if(!s) return;
    struct px_node *n=node_find(s,vol,e); if(!n) return;
    for(struct file_description *d=s->descriptions;d;d=d->next) if(d->references && d->node==n) {
        uint32_t pid=0;
        if(proc_object_holder) proc_object_holder(&d->object,d->win32 ? (uint32_t)d->lock_owner.id : 0,&pid,name);
        return;
    }
}
/* Open native objects only; a mapped EXE or DLL is px_legacy_image (round 3). */
bool px_legacy_busy(struct vfs *v, struct fat_volume *vol, const struct fat_entry *e)
{
    struct px_namespace *s = space_find(v); if (!s) return false;
    struct px_node *n = node_find(s, vol, e);
    if (!n) return false;
    for (struct px_node *p = s->nodes; p; p = p->next) if (p->refs) {
        struct px_node *ancestor = p;
        for (;;) {
            if (ancestor == n) return true;
            if (!ancestor->parent || ancestor->parent == ancestor) break;
            ancestor = ancestor->parent;
        }
    }
    return false;
}
void px_legacy_changed(struct vfs *v, struct fat_volume *vol, const struct fat_entry *old, const struct fat_entry *entry, bool committed_write)
{
    struct px_namespace *s = space_find(v); if (!s) return;
    if(!entry || old->parent!=entry->parent || old->index!=entry->index || !path_equal(old->name,entry->name))
        for(unsigned d=0;d<26;d++) if(v->volumes[d]==vol) policy_namespace_changed(v,d);
    struct px_node *n = node_find(s, vol, old);
    if (!n && entry)
        for (struct px_node *candidate = s->nodes; candidate; candidate = candidate->next)
            if (candidate->legacy && entry == &candidate->legacy->entry) { n = candidate; break; }
    if (!n) return;
    if (!committed_write && entry && !memcmp(old, entry, sizeof(*entry))) return;
    if (!entry) { n->linked = false; n->entry.index = UINT32_MAX; } /* open-unlinked, f1-89 item 2 */
    else {
        if (n->entry.first!=entry->first || n->entry.chain_generation!=entry->chain_generation) node_runs_free(n);
        n->entry = *entry; n->stale = false; /* fx-chainwalk round 3: current again */
        if (entry->parent != old->parent) {
            for (struct px_node *parent = s->nodes; parent; parent = parent->next)
                if (parent->linked && parent->volume == vol && directory(parent) && parent->entry.first == entry->parent) {
                    n->parent = parent; break;
                }
        }
    }
    file_clock_now(CLOCK_REALTIME, 0, &n->ctime);
    node_forget(n);
}
int px_legacy_closed(struct vfs *v, struct vfs_node *old)
{
    struct px_namespace *s = space_find(v); if (!s) return 0;
    for (struct px_node *n = s->nodes; n; n = n->next) if (n->legacy == old) {
        n->legacy = 0;
        if (n->delete_pending && n->linked) {
            px_retain(n);int e=px_delete_finish_locked(n);int drop=px_drop_locked(n);return e ? e : drop;
        }
        if (!n->linked && !n->refs && n->entry.first) {
            px_retain(n); return px_drop_locked(n);
        }
        node_forget(n);
        return 0;
    }
    return 0;
}
bool px_volume_busy(struct vfs *v, struct fat_volume *vol)
{
    struct px_namespace *s = space_find(v); if (!s) return false;
    /* List membership lasts through final-close cleanup under this lock.
     * fdtable may already have decremented references to zero while waiting
     * for the lock; such a description must still block durable detach. */
    for (struct file_description *d = s->descriptions; d; d = d->next)
        if (d->node->volume == vol) return true;
    return false;
}
/* Destructive table edits must preserve native and Win32 current directories,
 * including a drive root. Ordinary detach/shutdown retains its existing
 * expired-CWD semantics; this stronger check belongs to editor preflight. */
bool px_volume_directories_busy(struct vfs *v, struct fat_volume *vol, struct fs_ro_volume *ro)
{
    struct px_namespace *s=space_find(v); if (!s) return false;
    for (struct px_node *n=s->nodes;n;n=n->next)
        if (n->refs && directory(n) && n->linked && n->drive<26 && n->generation==v->generation[n->drive] &&
            ((vol && n->volume==vol) || (ro && n->ro==ro))) return true;
    return false;
}
bool px_volume_pinned(struct vfs *v, struct fat_volume *vol)
{
    struct px_namespace *s = space_find(v); if (!s) return false;
    /* A pending delete also releases the chain its node names. */
    for (struct px_node *n = s->nodes; n; n = n->next)
        if (n->volume == vol && n->kind == PX_FILE &&
            (n->refs || n->writing || n->namespace_busy || n->delete_pending)) return true;
    return false;
}
void px_volume_changed(struct vfs *v, struct fat_volume *vol)
{
    struct px_namespace *s = space_find(v); if (!s) return;
    for (struct px_node *n = s->nodes; n; n = n->next) if (n->volume == vol) {
        node_runs_free(n);
        if (n->linked && !n->mountpoint && !n->refs && !n->writing && !n->namespace_busy && !legacy_open(n) &&
            (n->kind == PX_FILE || n->kind == PX_DIRECTORY)) n->stale = true;
    }
}
void px_volume_detached(struct vfs *v, unsigned drive)
{
    struct px_namespace *s = space_find(v); if (!s) return;
    for (struct px_node *n = s->nodes; n; n = n->next) if ((n->volume || n->ro) && n->drive == drive) n->linked = false;
}

bool px_ro_busy(struct vfs *v, struct fs_ro_volume *ro)
{
    struct px_namespace *s=space_find(v); if (!s) return false;
    for (struct file_description *d=s->descriptions; d; d=d->next)
        if (d->node->ro==ro && d->node->linked && d->node->generation==v->generation[d->node->drive]) return true;
    return false;
}
/* fx-reboot-busy: name the holder px_volume_busy/px_ro_busy and the file
 * identities they retain (vfs_identity_busy) report: the first open file
 * description on the volume (a retained FAT identity first), its opener's
 * kind and the process whose descriptor table holds it. */
static void holder_text(char *out, size_t bytes, const char *s)
{
    size_t n = 0;
    while (s && s[n] && n + 1 < bytes) { char c = s[n]; out[n] = c >= 32 && c < 127 && c != ' ' ? c : '_'; n++; }
    out[n] = 0;
}
bool px_volume_holder(struct vfs *v, struct fat_volume *vol, struct fs_ro_volume *ro, struct vfs_holder *out)
{
    struct px_namespace *s = space_find(v); if (!s || (!vol && !ro)) return false;
    struct file_description *found = 0;
    for (unsigned pass = 0; pass < 2 && !found; pass++)
        for (struct file_description *d = s->descriptions; d && !found; d = d->next)
            if (d->node && (vol ? d->node->volume == vol : d->node->ro == ro) && (pass || d->identity)) found = d;
    if (!found) return false;
    holder_text(out->owner, sizeof(out->owner), found->win32 ? "win32" : found->subject ? "native" : "kernel");
    holder_text(out->file, sizeof(out->file), found->node->entry.name[0] ? found->node->entry.name : "(root)");
    uint32_t hint = found->lock_owner.type == VFS_OWNER_WIN32 ? (uint32_t)found->lock_owner.id : 0;
    out->pid = 0; out->process[0] = 0;
    if (proc_object_holder) proc_object_holder(&found->object, hint, &out->pid, out->process);
    return true;
}
/* fx-ntfsreparse: call 98 LINK. The link is named as stat names it (an
 * entry); the target text is the link's own print name, the native path the
 * resolver's answer for the same name followed, when it has one. */
int px_file_link_as_locked(struct px_namespace *s, struct px_node *cwd, const char *path,
                           struct ciuki_file_link *out, const struct security_subject *subject)
{
    if (!subject) return -EACCES;
    struct px_path r;
    int err = px_resolve_entry_as_locked(s, cwd, path, false, subject, &r);
    if (err) return err;
    struct px_node *n = r.node;
    if (!n->ro || !(n->entry.provider_ext & FS_RO_EXT_REPARSE)) return -EINVAL;
    struct fs_ro_link *link = kzalloc(sizeof(*link));
    char *text = kzalloc(CIUKI_PATH_MAX);
    if (!link || !text) { kfree(link); kfree(text); return -ENOMEM; }
    err = px_ro_check_locked(n);
    if (!err) err = VFS_IO(s->vfs, fs_ro_link(n->ro, n->ro_id, link));
    out->tag = link->tag;
    if (err == -FS_EOPNOTSUPP && link->tag) { out->kind = CIUKI_LINK_OTHER; err = 0; }
    else if (err == -FS_EIO || err == -FS_ENOMEM || err == -FS_EQUARANTINED) { px_ro_check_locked(n); err = px_error(err); }
    else if (err) err = -EINVAL; /* no readable link data: nothing to describe */
    else {
        out->kind = link->tag == FS_RO_TAG_MOUNT_POINT ? CIUKI_LINK_JUNCTION : CIUKI_LINK_SYMBOLIC;
        if (link->kind == FS_RO_LINK_RELATIVE || link->kind == FS_RO_LINK_ROOTED) out->flags |= CIUKI_LINK_RELATIVE;
        size_t k = strlen(link->print);
        if (k >= sizeof(out->target)) k = sizeof(out->target) - 1;
        memcpy(out->target, link->print, k); out->target[k] = 0;
        struct px_path t;
        if (!px_resolve_as_locked(s, cwd, path, false, subject, &t) && t.node && !px_getcwd_locked(t.node, text) &&
            strlen(text) < sizeof(out->path)) {
            memcpy(out->path, text, strlen(text) + 1); out->flags |= CIUKI_LINK_REACHABLE;
        }
    }
    kfree(link); kfree(text);
    return err;
}
/* fx-inuse: call 98 HOLDER. READ through the subject's resolver, like
 * stat; the holder's pid and program are the caller's to see only when the
 * holder runs for the same user, or the caller is an administrator/SYSTEM. */
static bool holder_visible(const struct security_subject *caller, const struct px_holder *h)
{
    if (subject_admin(caller)) return true;
    if (!h->subject_known || !h->subject || !security_subject_credential) return false;
    const struct ciuki_credential *a = security_subject_credential(caller), *b = security_subject_credential(h->subject);
    return a && b && a->uid == b->uid;
}
int px_file_holder_as_locked(struct px_namespace *s, struct px_node *cwd, const char *path,
                             struct ciuki_file_holder *out, const struct security_subject *subject)
{
    if (!subject) return -EACCES;
    struct px_path r;
    int err = px_resolve_as_locked(s, cwd, path, false, subject, &r);
    if (err) return err;
    struct px_holder h; memset(&h, 0, sizeof(h));
    bool held = r.node->volume && !r.node->mountpoint && subtree_holder(r.node, &h);
    if (!held && px_pinned(r.node) && !px_pin_owner()) {
        holder_set(&h, CIUKI_HOLDER_PIN, CIUKI_HOLDER_OWNER_KERNEL, r.node->entry.name);
        inuse_text(h.process, sizeof(h.process), "restart");
        held = true;
    }
    out->kind = held ? h.kind : CIUKI_HOLDER_NONE;
    out->owner = held ? h.owner : CIUKI_HOLDER_OWNER_UNKNOWN;
    out->pid = 0; memset(out->process, 0, sizeof(out->process)); memset(out->object, 0, sizeof(out->object));
    if (!held) return 0;
    memcpy(out->object, h.object, sizeof(h.object) < sizeof(out->object) ? sizeof(h.object) : sizeof(out->object));
    out->object[sizeof(out->object) - 1] = 0;
    if (h.kind == CIUKI_HOLDER_PIN || holder_visible(subject, &h)) {
        out->pid = h.pid;
        memcpy(out->process, h.process, sizeof(out->process)); out->process[sizeof(out->process) - 1] = 0;
    }
    return 0;
}
int px_ro_share(struct vfs *v, unsigned drive, uint64_t id, unsigned access, unsigned deny,unsigned mode,uint64_t owner)
{
    struct px_namespace *s=space_find(v); if (!s) return 0;
    for (struct px_node *n=s->nodes; n; n=n->next)
        if (n->linked && n->ro==v->ro_volumes[drive] && n->ro_id==id && n->generation==v->generation[drive]) return native_share(n,access,deny,mode,owner);
    return 0;
}
