/* Read-only semantic classification of journals predating provenance.
 * SPDX-License-Identifier: GPL-2.0-only */
extern int dosvm_image_verify(struct vfs_table *,int,const char [65],bool (*)(void *),void *) __attribute__((weak));
struct save_recovery {
    struct save_export walk;
    struct block_cache cache;
    struct dos_save save;
    struct dos_save_file file;
    struct vfs_table *table;
    int base;
    uint32_t sectors;
};
static int recovery_blocks(struct blkdev *d,uint64_t lba,uint32_t count,void *out,bool merged)
{
    struct save_recovery *r=d->ctx; int e=blkdev_range(d,lba,count);
    for (unsigned i=0;!e && i<count;i++) {
        uint8_t *sector=(uint8_t *)out+i*512u;
        e=merged ? dos_save_read(&r->save,(uint32_t)lba+i,sector) : -FS_ENOENT;
        if (e!=-FS_ENOENT) continue;
        memset(sector,0,512); e=0;
        if (lba+i>=r->sectors) continue;
        uint64_t pos; size_t got=0;
        e=vfs_seek(r->table,r->base,(int64_t)((lba+i)*512u),VFS_SEEK_SET,&pos);
        if (!e) e=vfs_read(r->table,r->base,sector,512,&got);
        if (!e && got!=512) e=-FS_EIO;
    }
    return e;
}
static int recovery_base_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{ return recovery_blocks(d,lba,count,out,false); }
static int recovery_view_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{ return recovery_blocks(d,lba,count,out,true); }
/* Both directions: a deleted base file is user data too. */
static int recovery_compare(struct save_export *x,struct fat_volume *view,struct fat_volume *base,bool *same)
{
    unsigned depth=1; memset(x->stack,0,sizeof(x->stack));
    x->stack[0].directory=view->root; x->stack[0].base=base->root;
    while (depth) {
        struct save_walk_frame *f=&x->stack[depth-1]; struct fat_entry entry,old;
        int e=fat_next(view,f->directory,&f->cursor,&entry);
        if (e==-FS_ENOENT) { depth--; continue; }
        if (e) return e;
        if (++x->budget>65536u) return -FS_ELOOP;
        if (!strncmp(entry.name,".",sizeof(entry.name)) || !strncmp(entry.name,"..",sizeof(entry.name)) || (entry.attr&FAT_ATTR_VOLUME)) continue;
        /* Only the root scratch name, never arbitrary TMP files or a
         * same-named file inside a user's directory. All bytes survive BAK. */
        if (depth==1 && !(entry.attr&FAT_ATTR_DIR) && path_equal(entry.name,"LAUNCH.TMP")) continue;
        e=fat_lookup(base,f->base,entry.name,&old);
        if (e && e!=-FS_ENOENT) return e;
        if (e || entry.attr!=old.attr || entry.size!=old.size || memcmp(&entry.times,&old.times,sizeof(entry.times))) {
            *same=false; return 0;
        }
        if (entry.attr&FAT_ATTR_DIR) {
            if (depth==sizeof(x->stack)/sizeof(x->stack[0])) return -FS_ELOOP;
            x->stack[depth++]=(struct save_walk_frame){.directory=entry.first,.base=old.first};
        } else for (uint32_t at=0;at<entry.size;) {
            size_t n=entry.size-at,got=0,old_got=0; if (n>sizeof(x->bytes)) n=sizeof(x->bytes);
            e=fat_read(view,&entry,at,x->bytes,n,&got);
            if (!e) e=fat_read(base,&old,at,x->original,n,&old_got);
            if (e || got!=n || old_got!=n) return e ? e : -FS_EIO;
            if (memcmp(x->bytes,x->original,n)) { *same=false; return 0; }
            at+=(uint32_t)n; fs_service();
        }
    }
    return 0;
}
static int save_system_only(struct vfs_table *t,const char *path,const struct dos_save_identity *id,bool *empty)
{
    *empty=false;
    struct save_recovery *r=fs_contig_alloc(sizeof(*r)); if (!r) return -FS_ENOMEM;
    memset(r,0,sizeof(*r)); r->base=r->file.fd=-1; r->table=t;
    struct fat_entry entry; bool cache_ready=false,view_open=false,base_open=false;
    int e=vfs_stat(t,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",&entry);
    if (e==-FS_ENOENT) { e=0; goto done; }
    if (e) goto done;
    if ((entry.attr&FAT_ATTR_DIR) || !entry.size || entry.size%512u || entry.size/512u>DOS_SAVE_MAX_SECTORS) goto done;
    r->sectors=entry.size/512u;
    r->base=vfs_open(t,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",VFS_READ,VFS_DENY_WRITE,0);
    if (r->base<0) { e=r->base; goto done; }
    if (dosvm_image_verify) e=dosvm_image_verify(t,r->base,id->base,0,0);
    else {
        struct sha256_ctx hash; sha256_init(&hash);
        for (uint32_t at=0;!e && at<entry.size;) {
            size_t n=entry.size-at,got=0; if (n>sizeof(r->walk.bytes)) n=sizeof(r->walk.bytes);
            e=vfs_read(t,r->base,r->walk.bytes,n,&got);
            if (!e && got!=n) e=-FS_EIO;
            if (!e) { sha256_update(&hash,r->walk.bytes,n); at+=(uint32_t)n; fs_service(); }
        }
        uint8_t digest[32]; char sha[65]; sha256_final(&hash,digest); sha256_hex(digest,sha);
        if (!e && memcmp(sha,id->base,65)) goto done;
    }
    if (e) goto done;
    r->file=(struct dos_save_file){.table=t,.fd=-1};
    r->file.fd=vfs_open_claim(t,path,VFS_READ,VFS_DENY_WRITE,0,2,0);
    if (r->file.fd<0) { e=r->file.fd; goto done; }
    e=vfs_handle_stat(t,r->file.fd,&entry,0); if (e) goto done;
    uint8_t header[512]; size_t got=0;
    e=vfs_read(t,r->file.fd,header,512,&got); if (e || got!=512) { if (!e) e=-FS_EIO; goto done; }
    r->save.sectors=fs_rd32(header+20);
    struct dos_save_io io; dos_save_file_io(&r->file,&io);
    e=dos_save_open(&r->save,&io,id,entry.size);
    if (e==DOS_SAVE_MISMATCH) { e=0; goto done; }
    if (e) goto done;
    e=cache_init(&r->cache,65536); if (e) goto done; cache_ready=true;
    struct blkdev base={.read=recovery_base_read,.capacity=r->save.sectors,.sector_size=512,.logical=true,.ctx=r};
    struct blkdev merged=base; merged.read=recovery_view_read;
    e=save_mount(&r->walk,&r->walk.view,&merged,&r->cache,0); view_open=!e;
    if (!e) { e=save_mount(&r->walk,&r->walk.base,&base,&r->cache,1); base_open=!e; }
    bool same=true;
    if (!e) e=recovery_compare(&r->walk,&r->walk.view,&r->walk.base,&same);
    if (!e && same) e=recovery_compare(&r->walk,&r->walk.base,&r->walk.view,&same);
    if (!e) *empty=same;
done:
    if (base_open) { int ce=fat_unmount(&r->walk.base); if (!e) e=ce; }
    if (view_open) { int ce=fat_unmount(&r->walk.view); if (!e) e=ce; }
    if (cache_ready) cache_destroy(&r->cache);
    dos_save_release(&r->save);
    if (r->file.fd>=0) { int ce=vfs_close(t,r->file.fd); if (!e) e=ce; }
    if (r->base>=0) { int ce=vfs_close(t,r->base); if (!e) e=ce; }
    fs_contig_free(r,sizeof(*r)); return e;
}
