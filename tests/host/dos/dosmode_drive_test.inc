/* fx-gap61 DOS-9: the private DOS drive in CiukiDOS mode, on the production
 * save manager, VFS and FAT. EXPORT writes the merged drive and names its
 * physical sectors; a C model of CIUKIDSK.SYS (header runs -> whole-disk
 * sectors, exactly what src/com/ciukidsk.asm reads) mounts that drive
 * after a "reboot" and writes to it as a real-mode program would; ABSORB
 * brings every changed sector back into the same journal.
 * Included by persistent_saves_test.c. SPDX-License-Identifier: GPL-2.0-only */
int dosvm_drive_image(unsigned,struct ciuki_dosvm_drive_image *,const struct dos_identity *);
int dosvm_drive_absorb_pending(const struct dos_identity *,unsigned,bool);
/* The unified recipe's layout: MBR, one FAT16 partition at LBA 63, the
 * image cut after the volume (dos_save_base_layout). */
#define DRIVE_SECTORS (63u+DISK_SECTORS-256u)
static uint8_t drive_header[8*512];
static uint32_t drive_physical(uint32_t file_sector)
{
    /* The driver's own lookup: runs in file order from file sector 0. */
    uint32_t runs=fs_rd32(drive_header+32),at=0;
    for (uint32_t i=0;i<runs;i++) {
        const uint8_t *r=i<32 ? drive_header+128+i*12 : drive_header+512*(1+(i-32)/42)+((i-32)%42)*12;
        uint32_t lba=fs_rd32(r),n=fs_rd32(r+8);
        assert(!fs_rd32(r+4) && n);
        if (file_sector<at+n) return lba+(file_sector-at);
        at+=n;
    }
    assert(!"sector beyond the image runs"); return 0;
}
static int driver_read(struct blkdev *d,uint64_t lba,uint32_t count,void *buf)
{
    int e=blkdev_range(d,lba,count); if (e) return e;
    for (uint32_t i=0;i<count;i++) memcpy((uint8_t *)buf+i*512,system_disk+(size_t)drive_physical(8+(uint32_t)lba+i)*512,512);
    return 0;
}
static int driver_write(struct blkdev *d,uint64_t lba,uint32_t count,const void *buf)
{
    int e=blkdev_range(d,lba,count); if (e) return e;
    for (uint32_t i=0;i<count;i++) memcpy(system_disk+(size_t)drive_physical(8+(uint32_t)lba+i)*512,(const uint8_t *)buf+i*512,512);
    return 0;
}
static int driver_flush(struct blkdev *d) { (void)d; return 0; }
static void drive_reboot(void)
{
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
}
static int drive_op(unsigned op,unsigned game,unsigned flags,struct ciuki_dosvm_drive_image *r)
{
    *r=(struct ciuki_dosvm_drive_image){.version=1,.size=sizeof(*r),.game=game,.flags=flags};
    return dosvm_drive_image(op,r,&legacy_owner);
}
/* The real-mode session: header found at header_lba with this nonce, the
 * driver's view mounted on its partition, one program writes. */
static void drive_session(const struct ciuki_dosvm_drive_image *r,const char *name,const char *text)
{
    memcpy(drive_header,system_disk+(size_t)r->header_lba*512,sizeof(drive_header));
    assert(!memcmp(drive_header,"CDOSDRV1",8));
    assert(fs_rd32(drive_header+8)==r->nonce[0] && fs_rd32(drive_header+12)==r->nonce[1]);
    uint32_t sum=0; for (unsigned i=0;i<sizeof(drive_header);i+=4) if (i!=112) sum+=fs_rd32(drive_header+i);
    assert(sum==fs_rd32(drive_header+112));
    assert(fs_rd32(drive_header+16)==8 && fs_rd32(drive_header+20)==r->disk_sectors && fs_rd32(drive_header+32)==r->runs);
    assert(drive_physical(0)==r->header_lba);
    static struct blkdev driver; static struct partition_table parts; static struct blkpart view;
    driver=(struct blkdev){.read=driver_read,.write=driver_write,.flush=driver_flush,.capacity=r->disk_sectors,
        .sector_size=512,.write_cache_state=BLKDEV_CACHE_DISABLED,.logical=true};
    OK(partition_scan(&driver,&parts));
    const struct partition *c=partition_dos_primary(&parts);
    assert(c && c->start==fs_rd32(drive_header+24));
    OK(blkpart_init(&view,&driver,c)); struct blkdev *drive=blkpart_device(&view); drive->logical=true;
    static struct block_cache session_cache; OK(cache_init(&session_cache,65536));
    struct dos_file_volume *dos=calloc(1,sizeof(*dos)); assert(dos);
    OK(dos_file_volume_open(dos,&session_cache,drive,true));
    if (!fs_rd32(drive_header+36)) read_file(&dos->table,"C:\\DOOM\\DOOMSAV0.DSG","e1m1 saved");   /* the DOS Box's file is there */
    write_file(&dos->table,name,text);
    OK(dos_file_volume_close(dos)); free(dos); cache_destroy(&session_cache);
}
static void drive_read(const char *name,const char *text)
{
    struct dos_save_identity id={.game=0,.kernel=2}; unsigned archived; char path[DOS_SAVE_PATH];
    uint8_t digest[32]; sha256(part_disk,DRIVE_SECTORS*512u,digest); sha256_hex(digest,id.base);
    namespace_open(&id,path,&archived); assert(!archived);
    static struct partition_table parts; static struct blkpart view;
    OK(partition_scan(&merged_device,&parts));
    OK(blkpart_init(&view,&merged_device,partition_dos_primary(&parts))); struct blkdev *drive=blkpart_device(&view); drive->logical=true;
    struct dos_file_volume *guest=calloc(1,sizeof(*guest)); assert(guest);
    OK(dos_file_volume_open(guest,&cache,drive,true));
    if (text) read_file(&guest->table,name,text);
    else { struct fat_entry entry; assert(vfs_stat(&guest->table,name,&entry)==-FS_ENOENT); }
    OK(dos_file_volume_close(guest)); free(guest); namespace_close(true);
}
static void drive_write(const char *name,const char *text)
{
    struct dos_save_identity id={.game=0,.kernel=2}; unsigned archived; char path[DOS_SAVE_PATH];
    uint8_t digest[32]; sha256(part_disk,DRIVE_SECTORS*512u,digest); sha256_hex(digest,id.base);
    namespace_open(&id,path,&archived);
    static struct partition_table parts; static struct blkpart view;
    OK(partition_scan(&merged_device,&parts));
    OK(blkpart_init(&view,&merged_device,partition_dos_primary(&parts))); struct blkdev *drive=blkpart_device(&view); drive->logical=true;
    struct dos_file_volume *guest=calloc(1,sizeof(*guest)); assert(guest);
    OK(dos_file_volume_open(guest,&cache,drive,true));
    int made=vfs_mkdir(&guest->table,"C:\\DOOM",0); assert(!made || made==-FS_EEXIST);
    write_file(&guest->table,name,text);
    OK(dos_file_volume_close(guest)); free(guest); namespace_close(true);
}
static void dos_mode_drive_tests(void)
{
    const unsigned volume=DISK_SECTORS-256u;
    memset(part_disk,0,sizeof(part_disk)); format(part_disk+63u*512u,volume);
    part_disk[446]=0x80; part_disk[450]=0x0e; fs_wr32(part_disk+454,63); fs_wr32(part_disk+458,volume);
    part_disk[510]=0x55; part_disk[511]=0xaa;
    format(system_disk,SYSTEM_SECTORS);
    system_device=(struct blkdev){.read=memory_read,.write=memory_write,.flush=memory_flush,
        .capacity=SYSTEM_SECTORS,.sector_size=512,.write_cache_state=BLKDEV_CACHE_DISABLED,.ctx=system_disk};
    base_device=system_device; base_device.capacity=DISK_SECTORS; base_device.ctx=part_disk; base_device.logical=true;
    merged_device=base_device; merged_device.read=merged_read; merged_device.write=merged_write; merged_device.flush=merged_flush;
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    OK(vfs_mkdir(&table,"C:\\SYSTEM",0)); OK(vfs_mkdir(&table,"C:\\SYSTEM\\DOS",0)); OK(vfs_mkdir(&table,"C:\\Documents",0));
    int image=vfs_open(&table,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(image>=0);
    size_t done=0; OK(vfs_write(&table,image,part_disk,DRIVE_SECTORS*512u,&done)); assert(done==DRIVE_SECTORS*512u);
    OK(vfs_commit(&table,image)); OK(vfs_close(&table,image));
    manager_storage.ready=true;
    struct ciuki_dosvm_drive_image r; struct fat_entry entry;
    /* No image yet: absorb says so and changes nothing. */
    assert(drive_op(CIUKI_DOSVM_DRIVE_ABSORB,0,0,&r)==-FS_ENOENT && !reservations);
    OK(dosvm_drive_absorb_pending(&legacy_owner,0,true)); assert(!reservations);
    /* Bad records are refused before any work. */
    r=(struct ciuki_dosvm_drive_image){.version=1,.size=sizeof(r),.flags=CIUKI_DOSVM_DRIVE_DISCARD};
    assert(dosvm_drive_image(CIUKI_DOSVM_DRIVE_EXPORT,&r,&legacy_owner)==-EINVAL);
    r=(struct ciuki_dosvm_drive_image){.version=1,.size=sizeof(r),.header_lba=1};
    assert(dosvm_drive_image(CIUKI_DOSVM_DRIVE_EXPORT,&r,&legacy_owner)==-EINVAL);
    r=(struct ciuki_dosvm_drive_image){.version=1,.size=sizeof(r),.game=CIUKI_DOSVM_GAME_COUNT+1};
    assert(dosvm_drive_image(CIUKI_DOSVM_DRIVE_ABSORB,&r,&legacy_owner)==-EINVAL);
    /* The DOS Box drive with a saved game, as the window left it. */
    drive_write("C:\\DOOM\\DOOMSAV0.DSG","e1m1 saved");
    manager_busy=true; assert(drive_op(CIUKI_DOSVM_DRIVE_EXPORT,0,0,&r)==-FS_EBUSY); manager_busy=false;
    OK(drive_op(CIUKI_DOSVM_DRIVE_EXPORT,0,0,&r)); assert(!reservations);
    assert(r.disk_sectors==DRIVE_SECTORS && r.runs>=1 && r.header_lba && (r.nonce[0] || r.nonce[1]));
    OK(vfs_stat(&table,DOS_SAVE_ROOT "\\DOSM0.IMG",&entry));
    assert(entry.size==(8u+DRIVE_SECTORS)*512u && (entry.attr&(FAT_ATTR_RO|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM))==(FAT_ATTR_RO|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM));
    /* Restart: the native side is gone; the driver serves the drive. */
    drive_reboot();
    drive_session(&r,"C:\\DOOM\\DOOMSAV1.DSG","e1m2 saved in CiukiDOS mode");
    drive_reboot();
    OK(drive_op(CIUKI_DOSVM_DRIVE_ABSORB,0,0,&r)); assert(r.changed && !r.state && !reservations);
    assert(vfs_stat(&table,DOS_SAVE_ROOT "\\DOSM0.IMG",&entry)==-FS_ENOENT);
    drive_read("C:\\DOOM\\DOOMSAV0.DSG","e1m1 saved");
    drive_read("C:\\DOOM\\DOOMSAV1.DSG","e1m2 saved in CiukiDOS mode");
    uint32_t changed=r.changed;
    /* An unchanged session (ESC at the loader) writes nothing back. */
    OK(drive_op(CIUKI_DOSVM_DRIVE_EXPORT,0,0,&r)); drive_reboot();
    OK(dosvm_drive_absorb_pending(&legacy_owner,0,false));
    assert(vfs_stat(&table,DOS_SAVE_ROOT "\\DOSM0.IMG",&entry)==-FS_ENOENT);
    /* A second Restart before anything read the drive takes the pending
     * session first: nothing a session wrote is overwritten. */
    OK(drive_op(CIUKI_DOSVM_DRIVE_EXPORT,0,0,&r)); drive_reboot();
    drive_session(&r,"C:\\SECOND.TXT","first session");
    drive_reboot();
    OK(drive_op(CIUKI_DOSVM_DRIVE_EXPORT,0,0,&r)); drive_reboot();
    drive_session(&r,"C:\\THIRD.TXT","second session");
    drive_reboot();
    OK(dosvm_drive_absorb_pending(&legacy_owner,0,true)); assert(!reservations);
    drive_read("C:\\SECOND.TXT","first session");
    drive_read("C:\\THIRD.TXT","second session");
    /* The DOS Box changed the drive after the export (a cancelled restart,
     * then a window): its journal wins and the image is kept as .OLD. */
    OK(drive_op(CIUKI_DOSVM_DRIVE_EXPORT,0,0,&r));
    drive_write("C:\\WINDOW.TXT","written in a window");
    OK(drive_op(CIUKI_DOSVM_DRIVE_ABSORB,0,0,&r)); assert(r.state==CIUKI_DOSVM_DRIVE_STALE && !r.changed);
    assert(vfs_stat(&table,DOS_SAVE_ROOT "\\DOSM0.IMG",&entry)==-FS_ENOENT);
    OK(vfs_stat(&table,DOS_SAVE_ROOT "\\DOSM0.OLD",&entry));
    drive_read("C:\\WINDOW.TXT","written in a window");
    /* Cancel before the reboot: the image is dropped unread. */
    OK(drive_op(CIUKI_DOSVM_DRIVE_EXPORT,0,0,&r));
    OK(drive_op(CIUKI_DOSVM_DRIVE_ABSORB,0,CIUKI_DOSVM_DRIVE_DISCARD,&r)); assert(!r.changed);
    assert(vfs_stat(&table,DOS_SAVE_ROOT "\\DOSM0.IMG",&entry)==-FS_ENOENT);
    /* A title's namespace is its own drive. */
    OK(drive_op(CIUKI_DOSVM_DRIVE_EXPORT,3,0,&r)); drive_reboot();
    memcpy(drive_header,system_disk+(size_t)r.header_lba*512,sizeof(drive_header)); assert(fs_rd32(drive_header+36)==3);
    OK(vfs_stat(&table,DOS_SAVE_ROOT "\\DOSM3.IMG",&entry));
    assert(drive_op(CIUKI_DOSVM_DRIVE_ABSORB,0,0,&r)==-FS_ENOENT);
    OK(drive_op(CIUKI_DOSVM_DRIVE_ABSORB,3,0,&r)); assert(!r.changed && !r.state && !reservations);
    uint32_t bytes=1; OK(dos_save_store_query(&table,DOS_SAVE_ROOT,3,&bytes)); assert(!bytes);   /* no journal made for nothing */
    OK(drive_op(CIUKI_DOSVM_DRIVE_EXPORT,4,0,&r)); drive_reboot();
    drive_session(&r,"C:\\TITLE4.SAV","a title's first save in CiukiDOS mode");
    drive_reboot();
    OK(drive_op(CIUKI_DOSVM_DRIVE_ABSORB,4,0,&r)); assert(r.changed && !r.state);
    OK(dos_save_store_query(&table,DOS_SAVE_ROOT,4,&bytes)); assert(bytes);
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    printf("PASS fx-gap61 DOS-9 drive: export/physical runs/driver session/absorb (%u sectors), unchanged, pending-before-export, stale kept as .OLD, discard, title namespace\n",changed);
}
