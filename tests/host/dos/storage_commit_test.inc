/* Amendment 1: live IFS -> private FAT -> production VM provider -> journal
 * -> outer VFS/FAT/cache; deterministic slow transport and mirror interleave.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../src/kernel/vm/dos_unified_ifs.h"
struct blkdev *durability_provider_open(struct vfs *,const struct dos_save_identity *);
struct dos_save *durability_provider_save(void);
void durability_provider_close(void);
static struct dos_file_volume *commit_volume;
static struct dos_unified commit_unified;
static struct dfv2_ifs commit_ifs;
static struct dfv2_backend commit_backend;
static void commit_pending_sector(void) {
    /* BIOS writes share this provider. Leave a pending tail after FAT's own
     * publication barriers so the following file commit must reach media. */
    uint8_t sector[512]; memset(sector,0x73,sizeof(sector));
    struct blkdev *p=commit_volume->provider; OK(p->write(p,7000,1,sector));
    assert(durability_provider_save()->pending);
}
static void commit_setup(void) {
    format(system_disk,SYSTEM_SECTORS); format(base_disk,DISK_SECTORS);
    physical_stopped=false; physical_cut_at=0;
    system_device=(struct blkdev){.read=memory_read,.write=memory_write,.flush=memory_flush,
        .capacity=SYSTEM_SECTORS,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED,.ctx=system_disk};
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    OK(vfs_mkdir(&table,"C:\\SYSTEM",0)); OK(vfs_mkdir(&table,"C:\\SYSTEM\\DOS",0));
    int base=vfs_open(&table,"C:\\BASE.IMG",VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0); assert(base>=0);
    size_t done=0; OK(vfs_write(&table,base,base_disk,sizeof(base_disk),&done)); assert(done==sizeof(base_disk));
    OK(vfs_commit(&table,base)); OK(vfs_close(&table,base));
    struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
    struct blkdev *provider=durability_provider_open(&space,&id);
    commit_volume=calloc(1,sizeof(*commit_volume)); assert(commit_volume);
    OK(dos_file_volume_open(commit_volume,&cache,provider,true));
}
static void commit_abandon(void) {
    /* Drop ownership without a private/outer FAT flush or journal seal. */
    commit_volume->table.request=0; commit_volume->fat.readonly=true;
    vfs_table_destroy(&commit_volume->table); commit_volume->table_ready=false;
    OK(dos_file_volume_discard(commit_volume)); free(commit_volume);
    durability_provider_close(); vfs_table_destroy(&table); vfs_destroy(&space); cache_destroy(&cache);
}
static void commit_reopen(void) {
    OK(cache_init(&cache,65536)); OK(fat_mount(&native,&cache,&system_device,0,SYSTEM_SECTORS,true));
    vfs_init(&space); OK(vfs_attach(&space,2,&native)); OK(vfs_table_init(&space,&table,2));
    struct dos_save_identity id=identity(DOS_SAVE_DESKTOP,'a');
    struct blkdev *provider=durability_provider_open(&space,&id);
    commit_volume=calloc(1,sizeof(*commit_volume)); assert(commit_volume);
    OK(dos_file_volume_open(commit_volume,&cache,provider,true));
    assert(!commit_volume->fat.readonly && !(commit_volume->fat.ro_reasons&FAT_RO_COPIES));
}
static void commit_ifs_start(void) {
    memset(durability_guest,0,sizeof(durability_guest)); memset(&commit_unified,0,sizeof(commit_unified));
    commit_unified.bound=true;
    commit_unified.layout.sda=(struct dos_file_far){0,0x8000};
    commit_unified.layout.sft_count=1; commit_unified.layout.slot[0]=(struct dos_file_far){0,0x8200};
    struct dos_file_ops ops={.check=durability_check,.read=durability_read,.write=durability_write,
        .release=durability_release,.wall=durability_wall,.monitor=durability_wall,.pause=durability_pause};
    dfv2_ifs_init(&commit_ifs,&commit_unified,&ops,0,1,1);
    OK(dfv2_ifs_map(&commit_ifs,2,&commit_volume->table,2,false));
    commit_ifs.active=true; commit_ifs.owned=1u<<2; dfv2_ifs_backend(&commit_ifs,&commit_backend);
    strcpy((char *)durability_guest+0x80000+DFV2_SDA_FN1,"C:\\SLOW.DAT");
    fs_wr16(durability_guest+0x82000,1);
    fs_wr16(durability_guest+0x82000+2,2); /* read/write */
    fs_wr16(durability_guest+0x82000+0x31,0x2000);
    fs_wr16(durability_guest+0x80000+DFV2_SDA_DTA,0x800);
    fs_wr16(durability_guest+0x80000+DFV2_SDA_DTA+2,0x5000);
    memset(durability_guest+0x50800,0x5a,512);
}
static struct dfv2_call commit_ifs_call(unsigned sub,unsigned cx,bool retry,struct dfv2_critical *critical) {
    struct dfv2_call k={.ax=(uint16_t)(0x1100|sub),.cx=(uint16_t)cx,.es=0x8200,.flags=0x202,.retry=retry};
    *critical=(struct dfv2_critical){0};
    assert(commit_backend.request(commit_backend.arg,DFV2_ROLE_LOCAL,&k,critical)==DOS_FILE_DONE);
    return k;
}
static void slow_commit_tests(void) {
    commit_setup(); commit_ifs_start(); struct dfv2_critical c;
    struct dfv2_call k=commit_ifs_call(0x17,0,false,&c); assert(!(k.flags&1));
    k=commit_ifs_call(0x09,512,false,&c); assert(!(k.flags&1) && k.cx==512);
    commit_pending_sector();
    /* FreeDOS's FCB/5701h close also publishes the SFT timestamp. */
    fs_wr16(durability_guest+0x82000+5,fs_rd16(durability_guest+0x82000+5)|0x4000);
    fs_wr16(durability_guest+0x82000+0x0f,0x5821);
    unsigned flushes=durability_slow_flushes;
    uint64_t start=durability_clock; durability_slow_flush_us=2500000;
    k=commit_ifs_call(0x06,0,false,&c);
    struct dos_save *s=durability_provider_save();
    if (durability_clock-start!=2500000 || durability_slow_flushes!=flushes+1)
        fprintf(stderr,"slow close elapsed=%llu flushes=%u ax=%u flags=%x critical=%u failed=%u pending=%u ro=%u\n",
            (unsigned long long)(durability_clock-start),durability_slow_flushes-flushes,k.ax,k.flags,c.raise,s->failed,s->pending,commit_volume->fat.readonly);
    assert(durability_clock-start==2500000 && durability_slow_flushes==flushes+1);
    assert(!(k.flags&1) && !c.raise && !commit_ifs.file[0].used);
    assert(!s->failed && !s->readonly && !s->pending && !s->sealed);
    /* fx-wgate: a close is a mutation with the 30 s budget; storage time is suspended. */
    assert(commit_ifs.request.deadline==start+2500000+DOS_FILE_WRITE_BUDGET_US);
    assert(!fs_request_current()); commit_abandon(); commit_reopen();
    char payload[513]; memset(payload,0x5a,512); payload[512]=0;
    /* read_file's small buffer is deliberately not used for this payload. */
    int fd=vfs_open(&commit_volume->table,"C:\\SLOW.DAT",VFS_READ,VFS_DENY_NONE,0); assert(fd>=0);
    char got[512]; size_t done=0; OK(vfs_read(&commit_volume->table,fd,got,sizeof(got),&done));
    assert(done==512 && !memcmp(got,payload,512)); OK(vfs_close(&commit_volume->table,fd));
    commit_abandon();
    puts("PASS slow unified close: timestamp publication, 2.5 s outer cache barrier, production VM provider/journal/FAT/VFS, committed writable reopen");

    /* Expire storage admission before a journal operation. fx-wgate owns
     * timeout classification after an issued journal/cache/FAT operation. */
    commit_setup(); commit_ifs_start();
    k=commit_ifs_call(0x17,0,false,&c); assert(!(k.flags&1));
    k=commit_ifs_call(0x09,512,false,&c); assert(!(k.flags&1));
    fs_lock_take(&commit_volume->table.vfs->lock); k=commit_ifs_call(0x06,0,false,&c);
    s=durability_provider_save();
    assert((k.flags&1) && k.ax!=19 && c.raise && c.di!=0 && commit_ifs.file[0].used && commit_ifs.file[0].dirty);
    assert(!s->failed && !s->readonly && commit_ifs.retry.armed);
    fs_lock_drop(&commit_volume->table.vfs->lock); k=commit_ifs_call(0x06,0,true,&c);
    assert(!(k.flags&1) && !c.raise && !commit_ifs.file[0].used && !s->pending && !s->failed);
    assert(!fs_request_current()); commit_abandon();
    puts("PASS commit deadline: 30 s admission timeout returns retryable INT24, retains dirty SFT, Retry commits without write protection");

    /* Legacy DOS request paths must retain time for mirror()/close too. */
    for (unsigned kind=0;kind<5;kind++) {
        commit_setup(); struct dos_file *d=calloc(1,sizeof(*d)); assert(d); durability_bind(d,commit_volume);
        strcpy((char *)durability_guest+0x50100,"C:\\LEGACY.DAT");
        memset(durability_guest+0x50800,0x5a,512);
        if (kind==4) {
            uint8_t *b=durability_guest+0x50400; b[0]=3; memcpy(b+1,"LEGACY  DAT",11);
            (void)durability_call(d,0x1600,0,0,0x400); (void)durability_call(d,0x1a00,0,0,0x800);
            (void)durability_call(d,0x1500,0,0,0x400);
            fs_wr16(b+20,0x5821); /* changed FCB timestamp: publication can flush */
            durability_slow_flush_us=2500000; (void)durability_call(d,0x1000,0,0,0x400);
        } else {
            unsigned h=kind==3 ? durability_call(d,0x6c00,0x4042,0,0x12).ax : durability_call(d,0x3c00,0,0,0x100).ax;
            (void)durability_call(d,0x4000,h,512,0x800); commit_pending_sector();
            durability_slow_flush_us=2500000;
            (void)durability_call(d,kind==0 ? 0x3e00 : kind==1 ? 0x0d00 : kind==2 ? 0x6800 : 0x4000,h,0,0);
        }
        s=durability_provider_save(); assert(!durability_slow_flush_us && !s->pending && !s->failed && !s->readonly);
        dos_file_cancel(d); free(d); commit_abandon();
    }
    puts("PASS slow DOS commits: written close, 0Dh, 68h, 6Ch and timestamped FCB close keep their post-storage DOS budget");
}

static pthread_mutex_t mirror_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t mirror_event=PTHREAD_COND_INITIALIZER;
static bool mirror_armed,mirror_paused,mirror_resume;
static int (*mirror_write_next)(struct blkdev *,uint64_t,uint32_t,const void *);
static int mirror_write(struct blkdev *dev,uint64_t lba,uint32_t count,const void *data) {
    int e=mirror_write_next(dev,lba,count,data);
    pthread_mutex_lock(&mirror_lock);
    if (!e && mirror_armed && lba==1) {
        mirror_armed=false; mirror_paused=true; pthread_cond_broadcast(&mirror_event);
        while (!mirror_resume) pthread_cond_wait(&mirror_event,&mirror_lock);
    }
    pthread_mutex_unlock(&mirror_lock); return e;
}
static void *mirror_grow(void *arg) {
    struct dos_file_volume *v=arg;
    for (unsigned i=0;i<32;i++) {
        char path[40]; snprintf(path,sizeof(path),"C:\\GROW\\NEW%02u.DAT",i);
        int fd=vfs_open(&v->table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); assert(fd>=0);
        OK(vfs_close(&v->table,fd));
        pthread_mutex_lock(&mirror_lock); bool grew=mirror_paused; pthread_mutex_unlock(&mirror_lock);
        if (grew) return 0;
    }
    assert(0); return 0;
}
static void *mirror_flush(void *arg) { OK(dos_file_volume_flush(arg)); return 0; }
static void mirror_commit_test(void) {
    commit_setup(); OK(vfs_mkdir(&commit_volume->table,"C:\\GROW",0));
    for (unsigned i=0;i<14;i++) {
        char path[40]; snprintf(path,sizeof(path),"C:\\GROW\\F%02u.DAT",i);
        int fd=vfs_open(&commit_volume->table,path,VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); assert(fd>=0);
        OK(vfs_close(&commit_volume->table,fd));
    }
    OK(dos_file_volume_flush(commit_volume));
    struct blkdev *dev=commit_volume->provider;
    mirror_write_next=dev->write; dev->write=mirror_write;
    mirror_armed=true; mirror_paused=mirror_resume=false;
    pthread_t writer,flusher; assert(!pthread_create(&writer,0,mirror_grow,commit_volume));
    pthread_mutex_lock(&mirror_lock);
    struct timespec until; clock_gettime(CLOCK_REALTIME,&until); until.tv_sec+=5;
    while (!mirror_paused) assert(!pthread_cond_timedwait(&mirror_event,&mirror_lock,&until));
    pthread_mutex_unlock(&mirror_lock);
    /* The first copy reached the journal and the second is still old. */
    uint8_t a[512],b[512]; struct dos_save *s=durability_provider_save();
    OK(dos_save_read(s,1,a)); OK(dos_save_read(s,1+DISK_SECTORS/256u,b)); assert(memcmp(a,b,512));
    uint32_t frontier=s->committed;
    assert(!pthread_create(&flusher,0,mirror_flush,commit_volume));
    bool waiting=false; uint32_t start=fs_now_ms();
    while (!waiting && fs_now_ms()-start<5000) {
        struct vfs *private=commit_volume->table.vfs;
        vfs_lock(private,0);
        waiting=private->turn_waiters[2]!=0;
        if (waiting) assert(!(private->reserved&(1u<<2)));
        vfs_unlock(private);
        if (!waiting) { struct timespec delay={0,1000000}; nanosleep(&delay,0); }
    }
    assert(waiting && s->committed==frontier);
    pthread_mutex_lock(&mirror_lock); mirror_resume=true; pthread_cond_broadcast(&mirror_event); pthread_mutex_unlock(&mirror_lock);
    assert(!pthread_join(writer,0) && !pthread_join(flusher,0));
    OK(dos_save_read(s,1,a)); OK(dos_save_read(s,1+DISK_SECTORS/256u,b)); assert(!memcmp(a,b,512));
    assert(!s->pending && !s->failed); commit_abandon(); commit_reopen();
    /* Ownership scan verified both complete mirrors; allocation still works. */
    write_file(&commit_volume->table,"C:\\GROW\\AFTER.DAT","writable after power cut");
    commit_abandon();
    puts("PASS lazy mirror interleave: directory growth paused between FAT copies, flush waits without reservations, power-cut reopen agrees and stays writable");
}
