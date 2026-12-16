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
    CHECK(result==DOS_FILE_DONE || (rename_power_lost && result==DOS_FILE_PENDING));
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
