#include "../boot_buffers_fixture.h"
/* IS5 destination/copy contract over production Win32/native/FAT/cache.
 * Authored fixtures only; no installer or game payload.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
#include <ciuki/blkpart.h>
#include <time.h>
#include "../../../apps/desktop/shell_link.h"
/* One physical device with two offset FAT32 partitions. Backing sectors
 * come from independent fake disks; no full disk/image copy is made. */
static struct blkdev physical;
static struct blkpart partitions[2];
static int partition_io(uint64_t lba,uint32_t count,void *data,bool write) {
    CHECK(lba>=2048); lba-=2048;
    unsigned i=lba>=disk[0].dev.capacity ? 1 : 0;
    if (i) lba-=disk[0].dev.capacity;
    CHECK(lba<disk[i].dev.capacity && count<=disk[i].dev.capacity-lba);
    return write ? disk[i].dev.write(&disk[i].dev,lba,count,data) : disk[i].dev.read(&disk[i].dev,lba,count,data);
}
static int physical_read(struct blkdev *dev,uint64_t lba,uint32_t n,void *data) {
    (void)dev; return partition_io(lba,n,data,false);
}
static int physical_write(struct blkdev *dev,uint64_t lba,uint32_t n,const void *data) {
    (void)dev; return partition_io(lba,n,(void *)data,true);
}
static int physical_flush(struct blkdev *dev) {
    (void)dev;
    int e=disk[0].dev.flush(&disk[0].dev); return e ? e : disk[1].dev.flush(&disk[1].dev);
}
static void refresh_partition(void *ctx,struct blkdev *dev) {
    (void)ctx;
    for (unsigned i=0;i<2;i++) if (dev==&partitions[i].block) (void)blkpart_device(&partitions[i]);
}
static bool partition_current(void *ctx,struct blkdev *dev) {
    (void)ctx;
    return !physical.quarantined && dev->media_generation==physical.media_generation;
}
static uint32_t barriers, transactions, lookups;
void cache_barrier_observer(uint32_t ms,uint64_t bytes,int error) {
    (void)ms; (void)bytes; (void)error; barriers++;
}
void w32_cost_observer(const char *line) {
    if (!strstr(line,"-cost-cache ")) return;
    const char *p=strstr(line," lookups="); CHECK(p); lookups+=(uint32_t)strtoul(p+9,0,10);
    p=strstr(line," tx="); CHECK(p); transactions+=(uint32_t)strtoul(p+4,0,10);
}
static struct ciuki_w32_file_args request(const char *name,struct ciuki_w32_file_args a) {
    if (name) { put_path(USER,name); a.path=USER; }
    CHECK(!w32_file_call(client_thread,&a)); return a;
}
static void fullpath(const char *name,unsigned flags,const char *expected) {
    struct ciuki_w32_file_args a=request(name,(struct ciuki_w32_file_args){.action=W32_F_FULLPATH,
        .flags=flags,.buffer=USER2,.bytes=FS_PATH_BYTES});
    char text[FS_PATH_BYTES]; CHECK(!a.error && !ua_read(client->memory,text,USER2,a.result));
    CHECK(!strcmp(text,expected));
}
static void destination(char drive) {
    char top[80],nested[100],missing[100],alias[100];
    snprintf(top,sizeof(top),"%c:\\Giochi lunghi",drive);
    snprintf(nested,sizeof(nested),"%s\\Half-Life",top);
    snprintf(missing,sizeof(missing),"%c:\\MISSING\\Half-Life",drive);
    CHECK(path_request(missing,W32_F_MKDIR)==3);
    CHECK(!path_request(top,W32_F_MKDIR));
    CHECK(!path_request(nested,W32_F_MKDIR));
    CHECK(path_request(nested,W32_F_MKDIR)==183);
    CHECK(!path_request(nested,W32_F_CHDIR));
    snprintf(alias,sizeof(alias),"%c:\\GIOCHI~1\\HALF-L~1",drive);
    fullpath(nested,1,alias);
    CHECK(!path_request(alias,W32_F_CHDIR));
    fullpath(".",2,nested);
    CHECK(path_request(missing,W32_F_CHDIR)==3);
    /* A typed non-existent destination must not report space successfully. */
    struct ciuki_w32_file_args a=request(missing,(struct ciuki_w32_file_args){.action=W32_F_DISK,
        .flags=W32_DISK_DIRECTORY,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_disk_info)});
    CHECK(a.error==3);
    a=request(nested,(struct ciuki_w32_file_args){.action=W32_F_DISK,.flags=W32_DISK_DIRECTORY,
        .buffer=USER2,.bytes=sizeof(struct ciuki_w32_disk_info)});
    struct ciuki_w32_disk_info info;
    CHECK(!a.error && !ua_read(client->memory,&info,USER2,sizeof(info)));
    CHECK((info.drives&0x14)==0x14 && info.type==3 && !strcmp(info.filesystem,"FAT32"));
    struct fat_volume *vol=&volumes[drive=='C' ? 0 : 1];
    CHECK(info.cluster_bytes==vol->spc*512u && info.sector_bytes==512);
    CHECK((((uint64_t)info.free_high<<32)|info.free_low)==(uint64_t)vol->free_clusters*info.cluster_bytes);
    CHECK((((uint64_t)info.total_high<<32)|info.total_low)==(uint64_t)vol->clusters*info.cluster_bytes);
    char root[4]={drive,':','\\',0};
    CHECK(!path_request(root,W32_F_CHDIR));
    a=request(0,(struct ciuki_w32_file_args){.action=W32_F_DISK,.buffer=USER2,.bytes=sizeof(info)});
    CHECK(!a.error && !ua_read(client->memory,&info,USER2,sizeof(info)) && info.serial==vol->volume_serial);
}
static void copy_loop(uint32_t user,char drive) {
    uint8_t data[4096]; memset(data,drive,sizeof(data));
    CHECK(!ua_write(client->memory,user,data,sizeof(data)));
    for (unsigned file=0;file<8;file++) {
        /* File 1 retains a real LFN for the raw LFN/SFN invalidation below;
         * exact uppercase 8.3 names intentionally have none on Windows 98. */
        char name[128]; snprintf(name,sizeof(name),file==1 ? "%c:\\Giochi lunghi\\Half-Life\\file%u.dat" :
                                "%c:\\Giochi lunghi\\Half-Life\\FILE%u.DAT",drive,file);
        struct ciuki_w32_file_args a=open_request(name,0xc0000000u,3,1); CHECK(!a.error);
        uint32_t h=a.result;
        transactions=lookups=barriers=0;
        uint32_t before=fs_now_ms();
        for (unsigned i=0;i<16;i++) {
            a=request(0,(struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=h,.buffer=user,.bytes=sizeof(data)});
            CHECK(!a.error && a.result==sizeof(data));
        }
        /* Ordinary small writes acknowledge acceptance; no per-write barrier. */
        CHECK(!barriers && transactions==16);
        printf("IS5COPY drive=%c file=%u bytes=65536 cache_lookups=%u fat_tx=%u write_barriers=%u elapsed_ms=%u\n",
            drive,file,lookups,transactions,barriers,fs_now_ms()-before);
        a=request(0,(struct ciuki_w32_file_args){.action=W32_F_FLUSH,.handle=h}); CHECK(!a.error);
        a=request(0,(struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h}); CHECK(!a.error);
        for (unsigned i=0;i<16;i++) {
            a=request(0,(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=sizeof(data)});
            CHECK(!a.error && a.result==sizeof(data));
            uint8_t actual[4096]; CHECK(!ua_read(client->memory,actual,user,sizeof(actual)) && !memcmp(actual,data,sizeof(data)));
        }
        close_handle(h);
        /* Repeat the same destination probes; cache hits still reauthorize. */
        char parent[80]; snprintf(parent,sizeof(parent),"%c:\\Giochi lunghi\\Half-Life",drive);
        CHECK(path_request(parent,W32_F_MKDIR)==183);
        transactions=lookups=0;
        CHECK(path_request(parent,W32_F_MKDIR)==183);
        CHECK(!transactions && !lookups);
    }
}
/* fx-dllcache2: the image search's negative rows (posixpath.c) over the
 * production FAT/VFS/px path. A probe is file_image_key_as, the kernel
 * loader's W32_LDR_HEADERS and exec-open resolution, as the client. */
static int image_probe(const char *path) {
    struct file_image_key key;
    return file_image_key_as(client->cwd, client->subject, path, &key);
}
static void create_file(const char *path) {
    struct ciuki_w32_file_args a=open_request(path,0xc0000000u,3,1); CHECK(!a.error); close_handle(a.result);
}
static void negative_probes(uint32_t user) {
    const char *dll="/Giochi lunghi/Half-Life/NOPE.DLL", *win="C:\\Giochi lunghi\\Half-Life\\NOPE.DLL";
    struct px_negative_stats base=px_negative_stats;
    CHECK(image_probe(dll)==-ENOENT && px_negative_stats.stores==base.stores+1 && px_negative_stats.hits==base.hits);
    CHECK(image_probe(dll)==-ENOENT && px_negative_stats.hits==base.hits+1);
    CHECK(image_probe("/Giochi lunghi/Half-Life/nope.dll")==-ENOENT && px_negative_stats.hits==base.hits+2);
    /* Only image probes use rows; an ordinary resolution looks up and stores none. */
    struct px_path r; vfs_lock(&vfs,0);
    CHECK(px_resolve_locked(space,space->root,dll,false,&r)==-ENOENT); vfs_unlock(&vfs);
    CHECK(px_negative_stats.hits==base.hits+2 && px_negative_stats.stores==base.stores+1);
    /* Created: its directory's generation moved, the probe finds it. */
    create_file(win);
    CHECK(image_probe(dll)!=-ENOENT);
    /* Removed: missing again (a new row), then a hit. */
    CHECK(!path_request(win,W32_F_DELETE));
    base=px_negative_stats;
    CHECK(image_probe(dll)==-ENOENT && px_negative_stats.stores==base.stores+1);
    CHECK(image_probe(dll)==-ENOENT && px_negative_stats.hits==base.hits+1);
    /* A create and a write in another directory leave this row valid. */
    create_file("C:\\NEGOTHER.TXT");
    struct ciuki_w32_file_args a=open_request("C:\\NEGOTHER.TXT",0xc0000000u,3,3); CHECK(!a.error);
    struct ciuki_w32_file_args w=request(0,(struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=a.result,.buffer=user,.bytes=512});
    CHECK(!w.error && w.result==512); close_handle(a.result);
    CHECK(image_probe(dll)==-ENOENT && px_negative_stats.hits==base.hits+2);
    /* Renamed in under that name: found. */
    create_file("C:\\Giochi lunghi\\MOVEME.DLL");
    put_path(USER,"C:\\Giochi lunghi\\MOVEME.DLL"); put_path(USER+512,win);
    struct ciuki_w32_file_args move={.action=W32_F_MOVE,.path=USER,.path2=USER+512};
    CHECK(!w32_file_call(client_thread,&move) && !move.error);
    CHECK(image_probe(dll)!=-ENOENT);
    CHECK(!path_request(win,W32_F_DELETE));
    /* A namespace change in flight (the drive's writer turn held): rows are
     * neither used nor taken. */
    CHECK(image_probe(dll)==-ENOENT);
    base=px_negative_stats;
    vfs_lock(&vfs,0); vfs.turn_owner[2]=1; vfs.turn_depth[2]=1; vfs_unlock(&vfs);
    CHECK(image_probe(dll)==-ENOENT && px_negative_stats.hits==base.hits && px_negative_stats.stores==base.stores);
    vfs_lock(&vfs,0); vfs.turn_owner[2]=0; vfs.turn_depth[2]=0; vfs_unlock(&vfs);
    CHECK(image_probe(dll)==-ENOENT && px_negative_stats.hits==base.hits+1);
    /* A re-published namespace (lookup epoch) retires every row. */
    vfs_lock(&vfs,0); vfs_lookup_changed_locked(&vfs); vfs_unlock(&vfs);
    base=px_negative_stats;
    CHECK(image_probe(dll)==-ENOENT && px_negative_stats.hits==base.hits && px_negative_stats.stores==base.stores+1);
    /* The FAT32 root (spelled 0 or its cluster) and the second volume. */
    base=px_negative_stats;
    CHECK(image_probe("/NEGROOT.DLL")==-ENOENT && image_probe("/NEGROOT.DLL")==-ENOENT);
    CHECK(px_negative_stats.stores==base.stores+1 && px_negative_stats.hits==base.hits+1);
    create_file("C:\\NEGROOT.DLL");
    CHECK(image_probe("/NEGROOT.DLL")!=-ENOENT);
    CHECK(!path_request("C:\\NEGROOT.DLL",W32_F_DELETE) && !path_request("C:\\NEGOTHER.TXT",W32_F_DELETE));
    CHECK(image_probe("/mnt/E/Giochi lunghi/Half-Life/NOPE.DLL")==-ENOENT);
    CHECK(image_probe("/mnt/E/Giochi lunghi/Half-Life/NOPE.DLL")==-ENOENT);
    create_file("E:\\Giochi lunghi\\Half-Life\\NOPE.DLL");
    CHECK(image_probe("/mnt/E/Giochi lunghi/Half-Life/NOPE.DLL")!=-ENOENT);
    CHECK(!path_request("E:\\Giochi lunghi\\Half-Life\\NOPE.DLL",W32_F_DELETE));
    printf("PASS fx-dllcache2 image search negative rows: hits=%llu stores=%llu, created/renamed-in/removed per directory generation, in-flight turn and epoch fenced, root and second volume\n",
        (unsigned long long)px_negative_stats.hits,(unsigned long long)px_negative_stats.stores);
}
/* fx-hlacc3: the image cache's in-use answer (win32/imagecache.c
 * w32_image_entry_mapped) stands in here for a process mapping the file:
 * the locations of the "mapped" files, as the loader records them. */
static struct { const void *vfs,*volume; uint32_t parent,index,first; } mapped_images[4];
static unsigned mapped_count;
/* The production rule (imagecache.c, kernel_core_test): the first cluster
 * names a non-empty file on its volume, so a rename keeps it mapped. */
bool w32_image_entry_mapped(const void *v,const void *volume,uint32_t parent,uint32_t index,uint32_t first) {
    for (unsigned i=0;i<mapped_count;i++)
        if (mapped_images[i].vfs==v && mapped_images[i].volume==volume && mapped_images[i].first==first &&
            (first || (mapped_images[i].parent==parent && mapped_images[i].index==index))) return true;
    return false;
}
static void map_image(const char *native) {
    struct px_path r; vfs_lock(&vfs,0);
    CHECK(!px_resolve_locked(space,space->root,native,false,&r) && r.node->kind==PX_FILE);
    mapped_images[mapped_count++]=(__typeof__(mapped_images[0])){&vfs,r.node->volume,r.node->entry.parent,
        r.node->entry.index,r.node->entry.first};
    vfs_unlock(&vfs);
}
static void write_file(uint32_t user,const char *path,const char *bytes) {
    struct ciuki_w32_file_args a=open_request(path,0x40000000u,7,2); CHECK(!a.error);
    CHECK(!ua_write(client->memory,user,bytes,strlen(bytes)));
    struct ciuki_w32_file_args w=request(0,(struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=a.result,.buffer=user,.bytes=(uint32_t)strlen(bytes)});
    CHECK(!w.error && w.result==strlen(bytes)); close_handle(a.result);
}
/* fx-hlacc3 (acc-hl c68b3d46): the Half-Life CD's 16-bit SETUP.EXE starts
 * the IS5 engine from TEMP and its deleter _ISDEL.EXE, which deletes the
 * _delis43.ini files in order: main (the engine), alt0 (ZDataI51.dll),
 * alt1 (_WUTL951.DLL), going on to the next only after a delete succeeded
 * and retrying while it fails (Win16 host trace of the original stub). On
 * Windows 98 the running engine cannot be deleted, so the support DLLs stay
 * until the engine exits. CiukiOS deleted the running engine at once, then
 * both DLLs; the engine found no _WUTL951.DLL at its start (FindFirstFile
 * error 2), never loaded its Wgrp95 shell-link functions and created no
 * Start-menu folder or shortcut. A mapped EXE or DLL now refuses delete,
 * rename and write opens through every frontend (Win32, native, DOS/Win16
 * legacy table); reads stay allowed. */
static void running_image_in_use(uint32_t user) {
    CHECK(!path_request("C:\\IS5TEMP",W32_F_MKDIR));
    const char *engine="C:\\IS5TEMP\\_INS5176._MP",*zdata="C:\\IS5TEMP\\ZDataI51.dll",*wutl="C:\\IS5TEMP\\_WUTL951.DLL";
    write_file(user,engine,"MZ engine"); write_file(user,zdata,"MZ zdata"); write_file(user,wutl,"MZ wutl");
    /* The engine runs and has loaded ZDataI51.dll; _WUTL951.DLL is not loaded yet. */
    map_image("/IS5TEMP/_INS5176._MP"); map_image("/IS5TEMP/ZDataI51.dll");
    /* Round 3 (lead decision, the NT FAT driver fastfat): DeleteFile of a
     * running image ERROR_ACCESS_DENIED (FatSetDispositionInfo,
     * STATUS_CANNOT_DELETE), an open for writing ERROR_SHARING_VIOLATION
     * (FatOpenExistingFcb), with FILE_FLAG_DELETE_ON_CLOSE ERROR_ACCESS_DENIED,
     * and a rename of the image itself allowed (FatSetRenameInfo refuses
     * only a mapped target being replaced). */
    CHECK(path_request(engine,W32_F_DELETE)==5);
    CHECK(path_request(zdata,W32_F_DELETE)==5);
    CHECK(open_request(engine,0x40000000u,7,3).error==32);
    CHECK(open_request(engine,0x40000000u,7,5).error==32); /* TRUNCATE_EXISTING */
    CHECK(open_request(engine,0xc0000000u,7,4).error==32); /* OPEN_ALWAYS, read/write */
    CHECK(open_request(engine,0x00010000u,7,3).error==32); /* DELETE access */
    put_path(USER,engine);
    struct ciuki_w32_file_args doomed={.action=W32_F_OPEN,.path=USER,.access=0x80000000u,.share=7,.disposition=3,
        .flags=0x04000000u}; /* FILE_FLAG_DELETE_ON_CLOSE */
    CHECK(!w32_file_call(client_thread,&doomed) && doomed.error==5);
    /* MoveFile of the running engine succeeds; the renamed file is still the
     * running image (its data did not move): delete and write stay refused
     * under the new name, and it can be renamed back. */
    put_path(USER,engine); put_path(USER+512,"C:\\IS5TEMP\\OLD._MP");
    struct ciuki_w32_file_args move={.action=W32_F_MOVE,.path=USER,.path2=USER+512};
    CHECK(!w32_file_call(client_thread,&move) && !move.error);
    CHECK(path_request("C:\\IS5TEMP\\OLD._MP",W32_F_DELETE)==5);
    CHECK(open_request("C:\\IS5TEMP\\OLD._MP",0x40000000u,7,3).error==32);
    put_path(USER,"C:\\IS5TEMP\\OLD._MP"); put_path(USER+512,engine);
    struct ciuki_w32_file_args back={.action=W32_F_MOVE,.path=USER,.path2=USER+512};
    CHECK(!w32_file_call(client_thread,&back) && !back.error);
    /* Reading the running image (its own resources, a checksum) stays allowed. */
    struct ciuki_w32_file_args reader=open_request(engine,0x80000000u,7,3); CHECK(!reader.error); close_handle(reader.result);
    /* The deleter's path: the shared DOS file personality (legacy table):
     * delete access denied (DOS 5), write open sharing violation (DOS 32),
     * rename of the image itself allowed. */
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
    CHECK(vfs_delete(&t,"C:/IS5TEMP/_INS5176._MP")==-FS_EACCES);
    CHECK(vfs_open(&t,"C:/IS5TEMP/_INS5176._MP",VFS_WRITE,VFS_DENY_NONE,0)==-FS_EBUSY);
    CHECK(!vfs_rename(&t,"C:/IS5TEMP/_INS5176._MP","C:/IS5TEMP/OLDER._MP"));
    CHECK(vfs_delete(&t,"C:/IS5TEMP/OLDER._MP")==-FS_EACCES);
    CHECK(!vfs_rename(&t,"C:/IS5TEMP/OLDER._MP","C:/IS5TEMP/_INS5176._MP"));
    int h=vfs_open(&t,"C:/IS5TEMP/_INS5176._MP",VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0 && !vfs_close(&t,h));
    CHECK(vfs_delete(&t,"C:/IS5TEMP/ZDataI51.dll")==-FS_EACCES);
    /* _ISDEL's order: main still refused, so alt1 is never reached; it is
     * still there when the engine's start looks for it. */
    struct ciuki_w32_file_args found=request(wutl,(struct ciuki_w32_file_args){.action=W32_F_STAT,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    CHECK(!found.error);
    /* The native namespace: unlink refused; a rename of the image itself
     * allowed; a rename that would replace the mapped image refused. */
    vfs_lock(&vfs,0);
    CHECK(px_remove_locked(space,client->cwd,"/IS5TEMP/_INS5176._MP",false)==-EACCES);
    CHECK(!px_rename_locked(space,client->cwd,"/IS5TEMP/_INS5176._MP","/IS5TEMP/NATIVE._MP"));
    CHECK(!px_rename_locked(space,client->cwd,"/IS5TEMP/NATIVE._MP","/IS5TEMP/_INS5176._MP"));
    vfs_unlock(&vfs);
    write_file(user,"C:\\IS5TEMP\\NEWENG._MP","MZ new engine");
    vfs_lock(&vfs,0);
    CHECK(px_rename_locked(space,client->cwd,"/IS5TEMP/NEWENG._MP","/IS5TEMP/_INS5176._MP")==-EACCES);
    vfs_unlock(&vfs);
    CHECK(!path_request("C:\\IS5TEMP\\NEWENG._MP",W32_F_DELETE));
    /* A real share-mode conflict on a file that is not mapped stays
     * ERROR_SHARING_VIOLATION: a reader that shares reading only. */
    struct ciuki_w32_file_args holder=open_request(wutl,0x80000000u,1,3); CHECK(!holder.error);
    CHECK(open_request(wutl,0x40000000u,7,3).error==32);
    CHECK(path_request(wutl,W32_F_DELETE)==32);
    put_path(USER,wutl); put_path(USER+512,"C:\\IS5TEMP\\OLD.DLL");
    struct ciuki_w32_file_args held_move={.action=W32_F_MOVE,.path=USER,.path2=USER+512};
    CHECK(!w32_file_call(client_thread,&held_move) && held_move.error==32);
    close_handle(holder.result);
    /* A file that is not mapped and not held is unaffected. */
    CHECK(!path_request(wutl,W32_F_DELETE));
    /* The engine exits (its views go): the deleter's deletes succeed. */
    mapped_count=0;
    CHECK(!vfs_delete(&t,"C:/IS5TEMP/_INS5176._MP") && !vfs_delete(&t,"C:/IS5TEMP/ZDataI51.dll"));
    vfs_table_destroy(&t);
    CHECK(!path_request("C:\\IS5TEMP",W32_F_RMDIR));
    puts("PASS fx-hlacc3 running IS5 engine and loaded DLL (fastfat codes): delete refused (Win32 5, DOS 5, native EACCES), write open refused (Win32 32, DOS 32, native EACCES), delete-on-close 5, rename of the image allowed and tracked, replacing it refused, read allowed, support DLL kept until the engine exits");
}
/* fx-hlacc3 round 3: the file half of the 1998 Half-Life launcher's CD
 * check (hl.exe, read locally, never copied), on an authored Joliet disc as
 * D: through the production ISO 9660 driver and Win32 frontend. For every
 * drive of GetLogicalDriveStrings with GetDriveType DRIVE_CDROM it needs
 * GetDiskFreeSpace with 0 free clusters and enough total bytes, a failing
 * CreateFile("<root>\n5.tmp", GENERIC_WRITE, FILE_SHARE_READ, CREATE_ALWAYS)
 * (a writable "CD" is refused), and for each listed file a successful
 * CreateFile(GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, FILE_FLAG_OVERLAPPED
 * | FILE_FLAG_NO_BUFFERING | FILE_ATTRIBUTE_READONLY) of a lower-case path
 * such as "directx\d3drm.dll" whose GetFileSize equals the expected size.
 * Windows 98 CDFS answers each of these so (case-insensitive names, no
 * free space, a read-only medium). */
static FILE *cd_file;
static int cd_read(struct blkdev *d,uint64_t lba,uint32_t n,void *b) {
    int e=blkdev_range(d,lba,n); if (e) return e;
    return fseek(cd_file,(long)(lba*d->sector_size),SEEK_SET) || fread(b,d->sector_size,n,cd_file)!=n ? -FS_EIO : 0;
}
static int cd_write(struct blkdev *d,uint64_t l,uint32_t n,const void *b) { (void)d;(void)l;(void)n;(void)b; return -FS_EROFS; }
static int cd_flush(struct blkdev *d) { (void)d; return -FS_EROFS; }
/* fx-scrun: Storm's SFileOpenArchive of a disc archive on the production
 * ISO 9660 path (tests/host/fs/is5hl.py starcraft_style_archive): CreateFile
 * (GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, no flags), GetFileSize, a
 * SetFilePointer + ReadFile(32) every 512 bytes until the header whose archive
 * size is the file size minus its offset, then the tables at the end of the
 * file, which ends inside a 2048-byte sector, and the archived file. Every
 * CD file answers GetFileInformationByHandle with GetVolumeInformation's
 * serial, a nonzero file index of its own and FILE_ATTRIBUTE_READONLY. */
static void starcraft_cd_archive(const struct ciuki_w32_disk_info *volume) {
    /* Windows 95/98's serial: byte-lane sums over the highest-type volume
     * descriptor (this authored disc: its Joliet SVD), lane 3 on top. */
    uint8_t best[2048], descriptor[2048], best_type=0;
    for (unsigned lba=16;lba<32;lba++) {
        CHECK(!fseek(cd_file,(long)lba*2048,SEEK_SET) && fread(descriptor,2048,1,cd_file)==1);
        if (memcmp(descriptor+1,"CD001",5)) continue;
        if (descriptor[0]==255) break;
        if (descriptor[0]>best_type) { best_type=descriptor[0]; memcpy(best,descriptor,2048); }
    }
    uint8_t sum[4]={0,0,0,0};
    for (unsigned j=0;j<2048;j+=4) for (unsigned k=0;k<4;k++) sum[k]=(uint8_t)(sum[k]+best[j+k]);
    CHECK(best_type==2 && volume->serial==((uint32_t)sum[3]<<24|(uint32_t)sum[2]<<16|(uint32_t)sum[1]<<8|sum[0]));
    put_path(USER,"D:\\install.exe");
    struct ciuki_w32_file_args a={.action=W32_F_OPEN,.path=USER,.access=0x80000000u,.share=1,.disposition=3};
    CHECK(!w32_file_call(client_thread,&a) && !a.error && a.result);
    if (a.error) return;
    uint32_t h=a.result;
    struct ciuki_w32_file_args st=request(0,(struct ciuki_w32_file_args){.action=W32_F_STAT,.handle=h,
        .flags=W32_STAT_INFORMATION,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    struct ciuki_w32_file_info f; CHECK(!st.error && !ua_read(client->memory,&f,USER2,sizeof(f)));
    uint32_t size=f.size_low;
    CHECK(!f.size_high && size==0x40000u+32u+33u+32u && size%2048);
    CHECK(f.volume_serial==volume->serial && f.volume_serial && f.file_id && (f.attributes&1) && !(f.attributes&16));
    uint64_t install_id=f.file_id;
    uint32_t offset=0,reads=0; uint8_t header[32]; bool found=false;
    for (;;) {
        struct ciuki_w32_file_args s=request(0,(struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h,.low=offset});
        CHECK(!s.error && s.low==offset);
        struct ciuki_w32_file_args r=request(0,(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=USER2,.bytes=32});
        if (r.error || r.result!=32) break;
        reads++; CHECK(!ua_read(client->memory,header,USER2,32));
        uint32_t magic,hsize,asize; memcpy(&magic,header,4); memcpy(&hsize,header+4,4); memcpy(&asize,header+8,4);
        if (magic==0x1a51504du && hsize>=32 && asize==size-offset) { found=true; break; }
        offset+=0x200;
    }
    CHECK(found && offset==0x40000u && reads==0x40000u/0x200u+1u);
    uint32_t block_at; memcpy(&block_at,header+20,4);
    struct ciuki_w32_file_args s=request(0,(struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h,.low=offset+block_at});
    struct ciuki_w32_file_args r=request(0,(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=USER2,.bytes=64});
    uint32_t block[4]; CHECK(!s.error && !r.error && r.result==16 && !ua_read(client->memory,block,USER2,16));
    CHECK(block[0]==32 && block[1]==33 && block[3]==0x80000000u);
    s=request(0,(struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h,.low=offset+block[0]});
    r=request(0,(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=USER2,.bytes=block[1]});
    char text[40]={0}; CHECK(!r.error && r.result==33 && !ua_read(client->memory,text,USER2,33));
    CHECK(!strcmp(text,"CiukiOS fx-scrun CD archive probe"));
    close_handle(h);
    put_path(USER,"D:\\valve.ico");
    a=(struct ciuki_w32_file_args){.action=W32_F_OPEN,.path=USER,.access=0x80000000u,.share=1,.disposition=3};
    CHECK(!w32_file_call(client_thread,&a) && !a.error && a.result);
    st=request(0,(struct ciuki_w32_file_args){.action=W32_F_STAT,.handle=a.result,.buffer=USER2,.bytes=sizeof(f)});
    CHECK(!st.error && !ua_read(client->memory,&f,USER2,sizeof(f)));
    CHECK(f.volume_serial==volume->serial && f.file_id && f.file_id!=install_id);
    close_handle(a.result);
    puts("PASS fx-scrun Storm archive open on ISO 9660: header search to 256 KiB, tables in the last partial sector, "
         "handle information with the volume serial (Windows 9x descriptor checksum), own file index, read-only");
}
static void halflife_cd_check(const char *iso) {
    cd_file=fopen(iso,"rb"); CHECK(cd_file); if (!cd_file) return;
    fseek(cd_file,0,SEEK_END); long bytes=ftell(cd_file);
    static struct blkdev dev; static struct fs_ro_volume cd;
    dev=(struct blkdev){.read=cd_read,.write=cd_write,.flush=cd_flush,.sector_size=2048,
        .capacity=(uint64_t)bytes/2048,.media_generation=1};
    CHECK(!fs_ro_mount(&cd,&iso9660_ops,&cache,&dev,0,dev.capacity));
    CHECK(!vfs_attach_ro(&vfs,3,&cd));
    struct ciuki_w32_disk_info info;
    CHECK(!disk_request(0,&info) && (info.drives&(1u<<3)));
    CHECK(!disk_request("D:\\",&info) && info.type==5 && !strcmp(info.filesystem,"CDFS"));
    CHECK(!info.free_low && !info.free_high);
    uint64_t total=(uint64_t)info.total_high<<32|info.total_low;
    CHECK(total==(uint64_t)bytes && info.sector_bytes==2048 && info.cluster_bytes==2048);
    /* The writable-medium probe must fail. */
    struct ciuki_w32_file_args probe=open_request("D:\\n5.tmp",0x40000000u,1,2);
    CHECK(probe.error); if (!probe.error) close_handle(probe.result);
    /* Listed files: lower-case names of upper/mixed-case disc entries. */
    static const struct { const char *path; uint32_t size; } listed[]={
        {"D:\\valve.ico",4710},{"D:\\directx\\d3drm.dll",9000},{"D:\\media\\previews\\media\\hw.mpg",3000}};
    for (unsigned i=0;i<sizeof(listed)/sizeof(listed[0]);i++) {
        put_path(USER,listed[i].path);
        struct ciuki_w32_file_args a={.action=W32_F_OPEN,.path=USER,.access=0x80000000u,.share=1,.disposition=3,
            .flags=0x60000001u};
        CHECK(!w32_file_call(client_thread,&a) && !a.error);
        if (a.error) continue;
        struct ciuki_w32_file_args st=request(0,(struct ciuki_w32_file_args){.action=W32_F_STAT,.handle=a.result,
            .buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
        struct ciuki_w32_file_info f; CHECK(!st.error && !ua_read(client->memory,&f,USER2,sizeof(f)));
        CHECK(f.size_low==listed[i].size && !f.size_high);
        close_handle(a.result);
    }
    starcraft_cd_archive(&info);
    CHECK(!vfs_detach(&vfs,3)); fclose(cd_file); cd_file=0;
    puts("PASS fx-hlacc3 Half-Life launcher CD check, file half: DRIVE_CDROM, CDFS, 0 free, total bytes, write probe refused, lower-case listed paths open with OVERLAPPED|NO_BUFFERING|READONLY and exact sizes");
}
/* Import real DDE/COM producer bytes, then discard every cached namespace
 * and FAT object before reading them and their long/short targets again. */
static void shortcut_reboot(uint32_t user,const char *directory) {
    const char *folders[]={"E:\\Sierra\\Half-Life","E:\\Sierra Games\\Half-Life"};
    char aliases[2][260];
    CHECK(!path_request("E:\\Sierra",W32_F_MKDIR));
    CHECK(!path_request("E:\\Sierra Games",W32_F_MKDIR));
    CHECK(!path_request("C:\\Links",W32_F_MKDIR));
    for(unsigned k=0;k<2;k++) {
        CHECK(!path_request(folders[k],W32_F_MKDIR));char target[260];snprintf(target,sizeof(target),"%s\\hl.exe",folders[k]);
        struct ciuki_w32_file_args a=open_request(target,0x40000000u,7,2);CHECK(!a.error);
        uint32_t h=a.result;const char marker[]="MZ authored hlfix fixture";
        CHECK(!ua_write(client->memory,user,marker,sizeof(marker)-1));
        a=request(0,(struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=h,.buffer=user,.bytes=sizeof(marker)-1});
        CHECK(!a.error && a.result==sizeof(marker)-1);close_handle(h);
        a=request(target,(struct ciuki_w32_file_args){.action=W32_F_FULLPATH,.flags=1,.buffer=USER2,.bytes=260});
        CHECK(!a.error && !ua_read(client->memory,aliases[k],USER2,a.result));
    }
    for(unsigned i=0;i<4;i++) {
        char input[1400],name[80];snprintf(input,sizeof(input),"%s/Link%u.lnk",directory,i);
        FILE *f=fopen(input,"rb");CHECK(f);uint8_t bytes[4096];size_t n=fread(bytes,1,sizeof(bytes),f);CHECK(!ferror(f) && !fclose(f));
        struct desk_launch_record r;CHECK(desk_link_decode(bytes,(unsigned)n,&r));
        snprintf(name,sizeof(name),"C:\\Links\\Link%u.lnk",i);
        struct ciuki_w32_file_args a=open_request(name,0x40000000u,7,2);CHECK(!a.error);uint32_t h=a.result;
        CHECK(!ua_write(client->memory,user,bytes,n));
        a=request(0,(struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=h,.buffer=user,.bytes=n});CHECK(!a.error && a.result==n);close_handle(h);
    }
    struct w32_process *state=client->w32;
    for(unsigned d=0;d<26;d++)if(state->drive_cwd[d]){px_release(state->drive_cwd[d]);state->drive_cwd[d]=0;}
    px_release(client->cwd);client->cwd=0;
    CHECK(!vfs_detach(&vfs,2) && !vfs_detach(&vfs,4));vfs_destroy(&vfs);cache_destroy(&cache);
    memset(volumes,0,sizeof(volumes));CHECK(!cache_init(&cache,8u*1024u*1024u));vfs_init(&vfs);cache.refresh=refresh_partition;
    /* Reboot reconstructs the same nonblocking partition coherency policy. */
    cache.lookup_current=partition_current;
    for(unsigned i=0;i<2;i++) {
        CHECK(!fat_mount(&volumes[i],&cache,blkpart_device(&partitions[i]),0,partitions[i].block.capacity,true));
        CHECK(!vfs_attach(&vfs,2+i*2,&volumes[i]));
    }
    CHECK(!files_attach(&vfs,&space));client->cwd=space->root;px_retain(client->cwd);
    for(unsigned i=0;i<4;i++) {
        char name[80];snprintf(name,sizeof(name),"C:\\Links\\Link%u.lnk",i);
        struct ciuki_w32_file_args a=open_request(name,0x80000000u,7,3);CHECK(!a.error);uint32_t h=a.result;
        a=request(0,(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=4096});CHECK(!a.error);
        uint8_t bytes[4096];CHECK(!ua_read(client->memory,bytes,user,a.result));close_handle(h);
        struct desk_launch_record r;CHECK(desk_link_decode(bytes,a.result,&r));
        char expected[260];snprintf(expected,sizeof(expected),"%s\\hl.exe",folders[i/2]);CHECK(!strcmp(r.target,expected));
        CHECK(!strcmp(r.directory,folders[i/2]) && !strcmp(r.icon,r.target));
        a=open_request(r.target,0x80000000u,7,3);CHECK(!a.error);close_handle(a.result);
        CHECK(!path_request(r.directory,W32_F_CHDIR));
        char short_path[260];a=request(r.target,(struct ciuki_w32_file_args){.action=W32_F_FULLPATH,.flags=1,.buffer=USER2,.bytes=260});
        CHECK(!a.error && !ua_read(client->memory,short_path,USER2,a.result));
        CHECK(!strcmp(short_path,aliases[i/2]));
        fullpath(short_path,2,r.target);a=open_request(short_path,0x80000000u,7,3);CHECK(!a.error);close_handle(a.result);
        char output[1400];snprintf(output,sizeof(output),"%s/Link%u.lnk",directory,i);FILE *f=fopen(output,"wb");CHECK(f);
        unsigned n=desk_link_encode(&r,bytes,sizeof(bytes));CHECK(n && fwrite(bytes,1,n,f)==n && !fclose(f));
    }
    CHECK(!path_request("C:\\",W32_F_CHDIR));
    puts("PASS fx-hlfix DDE/COM bytes survived cold FAT32/cache/namespace remount; E: long/SFN targets, icon and Start In resolve");
}
int main(int argc,char **argv) {
    CHECK(argc==4 || argc==5); setvbuf(stdout,0,_IONBF,0);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!cache_init(&cache,8u*1024u*1024u)); vfs_init(&vfs);
    for (unsigned i=0;i<2;i++) { CHECK(!fake_open(&disk[i],argv[1+i])); disk[i].undo_enabled=true; }
    physical=(struct blkdev){.read=physical_read,.write=physical_write,.flush=physical_flush,
        .capacity=2048+disk[0].dev.capacity+disk[1].dev.capacity,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
    for (unsigned i=0;i<2;i++) {
        struct partition part={.start=2048+i*disk[0].dev.capacity,.count=disk[i].dev.capacity};
        CHECK(!blkpart_init(&partitions[i],&physical,&part));
        CHECK(!fat_mount(&volumes[i],&cache,blkpart_device(&partitions[i]),0,part.count,true) && volumes[i].type==32);
        CHECK(!vfs_attach(&vfs,2+i*2,&volumes[i]));
    }
    cache.refresh=refresh_partition;
    cache.lookup_current=partition_current;
    CHECK(!files_attach(&vfs,&space));
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    static struct w32_process state; client->w32=&state;
    client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
    struct ciuki_mmap_args map={.size=sizeof(map),.length=4096,.prot=PROT_READ|PROT_WRITE,
        .flags=MAP_PRIVATE|MAP_ANONYMOUS,.fd=-1};
    uint32_t user=(uint32_t)ua_mmap(client->memory,&map); CHECK((int32_t)user>0);
    struct vfs_request req={.deadline=UINT64_MAX,.now=win32_file_now,.pause=win32_file_pause,.site="win32",.operation="is5"};
    struct fs_request_scope scope; fs_request_enter(&scope,&req);
    destination('C'); destination('E');
    CHECK(!path_request("E:\\Giochi lunghi\\Half-Life",W32_F_CHDIR));
    CHECK(!path_request("C:\\Giochi lunghi\\Half-Life",W32_F_CHDIR));
    fullpath("E:",0,"E:\\Giochi lunghi\\Half-Life");
    CHECK(!path_request("E:",W32_F_CHDIR));
    fullpath("C:",0,"C:\\Giochi lunghi\\Half-Life");
    copy_loop(user,'C'); copy_loop(user,'E');
    negative_probes(user);
    running_image_in_use(user);
    halflife_cd_check(argv[3]);
    if(argc==5)shortcut_reboot(user,argv[4]);
    struct ciuki_w32_file_args isolated=open_request("C:\\Giochi lunghi\\Half-Life\\FILE1.DAT",0x80000000u,3,3);
    CHECK(!isolated.error);
    struct ciuki_w32_file_args one=request(0,(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=isolated.result,.buffer=user,.bytes=1});
    uint8_t byte; CHECK(!one.error && one.result==1 && !ua_read(client->memory,&byte,user,1) && byte=='C');
    close_handle(isolated.result);
    /* Removed/reused names and raw invalidation must never hit stale hints. */
    CHECK(!path_request("C:\\Giochi lunghi\\Half-Life\\FILE0.DAT",W32_F_DELETE));
    struct ciuki_w32_file_args gone=request("C:\\Giochi lunghi\\Half-Life\\FILE0.DAT",
        (struct ciuki_w32_file_args){.action=W32_F_STAT,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    CHECK(gone.error==2);
    vfs_lock(&vfs,0); vfs_chain_forget(&vfs,&volumes[0]); vfs_unlock(&vfs);
    transactions=0;
    CHECK(path_request("C:\\Giochi lunghi\\Half-Life",W32_F_MKDIR)==183);
    CHECK(transactions);
    transactions=0;
    CHECK(path_request("C:\\Giochi lunghi\\Half-Life",W32_F_MKDIR)==183 && !transactions);
    cache_invalidate(&cache,blkpart_device(&partitions[0]),false);
    transactions=0;
    CHECK(path_request("C:\\Giochi lunghi\\Half-Life",W32_F_MKDIR)==183 && transactions);
    /* A valid raw LFN/SFN edit also must not re-cache the retained node's old
     * name after resolving the new one. Restore the exact original bytes. */
    struct px_path located; vfs_lock(&vfs,0);
    CHECK(!px_resolve_locked(space,space->root,"/Giochi lunghi/Half-Life/FILE1.DAT",false,&located));
    struct fat_entry raw=located.node->entry; vfs_unlock(&vfs);
    CHECK(raw.lfn_count==1 && raw.index<volumes[0].spc*16u && raw.lfn_index/16u==raw.index/16u);
    uint64_t sector=volumes[0].start+volumes[0].data_sector+(uint64_t)(raw.parent-2)*volumes[0].spc+raw.index/16u;
    uint8_t saved[512],edited[512];
    CHECK(!cache_read(&cache,blkpart_device(&partitions[0]),sector,saved));
    memcpy(edited,saved,512);
    uint8_t *short_entry=edited+(raw.index%16)*32;
    uint8_t *long_entry=edited+(raw.lfn_index%16)*32;
    memcpy(short_entry,"FILEX   DAT",11);
    uint8_t checksum=0;
    for (unsigned i=0;i<11;i++) checksum=(uint8_t)(((checksum&1u)<<7)+(checksum>>1)+short_entry[i]);
    fs_wr16(long_entry+9,'x'); long_entry[13]=checksum;
    CHECK(!cache_write(&cache,blkpart_device(&partitions[0]),sector,edited));
    struct ciuki_w32_file_args renamed=request("C:\\Giochi lunghi\\Half-Life\\FILEX.DAT",
        (struct ciuki_w32_file_args){.action=W32_F_STAT,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    CHECK(!renamed.error);
    struct ciuki_w32_file_args old=request("C:\\Giochi lunghi\\Half-Life\\FILE1.DAT",
        (struct ciuki_w32_file_args){.action=W32_F_STAT,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    CHECK(old.error==2);
    CHECK(!cache_write(&cache,blkpart_device(&partitions[0]),sector,saved));
    /* A hot hint must refresh the partition's parent before trusting its
     * old scalar health flags. Test on a fresh read-only E: session after
     * its normal writable checks: a device fault permanently revokes writes
     * in a writable session, including a later attempt at clean unmount. */
    CHECK(!vfs_detach(&vfs,4));
    CHECK(!fat_mount(&volumes[1],&cache,blkpart_device(&partitions[1]),0,partitions[1].block.capacity,false));
    CHECK(!vfs_attach(&vfs,4,&volumes[1]) && volumes[1].readonly && !volumes[1].writable_session);
    struct ciuki_w32_file_args available=request("E:\\Giochi lunghi\\Half-Life\\FILE1.DAT",
        (struct ciuki_w32_file_args){.action=W32_F_STAT,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    CHECK(!available.error);
    unsigned reads=disk[1].reads;
    physical.quarantined=true;
    struct ciuki_w32_file_args unavailable=request("E:\\Giochi lunghi\\Half-Life\\FILE1.DAT",
        (struct ciuki_w32_file_args){.action=W32_F_STAT,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    CHECK(unavailable.error==1117 && disk[1].reads==reads);
    physical.quarantined=false;
    CHECK(!blkpart_device(&partitions[0])->quarantined && !blkpart_device(&partitions[1])->quarantined);
    puts("PASS IS5 cache hints: raw invalidation and parent quarantine fenced without device reads");
    fs_request_leave(&scope); CHECK(!ua_munmap(client->memory,user,4096));
    for (unsigned d=0;d<26;d++) if (state.drive_cwd[d]) px_release(state.drive_cwd[d]);
    client->w32=0; CHECK(!core_allocations); all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&vfs,2) && !vfs_detach(&vfs,4)); vfs_destroy(&vfs); cache_destroy(&cache);
    /* Leave the actual installed trees for Python's independent fsck;
     * fake_reset would restore the empty formatting baseline first. */
    for (unsigned i=0;i<2;i++) { CHECK(!disk[i].pending_count); fake_close(&disk[i]); }
    CHECK(!pages_used); free(ram);
    puts("PASS IS5 C:/E: FAT32 nested destinations, 8.3 aliases, per-drive cwd, volume identity/space, buffered copy, warm resolution and invalidation");
    return 0;
}
