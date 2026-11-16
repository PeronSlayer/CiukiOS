/* Production FAT views, journal selector and own-profile restore service. */
int dosvm_save_versions(unsigned,struct ciuki_dosvm_save_version *,const struct dos_identity *);
static void restore_classification_tests(const struct dos_save_identity *new_base)
{
    struct dos_save_identity current=*new_base,old=*new_base; current.game=old.game=3;
    memcpy(old.base,rebase_old_sha,65);
    char old_path[DOS_SAVE_PATH],fresh[DOS_SAVE_PATH],selected[DOS_SAVE_PATH],displaced[DOS_SAVE_PATH];
    unsigned archived; uint8_t sector[512]; memset(sector,0x53,512);
    namespace_open(&old,old_path,&archived); OK(dos_save_write(&save,77,sector)); namespace_close(true);
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,old_path,3));
    struct dos_file_volume *guest=calloc(1,sizeof(*guest)); assert(guest);
    for (unsigned variant=0;variant<8;variant++) {
        namespace_open(&current,fresh,&archived);
        OK(dos_file_volume_open(guest,&cache,&merged_device,true));
        write_file(&guest->table,variant ? "C:\\LAUNCH.TMP" : "C:\\launch.tmp","launcher scratch");
        if (variant==1) write_file(&guest->table,"C:\\USER.TMP","a user's temporary file");
        if (variant==2) OK(vfs_mkdir(&guest->table,"C:\\EMPTY",0));
        if (variant==3) OK(vfs_delete(&guest->table,"C:\\KEEP.TXT"));
        if (variant==4) OK(vfs_attrib(&guest->table,"C:\\KEEP.TXT",FAT_ATTR_RO));
        if (variant==5) write_file(&guest->table,"C:\\KEEP.TXT","changed base default");
        if (variant==6) {
            OK(vfs_mkdir(&guest->table,"C:\\USER",0));
            write_file(&guest->table,"C:\\USER\\LAUNCH.TMP","user file");
        }
        if (variant==7) {
            struct fat_times times={.create_date=0x5a61,.write_date=0x5a61};
            OK(vfs_times(&guest->table,"C:\\KEEP.TXT",&times));
        }
        OK(dos_file_volume_close(guest)); namespace_close(true);
        struct dos_save_identity chosen=current; unsigned calls=0;
        OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&chosen,rebase_verify,&calls,selected,displaced));
        if (!variant) {
            assert(calls==1 && !strcmp(chosen.base,old.base) && !strcmp(displaced,fresh));
            OK(dos_save_store_restore(&table,DOS_SAVE_ROOT,&chosen,selected,displaced));
            assert(rebase_archive_count(3,current.base)==1);
            OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,old_path,3));
        } else {
            assert(!calls && !strcmp(selected,fresh) && !displaced[0]);
            OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,fresh,3));
        }
    }
    free(guest);
    /* Find a retained-base version through the public record service. */
    struct ciuki_dosvm_save_version v={.version=1,.size=sizeof(v),.game=3};
    unsigned count=0;
    for (;;) {
        OK(dosvm_save_versions(CIUKI_DOSVM_SAVE_VERSIONS,&v,&legacy_owner));
        if (!v.archive[0] || !strcmp(v.base,old.base)) break;
        uint32_t cursor=v.cursor; v=(struct ciuki_dosvm_save_version){.version=1,.size=sizeof(v),.game=3,.cursor=cursor};
        assert(++count<20);
    }
    assert(v.archive[0] && !strcmp(v.base,old.base));
    /* A real user-written current, and a Reset barrier, may be displaced
     * only through the owner's explicit Restore action. */
    namespace_open(&current,fresh,&archived); OK(dos_save_write(&save,77,sector)); namespace_close(true);
    struct ciuki_dosvm_save_version bad=v; bad.bytes++;
    assert(dosvm_save_versions(CIUKI_DOSVM_SAVE_RESTORE,&bad,&legacy_owner)==-FS_EINVAL && !reservations);
    bad=v; strcpy(bad.archive,"G3-../ESCAPE.BAK");
    assert(dosvm_save_versions(CIUKI_DOSVM_SAVE_RESTORE,&bad,&legacy_owner)==-FS_EINVAL);
    manager_busy=true;
    assert(dosvm_save_versions(CIUKI_DOSVM_SAVE_RESTORE,&v,&legacy_owner)==-FS_EBUSY);
    manager_busy=false;
    assert(dos_save_store_choose(&table,DOS_SAVE_ROOT,&v,rebase_unavailable,0)==-FS_ENOENT);
    struct fat_entry entry; OK(vfs_stat(&table,fresh,&entry));
    unsigned before=rebase_archive_count(3,current.base);
    OK(dosvm_save_versions(CIUKI_DOSVM_SAVE_RESTORE,&v,&legacy_owner));
    assert(!reservations && rebase_archive_count(3,current.base)==before+1);
    OK(vfs_stat(&table,old_path,&entry)); assert(vfs_stat(&table,fresh,&entry)==-FS_ENOENT);
    struct dos_save_identity chosen=current; unsigned calls=0;
    OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&chosen,rebase_verify,&calls,selected,displaced));
    assert(calls==1 && !strcmp(chosen.base,old.base) && !strcmp(selected,old_path));
    /* Selected name is now stale, never restored twice accidentally. */
    assert(dosvm_save_versions(CIUKI_DOSVM_SAVE_RESTORE,&v,&legacy_owner)==-FS_ENOENT);
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,old_path,3));
    struct ciuki_dosvm_command reset={0}; OK(game_data(3,CIUKI_DOSVM_SAVE_RESET,&reset));
    v=(struct ciuki_dosvm_save_version){.version=1,.size=sizeof(v),.game=3};
    do {
        uint32_t cursor=v.cursor;
        v=(struct ciuki_dosvm_save_version){.version=1,.size=sizeof(v),.game=3,.cursor=cursor};
        OK(dosvm_save_versions(CIUKI_DOSVM_SAVE_VERSIONS,&v,&legacy_owner));
        assert(v.archive[0]);
    } while (strcmp(v.base,old.base));
    OK(dosvm_save_versions(CIUKI_DOSVM_SAVE_RESTORE,&v,&legacy_owner));
    OK(vfs_stat(&table,old_path,&entry)); assert(vfs_stat(&table,fresh,&entry)==-FS_ENOENT);
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,old_path,3));
    /* Explicitly selecting an initialized current-base version must also
     * survive the next launch, and archiving it must retire that intent. */
    namespace_open(&current,fresh,&archived); namespace_close(true);
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,fresh,3));
    v=(struct ciuki_dosvm_save_version){.version=1,.size=sizeof(v),.game=3};
    for (;;) {
        uint32_t cursor=v.cursor;
        v=(struct ciuki_dosvm_save_version){.version=1,.size=sizeof(v),.game=3,.cursor=cursor};
        OK(dosvm_save_versions(CIUKI_DOSVM_SAVE_VERSIONS,&v,&legacy_owner)); assert(v.archive[0]);
        if (!strcmp(v.base,current.base)) {
            char candidate[DOS_SAVE_PATH]; snprintf(candidate,sizeof(candidate),"%s\\%s",DOS_SAVE_ROOT,v.archive);
            struct dos_save_file file={.table=&table};
            file.fd=vfs_open(&table,candidate,VFS_READ,VFS_DENY_WRITE,0); assert(file.fd>=0);
            struct dos_save_io io; dos_save_file_io(&file,&io); bool data=true;
            OK(dos_save_has_data(&io,&current,v.bytes,&data)); OK(vfs_close(&table,file.fd));
            if (!data) break;
        }
    }
    OK(dosvm_save_versions(CIUKI_DOSVM_SAVE_RESTORE,&v,&legacy_owner));
    chosen=current; calls=0;
    OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&chosen,rebase_verify,&calls,selected,displaced));
    assert(!calls && !displaced[0] && !strcmp(selected,fresh));
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,fresh,3));
    namespace_open(&current,fresh,&archived); namespace_close(true);
    chosen=current; calls=0;
    OK(dos_save_store_select(&table,DOS_SAVE_ROOT,&chosen,rebase_verify,&calls,selected,displaced));
    assert(calls==1 && !strcmp(chosen.base,old.base) && !strcmp(displaced,fresh));
    puts("PASS fx-dukerestore: launcher-only journal recovers retained base; user files, metadata, deletions and empty directories win; explicit Restore archives written current/Reset; stale, traversal, busy and missing-base refusal");
}
