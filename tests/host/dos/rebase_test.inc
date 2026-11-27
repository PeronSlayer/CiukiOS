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
static unsigned rebase_archive_count(unsigned game,const char sha[65])
{
    char pattern[DOS_SAVE_PATH]; snprintf(pattern,sizeof(pattern),"%s\\G%u-*.BAK",DOS_SAVE_ROOT,game);
    struct vfs_find find; struct fat_entry entry; unsigned count=0;
    int e=vfs_find_first(&table,pattern,0,&find,&entry);
    while (!e) {
        char path[DOS_SAVE_PATH]; snprintf(path,sizeof(path),"%s\\%s",DOS_SAVE_ROOT,entry.name);
        int fd=vfs_open(&table,path,VFS_READ,VFS_DENY_WRITE,0); assert(fd>=0);
        uint8_t header[512]; size_t got=0; OK(vfs_read(&table,fd,header,sizeof(header),&got)); OK(vfs_close(&table,fd));
        if (got==sizeof(header) && !memcmp(header+64,sha,65)) count++;
        e=vfs_find_next(&table,&find,&entry);
    }
    assert(e==-FS_ENOENT); return count;
}
static int rebase_unavailable(void *arg,const char sha[65])
{ (void)arg; (void)sha; return -FS_ENOENT; }
static void rebase_current_cases(const struct dos_save_identity *new_base)
{
    struct dos_save_identity old=*new_base,current=*new_base; old.game=current.game=1;
    memcpy(old.base,rebase_old_sha,65);
    char old_path[DOS_SAVE_PATH],current_path[DOS_SAVE_PATH],selected[DOS_SAVE_PATH],empty[DOS_SAVE_PATH]; unsigned archived;
    uint8_t sector[512]; memset(sector,0x6d,sizeof(sector));
    namespace_open(&old,old_path,&archived); OK(dos_save_write(&save,77,sector)); namespace_close(true);
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,old_path,old.game));
    assert(rebase_archive_count(1,old.base)==1);
    namespace_open(&current,current_path,&archived); assert(!save.rows && save.committed==1024);
    struct dos_save_identity id=current; unsigned calls=0;
    assert(dos_save_store_select(&table,DOS_SAVE_ROOT,&id,rebase_verify,&calls,selected,empty)==-VFS_ESHARE);
    assert(!calls); namespace_close(true);
    struct fat_entry empty_entry; OK(vfs_stat(&table,current_path,&empty_entry));
    /* No verified retained base: keep the empty current without mutation. */
    OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&id,rebase_unavailable,0,selected,empty));
    assert(!strcmp(selected,current_path) && !empty[0] && !strcmp(id.base,current.base));
    OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&id,rebase_verify,&calls,selected,empty));
    assert(calls==1 && !strcmp(id.base,old.base) && !strcmp(empty,current_path));
    char archive[DOS_SAVE_PATH]; memcpy(archive,selected,strlen(selected)+1);
    struct fat_entry entry; OK(vfs_stat(&table,current_path,&entry)); assert(entry.size==empty_entry.size);
    /* A user file written after selection must refuse displacement. */
    namespace_open(&current,current_path,&archived);
    struct dos_file_volume *guest=calloc(1,sizeof(*guest)); assert(guest);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    write_file(&guest->table,"C:\\USER.CFG","user data after selection");
    OK(dos_file_volume_close(guest)); free(guest); namespace_close(true);
    assert(dos_save_store_restore(&table,DOS_SAVE_ROOT,&id,selected,empty)==-FS_EBUSY);
    OK(vfs_stat(&table,archive,&entry)); OK(vfs_stat(&table,current_path,&entry));
    id=current; calls=0;
    OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&id,rebase_verify,&calls,selected,empty));
    assert(!calls && !empty[0] && !strcmp(selected,current_path) && !strcmp(id.base,current.base));
    assert(rebase_archive_count(1,old.base)==1 && rebase_archive_count(1,current.base)==0);
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,current_path,1));
    namespace_open(&current,current_path,&archived); namespace_close(true);
    id=current; calls=0;
    OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&id,rebase_verify,&calls,selected,empty));
    /* The newer written archive for the current base cannot displace the
     * empty current; the older archive on the retained base is selected. */
    assert(calls==1 && !strcmp(id.base,old.base) && !strcmp(selected,archive));
    OK(dos_save_store_restore(&table,DOS_SAVE_ROOT,&id,selected,empty));
    assert(vfs_stat(&table,current_path,&entry)==-FS_ENOENT);
    assert(rebase_archive_count(1,current.base)==2); /* written and empty BAKs */
    namespace_open(&old,old_path,&archived); assert(!archived && save.rows==1);
    OK(dos_save_read(&save,77,sector)); for (unsigned i=0;i<512;i++) assert(sector[i]==0x6d);
    namespace_close(true);
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,old_path,1));
    assert(rebase_archive_count(1,old.base)==1 && rebase_archive_count(1,current.base)==2);
    puts("PASS fx-dosrebase2: empty current restores retained archive; written current and concurrent write win; unavailable base and sharing preserve current; written/empty/retained journals kept");
}
#include "restore_test.inc"
#include "dosarea_start_test.inc"
static void rebase_tests(void)
{
    empty_probe_tests();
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
    const char *runtime[]={"C:\\Command.com","C:\\CIUKIDF.SYS","C:\\CIUKIEMM.SYS",
        "C:\\IT\\COMMAND.COM","C:\\FDCONFIG.SYS","C:\\FDAUTO.BAT","C:\\REMOVED.EXE",
        "C:\\SYSTEM\\DOS4GW.EXE","C:\\SYSFILE.DAT"};
    const unsigned runtime_count=sizeof(runtime)/sizeof(*runtime);
    OK(dos_file_volume_open(guest,&cache,&base_device,true));
    write_file(&guest->table,"C:\\KERNEL.SYS","old kernel"); write_file(&guest->table,"C:\\KEEP.TXT","base default");
    OK(vfs_mkdir(&guest->table,"C:\\IT",0)); OK(vfs_mkdir(&guest->table,"C:\\SYSTEM",0));
    for (unsigned k=0;k<runtime_count;k++) write_file(&guest->table,runtime[k],"old runtime");
    OK(vfs_attrib(&guest->table,"C:\\SYSFILE.DAT",FAT_ATTR_SYSTEM));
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
        /* Runtime protection cannot depend on journal-controlled metadata.
         * Cover timestamp-only, attributes-only and content replacement. */
        if (i==0) OK(vfs_times(&guest->table,"C:\\KERNEL.SYS",&times));
        if (i==1) OK(vfs_attrib(&guest->table,"C:\\KERNEL.SYS",FAT_ATTR_HIDDEN));
        if (i==2) write_file(&guest->table,"C:\\KERNEL.SYS","private old kernel");
        for (unsigned k=0;k<runtime_count;k++) {
            write_file(&guest->table,runtime[k],"private changed runtime");
            OK(vfs_times(&guest->table,runtime[k],&times));
            OK(vfs_attrib(&guest->table,runtime[k],FAT_ATTR_HIDDEN));
        }
        write_file(&guest->table,"C:\\NEWDRV.SYS","old user driver");
        write_file(&guest->table,"C:\\USER.EXE","user added executable");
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
    struct fat_times new_times[sizeof(runtime)/sizeof(*runtime)];
    format(base_disk,DISK_SECTORS); OK(dos_file_volume_open(guest,&cache,&base_device,true));
    write_file(&guest->table,"C:\\SHIFT.TXT","new base allocation");
    write_file(&guest->table,"C:\\KERNEL.SYS","new CiukiDOS kernel"); write_file(&guest->table,"C:\\KEEP.TXT","new base default");
    OK(vfs_mkdir(&guest->table,"C:\\IT",0)); OK(vfs_mkdir(&guest->table,"C:\\SYSTEM",0));
    for (unsigned k=0;k<runtime_count;k++) if (strcmp(runtime[k],"C:\\REMOVED.EXE")) {
        write_file(&guest->table,runtime[k],"new runtime");
        OK(vfs_attrib(&guest->table,runtime[k],FAT_ATTR_RO));
        struct fat_entry pristine; OK(vfs_stat(&guest->table,runtime[k],&pristine)); new_times[k]=pristine.times;
    }
    write_file(&guest->table,"C:\\NEWDRV.SYS","new shipped driver");
    OK(dos_file_volume_close(guest)); rebase_image("C:\\SYSTEM\\DOS\\UNIFIED.IMG",base_disk);
    struct dos_save_identity current={.kernel=2}; sha256(base_disk,sizeof(base_disk),digest); sha256_hex(digest,current.base);
    rebase_current_cases(&current);
    restore_classification_tests(&current);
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
    OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&recover,rebase_verify,&recover_calls,recovered,0));
    OK(dos_save_store_restore(&table,DOS_SAVE_ROOT,&recover,recovered,0));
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
        /* Browsing/export/migration share recovery when a failed launch
         * initialized an otherwise empty current journal. */
        unsigned initialized; char fresh[DOS_SAVE_PATH],empty[DOS_SAVE_PATH];
        namespace_open(&current,fresh,&initialized); assert(!initialized && !save.rows); namespace_close(true);
        OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&selected,rebase_verify,&calls,path,empty));
        assert(calls==(i ? 1u : 2u) && !strcmp(selected.base,rebase_old_sha) && strstr(path,".BAK"));
        assert(!strcmp(empty,fresh));
        struct fat_entry archive; OK(vfs_stat(&table,path,&archive));
        struct ciuki_dosvm_command c={0};
        manager_busy=true; assert(game_data(current.game,CIUKI_DOSVM_SAVE_MIGRATE,&c)==-FS_EBUSY); manager_busy=false;
        OK(game_data(current.game,CIUKI_DOSVM_SAVE_EXPORT,&c)); assert(c.changed==runtime_count+5);
        OK(game_data(current.game,CIUKI_DOSVM_SAVE_MIGRATE,&c)); assert(c.changed==3 && !reservations);
        assert(rebase_archive_count(current.game,current.base)==1);
        struct fat_entry preserved; OK(vfs_stat(&table,path,&preserved)); assert(preserved.size==archive.size);
        selected=current; calls=0; OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&selected,rebase_verify,&calls,path,0));
        assert(!calls && !strcmp(selected.base,current.base) && strstr(path,".COW"));
        c.changed=0; OK(game_data(current.game,CIUKI_DOSVM_SAVE_MIGRATE,&c)); assert(!c.changed);
        unsigned archived; namespace_open(&current,path,&archived); assert(!archived);
        OK(dos_file_volume_open(guest,&cache,&merged_device,true));
        read_file(&guest->table,"C:\\KERNEL.SYS","new CiukiDOS kernel"); read_file(&guest->table,"C:\\SHIFT.TXT","new base allocation");
        for (unsigned k=0;k<runtime_count;k++) {
            struct fat_entry protected;
            if (!strcmp(runtime[k],"C:\\REMOVED.EXE")) {
                assert(vfs_stat(&guest->table,runtime[k],&protected)==-FS_ENOENT); continue;
            }
            read_file(&guest->table,runtime[k],"new runtime");
            OK(vfs_stat(&guest->table,runtime[k],&protected));
            assert(protected.attr==FAT_ATTR_RO && !memcmp(&protected.times,&new_times[k],sizeof(protected.times)));
        }
        read_file(&guest->table,"C:\\NEWDRV.SYS","new shipped driver");
        read_file(&guest->table,"C:\\USER.EXE","user added executable");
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
    OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&after_reset,rebase_verify,&reset_calls,reset_path,0));
    struct fat_entry marker; OK(vfs_stat(&table,reset_path,&marker)); assert(!marker.size && !reset_calls);
    reset.changed=1; OK(game_data(5,CIUKI_DOSVM_SAVE_EXPORT,&reset)); assert(!reset.changed);
    OK(game_data(5,CIUKI_DOSVM_SAVE_MIGRATE,&reset)); assert(!reset.changed);
    OK(vfs_stat(&table,reset_path,&marker)); assert(!marker.size);
    after_reset=identity(5,'d');
    assert(dos_save_store_select(&table,DOS_SAVE_ROOT,&after_reset,rebase_verify,&reset_calls,reset_path,0)==-FS_ENOENT && !reset_calls);
    OK(game_data(0,CIUKI_DOSVM_SAVE_RESET,&reset));
    uint32_t bytes_out,count_out,journal_out;
    OK(dosvm_titles_list(&legacy_owner,0x1000,sizeof(manager_text),&bytes_out,&count_out,&journal_out));
    assert(!count_out && journal_out==1);
    dosarea_start_tests(guest);
    free(guest); vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    puts("PASS fx-dosrebase: desktop/DOOM/Duke archives, retained export, idle exclusion, two FAT allocations, migration, empty directories, attributes/timestamps, metadata-only/content kernel changes, old/new runtime inventories, removed binaries, user executable and archives preserved, idempotence");
}
