/* SPDX-License-Identifier: GPL-2.0-only */
#include "dos_file_volume.h"
#include "dos_storage_request.h"
#include <ciuki/vfs_hooks.h>
static void window_release(struct dos_file_volume *v) {
    if (!v->fat_window) return;
    blkdev_fat_window_detach(v->provider,v->fat_window);
    fs_free(v->fat_window); v->fat_window=0;
}
int dos_file_volume_open(struct dos_file_volume *v,struct block_cache *cache,struct blkdev *provider,bool writable) {
    if (!provider || !provider->logical || provider->sector_size!=512) return -FS_EINVAL;
    memset(v,0,sizeof(*v)); v->provider=provider;
    __atomic_store_n(&provider->fat_window,(struct blkdev_fat_window *)0,__ATOMIC_RELEASE); /* never a stale one */
    if ((v->fat_window=fs_alloc(sizeof(*v->fat_window)))) blkdev_fat_window_attach(provider,v->fat_window);
    int e=fat_mount(&v->fat,cache,provider,0,provider->capacity,writable);
    if (e) { window_release(v); return e; }
    vfs_init(&v->space); v->mounted=true;
    e=vfs_attach(&v->space,2,&v->fat);
    if (!e) e=vfs_table_init(&v->space,&v->table,2);
    /* The caller never sees this volume: even a failed close leaves it. */
    if (e) { (void)dos_file_volume_close(v); window_release(v); return e; }
    v->table_ready=true; return 0;
}
static int volume_flush(struct dos_file_volume *v,bool *drained) {
    if (drained) *drained=false;
    if (!v->mounted) return -FS_EINVAL;
    struct dos_storage_scope scope; dos_storage_enter(&scope,0);
    bool captured=false;
    int e=vfs_admit(&v->space,1u<<2,&scope.request);
    if (!e) {
        /* Logical FAT drops admission around each provider call. Only the
         * writer turn spans both mirror writes. Its wait drops reservations
         * before sleeping; acquire it before the provider disk gate. */
        uint32_t turn=0;
        e=vfs_turn_take_locked(&v->space,1u<<2,&turn);
        if (!e && (!(v->space.active&(1u<<2)) || v->space.volumes[2]!=&v->fat)) e=-FS_EIO;
        if (!e && !v->fat.readonly) {
            if (v->snapshot) {
                e=VFS_IO_MODE(&v->space,VFS_WINDOW_FREE,fat_consistent(&v->fat));
                if (!e) e=VFS_IO_MODE(&v->space,VFS_WINDOW_FREE,v->snapshot(v->snapshot_ctx));
                captured=!e;
                if (e==1) e=0; /* clean provider, no snapshot */
            } else e=vfs_fat_transaction_locked(&v->space,&v->fat,(struct fat_transaction_args){.op=FAT_TX_COMMIT});
        }
        if (captured) v->space.transaction_users[2]++;
        vfs_turn_drop_locked(&v->space,turn); vfs_unlock(&v->space);
    }
    if (captured) {
        e=v->writeback(v->snapshot_ctx);
        vfs_lock(&v->space,0); v->space.transaction_users[2]--;
        fs_event_wake(&v->space.volume_changed); vfs_unlock(&v->space);
        if (drained) *drained=!e;
    }
    dos_storage_leave(&scope); return e;
}
int dos_file_volume_flush(struct dos_file_volume *v) { return volume_flush(v,0); }
/* A private close must prove that retiring its table will leave no foreign
 * owner before unmounting FAT. Namespace/turn held; the guest is quiescent. */
static int close_owned(struct dos_file_volume *v) {
    struct vfs *s=&v->space;
    if (s->transaction_users[2]) return -FS_EBUSY;
    for (unsigned i=0;i<VFS_TABLES;i++) if (s->tables[i] && s->tables[i]!=&v->table) return -FS_EBUSY;
    if (px_volume_busy && px_volume_busy(s,&v->fat)) return -FS_EBUSY;
    for (unsigned i=0;i<VFS_NODES;i++) {
        struct vfs_node *n=&s->nodes[i];
        if (!n->refs || n->volume!=&v->fat) continue;
        unsigned owned=0;
        for (unsigned h=0;h<VFS_HANDLES;h++) {
            struct vfs_description *d=v->table.handles[h];
            if (!d || d->node!=n) continue;
            unsigned slots=0; bool first=true;
            for (unsigned j=0;j<VFS_HANDLES;j++) if (v->table.handles[j]==d) {
                slots++; if (j<h) first=false;
            }
            if (slots!=d->refs || d->io_active) return -FS_EBUSY;
            if (first) owned++;
        }
        if (owned!=n->refs || n->pins) return -FS_EBUSY;
    }
    int e=0; fs_lock_take(&s->identity_lock);
    for (unsigned i=0;i<VFS_IDENTITIES;i++) {
        struct vfs_file_identity *id=&s->identities[i];
        if (id->volume!=&v->fat) continue;
        unsigned owned=0;
        for (unsigned j=0;j<VFS_NODES;j++) if (s->nodes[j].refs && s->nodes[j].identity==id) owned++;
        if (id->refs!=owned || id->pages) { e=-FS_EBUSY; break; }
    }
    fs_lock_drop(&s->identity_lock); return e;
}
int dos_file_volume_quiesce(struct dos_file_volume *v) {
    if (!v->mounted || !v->fat.mounted) return 0;
    struct dos_storage_scope scope;
    /* The stopped guest's last IFS request is expired/cancelled. Teardown
     * owns a new storage request, including pending-shrink handle calls. */
    if (v->table_ready) dos_storage_table_enter(&scope,&v->table,0);
    else dos_storage_enter(&scope,0);
    /* Keep every description, including its shrink cursor, until all
     * errorable publication and unmount I/O has completed. */
    if (v->table_ready) for (unsigned h=0;h<VFS_HANDLES;h++) {
        struct vfs_description *d=v->table.handles[h];
        if (d && d->node->shrink.phase) {
            int e;
            for (;;) {
                e=fs_request_check(); if (e) break;
                e=vfs_commit(&v->table,(int)h);
                if (e!=-FS_EAGAIN) break;
                /* STOPPING VMs have no lazy poll. Repair and drain the
                 * complete publication ourselves, outside the writer turn,
                 * using the same total teardown deadline. Retry only when
                 * capacity was actually freed. */
                bool drained;
                int flush=volume_flush(v,&drained);
                if (flush) { e=flush; break; }
                if (!drained) break;
            }
            if (e) { dos_storage_leave(&scope); return e; }
        }
    }
    int e;
    for (;;) {
        e=vfs_admit(&v->space,1u<<2,&scope.request);
        if (!e) {
            uint32_t turn=0;
            e=vfs_turn_take_locked(&v->space,1u<<2,&turn);
            if (!e) e=close_owned(v);
            if (!e) e=VFS_IO_MODE(&v->space,VFS_WINDOW_FREE,fat_unmount(&v->fat));
            vfs_turn_drop_locked(&v->space,turn); vfs_unlock(&v->space);
        }
        /* Ordinary deletion owns its cursor on the volume, rather than an
         * open description. It has the same stopped-VM drain requirement. */
        if (e!=-FS_EAGAIN || !v->fat.deletion) break;
        bool drained;
        int flush=volume_flush(v,&drained);
        if (flush) { e=flush; break; }
        if (!drained) break;
    }
    dos_storage_leave(&scope); return e;
}
int dos_file_volume_close(struct dos_file_volume *v) {
    if (!v->mounted) return 0;
    int e=dos_file_volume_quiesce(v); if (e) return e;
    struct dos_storage_scope scope; dos_storage_enter(&scope,0);
    if (v->table_ready) { vfs_table_destroy(&v->table); v->table_ready=false; }
    e=vfs_detach(&v->space,2);
    dos_storage_leave(&scope);
    if (e) return e;
    vfs_destroy(&v->space); v->mounted=false; window_release(v); return 0;
}
static int volume_discard(struct dos_file_volume *v,bool failed) {
    if (!v->mounted) return 0;
    if (v->table_ready || !v->provider->logical || (failed && !v->fat.readonly)) return -FS_EBUSY;
    struct vfs *space=&v->space; vfs_lock(space,0);
    int e=0;
    if (px_volume_busy && px_volume_busy(space,&v->fat)) e=-FS_EBUSY;
    if (space->reserved || space->mutating || space->waiters || space->transaction_users[2]) e=-FS_EBUSY;
    for (unsigned i=0;i<26;i++)
        if (space->readers[i] || (i!=2 && (space->volumes[i] || space->ro_volumes[i]))) e=-FS_EBUSY;
    for (unsigned i=0;i<VFS_TABLES;i++) if (space->tables[i]) e=-FS_EBUSY;
    for (unsigned i=0;i<VFS_NODES;i++) if (space->nodes[i].refs) e=-FS_EBUSY;
    for (unsigned i=0;i<VFS_DESCRIPTIONS;i++) if (space->descriptions[i].refs) e=-FS_EBUSY;
    for (unsigned i=0;i<VFS_RANGE_LOCKS;i++) if (space->range_locks[i].description) e=-FS_EBUSY;
    if (vfs_identity_busy(space,&v->fat)) e=-FS_EBUSY;
    if (!e) {
        /* Only this VM's logical cache identity can be forgotten. Its outer
         * physical volumes/cache errors remain owned by native storage. */
        cache_invalidate(v->fat.cache,v->provider,true);
        fat_census_end(&v->fat); fat_discard_pending(&v->fat);
        vfs_identity_expire(space,&v->fat);
        v->fat.identity_changed=0; v->fat.identity_ctx=0;
        v->fat.io_window=0; v->fat.io_window_ctx=0;
        space->volumes[2]=0; space->generation[2]++;
        v->fat.mounted=false;
    }
    vfs_unlock(space);
    if (!e) { vfs_destroy(space); v->mounted=false; window_release(v); }
    return e;
}
int dos_file_volume_discard(struct dos_file_volume *v) {
    if (!v->mounted) return 0;
    if (!v->provider->logical || !v->fat.readonly) return -FS_EBUSY;
    /* Device failure is the explicit non-retryable retirement path. An
     * orderly close now retains this table until its caller chooses it. */
    if (v->table_ready) { vfs_table_destroy(&v->table); v->table_ready=false; }
    return volume_discard(v,true);
}
int dos_file_volume_abandon(struct dos_file_volume *v) {
    if (!v->mounted) return 0;
    if (!v->provider->logical) return -FS_EBUSY;
    if (v->table_ready) { vfs_table_destroy(&v->table); v->table_ready=false; }
    return volume_discard(v,false);
}
struct raw_sector { struct blkdev *provider; uint32_t lba; void *sector; bool write; };
static int raw_sector(void *arg) {
    struct raw_sector *r=arg;
    return r->write ? blkdev_write(r->provider,r->lba,1,r->sector) : blkdev_read(r->provider,r->lba,1,r->sector);
}
/* f1-93: the provider call is a device window of the logical volume: the
 * VM's volume guard is not held across the outer image I/O. A raw write
 * changes FAT state underneath the parser, so it takes the writer turn
 * like a FAT mutation and is announced to concurrent readers. */
static int volume_raw(struct dos_file_volume *v,uint32_t lba,void *sector,bool write,const struct vfs_request *request) {
    if (!v->mounted || blkdev_range(v->provider,lba,1)) return -FS_EINVAL;
    int e=vfs_admit(&v->space,1u<<2,request); if (e) return e;
    uint32_t turn=0;
    if (write && v->fat.readonly) e=-FS_EROFS;
    else if (write && (e=vfs_turn_take_locked(&v->space,1u<<2,&turn))) { }
    else if (!(v->space.active&(1u<<2)) || v->space.volumes[2]!=&v->fat) e=-FS_EIO;
    else {
        /* A BIOS write cannot overtake a native FAT mirror repair either. */
        if (write && v->fat.mirror_pending)
            e=VFS_IO_MODE(&v->space,VFS_WINDOW_FREE,fat_consistent(&v->fat));
        struct raw_sector call={v->provider,lba,sector,write};
        if (!e) e=VFS_IO_MODE(&v->space,VFS_WINDOW_FREE,vfs_io_window_call(&v->space,&v->fat,write,raw_sector,&call));
    }
    if (!e && write) {
        /* FAT has no private chain cache. Refresh live metadata with its own
         * parser after raw writes; no stale first-cluster/size/write cursor.
         * Directory identity changes invalidate the whole mount lifetime.
         * fx-chainwalk round 2: closed files' legacy chain records go too. */
        vfs_chain_forget(&v->space,&v->fat);
        for (unsigned i=0;i<VFS_NODES;i++) {
            struct vfs_node *n=&v->space.nodes[i];
            if (!n->refs || n->volume!=&v->fat) continue;
            struct fat_entry fresh;
            int found=vfs_dir_step_locked(&v->space,&v->fat,n->entry.parent,n->entry.alias[0] ? n->entry.alias : n->entry.name,0,&fresh,false);
            if (found || fresh.index!=n->entry.index) { v->space.generation[2]++; break; }
            n->entry=fresh;
        }
    }
    vfs_turn_drop_locked(&v->space,turn);
    vfs_unlock(&v->space); return e;
}

int dos_file_volume_raw(struct dos_file_volume *v,uint32_t lba,void *sector,bool write,const struct vfs_request *request) {
    struct fs_request_scope scope;
    fs_request_enter(&scope,request ? request : fs_request_current());
    int e=volume_raw(v,lba,sector,write,request);
    fs_request_leave(&scope); return e;
}
