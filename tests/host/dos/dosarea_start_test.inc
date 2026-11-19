/* fx-dosarea: the launch-time journal selection is bounded by metadata.
 * T23 da2b6d17 (and 5aa45cc4, second launch): every Warcraft II launch
 * whose title journal held only launcher bookkeeping (24 KB) spent 78-80 s
 * in dos_save_store_select, classifying that journal "system only" by
 * reading every file of the 54.7 MB unified base and of the view, in both
 * directions, sector by sector. The figures below are bytes read from the
 * host system disk during one selection (memory_read, copy_measuring). */
static uint64_t dosarea_select(struct dos_save_identity *id,unsigned *calls,char selected[DOS_SAVE_PATH],
                               char empty[DOS_SAVE_PATH],int *result)
{
    copy_read_bytes=0; copy_commands=0; copy_measuring=true;
    *result=dos_save_store_select(&table,DOS_SAVE_ROOT,id,rebase_verify,calls,selected,empty);
    copy_measuring=false;
    return copy_read_bytes;
}
static void dosarea_journal(const struct dos_save_identity *id,char path[DOS_SAVE_PATH],
                            struct dos_file_volume *guest,int user_change)
{
    struct dos_save_identity copy=*id; unsigned archived;
    namespace_open(&copy,path,&archived); assert(!archived);
    OK(dos_file_volume_open(guest,&cache,&merged_device,true));
    write_file(&guest->table,"C:\\LAUNCH.TMP","launcher scratch");
    if (user_change==2) write_file(&guest->table,"C:\\GAME00.SAV","a saved game"); /* Duke's saves */
    if (user_change==1) {
        /* Same size, same metadata, different bytes: only the data
         * sectors in the journal tell it apart from the base. */
        struct fat_entry before; OK(vfs_stat(&guest->table,"C:\\GAME03.DAT",&before));
        int fd=vfs_open(&guest->table,"C:\\GAME03.DAT",VFS_WRITE,VFS_DENY_ALL,0); assert(fd>=0);
        uint64_t pos; OK(vfs_seek(&guest->table,fd,70000,VFS_SEEK_SET,&pos));
        size_t done=0; OK(vfs_write(&guest->table,fd,"SAVE",4,&done)); assert(done==4);
        OK(vfs_commit(&guest->table,fd)); OK(vfs_close(&guest->table,fd));
        OK(vfs_times(&guest->table,"C:\\GAME03.DAT",&before.times));
        struct fat_entry after; OK(vfs_stat(&guest->table,"C:\\GAME03.DAT",&after));
        assert(after.size==before.size && !memcmp(&after.times,&before.times,sizeof(after.times)));
    }
    OK(dos_file_volume_close(guest)); namespace_close(true);
}
static void dosarea_start_tests(struct dos_file_volume *guest)
{
    /* A base mostly filled by its files, as the unified base is. */
    static char text[96u*1024u];
    memset(text,'w',sizeof(text)-1); text[sizeof(text)-1]=0;
    format(base_disk,DISK_SECTORS);
    OK(dos_file_volume_open(guest,&cache,&base_device,true));
    uint64_t content=0;
    for (unsigned i=0;i<24;i++) {
        char name[24]; snprintf(name,sizeof(name),"C:\\GAME%02u.DAT",i);
        for (size_t k=0;k+1<sizeof(text);k+=4096) text[k]=(char)('A'+(i+k/4096)%26);
        write_file(&guest->table,name,text); content+=sizeof(text)-1;
    }
    write_file(&guest->table,"C:\\KEEP.TXT","base default");
    OK(dos_file_volume_close(guest));
    rebase_image("C:\\SYSTEM\\DOS\\UNIFIED.IMG",base_disk);
    struct dos_save_identity current={.kernel=2}; uint8_t digest[32];
    sha256(base_disk,sizeof(base_disk),digest); sha256_hex(digest,current.base);
    const uint64_t image=sizeof(base_disk);
    char path[DOS_SAVE_PATH],selected[DOS_SAVE_PATH],empty[DOS_SAVE_PATH];
    unsigned calls; int result;

    /* A: no archive of another base exists (the trial machine's case). The
     * classification cannot change the result and is not computed. */
    current.game=4;
    dosarea_journal(&current,path,guest,0);
    struct dos_save_identity chosen=current; calls=0;
    uint64_t a=dosarea_select(&chosen,&calls,selected,empty,&result);
    OK(result); assert(!calls && !strcmp(selected,path) && !empty[0] && !strcmp(chosen.base,current.base));
    printf("fx-dosarea start A (no archive): select read %llu bytes (base image %llu, file content %llu)\n",
           (unsigned long long)a,(unsigned long long)image,(unsigned long long)content);
    assert(a<=256u*1024u); /* namespace directory only; pre-fix: image hash plus four passes over the content */

    /* B: an archive of a retained base exists, so the classification runs.
     * Files the journal never touched are not re-read. */
    struct dos_save_identity old=current; old.game=current.game=6; memcpy(old.base,rebase_old_sha,65);
    char old_path[DOS_SAVE_PATH]; unsigned archived; uint8_t sector[512]; memset(sector,0x4b,sizeof(sector));
    namespace_open(&old,old_path,&archived); OK(dos_save_write(&save,77,sector)); namespace_close(true);
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,old_path,old.game));
    dosarea_journal(&current,path,guest,0);
    chosen=current; calls=0;
    uint64_t b=dosarea_select(&chosen,&calls,selected,empty,&result);
    OK(result); assert(calls==1 && !strcmp(chosen.base,old.base) && !strcmp(empty,path) && strstr(selected,".BAK"));
    printf("fx-dosarea start B (archive, launcher-only journal): select read %llu bytes\n",(unsigned long long)b);
    /* The harness has no dosvm_image_verify stamp, so the classification's
     * own base check hashes the image once (the kernel uses the stamp). */
    assert(b<=image+1024u*1024u); /* pre-fix: image plus about four times the content */

    /* C: same metadata, changed bytes: the data sectors in the journal keep
     * the byte comparison, so the user's data still wins (no recovery). */
    current.game=7; old.game=7;
    namespace_open(&old,old_path,&archived); OK(dos_save_write(&save,77,sector)); namespace_close(true);
    OK(dos_save_store_archive(&table,DOS_SAVE_ROOT,old_path,old.game));
    dosarea_journal(&current,path,guest,1);
    chosen=current; calls=0;
    uint64_t c=dosarea_select(&chosen,&calls,selected,empty,&result);
    OK(result); assert(!calls && !strcmp(selected,path) && !empty[0] && !strcmp(chosen.base,current.base));
    printf("fx-dosarea start C (archive, user bytes changed in place): select read %llu bytes\n",(unsigned long long)c);
    /* D: Duke Nukem 3D's case (owner 21:05, same boot: 7.6 s from
     * vm-create to vm_start): a journal with real saves, no archive. */
    current.game=8;
    dosarea_journal(&current,path,guest,2);
    chosen=current; calls=0;
    uint64_t d=dosarea_select(&chosen,&calls,selected,empty,&result);
    OK(result); assert(!calls && !strcmp(selected,path) && !empty[0]);
    printf("fx-dosarea start D (saves, no archive): select read %llu bytes\n",(unsigned long long)d);
    assert(d<=256u*1024u);
    /* Start budget (docs/validation/fx-dosarea.md). T23 model: the 80 s
     * Warcraft II selection read about 4 x the unified base's ~50 MB of
     * files, about 2.5 MB/s through the VFS; at that rate the 256 KiB
     * metadata bound of A and D is about 0.1 s of the 1 s vm-create
     * budget, against 80 s (Warcraft II) and 7.6 s (Duke Nukem 3D) before. */
    double model_ms=(double)(a>d ? a : d)/(2.5*1024.0*1024.0)*1000.0;
    printf("fx-dosarea start budget: selection %.0f ms on the T23 model (budget 1000 ms for vm-create)\n",model_ms);
    assert(model_ms<1000.0);
    printf("PASS fx-dosarea start: launch-time selection reads metadata only (A %llu D %llu B-image %lld bytes); retained-archive recovery and in-place user changes unchanged\n",
           (unsigned long long)a,(unsigned long long)d,(long long)b-(long long)image);
}
