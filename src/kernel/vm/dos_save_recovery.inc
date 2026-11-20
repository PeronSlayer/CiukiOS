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
/* fx-dosarea: one VFS read per run of base sectors instead of one seek and
 * one 512-byte read per sector (the merged view still answers each journal
 * sector from the index). Results are byte-identical to the per-sector loop:
 * journal records first, base bytes below r->sectors, zeros beyond. */
static int recovery_blocks(struct blkdev *d,uint64_t lba,uint32_t count,void *out,bool merged)
{
    struct save_recovery *r=d->ctx; int e=blkdev_range(d,lba,count);
    for (uint32_t i=0;!e && i<count;) {
        uint8_t *sector=(uint8_t *)out+i*512u;
        e=merged ? dos_save_read(&r->save,(uint32_t)lba+i,sector) : -FS_ENOENT;
        if (e!=-FS_ENOENT) { i++; continue; }
        e=0;
        if (lba+i>=r->sectors) { memset(sector,0,512); i++; continue; }
        uint32_t run=1;
        while (i+run<count && lba+i+run<r->sectors &&
               (!merged || !dos_save_present(&r->save,(uint32_t)(lba+i+run)))) run++;
        uint64_t pos; size_t got=0;
        e=vfs_seek(r->table,r->base,(int64_t)((lba+i)*512u),VFS_SEEK_SET,&pos);
        if (!e) e=vfs_read(r->table,r->base,sector,(size_t)run*512u,&got);
        if (!e && got!=(size_t)run*512u) e=-FS_EIO;
        i+=run;
    }
    return e;
}
static int recovery_base_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{ return recovery_blocks(d,lba,count,out,false); }
static int recovery_view_read(struct blkdev *d,uint64_t lba,uint32_t count,void *out)
{ return recovery_blocks(d,lba,count,out,true); }
/* fx-dosarea: the view is the base with the journal's sectors laid over it.
 * A file whose metadata already match reads exactly the base's bytes when
 * both volumes have the same geometry, the same cluster chain for it (each
 * link read through its own FAT, so a journal FAT sector is honoured) and no
 * journal record in any sector of those clusters: then the byte comparison
 * can only find equality and is skipped. Anything else (different chains,
 * a journal data sector, an invalid link, a sector outside the journal
 * space) keeps the byte comparison and its error reporting. T23 da2b6d17:
 * the byte comparison of every file, both directions, cost about 80 s of a
 * Warcraft II launch whose journal held 24 KB of launcher bookkeeping. */
static uint64_t recovery_offset(const struct save_export *x,const struct fat_volume *v)
{
    for (unsigned i=0;i<2;i++) if (v->dev==&x->partition[i].block) return x->partition[i].start;
    return 0;
}
static bool recovery_same_storage(struct save_recovery *r,struct fat_volume *view,struct fat_volume *base,
                                  const struct fat_entry *a,const struct fat_entry *b)
{
    struct save_export *x=&r->walk;
    uint64_t offset=recovery_offset(x,view);
    if (a->first!=b->first || a->size!=b->size || view->type!=base->type || view->spc!=base->spc ||
        !view->spc || view->start!=base->start || view->data_sector!=base->data_sector ||
        view->clusters!=base->clusters || view->defrag_redo_count || base->defrag_redo_count ||
        offset!=recovery_offset(x,base)) return false;
    if (!a->size) return true; /* nothing is read */
    uint32_t cluster_bytes=view->spc*512u,clusters=(uint32_t)(((uint64_t)a->size+cluster_bytes-1u)/cluster_bytes);
    uint32_t c=a->first;
    for (uint32_t i=0;i<clusters;i++) {
        if (c<2 || c>=view->clusters+2u) return false;
        uint64_t lba=offset+view->start+view->data_sector+(uint64_t)(c-2u)*view->spc;
        for (unsigned s=0;s<view->spc;s++) {
            if (lba+s>=r->save.sectors || dos_save_present(&r->save,(uint32_t)(lba+s))) return false;
        }
        if (i+1u==clusters) break;
        uint32_t next_view,next_base;
        if (fat_get_cluster(view,c,&next_view) || fat_get_cluster(base,c,&next_base) || next_view!=next_base) return false;
        c=next_view;
        if (!(i&127u)) fs_service();
    }
    return true;
}
/* Both directions: a deleted base file is user data too. */
static int recovery_compare(struct save_recovery *r,struct fat_volume *view,struct fat_volume *base,bool *same)
{
    struct save_export *x=&r->walk;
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
        } else if (!recovery_same_storage(r,view,base,&entry,&old)) for (uint32_t at=0;at<entry.size;) {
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
    if (!e) e=recovery_compare(r,&r->walk.view,&r->walk.base,&same);
    if (!e && same) e=recovery_compare(r,&r->walk.base,&r->walk.view,&same);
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
