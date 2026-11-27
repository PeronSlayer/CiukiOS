/* Games-size disk through the VM journal and production title/save managers.
 * Included by persistent_saves_test.c; no guest or canonical image build.
 * SPDX-License-Identifier: GPL-2.0-only */
static char manager_text[CIUKI_DOSVM_TITLE_TEXT_MAX];
int copy_to_user(uint32_t dst,const void *src,uint32_t bytes)
{
    assert(dst==0x1000 && bytes<sizeof(manager_text));
    memset(manager_text,0,sizeof(manager_text)); memcpy(manager_text,src,bytes); return 0;
}
int dosvm_titles_list(const struct dos_identity *,uint32_t,uint32_t,uint32_t *,uint32_t *,uint32_t *);
int dosvm_titles_remove(const struct dos_identity *,const char *,uint32_t *);
static void large_entry(uint8_t *entry,const char name[11],uint8_t attr,uint16_t cluster,uint32_t bytes)
{
    memcpy(entry,name,11); entry[11]=attr; fs_wr16(entry+26,cluster); fs_wr32(entry+28,bytes);
}
static void large_remount(uint32_t sectors)
{
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,sectors,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
}
static void large_manager_test(void)
{
    enum { sectors=524288, start=63, reserved=73, fats=256, roots=32, spc=16,
           data=start+reserved+2*fats+roots, game=20000, title=20001, program=20002, saved=20003,
           save_lba=data+(saved-2)*spc, outer_sectors=655360, outer_fats=160 };
    uint8_t *image=calloc(sectors,512), *outer=calloc(outer_sectors,512); assert(image && outer);
    uint8_t *b=image+start*512u;
    image[446]=0x80; image[450]=0x0e; fs_wr32(image+454,start); fs_wr32(image+458,sectors-start);
    fs_wr16(image+510,0xaa55);
    b[0]=0xeb; b[1]=0x3c; b[2]=0x90; memcpy(b+3,"CIULARGE",8);
    fs_wr16(b+11,512); b[13]=spc; fs_wr16(b+14,reserved); b[16]=2; fs_wr16(b+17,512);
    b[21]=0xf8; fs_wr16(b+22,fats); fs_wr16(b+24,63); fs_wr16(b+26,16);
    fs_wr32(b+28,start); fs_wr32(b+32,sectors-start); b[38]=0x29;
    memcpy(b+43,"NO NAME    ",11); memcpy(b+54,"FAT16   ",8); fs_wr16(b+510,0xaa55);
    for (unsigned i=0;i<2;i++) {
        uint8_t *fat=b+(reserved+i*fats)*512u;
        fs_wr16(fat,0xfff8); fs_wr16(fat+2,0xffff); fs_wr16(fat+6,0xffff);
        for (unsigned cluster=game;cluster<=saved;cluster++) fs_wr16(fat+cluster*2,0xffff);
    }
    uint8_t *root=b+(reserved+2*fats)*512u;
    large_entry(root,"GAME       ",FAT_ATTR_DIR,game,0);
    large_entry(root+32,"KEEP    TXT",0,3,4);
    memcpy(image+(data+spc)*512u,"keep",4);
    uint8_t *dir=image+(data+(game-2)*spc)*512u;
    large_entry(dir,".          ",FAT_ATTR_DIR,game,0);
    large_entry(dir+32,"..         ",FAT_ATTR_DIR,0,0);
    large_entry(dir+64,"HIGH       ",FAT_ATTR_DIR,title,0);
    dir=image+(data+(title-2)*spc)*512u;
    large_entry(dir,".          ",FAT_ATTR_DIR,title,0);
    large_entry(dir+32,"..         ",FAT_ATTR_DIR,game,0);
    large_entry(dir+64,"RUN     COM",0,program,1);
    large_entry(dir+96,"SAVE    DAT",0,saved,11);
    image[(data+(program-2)*spc)*512u]=0xc3;
    memcpy(image+save_lba*512u,"old level 0",11);
    assert(save_lba>DOS_SAVE_SECTORS && data+(game-2)*spc>DOS_SAVE_SECTORS);

    /* fx-beta-uninstall protects every base title. Install HIGH in the COW
     * instead, retaining the upper-half clusters this regression exercises. */
    const uint32_t installed_lba[]={start+reserved+title*2/512,
        start+reserved+fats+title*2/512,data+(game-2)*spc,
        data+(title-2)*spc,data+(program-2)*spc};
    uint8_t installed[5][512];
    for (unsigned i=0;i<5;i++) memcpy(installed[i],image+installed_lba[i]*512u,512);
    for (unsigned i=0;i<2;i++)
        for (unsigned cluster=title;cluster<=saved;cluster++)
            fs_wr16(image+(start+reserved+i*fats)*512u+cluster*2,0);
    memset(image+installed_lba[2]*512u+64,0,32);
    memset(image+installed_lba[3]*512u,0,512);
    memset(image+installed_lba[4]*512u,0,512);

    /* A full stored 256 MiB base also catches the managers' old file-size
     * guard, rather than only exercising a tiny base with a sparse tail. */
    memcpy(outer,b,512); fs_wr16(outer+14,1); fs_wr16(outer+22,outer_fats);
    fs_wr32(outer+28,0); fs_wr32(outer+32,outer_sectors);
    for (unsigned i=0;i<2;i++) {
        fs_wr16(outer+(1+i*outer_fats)*512u,0xfff8);
        fs_wr16(outer+(1+i*outer_fats)*512u+2,0xffff);
    }
    system_device=(struct blkdev){.read=memory_read,.write=memory_write,.flush=memory_flush,
        .capacity=outer_sectors,.sector_size=512,.write_cache_state=BLKDEV_CACHE_DISABLED,.ctx=outer};
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,outer_sectors,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    OK(vfs_mkdir(&table,"C:\\SYSTEM",0)); OK(vfs_mkdir(&table,"C:\\SYSTEM\\DOS",0));
    OK(vfs_mkdir(&table,"C:\\Documents",0)); manager_storage.ready=true;
    int fd=vfs_open(&table,"C:\\BASE.IMG",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(fd>=0);
    for (unsigned at=0;at<sectors*512u;at+=1024u*1024u) {
        size_t done=0; OK(vfs_write(&table,fd,image+at,1024u*1024u,&done)); assert(done==1024u*1024u);
    }
    OK(vfs_commit(&table,fd)); OK(vfs_close(&table,fd));
    struct dos_save_identity id=identity(1,'a'); uint8_t digest[32];
    sha256(image,sectors*512u,digest); sha256_hex(digest,id.base);
    uint8_t sector[512]={0},got[512]; memcpy(sector,"new level 7",11);
    /* Both namespaces commit and reopen through the production provider.
     * Drop the file-volume/cache ownership between opens, as at reboot. */
    for (unsigned which=0;which<2;which++) {
        id.game=which ? DOS_SAVE_DESKTOP : 1;
        struct blkdev *p=durability_provider_open(&space,&id);
        assert(p->capacity==sectors && durability_provider_save()->sectors==sectors);
        for (unsigned i=0;i<5;i++) OK(p->write(p,installed_lba[i],1,installed[i]));
        OK(p->write(p,save_lba,1,sector));
        OK(p->write(p,sectors-1,1,sector));
        OK(durability_provider_orderly_close()); durability_provider_close();
        large_remount(outer_sectors);
        p=durability_provider_open(&space,&id);
        assert(durability_provider_save()->sealed && durability_provider_save()->rows==7);
        OK(p->read(p,save_lba,1,got)); assert(!memcmp(got,sector,512));
        OK(p->read(p,sectors-1,1,got)); assert(!memcmp(got,sector,512));
        durability_provider_close();
    }
    OK(vfs_rename(&table,"C:\\BASE.IMG","C:\\SYSTEM\\DOS\\UNIFIED.IMG"));
    struct ciuki_dosvm_command command={0};
    /* Both the newly installed executable and its save differ from the base. */
    OK(game_data(1,CIUKI_DOSVM_SAVE_EXPORT,&command)); assert(command.changed==2 && !reservations);
    char path[128]; snprintf(path,sizeof(path),"%s\\GAME\\HIGH\\SAVE.DAT",command.name);
    read_file(&table,path,"new level 7");
    snprintf(path,sizeof(path),"%s\\GAME\\HIGH\\RUN.COM",command.name);
    read_file(&table,path,"\xc3");
    uint32_t bytes=0,count=0,journal=0,kib=0;
    OK(dosvm_titles_list(&legacy_owner,0x1000,sizeof(manager_text),&bytes,&count,&journal));
    assert(count==1 && journal==1 && bytes && strstr(manager_text,"HIGH\t"));
    OK(dosvm_titles_remove(&legacy_owner,"HIGH",&kib)); assert(kib);
    OK(dosvm_titles_list(&legacy_owner,0x1000,sizeof(manager_text),&bytes,&count,&journal));
    assert(!count && !bytes && journal==1);
    large_remount(outer_sectors);
    /* Reopen the journal independently after removal, checking all freed
     * high clusters, unrelated data, and the committed high save record. */
    save=(struct dos_save){.sectors=sectors}; save_file=(struct dos_save_file){.table=&table};
    char journal_path[DOS_SAVE_PATH]; unsigned archived=0;
    OK(dos_save_store_open(&save_file,&save,&id,DOS_SAVE_ROOT,journal_path,&archived)); assert(!archived);
    OK(dos_save_read(&save,save_lba,got)); assert(!memcmp(got,sector,512));
    for (unsigned i=0;i<2;i++) {
        OK(dos_save_read(&save,start+reserved+i*fats+title*2/512,got));
        for (unsigned cluster=title;cluster<=saved;cluster++) assert(!fs_rd16(got+(cluster*2)%512));
    }
    struct blkdev old_base=base_device,old_merged=merged_device;
    base_device=system_device; base_device.capacity=sectors; base_device.ctx=image; base_device.logical=true;
    merged_device=base_device; merged_device.read=merged_read; merged_device.write=merged_write; merged_device.flush=merged_flush;
    struct partition_table parts; struct blkpart part;
    OK(partition_scan(&merged_device,&parts));
    OK(blkpart_init(&part,&merged_device,partition_dos_primary(&parts)));
    blkpart_device(&part)->logical=true;
    struct dos_file_volume *view=calloc(1,sizeof(*view)); assert(view);
    OK(dos_file_volume_open(view,&cache,blkpart_device(&part),false));
    read_file(&view->table,"C:\\KEEP.TXT","keep");
    struct fat_entry entry; assert(vfs_stat(&view->table,"C:\\GAME\\HIGH",&entry)==-FS_ENOENT);
    OK(dos_file_volume_close(view)); free(view);
    base_device=old_base; merged_device=old_merged;
    namespace_close(true);
    fd=vfs_open(&table,"C:\\SYSTEM\\DOS\\UNIFIED.IMG",VFS_READ,VFS_DENY_WRITE,0); assert(fd>=0);
    uint64_t pos; size_t done;
    OK(vfs_seek(&table,fd,save_lba*512u,VFS_SEEK_SET,&pos));
    OK(vfs_read(&table,fd,got,512,&done)); assert(done==512 && !memcmp(got,"old level 0",11));
    for (unsigned i=0;i<5;i++) {
        OK(vfs_seek(&table,fd,installed_lba[i]*512u,VFS_SEEK_SET,&pos));
        OK(vfs_read(&table,fd,got,512,&done));
        assert(done==512 && !memcmp(got,image+installed_lba[i]*512u,512));
    }
    OK(vfs_close(&table,fd));
    vfs_table_destroy(&table); OK(vfs_detach(&space,2)); vfs_destroy(&space); cache_destroy(&cache);
    free(image); free(outer); system_device.ctx=system_disk; system_device.capacity=SYSTEM_SECTORS;
    puts("PASS Games 256 MiB: upper-half file and last sector commit/reopen; production title list/remove/reopen and save export; base unchanged");
}
