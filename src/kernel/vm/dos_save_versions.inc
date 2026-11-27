/* Previous versions remain inside the caller's title/profile namespace.
 * SPDX-License-Identifier: GPL-2.0-only */
static bool version_name(const char *name,unsigned game)
{
    size_t n=0; while (n<64 && name[n]) n++;
    if (n<5 || n==64 || strncmp(name+n-4,".BAK",5)) return false;
    char prefix[16]; save_format(prefix,sizeof(prefix),"G%u-",game);
    if (strncmp(name,prefix,strlen(prefix))) return false;
    for (size_t i=strlen(prefix);i<n-4;i++) if ((name[i]<'0' || name[i]>'9') && name[i]!='-') return false;
    return true;
}
int dos_save_store_version(struct vfs_table *t,const char *root,struct ciuki_dosvm_save_version *v)
{
    if (save_root_valid(root)) return -FS_EINVAL;
    struct vfs_find find; struct fat_entry entry;
    /* Use the directory slot cursor, not a bounded in-memory archive list. */
    char pattern[DOS_SAVE_PATH]; save_format(pattern,sizeof(pattern),"%s\\*",root);
    int e=vfs_find_first(t,pattern,0,&find,&entry);
    while (!e) {
        if (entry.index>=v->cursor && !(entry.attr&FAT_ATTR_DIR) && version_name(entry.name,v->game)) {
            char path[DOS_SAVE_PATH]; save_format(path,sizeof(path),"%s\\%s",root,entry.name);
            struct dos_save_identity id; e=save_identity(t,path,&id);
            if (!e && id.game==v->game && id.kernel==CIUKI_DOSVM_UNIFIED) {
                v->cursor=entry.index+1; v->bytes=entry.size;
                v->write_date=entry.times.write_date; v->write_time=entry.times.write_time;
                memcpy(v->base,id.base,65); memcpy(v->archive,entry.name,strlen(entry.name)+1);
                return 0;
            }
            if (e && e!=-FS_EINVAL) return e;
        }
        e=vfs_find_next(t,&find,&entry);
    }
    if (e!=-FS_ENOENT) return e;
    v->archive[0]=0; return 0;
}
static int version_chain(struct vfs_table *t,const char *path,const struct dos_save_identity *id,uint32_t size)
{
    struct dos_save *save=fs_contig_alloc(sizeof(*save)); if (!save) return -FS_ENOMEM;
    memset(save,0,sizeof(*save)); struct dos_save_file file={.table=t,.fd=-1};
    file.fd=vfs_open_claim(t,path,VFS_READ,VFS_DENY_WRITE,0,2,0);
    int e=file.fd<0 ? file.fd : 0;
    uint8_t header[512]; size_t got=0;
    if (!e) e=vfs_read(t,file.fd,header,512,&got);
    if (!e && got!=512) e=-FS_EIO;
    if (!e) {
        save->sectors=fs_rd32(header+20);
        struct dos_save_io io; dos_save_file_io(&file,&io);
        e=dos_save_open(save,&io,id,size);
        if (e==DOS_SAVE_MISMATCH) e=-FS_EIO;
    }
    dos_save_release(save); fs_contig_free(save,sizeof(*save));
    if (file.fd>=0) { int ce=vfs_close(t,file.fd); if (!e) e=ce; }
    return e;
}
int dos_save_store_choose(struct vfs_table *t,const char *root,const struct ciuki_dosvm_save_version *v,
                          dos_save_base_verify verify,void *arg)
{
    if (save_root_valid(root) || !version_name(v->archive,v->game) || !save_sha_valid(v->base) || !verify) return -FS_EINVAL;
    char path[DOS_SAVE_PATH]; save_format(path,sizeof(path),"%s\\%s",root,v->archive);
    struct fat_entry entry; int e=vfs_stat(t,path,&entry); if (e) return e;
    if ((entry.attr&FAT_ATTR_DIR) || entry.size!=v->bytes || entry.times.write_date!=v->write_date || entry.times.write_time!=v->write_time) return -FS_EINVAL;
    struct dos_save_identity id; e=save_identity(t,path,&id); if (e) return e;
    if (id.game!=v->game || id.kernel!=CIUKI_DOSVM_UNIFIED || memcmp(id.base,v->base,65)) return -FS_EINVAL;
    e=version_chain(t,path,&id,entry.size); if (e) return e;
    e=verify(arg,id.base); if (e) return e;
    /* All validation precedes mutation. The caller's maintenance reservation
     * excludes a title CREATE. Displaced data and Reset barriers become BAK. */
    char pattern[DOS_SAVE_PATH]; save_pattern(pattern,root,v->game);
    for (unsigned budget=0;budget<4096;budget++) {
        struct vfs_find find; e=vfs_find_first(t,pattern,0,&find,&entry);
        if (e==-FS_ENOENT) {
            e=dos_save_store_restore(t,root,&id,path,0); if (e) return e;
            char active[DOS_SAVE_PATH],pin[DOS_SAVE_PATH];
            save_format(active,sizeof(active),"%s\\G%uK%u%s.COW",root,id.game,id.kernel,id.base);
            if (!save_pin_path(active,pin)) return -FS_EINVAL;
            int fd=vfs_open(t,pin,VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_ALL,0);
            if (fd<0) return fd;
            e=vfs_commit(t,fd); int ce=vfs_close(t,fd); return e ? e : ce;
        }
        if (e) return e;
        if (strlen(entry.name)>=DOS_SAVE_PATH-1-strlen(root)) return -FS_ENAMETOOLONG;
        char current[DOS_SAVE_PATH]; save_format(current,sizeof(current),"%s\\%s",root,entry.name);
        e=save_archive(t,root,current,v->game); if (e) return e;
    }
    return -FS_ELOOP;
}
