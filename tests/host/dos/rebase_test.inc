/* fx-dosrebase: two FAT bases with different cluster allocation. */
static char rebase_old_sha[65];
static int rebase_verify(void *arg,const char sha[65])
{ unsigned *calls=arg; (*calls)++; return strcmp(sha,rebase_old_sha) ? -FS_EIO : 0; }
static void rebase_image(const char *path,const uint8_t *data)
{
    int fd=vfs_open(&table,path,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,0); assert(fd>=0);
    size_t done=0; OK(vfs_write(&table,fd,data,sizeof(base_disk),&done)); assert(done==sizeof(base_disk));
    OK(vfs_commit(&table,fd)); OK(vfs_close(&table,fd));
}
static void rebase_tests(void)
{
    format(system_disk,SYSTEM_SECTORS); format(base_disk,DISK_SECTORS);
    system_device=(struct blkdev){.read=memory_read,.write=memory_write,.flush=memory_flush,
        .capacity=SYSTEM_SECTORS,.sector_size=512,.write_cache_state=BLKDEV_CACHE_DISABLED,.ctx=system_disk};
    base_device=system_device; base_device.capacity=DISK_SECTORS; base_device.ctx=base_disk; base_device.logical=true;
    merged_device=base_device; merged_device.read=merged_read; merged_device.write=merged_write; merged_device.flush=merged_flush;
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2)); manager_storage.ready=true;
    OK(vfs_mkdir(&table,"C:\\SYSTEM",0)); OK(vfs_mkdir(&table,"C:\\SYSTEM\\DOS",0));
    OK(vfs_mkdir(&table,DOS_SAVE_BASES,0)); OK(vfs_mkdir(&table,"C:\\Documents",0));
    struct dos_file_volume *guest=calloc(1,sizeof(*guest)); assert(guest);
    OK(dos_file_volume_open(guest,&cache,&base_device,true));
    write_file(&guest->table,"C:\\KERNEL.SYS","old kernel"); write_file(&guest->table,"C:\\KEEP.TXT","base default");
    OK(dos_file_volume_close(guest));
    uint8_t digest[32]; sha256(base_disk,sizeof(base_disk),digest); sha256_hex(digest,rebase_old_sha);
    char retained[DOS_SAVE_PATH]; snprintf(retained,sizeof(retained),"%s\\%s.IMG",DOS_SAVE_BASES,rebase_old_sha);
    rebase_image(retained,base_disk);
    struct dos_save_identity old={.kernel=2}; memcpy(old.base,rebase_old_sha,65);
    struct fat_times times={.create_date=0x5b61,.create_time=0x1234,.create_tenths=123,
        .access_date=0x5b62,.write_date=0x5b63,.write_time=0x5432};
    const unsigned games[]={0,2,5}; char paths[3][DOS_SAVE_PATH];
    for (unsigned i=0;i<3;i++) {
        old.game=games[i]; unsigned archived; namespace_open(&old,paths[i],&archived); assert(!archived);
        OK(dos_file_volume_open(guest,&cache,&merged_device,true));
        OK(vfs_mkdir(&guest->table,"C:\\User Folder",0)); OK(vfs_mkdir(&guest->table,"C:\\User Folder\\Empty",0));
        char deep[160]="C:\\User Folder";
        for (unsigned n=0;n<20;n++) { strcat(deep,"\\D"); OK(vfs_mkdir(&guest->table,deep,0)); }
        write_file(&guest->table,"C:\\User Folder\\Save.dat","user installed data"); write_file(&guest->table,"C:\\KEEP.TXT","user config!");
        OK(vfs_times(&guest->table,"C:\\User Folder\\Save.dat",&times));
        OK(vfs_attrib(&guest->table,"C:\\User Folder\\Save.dat",FAT_ATTR_RO|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM|FAT_ATTR_ARCHIVE));
        OK(vfs_times(&guest->table,"C:\\User Folder\\Empty",&times));
        OK(vfs_attrib(&guest->table,"C:\\User Folder\\Empty",FAT_ATTR_DIR|FAT_ATTR_HIDDEN));
        OK(dos_file_volume_close(guest)); namespace_close(true);
        OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,paths[i],old.game));
    }
    /* New file before KERNEL.SYS: sector replay would corrupt the new base. */
    format(base_disk,DISK_SECTORS); OK(dos_file_volume_open(guest,&cache,&base_device,true));
    write_file(&guest->table,"C:\\SHIFT.TXT","new base allocation");
    write_file(&guest->table,"C:\\KERNEL.SYS","new CiukiDOS kernel"); write_file(&guest->table,"C:\\KEEP.TXT","new base default");
    OK(dos_file_volume_close(guest)); rebase_image("C:\\SYSTEM\\DOS\\UNIFIED.IMG",base_disk);
    struct dos_save_identity current={.kernel=2}; sha256(base_disk,sizeof(base_disk),digest); sha256_hex(digest,current.base);
    /* A newer candidate whose base verification fails must not hide an
     * older verified candidate, or cause either archive to be deleted. */
    struct dos_save_identity rejected=identity(0,'f'); unsigned rejected_archived;
    char rejected_path[DOS_SAVE_PATH]; namespace_open(&rejected,rejected_path,&rejected_archived);
    assert(!rejected_archived); namespace_close(true);
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,rejected_path,0));
    /* Occupy the short archive's old LFN slots, then restore it through the
     * transactional relocation path. No copy or sector replay is involved. */
    write_file(&table,DOS_SAVE_ROOT "\\OCCUPIED.TXT","occupied");
    struct dos_save_identity recover=current; char recovered[DOS_SAVE_PATH]; unsigned recover_calls=0;
    OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&recover,rebase_verify,&recover_calls,recovered));
    OK(dos_save_store_restore(&table,DOS_SAVE_ROOT,&recover,recovered));
    struct fat_entry restored; OK(vfs_stat(&table,paths[0],&restored));
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,paths[0],0));
    /* A corrupt retained image must refuse migration without touching the
     * archive. Restore the byte and retry with the same journal. */
    int damaged=vfs_open(&table,retained,VFS_WRITE,VFS_DENY_ALL,0); assert(damaged>=0);
    uint8_t bad=0; size_t written=0; OK(vfs_write(&table,damaged,&bad,1,&written)); OK(vfs_close(&table,damaged));
    struct ciuki_dosvm_command refused={0};
    assert(game_data(0,CIUKI_DOSVM_SAVE_MIGRATE,&refused)==-FS_EIO && !reservations);
    damaged=vfs_open(&table,retained,VFS_WRITE,VFS_DENY_ALL,0); assert(damaged>=0); bad=0xeb;
    OK(vfs_write(&table,damaged,&bad,1,&written)); OK(vfs_close(&table,damaged));
    for (unsigned i=0;i<3;i++) {
        current.game=games[i]; struct dos_save_identity selected=current; char path[DOS_SAVE_PATH]; unsigned calls=0;
        OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&selected,rebase_verify,&calls,path));
        assert(calls==(i ? 1u : 2u) && !strcmp(selected.base,rebase_old_sha) && strstr(path,".BAK"));
        struct fat_entry archive; OK(vfs_stat(&table,path,&archive));
        struct ciuki_dosvm_command c={0};
        manager_busy=true; assert(game_data(current.game,CIUKI_DOSVM_SAVE_MIGRATE,&c)==-FS_EBUSY); manager_busy=false;
        OK(game_data(current.game,CIUKI_DOSVM_SAVE_EXPORT,&c)); assert(c.changed==2);
        OK(game_data(current.game,CIUKI_DOSVM_SAVE_MIGRATE,&c)); assert(c.changed==2 && !reservations);
        struct fat_entry preserved; OK(vfs_stat(&table,path,&preserved)); assert(preserved.size==archive.size);
        selected=current; calls=0; OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&selected,rebase_verify,&calls,path));
        assert(!calls && !strcmp(selected.base,current.base) && strstr(path,".COW"));
        c.changed=0; OK(game_data(current.game,CIUKI_DOSVM_SAVE_MIGRATE,&c)); assert(!c.changed);
        unsigned archived; namespace_open(&current,path,&archived); assert(!archived);
        OK(dos_file_volume_open(guest,&cache,&merged_device,true));
        read_file(&guest->table,"C:\\KERNEL.SYS","new CiukiDOS kernel"); read_file(&guest->table,"C:\\SHIFT.TXT","new base allocation");
        read_file(&guest->table,"C:\\KEEP.TXT","user config!");
        struct fat_entry entry; OK(vfs_stat(&guest->table,"C:\\User Folder\\Save.dat",&entry));
        assert(!memcmp(&entry.times,&times,sizeof(times)));
        read_file(&guest->table,"C:\\User Folder\\Save.dat","user installed data");
        assert(entry.attr==(FAT_ATTR_RO|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM|FAT_ATTR_ARCHIVE));
        assert(entry.times.create_date==times.create_date && entry.times.create_time==times.create_time &&
            entry.times.create_tenths==times.create_tenths && entry.times.write_date==times.write_date && entry.times.write_time==times.write_time);
        OK(vfs_stat(&guest->table,"C:\\User Folder\\Empty",&entry));
        assert(entry.attr==(FAT_ATTR_DIR|FAT_ATTR_HIDDEN) && !memcmp(&entry.times,&times,sizeof(times)));
        char deep[160]="C:\\User Folder"; for (unsigned n=0;n<20;n++) strcat(deep,"\\D");
        OK(vfs_stat(&guest->table,deep,&entry)); assert(entry.attr&FAT_ATTR_DIR);
        OK(dos_file_volume_close(guest)); namespace_close(true);
    }
    struct ciuki_dosvm_command reset={0}; OK(game_data(5,CIUKI_DOSVM_SAVE_RESET,&reset));
    uint32_t bytes=1; OK(dos_save_store_query(&table,DOS_SAVE_ROOT,5,&bytes)); assert(!bytes);
    current.game=5; struct dos_save_identity after_reset=current; char reset_path[DOS_SAVE_PATH]; unsigned reset_calls=0;
    OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&after_reset,rebase_verify,&reset_calls,reset_path));
    struct fat_entry marker; OK(vfs_stat(&table,reset_path,&marker)); assert(!marker.size && !reset_calls);
    reset.changed=1; OK(game_data(5,CIUKI_DOSVM_SAVE_EXPORT,&reset)); assert(!reset.changed);
    OK(game_data(5,CIUKI_DOSVM_SAVE_MIGRATE,&reset)); assert(!reset.changed);
    OK(vfs_stat(&table,reset_path,&marker)); assert(!marker.size);
    after_reset=identity(5,'d');
    assert(dos_save_store_select(&table,DOS_SAVE_ROOT,&after_reset,rebase_verify,&reset_calls,reset_path)==-FS_ENOENT && !reset_calls);
    OK(game_data(0,CIUKI_DOSVM_SAVE_RESET,&reset));
    uint32_t bytes_out,count_out,journal_out;
    OK(dosvm_titles_list(&legacy_owner,0x1000,sizeof(manager_text),&bytes_out,&count_out,&journal_out));
    assert(!count_out && journal_out==1);
    free(guest); vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    puts("PASS fx-dosrebase: desktop/DOOM/Duke archives, retained export, idle exclusion, two FAT allocations, migration, empty directories, attributes/timestamps, new kernel and archives preserved, idempotence");
}
