/* fx-fatalias Round 4: real AH=56h and unified AX=7156h over the direct
 * logical provider. No transaction buffering, whole-sector power cuts.
 * SPDX-License-Identifier: GPL-2.0-only */
static void fatalias_ifs_bind(struct dos_unified *u,struct dfv2_ifs *ifs,struct dfv2_backend *back) {
    memset(u,0,sizeof(*u));
    struct dfv2_layout *l=&u->layout;
    l->cds=(struct dos_file_far){0,0x9000}; l->cds_count=26; l->cds_stride=88;
    l->sda=(struct dos_file_far){0,0x9200}; l->sda_bytes=0x78c;
    l->sft_count=1; l->slot[0]=(struct dos_file_far){0,0x9500};
    l->field[DFV2_DRIVE]=(struct dos_file_far){0x16,0x9200};
    l->drive_dpb=(struct dos_file_far){0,0x9300}; l->lol=(struct dos_file_far){0,0x9400};
    memset(guest+0x90000,0,88*26); memset(guest+0x92000,0,0x78c);
    memset(guest+0x93000,0,26*61); guest[0x92016]=2;
    uint8_t *cds=guest+0x90000+2*88;
    memcpy(cds,"C:\\",4); fs_wr16(cds+0x43,0x4000); fs_wr16(cds+0x4f,2); fs_wr16(cds+0x47,0x8800);
    struct dfv2_ifs_host host={.mount=query_mount};
    dfv2_ifs_init(ifs,u,&ops,&host,1,fixture_generation); dfv2_ifs_backend(ifs,back);
    u->staged=l; OK(back->prepare(back->arg,DFV2_EVENT_BIND,0x2000,0));
    back->commit(back->arg,DFV2_EVENT_BIND,0x2000); u->staged=0;
    CHECK(ifs->active && ifs->owned==12);
}
static bool fatalias_dos_rename(struct dfv2_backend *back,const char *from,const char *to) {
    if (back) {
        strcpy((char *)guest+0x98000,from); strcpy((char *)guest+0x99000,to);
        struct dfv2_call k={.ax=0x7156,.ds=0x9800,.es=0x9900,.flags=0x203};
        struct dfv2_critical critical={0};
        CHECK(back->request(back->arg,DFV2_ROLE_DIRECT,&k,&critical)==DOS_FILE_DONE);
        return !(k.flags&1);
    }
    path_set(from); strcpy((char *)guest+0x50200,to);
    struct dos_file_frame f=frame(0x5600); f.dx=0x100; f.di=0x200;
    enum dos_file_result result=dos_file_dispatch(&bridge,&f,DOS_FILE_V86,0x21);
    if (rename_stop_write && result==DOS_FILE_PENDING && bridge.critical) {
        result=dos_file_complete(&bridge,bridge.token,3,&f);
    }
    CHECK(result==DOS_FILE_DONE || ((rename_power_lost || (rename_stop_write && cancel_request)) && result==DOS_FILE_PENDING));
    return result==DOS_FILE_DONE && !(f.flags&1);
}
static void fatalias_namespace(struct fat_volume *v,uint32_t dir,uint32_t first,
                               const char *old_name,const char *new_name) {
    struct fat_entry old,new,entry; unsigned owners=0; uint32_t cursor=0;
    int a=fat_lookup(v,dir,old_name,&old),b=fat_lookup(v,dir,new_name,&new);
    CHECK((!a && b==-FS_ENOENT) || (!b && a==-FS_ENOENT));
    CHECK((a ? new.first : old.first)==first);
    int e;
    while (!(e=fat_next(v,dir,&cursor,&entry))) {
        if (entry.first!=first) continue;
        owners++; CHECK(!strcmp(entry.name,old_name) || !strcmp(entry.name,new_name));
        char bytes[7]; size_t done; OK(fat_read(v,&entry,0,bytes,sizeof(bytes),&done));
        CHECK(done==sizeof(bytes) && !memcmp(bytes,"payload",sizeof(bytes)));
    }
    CHECK(e==-FS_ENOENT && owners==1);
    struct fat_entry dot,up; OK(fat_lookup(v,dir,".",&dot)); OK(fat_lookup(v,dir,"..",&up));
    CHECK(dot.first==dir && !up.first);
}
static void fatalias_dos_tests(void) {
    unsigned trials=0,committed=0;
    CHECK(device.logical && device.write_cache_state==BLKDEV_CACHE_DISABLED);
    /* Same alias and LFN count, shrinking, and growth into a deleted prefix;
     * each with an old/new slot union in one sector or across sectors. */
    for (unsigned kind=0;kind<6;kind++) for (unsigned lfn=0;lfn<2;lfn++) for (unsigned flush=0;flush<2;flush++) {
        unsigned events=0;
        for (unsigned cut=0;cut<=events;cut++) {
            device.write_cache_state=flush ? BLKDEV_CACHE_ENABLED : BLKDEV_CACHE_DISABLED;
            setup(); CHECK(!volume.transaction);
            struct dos_unified u; struct dfv2_ifs ifs; struct dfv2_backend back;
            if (lfn) fatalias_ifs_bind(&u,&ifs,&back);
            OK(vfs_mkdir(&native_table,"C:/CUT",0));
            struct fat_entry dir,source; OK(vfs_stat(&native_table,"C:/CUT",&dir));
            if (kind>=3) for (unsigned i=0;i<13;i++) {
                char path[40]; snprintf(path,sizeof(path),"C:/CUT/PAD%u",i); lfn_native_file(path,"");
            }
            if (kind%3==2) lfn_native_file("C:/CUT/PREFIX","");
            const char *old_name=kind%3==2 ? "Longname original.txt" : "Longname original document alpha.txt";
            const char *new_name=kind%3==1 ? "UPPER.TXT" : "Longname modified document omega.txt";
            char from[100],to[100]; snprintf(from,sizeof(from),"C:/CUT/%s",old_name); snprintf(to,sizeof(to),"C:/CUT/%s",new_name);
            lfn_native_file(from,"payload"); OK(vfs_stat(&native_table,from,&source));
            CHECK(!strcmp(source.alias,"LONGNA~1.TXT"));
            CHECK(source.index==(kind>=3 ? 18u : 5u));
            CHECK(source.lfn_index==(kind>=3 ? (kind%3==2 ? 16u : 15u) : (kind%3==2 ? 3u : 2u)));
            if (kind%3==2) OK(vfs_delete(&native_table,"C:/CUT/PREFIX"));
            OK(vfs_flush_drive(&native_table,2));
            rename_events=0; rename_cut_at=cut; rename_tracking=true;
            bool success=fatalias_dos_rename(lfn ? &back : 0,from,to);
            rename_tracking=false;
            if (!cut) {
                CHECK(success && !rename_power_lost); events=rename_events; CHECK(events>0);
                struct fat_entry dest; OK(vfs_stat(&native_table,to,&dest));
                CHECK(!strcmp(dest.alias,kind%3==1 ? "UPPER.TXT" : source.alias));
                CHECK(kind<3 ? dest.index==source.index : dest.index!=source.index);
            } else {
                CHECK(rename_power_lost && !success && rename_events==cut); trials++;
            }
            /* Dispose of stale runtime state with the provider still offline.
             * Readonly, nonwriting unmount is fixture cleanup, never recovery. */
            unsigned before=writes;
            if (lfn) back.destroy(back.arg);
            fat_discard_pending(&volume); volume.readonly=true; volume.writable_session=false;
            teardown(); CHECK(writes==before);
            rename_power_lost=false;
            static struct fat_volume recovered; static struct block_cache cold;
            OK(cache_init(&cold,65536)); before=writes;
            OK(fat_mount(&recovered,&cold,&device,0,8192,false)); CHECK(writes==before);
            fatalias_namespace(&recovered,dir.first,source.first,old_name,new_name);
            if (recovered.defrag_redo_count) { CHECK(kind>=3); committed++; }
            OK(fat_unmount(&recovered)); cache_destroy(&cold); CHECK(writes==before);
            OK(cache_init(&cold,65536)); OK(fat_mount(&recovered,&cold,&device,0,8192,true));
            CHECK(!recovered.readonly); fatalias_namespace(&recovered,dir.first,source.first,old_name,new_name);
            CHECK(!memcmp(disk+512,disk+33*512,32*512));
            OK(fat_unmount(&recovered)); cache_destroy(&cold);
        }
        /* One whole-sector namespace write, plus its optional flush. */
        if (kind<3) CHECK(events==(flush ? 2u : 1u));
        printf("PASS fatalias DOS %s logical %s %s cache=%s: %u write/flush cuts, old-or-new exact name, unique owner, intact payload, RO/writable recovery\n",
               lfn ? "AX=7156h" : "AH=56h",kind<3 ? "one-sector" : "two-sector",
               kind%3==0 ? "same-alias" : kind%3==1 ? "shrink" : "grow",flush ? "enabled" : "disabled",events);
    }
    CHECK(trials>0 && committed>0); device.write_cache_state=BLKDEV_CACHE_DISABLED;
    rename_cut_at=rename_events=0;
    printf("PASS fatalias DOS logical crash cuts=%u, committed redo overlays=%u; zero cleanup writes\n",trials,committed);
}

/* Round 5: stop the writer after the first planned directory sector has
 * landed, then admit a reader that did not see the write announcement.
 * It must wait for the retained turn, rather than validate a partial view. */
static struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    bool ready,paused,attempted,completed,waited;
    unsigned mode,sectors,listings;
    uint64_t first_sector;
    uint32_t directory,first;
    struct vfs_table reader;
    struct vfs_find pattern;
} fatalias_live={.lock=PTHREAD_MUTEX_INITIALIZER,.changed=PTHREAD_COND_INITIALIZER};
static const char *fatalias_live_old="Longname original document alpha.txt";
static const char *fatalias_live_new="Longname modified document omega.txt";
static void fatalias_live_listing(bool after) {
    struct fat_entry ent; int e;
    if (!fatalias_live.mode) {
        /* Restart an already resolved listing: parent lookup must not mask
         * a missing gate in vfs_dir_walk_locked itself. */
        struct vfs_find f=fatalias_live.pattern; f.cursor=0;
        e=vfs_find_next(&fatalias_live.reader,&f,&ent);
        if (!e) {
            CHECK(ent.first==fatalias_live.first);
            CHECK(!strcmp(ent.name,after ? fatalias_live_new : fatalias_live_old));
            e=vfs_find_next(&fatalias_live.reader,&f,&ent); CHECK(e==-FS_ENOENT);
            fatalias_live.listings++; return;
        }
    } else {
        vfs_lock(&space,1u<<2); vfs_tag_locked(&space,"find");
        uint32_t cursor=15;
        e=vfs_fat_transaction_locked(&space,&volume,(struct fat_transaction_args){
            .op=fatalias_live.mode==1 ? FAT_TX_LOOKUP : FAT_TX_NEXT,
            .directory=fatalias_live.directory,.name="LONGNA~1.TXT",.directory_cursor=&cursor,.entry=&ent});
        vfs_unlock(&space);
    }
    CHECK(!e && ent.first==fatalias_live.first);
    CHECK(!strcmp(ent.name,after ? fatalias_live_new : fatalias_live_old));
    fatalias_live.listings++;
}
static void *fatalias_live_reader(void *arg) {
    (void)arg;
    for (unsigned i=0;i<4;i++) fatalias_live_listing(false);
    pthread_mutex_lock(&fatalias_live.lock);
    fatalias_live.ready=true; pthread_cond_broadcast(&fatalias_live.changed);
    while (!fatalias_live.paused) pthread_cond_wait(&fatalias_live.changed,&fatalias_live.lock);
    fatalias_live.attempted=true; pthread_cond_broadcast(&fatalias_live.changed);
    pthread_mutex_unlock(&fatalias_live.lock);
    for (unsigned i=0;i<16;i++) fatalias_live_listing(true);
    pthread_mutex_lock(&fatalias_live.lock);
    fatalias_live.completed=true; pthread_cond_broadcast(&fatalias_live.changed);
    pthread_mutex_unlock(&fatalias_live.lock);
    return 0;
}
static void fatalias_live_sector(uint64_t lba) {
    if (lba!=fatalias_live.first_sector && lba!=fatalias_live.first_sector+1) return;
    /* Slot reservations clear newly exposed slots before publishing their
     * owners. Gate only on retirement of old LFN slot 15. */
    pthread_mutex_lock(&disk_lock);
    bool retired=disk[fatalias_live.first_sector*512+15*32]==0xe5;
    pthread_mutex_unlock(&disk_lock);
    if (!retired) return;
    fatalias_live.sectors|=lba==fatalias_live.first_sector ? 1u : 2u;
    if (lba!=fatalias_live.first_sector || fatalias_live.paused) return;
    pthread_mutex_lock(&fatalias_live.lock);
    fatalias_live.paused=true; pthread_cond_broadcast(&fatalias_live.changed);
    while (!fatalias_live.attempted) pthread_cond_wait(&fatalias_live.changed,&fatalias_live.lock);
    pthread_mutex_unlock(&fatalias_live.lock);
    struct timespec begin,now,delay={0,100000}; CHECK(!clock_gettime(CLOCK_MONOTONIC,&begin));
    for (;;) {
        /* Device windows retain the turn but release namespace/volume
         * admission. Waiting readers must release their tickets too, so
         * the writer can resume without a FIFO/turn deadlock. */
        vfs_lock(&space,0);
        bool queued=space.turn_waiters[2]!=0;
        CHECK(space.turn_depth[2] && space.turn_owner[2]==fs_task_token());
        vfs_unlock(&space);
        if (queued) { fatalias_live.waited=true; break; }
        pthread_mutex_lock(&fatalias_live.lock); bool completed=fatalias_live.completed; pthread_mutex_unlock(&fatalias_live.lock);
        CHECK(!completed); CHECK(!clock_gettime(CLOCK_MONOTONIC,&now)); CHECK(now.tv_sec-begin.tv_sec<10);
        nanosleep(&delay,0);
    }
}
static void fatalias_live_tests(void) {
    CHECK(device.logical);
    for (unsigned lfn=0;lfn<2;lfn++) for (unsigned strict=0;strict<2;strict++) for (unsigned mode=0;mode<3;mode++) {
        device.write_cache_state=strict ? BLKDEV_CACHE_ENABLED : BLKDEV_CACHE_DISABLED;
        setup(); volume.strict_names=strict;
        struct dos_unified u; struct dfv2_ifs ifs; struct dfv2_backend back;
        if (lfn) fatalias_ifs_bind(&u,&ifs,&back);
        OK(vfs_mkdir(&native_table,"C:/LIVE",0));
        for (unsigned i=0;i<13;i++) { char p[40]; snprintf(p,sizeof(p),"C:/LIVE/PAD%u",i); lfn_native_file(p,""); }
        char from[100],to[100]; snprintf(from,sizeof(from),"C:/LIVE/%s",fatalias_live_old); snprintf(to,sizeof(to),"C:/LIVE/%s",fatalias_live_new);
        lfn_native_file(from,"payload");
        struct fat_entry dir,source; OK(vfs_stat(&native_table,"C:/LIVE",&dir)); OK(vfs_stat(&native_table,from,&source));
        CHECK(source.lfn_index==15 && source.index==18 && !strcmp(source.alias,"LONGNA~1.TXT"));
        OK(vfs_flush_drive(&native_table,2));
        OK(vfs_table_init(&space,&fatalias_live.reader,2));
        OK(vfs_find_first(&fatalias_live.reader,"C:/LIVE/Longname*",0,&fatalias_live.pattern,&source));
        fatalias_live.mode=mode; fatalias_live.directory=dir.first; fatalias_live.first=source.first;
        fatalias_live.first_sector=volume.data_sector+(dir.first-2)*volume.spc;
        fatalias_live.ready=fatalias_live.paused=fatalias_live.attempted=fatalias_live.completed=fatalias_live.waited=false;
        fatalias_live.sectors=fatalias_live.listings=0;
        pthread_t reader; OK(pthread_create(&reader,0,fatalias_live_reader,0));
        pthread_mutex_lock(&fatalias_live.lock);
        while (!fatalias_live.ready) pthread_cond_wait(&fatalias_live.changed,&fatalias_live.lock);
        pthread_mutex_unlock(&fatalias_live.lock);
        rename_live_write=fatalias_live_sector;
        CHECK(fatalias_dos_rename(lfn ? &back : 0,from,to));
        rename_live_write=0; CHECK(fatalias_live.paused); OK(pthread_join(reader,0));
        CHECK(fatalias_live.waited && fatalias_live.sectors==3 && fatalias_live.listings==20);
        fatalias_namespace(&volume,dir.first,source.first,fatalias_live_old,fatalias_live_new);
        vfs_table_destroy(&fatalias_live.reader);
        if (lfn) back.destroy(back.arg);
        teardown();
        printf("PASS fatalias live %s logical two-sector %s strict=%u cache=%s: reader queued after first sector, 20 exact endpoint scans, unique owner and intact payload\n",
               lfn ? "AX=7156h" : "AH=56h",mode==0 ? "listing" : mode==1 ? "TX_LOOKUP" : "TX_NEXT",strict,strict ? "enabled" : "disabled");
    }
    device.write_cache_state=BLKDEV_CACHE_DISABLED;
}

/* Round 6: a recoverable provider failure leaves the device online. Inspect
 * the mounted namespace after DOS has returned, before any recovery/remount. */
static struct {
    uint64_t sector;
    unsigned after,seen,kind;
    bool fired;
} fatalias_early;
static int fatalias_early_sector(uint64_t lba) {
    if (fatalias_early.fired || (lba!=fatalias_early.sector && lba!=fatalias_early.sector+1)) return 0;
    /* Ignore reservation writes that expose empty destination slots. */
    if (disk[fatalias_early.sector*512+15*32]!=0xe5) return 0;
    if (++fatalias_early.seen!=fatalias_early.after) return 0;
    fatalias_early.fired=true;
    if (!fatalias_early.kind) { cancel_request=true; return 0; }
    return fatalias_early.kind==1 ? -FS_ENOSPC : -FS_EIO;
}
static void fatalias_early_view(uint32_t dir,uint32_t first) {
    fatalias_namespace(&volume,dir,first,fatalias_live_old,fatalias_live_new);
    struct vfs_find find; struct fat_entry ent;
    OK(vfs_find_first(&native_table,"C:/EARLY/Longname*",0,&find,&ent));
    CHECK(ent.first==first && !strcmp(ent.name,fatalias_live_new));
    CHECK(vfs_find_next(&native_table,&find,&ent)==-FS_ENOENT);
    CHECK(!space.turn_depth[2] && !space.active && !space.reserved);
}
static void fatalias_early_tests(void) {
    unsigned cases=0;
    CHECK(device.logical);
    for (unsigned lfn=0;lfn<2;lfn++) for (unsigned strict=0;strict<2;strict++)
    for (unsigned flush=0;flush<2;flush++) for (unsigned kind=0;kind<3;kind++) for (unsigned after=1;after<=2;after++) {
        device.write_cache_state=flush ? BLKDEV_CACHE_ENABLED : BLKDEV_CACHE_DISABLED;
        setup(); volume.strict_names=strict;
        struct dos_unified u; struct dfv2_ifs ifs; struct dfv2_backend back;
        if (lfn) fatalias_ifs_bind(&u,&ifs,&back);
        OK(vfs_mkdir(&native_table,"C:/EARLY",0));
        for (unsigned i=0;i<13;i++) { char p[40]; snprintf(p,sizeof(p),"C:/EARLY/PAD%u",i); lfn_native_file(p,""); }
        char from[100],to[100]; snprintf(from,sizeof(from),"C:/EARLY/%s",fatalias_live_old); snprintf(to,sizeof(to),"C:/EARLY/%s",fatalias_live_new);
        lfn_native_file(from,"payload");
        struct fat_entry dir,source; OK(vfs_stat(&native_table,"C:/EARLY",&dir)); OK(vfs_stat(&native_table,from,&source));
        CHECK(source.lfn_index==15 && source.index==18);
        OK(vfs_flush_drive(&native_table,2));
        fatalias_early.sector=volume.data_sector+(dir.first-2)*volume.spc;
        fatalias_early.after=after; fatalias_early.seen=0; fatalias_early.kind=kind; fatalias_early.fired=false;
        rename_stop_write=fatalias_early_sector;
        CHECK(!fatalias_dos_rename(lfn ? &back : 0,from,to));
        rename_stop_write=0;
        CHECK(fatalias_early.fired && fatalias_early.seen==after && !rename_power_lost);
        cancel_request=false;
        unsigned before=writes;
        fatalias_early_view(dir.first,source.first); CHECK(writes==before);
        CHECK(volume.readonly && volume.defrag_redo_count==2);
        /* Even a failed unmount replay retains the same complete endpoint.
         * Half the cases instead simulate a cold restart without cleanup I/O. */
        if (after==2) {
            fail_write=1; CHECK(fat_prepare_unmount(&volume)==-FS_EIO); fail_write=0;
            CHECK(volume.defrag_redo_count==2); fatalias_early_view(dir.first,source.first);
            /* The fixture acknowledges the prior write error for disposal;
             * production replay does not clear the session's error status. */
            CHECK(fat_prepare_unmount(&volume)==-FS_EROFS);
            CHECK(!volume.defrag_redo_count);
        }
        if (lfn) back.destroy(back.arg);
        if (after==1) fat_discard_pending(&volume);
        volume.writable_session=false; before=writes;
        teardown(); CHECK(writes==before);
        static struct fat_volume recovered; static struct block_cache cold;
        OK(cache_init(&cold,65536)); before=writes;
        OK(fat_mount(&recovered,&cold,&device,0,8192,false)); CHECK(writes==before);
        fatalias_namespace(&recovered,dir.first,source.first,fatalias_live_old,fatalias_live_new);
        struct fat_entry ent; OK(fat_lookup(&recovered,dir.first,fatalias_live_new,&ent));
        CHECK(!strcmp(ent.name,fatalias_live_new));
        CHECK(after==1 ? recovered.defrag_redo_count==2 : !recovered.defrag_redo_count);
        OK(fat_enable_write(&recovered)); CHECK(!recovered.defrag_redo_count && !recovered.readonly);
        fatalias_namespace(&recovered,dir.first,source.first,fatalias_live_old,fatalias_live_new);
        OK(fat_unmount(&recovered)); cache_destroy(&cold); cases++;
        printf("PASS fatalias early %s %s after sector=%u strict=%u cache=%s: mounted endpoint, replay retry and same cold endpoint\n",
               lfn ? "AX=7156h" : "AH=56h",kind==0 ? "cancel" : kind==1 ? "ENOSPC" : "EIO",after,strict,flush ? "enabled" : "disabled");
    }
    device.write_cache_state=BLKDEV_CACHE_DISABLED;
    printf("PASS fatalias early: %u logical error exits, zero live allocation/request leaks\n",cases);
}
