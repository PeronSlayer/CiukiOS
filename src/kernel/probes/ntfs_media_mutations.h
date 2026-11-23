/* fx-cxf4ntfs: the f4 fixture's writable operations, also driven by host tests.
 * Private to the probe; no ABI. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NTFS_MEDIA_MUTATIONS_H
#define CIUKI_NTFS_MEDIA_MUTATIONS_H
#define NTFS_MEDIA_PAYLOAD "CiukiOS NTFS writable fixture.\n"
static const struct fat_times ntfs_media_times={.create_date=0x5821,.create_time=0x1883,.access_date=0x5822,
                                               .write_date=0x5823,.write_time=0x2084};

static int ntfs_media_close(struct vfs_table *table, int h)
{
    return h < 0 ? h : vfs_close(table,h);
}

static bool ntfs_media_mutations(struct vfs_table *table, unsigned drive,
                                 void (*record)(unsigned,int))
{
    char file[20], renamed[20], deleted[20], directory[20];
    ksnprintf(file,sizeof(file),"%c:/CIUKIRW.TMP",'A'+drive);
    ksnprintf(renamed,sizeof(renamed),"%c:/CIUKIRW.DAT",'A'+drive);
    ksnprintf(deleted,sizeof(deleted),"%c:/CIUKIDEL.TMP",'A'+drive);
    ksnprintf(directory,sizeof(directory),"%c:/CIUKIDIR",'A'+drive);
    int result[13]; size_t done=0;
    int seed=vfs_open(table,file,VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_NONE,0);
    result[0]=seed<0 ? seed : vfs_write(table,seed,"truncate me",11,&done);
    if (!result[0] && done!=11) result[0]=-FS_EIO;
    bool pass=seed<0 || !vfs_close(table,seed);
    int reader=vfs_open(table,file,VFS_READ,VFS_DENY_NONE,0);
    done=0;
    result[11]=reader<0 ? reader : vfs_write(table,reader,"x",1,&done);
    pass &= !done;
    result[12]=reader<0 ? reader : vfs_truncate(table,reader,0);
    if (reader>=0) pass &= !vfs_close(table,reader);
    int h=vfs_open(table,file,VFS_READ|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_NONE,0);
    result[1]=h<0 ? h : ntfs_media_close(table,h);
    h=vfs_open(table,file,VFS_WRITE|VFS_TRUNCATE,VFS_DENY_NONE,0);
    result[2]=h<0 ? h : 0;
    if (h>=0) {
        struct fat_entry st; uint64_t position;
        int e=vfs_handle_stat(table,h,&st,&position);
        if (e || st.size) result[2]=e ? e : -FS_EIO;
    }
    static const char bytes[]=NTFS_MEDIA_PAYLOAD "discard";
    done=0;
    result[3]=h<0 ? h : vfs_write(table,h,bytes,sizeof(bytes)-1,&done);
    if (!result[3] && done!=sizeof(bytes)-1) result[3]=-FS_EIO;
    result[4]=h<0 ? h : vfs_truncate(table,h,sizeof(NTFS_MEDIA_PAYLOAD)-1);
    if (h>=0) pass &= !vfs_close(table,h);
    result[5]=vfs_attrib(table,file,0x22); /* hidden + archive */
    result[6]=vfs_times(table,file,&ntfs_media_times);
    result[7]=vfs_rename(table,file,renamed);
    int e=ntfs_media_close(table,vfs_open(table,deleted,VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_NONE,0));
    result[8]=e ? e : vfs_delete(table,deleted);
    result[9]=vfs_mkdir(table,directory,0);
    result[10]=vfs_rmdir(table,directory);
    for (unsigned i=0; i<13; i++) {
        record(i,result[i]);
        pass &= result[i]==(i==1 ? -FS_EEXIST : i>=11 ? -FS_EACCES : 0);
    }
    return pass;
}
#endif
