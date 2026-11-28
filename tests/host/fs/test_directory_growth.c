/* Every physical publication/recovery cut while a live directory grows.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main previous_fs_main
#include "test_fs.c"
#undef main

static uint32_t directory,tail;
static unsigned fillers;
static unsigned active_cut,active_mode;
static bool root_case,direct_case,mkdir_case,lazy_case;
static char leaf[256],fullpath[FS_PATH_BYTES];
static int (*original_flush)(struct blkdev *);
static unsigned interrupt_at,interrupt_seen;
static int interrupt_result;
static int interrupt_flush(struct blkdev *dev) {
    if (++interrupt_seen==interrupt_at) return interrupt_result;
    return original_flush(dev);
}
static uint32_t geometry_sector(uint32_t cluster) { return vol.data_sector+(cluster-2)*vol.spc; }
static uint32_t raw_link(struct fake *f, unsigned copy, uint32_t cluster) {
    uint32_t off=cluster*(vol.type/8); uint8_t b[512];
    OK(fake_raw_read(f,vol.reserved+copy*vol.fat_sectors+off/512,b));
    return vol.type==32 ? fs_rd32(b+off%512)&0xfffffff : fs_rd16(b+off%512);
}
static void record_checksum(uint8_t b[512]) {
    uint32_t crc=0xffffffffu;
    for (unsigned i=0;i<508;i++) {
        crc^=b[i];
        for (unsigned k=0;k<8;k++) crc=crc&1 ? 0xedb88320u^(crc>>1) : crc>>1;
    }
    fs_wr32(b+508,~crc);
}
static uint32_t mismatch_target(struct fake *f) {
    uint32_t a=raw_link(f,0,tail),b=raw_link(f,1,tail);
    if (a==b) return 0;
    return a>=2 && a<vol.clusters+2 ? a : b>=2 && b<vol.clusters+2 ? b : 0;
}
static void assert_clean(struct fake *f) {
    for (unsigned copy=0;copy<2;copy++) {
        struct scan_result s=independent_scan(f->fd,copy);
        CHECK(!s.lost && !s.crosslinks && !s.corrupt && !s.divergent && !s.dirty);
    }
}
static void check_names(void) {
    struct fat_entry e;
    for (unsigned i=0;i<fillers;i++) {
        char name[32]; snprintf(name,sizeof(name),"Fill%05u",i);
        OK(fat_lookup(&vol,directory,name,&e)); CHECK(!e.size && !e.first);
    }
    int ecode=fat_lookup(&vol,directory,leaf,&e);
    CHECK(!ecode || ecode==-FS_ENOENT);
    if (!ecode) {
        CHECK(!strcmp(e.name,leaf));
        CHECK((bool)(e.attr&FAT_ATTR_DIR)==mkdir_case);
        if (!mkdir_case) CHECK(!e.size && !e.first);
    }
    OK(vfs_stat(&table,"C:/SHORT.BIN",&e)); CHECK(e.size==12345);
    size_t got; OK(fat_read(&vol,&e,0,readback,12345,&got)); CHECK(got==12345);
    for (unsigned i=0;i<got;i++) CHECK(readback[i]==seed(i));
}
static int new_entry(void) {
    if (direct_case) {
        struct fat_entry file;
        return fat_create(&vol,directory,leaf,mkdir_case ? FAT_ATTR_DIR : 0,&file);
    }
    if (mkdir_case) return vfs_mkdir(&table,fullpath,0);
    int h=vfs_open(&table,fullpath,VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,0,0);
    return h<0 ? h : vfs_close(&table,h);
}
static int work(struct fake *f, unsigned cut) {
    mounted(f,true); CHECK(!vol.readonly);
    /* Keep old tail/new cluster in different FAT sectors AND different
     * bitmap windows on FAT32. This also defeats accidental FAT coalescing. */
    vol.next_free=vol.clusters-64;
    f->events=0; f->cut_at=cut;
    int e=new_entry();
    if (!e) e=fat_commit(&vol);
    abandon(); return e;
}
static int retry_work(struct fake *f,unsigned stage,int error,unsigned cut) {
    mounted(f,true); vol.next_free=vol.clusters-64;
    original_flush=f->dev.flush; interrupt_seen=0; interrupt_at=stage; interrupt_result=error;
    f->dev.flush=interrupt_flush;
    int e=new_entry();
    if (!e) e=fat_commit(&vol);
    f->dev.flush=original_flush;
    if (e!=error || vol.readonly || cache_error(&cache,&f->dev))
        fprintf(stderr,"growth interrupted stage=%u seen=%u expected=%d result=%d ro=%x cache=%d\n",
                stage,interrupt_seen,error,e,vol.ro_reasons,cache_error(&cache,&f->dev));
    CHECK(e==error && !vol.readonly && !cache_error(&cache,&f->dev));
    f->events=0; f->cut_at=cut;
    e=new_entry(); if (e==-FS_EEXIST) e=0;
    if (!e) e=fat_commit(&vol);
    abandon(); return e;
}
static void cut_state(struct fake *f, unsigned cut) {
    CHECK(work(f,cut)<0 && f->cut); fake_power_loss(f);
}
static int background_finish(void) {
    unsigned turns=0;int e=0;
    while (vol.census && !e) {
        CHECK(++turns<100000);
        e=fat_census_step(&vol,1); if (e>0) e=0;
    }
    return e;
}
static void recover(struct fake *f, bool fallback) {
    if (lazy_case) {
        OK(cache_init(&cache,fallback ? 64*1024 : 0));
        OK(fat_mount_lazy(&vol,&cache,&f->dev,0,f->dev.capacity)); CHECK(vol.mount_pending);
        if (fallback) fs_host_page_fail=1;
        OK(background_finish()); fs_host_page_fail=0;
        if (fallback) CHECK(vol.scan_passes>1);
        CHECK(!vol.mount_pending); OK(fat_enable_write(&vol));
        vfs_init(&vfs); OK(vfs_attach(&vfs,2,&vol)); OK(vfs_table_init(&vfs,&table,2));
    } else if (!fallback) mounted(f,true);
    else {
        OK(cache_init(&cache,64*1024));
        fs_host_page_fail=1; /* fail only the first ownership bitmap page */
        OK(fat_mount(&vol,&cache,&f->dev,0,f->dev.capacity,false)); fs_host_page_fail=0;
        CHECK(vol.scan_passes>1);
        /* Force fallback again during repair's independent complete proof. */
        fs_host_page_fail=1; OK(fat_enable_write(&vol)); fs_host_page_fail=0;
        vfs_init(&vfs); OK(vfs_attach(&vfs,2,&vol)); OK(vfs_table_init(&vfs,&table,2));
    }
    if (vol.readonly) fprintf(stderr,"growth repair mode=%u cut=%u ro=%x file=%s cluster=%u\n",active_mode,active_cut,vol.ro_reasons,vol.readonly_file,vol.readonly_cluster);
    CHECK(!vol.readonly); check_names(); unmounted(); assert_clean(f);
}
static int recovery_work(struct fake *f,unsigned cut) {
    OK(cache_init(&cache,0));
    if (lazy_case) OK(fat_mount_lazy(&vol,&cache,&f->dev,0,f->dev.capacity));
    else OK(fat_mount(&vol,&cache,&f->dev,0,f->dev.capacity,false));
    unsigned begin=f->events; f->cut_at=cut ? begin+cut : 0;
    int e=lazy_case ? background_finish() : 0;
    if (!e) e=fat_enable_write(&vol);
    unsigned events=f->events-begin;
    fat_census_end(&vol); cache_destroy(&cache);
    return e ? e : (int)events;
}
/* Read-only mount performs no writes. Cut every event of the write upgrade,
 * then reboot again without injection. No sector snapshot of a whole image. */
static void recovery_cuts(struct fake *f, unsigned cut) {
    cut_state(f,cut);
    int counted=recovery_work(f,0); CHECK(counted>0); unsigned events=(unsigned)counted;
    fake_reset(f);
    for (unsigned second=1;second<=events;second++) {
        cut_state(f,cut);
        CHECK(recovery_work(f,second)<0 && f->cut); fake_power_loss(f);
        recover(f,false); fake_reset(f);
    }
    printf("PASS FAT%u %s growth recovery: every event cut again (%u events)\n",vol.type,lazy_case ? "background" : "synchronous",events);
}
static void retry_tests(struct fake *f,unsigned flushes) {
    const int errors[]={-FS_EAGAIN,-VFS_ETIMEOUT,-VFS_ECANCELLED};
    for (unsigned i=0;i<3;i++) for (unsigned stage=1;stage<=flushes;stage++) {
        OK(retry_work(f,stage,errors[i],0)); fake_power_loss(f); recover(f,false); fake_reset(f);
    }
    /* Interrupt the first live-link barrier, retry WITHOUT a remount, then
     * cut every event of that retry. Its marker must outlive the FAT debt. */
    OK(retry_work(f,4,-FS_EAGAIN,0)); unsigned events=f->events; fake_reset(f);
    for (unsigned cut=1;cut<=events;cut++) {
        CHECK(retry_work(f,4,-FS_EAGAIN,cut)<0 && f->cut); fake_power_loss(f);
        recover(f,false); fake_reset(f);
    }
    printf("PASS FAT%u growth live retries: EAGAIN/timeout/cancel at %u barriers, then %u retry cuts without remount\n",vol.type,flushes,events);
}
static void corruption(struct fake *f, unsigned cut) {
    /* No record, bad CRC, wrong volume/head/tail, visible bytes, a target
     * with a different link, and a sole-ownership violation must NOT repair. */
    cut_state(f,cut);
    uint32_t prepared=mismatch_target(f),second=raw_link(f,0,prepared);
    if (second<2 || second>=vol.clusters+2) second=raw_link(f,1,prepared);
    bool chained=second>=2 && second<vol.clusters+2;
    fake_reset(f);
    unsigned base_cases=vol.spc>1 ? 10 : 9, cases=base_cases+(chained ? 3 : 0);
    for (unsigned kind=0;kind<cases;kind++) {
        cut_state(f,cut); uint32_t target=mismatch_target(f); CHECK(target);
        uint32_t sec=geometry_sector(target); uint8_t b[512]; OK(fake_raw_read(f,sec,b));
        if (kind>=base_cases) {
            /* Every successor needs its own exact prepare record, not
             * merely a plausible FAT link from the first prepared target. */
            OK(fake_raw_read(f,geometry_sector(second),b));
            if (kind==base_cases) b[508]^=1;
            else if (kind==base_cases+1) { b[60]^=1; record_checksum(b); }
            else memset(b,0,512);
            OK(fake_raw_write(f,geometry_sector(second),b));
        }
        else if (kind==0) memset(b,0,512);
        else if (kind<=3) {
            b[kind==1 ? 508 : kind==2 ? 44 : 56]^=1;
            if (kind!=1) record_checksum(b); /* valid CRC, wrong identity */
        }
        else if (kind==4) b[0]='X';
        else if (kind==5) b[100]=1;
        if (kind<6) OK(fake_raw_write(f,sec,b));
        if (kind==6) patch_fat(f,&vol,0,target,0);
        if (kind==7) {
            /* A live file claims the recorded target as visible data. */
            mounted(f,false); struct fat_entry file; OK(fat_lookup(&vol,directory,"Fill00000",&file));
            uint32_t s=geometry_sector(directory)+file.index/16; unmounted();
            OK(fake_raw_read(f,s,b)); unsigned off=file.index%16*32;
            fs_wr16(b+off+26,(uint16_t)target); fs_wr16(b+off+20,vol.type==32 ? (uint16_t)(target>>16) : 0);
            fs_wr32(b+off+28,512); OK(fake_raw_write(f,s,b));
        }
        if (kind==8) {
            /* A plausible but unrecorded alternative tail is not authority. */
            patch_fat(f,&vol,0,tail,target+1); patch_fat(f,&vol,0,target+1,vol.type==32 ? 0xfffffff : 0xffff);
            patch_fat(f,&vol,1,target+1,vol.type==32 ? 0xfffffff : 0xffff);
        }
        if (kind==9 && kind<base_cases) {
            memset(b,0,512);b[511]=1;
            OK(fake_raw_write(f,sec+vol.spc-1,b)); /* data beyond the intent sector */
        }
        OK(cache_init(&cache,kind==7 && vol.type==32 ? 64*1024 : 0)); unsigned writes=f->writes;
        if (kind==7 && vol.type==32) fs_host_page_fail=1;
        if (lazy_case) {
            OK(fat_mount_lazy(&vol,&cache,&f->dev,0,f->dev.capacity));
            int e=background_finish(); CHECK(!e || e==-FS_EUCLEAN);
        } else OK(fat_mount(&vol,&cache,&f->dev,0,f->dev.capacity,false));
        fs_host_page_fail=0;
        CHECK(vol.ro_reasons&(FAT_RO_COPIES|FAT_RO_CORRUPT));
        CHECK(fat_enable_write(&vol)==-FS_EROFS && f->writes==writes);
        fat_census_end(&vol); cache_destroy(&cache); fake_reset(f);
    }
    printf("PASS directory corruption: %u unproved/corrupt/crosslinked cases stay read-only, no repair writes\n",cases);
}
static void scenario(struct fake *f, bool root, unsigned remaining, unsigned length, bool direct, bool mkdir) {
    root_case=root; direct_case=direct; mkdir_case=mkdir;
    f->undo_enabled=true; mounted(f,true); CHECK(!vol.readonly);
    if (root_case) directory=vol.root;
    else { OK(vfs_mkdir(&table,"C:/Grow",0)); struct fat_entry dir; OK(vfs_stat(&table,"C:/Grow",&dir)); directory=dir.first; }
    tail=directory;
    uint32_t end=0; uint8_t b[512];
    for (unsigned s=0;s<vol.spc;s++) {
        OK(cache_read(&cache,&f->dev,geometry_sector(directory)+s,b));
        unsigned i=0; while (i<16 && b[i*32]) i++;
        end=s*16+i; if (i<16) break;
    }
    unsigned slots=vol.spc*16; CHECK(end+remaining<slots);
    /* A three-slot filler adjusts parity without bypassing production VFAT. */
    if ((slots-remaining-end)&1) {
        struct fat_entry e; OK(fat_create(&vol,directory,"Parity filler name",0,&e)); end=e.index+1;
    }
    fillers=0;
    while (end<slots-remaining) {
        char name[32]; snprintf(name,sizeof(name),"Fill%05u",fillers++);
        struct fat_entry e; OK(fat_create(&vol,directory,name,0,&e)); end=e.index+1;
    }
    CHECK(end==slots-remaining); unmounted();
    unsigned original_count=f->undo_count;
    struct fake_sector *original=malloc((size_t)original_count*sizeof(*original)); CHECK(original);
    memcpy(original,f->undo,(size_t)original_count*sizeof(*original)); f->undo_count=0;
    memset(leaf,'x',length); leaf[length]=0;
    snprintf(fullpath,sizeof(fullpath),root_case ? "C:/%s" : "C:/Grow/%s",leaf);
    unsigned trials=0,covered_fat[2]={0},covered_data=0,covered_dir=0,covered_hint=0;
    unsigned mismatch_cut=0,nested_cut=0,flushes=0;
    for (unsigned mode=0;mode<4;mode++) {
        f->reorder=mode!=0; f->cut_mode=mode ? mode-1 : 0;
        OK(work(f,0)); unsigned events=f->events; CHECK(events>10);
        if (!mode) for (unsigned i=0;i<events;i++) if (f->trace[i].kind=='B') flushes++;
        for (unsigned i=0;i<events;i++) if (f->trace[i].kind=='W') {
            uint64_t s=f->trace[i].lba;
            if (s>=vol.reserved && s<vol.reserved+2*vol.fat_sectors) covered_fat[(s-vol.reserved)/vol.fat_sectors]++;
            else if (vol.type==32 && s==vol.fsinfo) covered_hint++;
            else if (s>=geometry_sector(directory) && s<geometry_sector(directory)+vol.spc) covered_dir++;
            else covered_data++;
        }
        fake_reset(f);
        for (unsigned cut=1;cut<=events;cut++) {
            cut_state(f,cut);
            uint32_t target=!mode ? mismatch_target(f) : 0;
            if (target) {
                if (!mismatch_cut) mismatch_cut=cut;
                uint32_t a=raw_link(f,0,target),b=raw_link(f,1,target);
                if (!nested_cut && ((a>=2 && a<vol.clusters+2) || (b>=2 && b<vol.clusters+2))) nested_cut=cut;
            }
            active_cut=cut;active_mode=mode;
            recover(f,false); fake_reset(f); trials++;
        }
        printf("PASS FAT%u directory growth: spc=%u root=%u remaining=%u name=%u direct=%u mkdir=%u lazy=%u mode=%u cuts=%u\n",
               vol.type,vol.spc,root_case,remaining,length,direct_case,mkdir_case,lazy_case,mode,events);
    }
    CHECK(covered_fat[0] && covered_fat[1] && covered_data);
    CHECK(covered_dir || !remaining); CHECK(vol.type!=32 || covered_hint);
    CHECK(mismatch_cut);
    f->reorder=false; f->cut_mode=0;
    if (!root_case && !mkdir_case && remaining==1) {
        corruption(f,mismatch_cut);
        recovery_cuts(f,mismatch_cut);
        if (nested_cut && nested_cut!=mismatch_cut) {
            corruption(f,nested_cut);
            recovery_cuts(f,nested_cut);
        }
        retry_tests(f,flushes);
        if (vol.type==32) {
            cut_state(f,mismatch_cut);
            /* Reverse the persisted mirrors: active EOC must still claim
             * the recorded target in a DIFFERENT ownership-bitmap window. */
            uint32_t target=mismatch_target(f); CHECK(target);
            uint8_t record[512]; OK(fake_raw_read(f,geometry_sector(target),record));
            patch_fat(f,&vol,0,tail,fs_rd32(record+68)); patch_fat(f,&vol,1,tail,target);
            recover(f,true); fake_reset(f);
            puts("PASS FAT32 growth: active EOC, other mirror linked, bounded bitmap fallback across multiple windows");
        }
    }
    /* Restore only the small original sector set changed by seeding. */
    f->undo_enabled=false;
    for (unsigned i=0;i<original_count;i++) OK(fake_raw_write(f,original[i].lba,original[i].data));
    free(original); f->undo_enabled=true; fake_reset(f);
    printf("PASS directory growth stages: FAT1=%u FAT2=%u data/intent=%u directory=%u FSInfo=%u trials=%u\n",
           covered_fat[0],covered_fat[1],covered_data,covered_dir,covered_hint,trials);
}
int main(int argc,char **argv) {
    CHECK(argc==5); setvbuf(stdout,0,_IOLBF,0); fs_set_calendar_clock(test_clock);
    for (unsigned i=1;i<5;i++) {
        lazy_case=i>=3;
        struct fake f; OK(fake_open(&f,argv[i]));
        if (i==4) scenario(&f,false,1,247,false,false); /* multi-turn zero-data proof */
        else {
            scenario(&f,false,0,9,true,false);
            scenario(&f,false,1,247,false,false);
            scenario(&f,false,1,40,false,true);
            if (vol.type==32) scenario(&f,true,1,255,false,false);
        }
        fake_close(&f);
        CHECK(!fs_host_contig_live && !fs_host_memory_live());
    }
    printf("RESULT directory growth checks=%u failures=0 ASan/UBSan=enabled\n",checks);
    return 0;
}
