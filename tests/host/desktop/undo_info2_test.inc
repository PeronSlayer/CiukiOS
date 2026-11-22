/* SPDX-License-Identifier: MIT -- inverse data publication and INFO2 failures. */
static int undo_info_stage,undo_info_nth,undo_info_opens,undo_info_fd,undo_info_armed,undo_info_edit;
static int undo_info_open(void *ctx,const char *path,int create)
{
    int selected=create && !strcmp(path,"/RECYCLED/INFO2.tmp") && ++undo_info_opens==undo_info_nth;
    if(selected && undo_info_armed && !undo_info_stage) { undo_info_armed=0;return -EACCES; }
    int fd=fake_vfs.open(ctx,path,create);if(fd>=0 && selected && undo_info_armed)undo_info_fd=fd;return fd;
}
static int undo_info_write(void *ctx,int fd,const void *data,unsigned n)
{ if(undo_info_armed && undo_info_stage==1 && fd==undo_info_fd) { undo_info_armed=0;return -ENOSPC; }return fake_vfs.write(ctx,fd,data,n); }
static int undo_info_sync(void *ctx,int fd)
{ if(undo_info_armed && undo_info_stage==2 && fd==undo_info_fd) { undo_info_armed=0;return -EIO; }return fake_vfs.sync(ctx,fd); }
static int undo_info_rename(void *ctx,const char *from,const char *to)
{
    if(undo_info_armed && undo_info_stage==3 && undo_info_opens==undo_info_nth && !strcmp(to,"/RECYCLED/INFO2")) { undo_info_armed=0;return -EIO; }
    int e=fake_vfs.rename(ctx,from,to);
    if(!e && undo_info_edit && !strcmp(to,"/RECYCLED/Dc1.txt") && strstr(from,".ciuki-copy-")) {
        int n=fake_lookup("/work/a.txt");assert(n>=0);fake_nodes[n].data[0]^=64;undo_info_edit=0;
    }
    return e;
}
static struct fm_vfs undo_info_fs(void)
{
    struct fm_vfs fs=fake_vfs;fs.open=undo_info_open;fs.write=undo_info_write;fs.sync=undo_info_sync;fs.rename=undo_info_rename;return fs;
}
static void undo_info_arm(int stage,int nth)
{ undo_info_stage=stage;undo_info_nth=nth;undo_info_opens=0;undo_info_fd=-1;undo_info_armed=1; }
static void undo_info_stop(struct fm_job *j)
{
    for(unsigned step=0;j->state==FM_RUNNING;step++) { assert(step<50000);fm_job_step(j); }
    assert(j->state==FM_FAILED || j->state==FM_CANCELLED);assert(!j->undo_return && !j->cleanup_error);
    assert(fake_lookup(FM_UNDO_LOCK_FILE)<0 && fake_lookup("/RECYCLED/INFO2.lck")<0);
}
/* Dense legacy fixtures exceed fake_vfs's 40 KiB per-file storage. Present
 * their actual bytes through a read-only VFS instead of enlarging every node. */
struct undo_dense { uint8_t *bytes;unsigned size,at; };
static int undo_dense_stat(void *ctx,const char *path,struct fm_meta *meta)
{ struct undo_dense *d=ctx;assert(!strcmp(path,FM_UNDO_FILE));*meta=(struct fm_meta){.type=FM_FILE,.size=d->size};return 0; }
static int undo_dense_open(void *ctx,const char *path,int create)
{ struct undo_dense *d=ctx;assert(!strcmp(path,FM_UNDO_FILE) && !create);d->at=0;return 1; }
static int undo_dense_read(void *ctx,int fd,void *out,unsigned size)
{
    struct undo_dense *d=ctx;assert(fd==1 && d->at<=d->size);
    unsigned n=d->size-d->at;if(n>size)n=size;memcpy(out,d->bytes+d->at,n);d->at+=n;return (int)n;
}
static int undo_dense_close(void *ctx,int fd)
{ (void)ctx;assert(fd==1);return 0; }
static void undo_info2_failure_tests(void)
{
    for(int folder=0;folder<2;folder++)for(int other=0;other<2;other++)for(int stage=0;stage<4;stage++) {
        baseline();fake_create("/mnt/d",FM_DIR);struct fm_job *j=calloc(1,sizeof(*j));assert(j);
        const char *source=folder?"/work/tree":"/work/a.txt";
        const char *stored=folder?"/RECYCLED/Dc1":"/RECYCLED/Dc1.txt";
        const char *output=other?(folder?"/mnt/d/tree":"/mnt/d/a.txt"):source;
        if(folder) { fake_create(source,FM_DIR);fake_create("/work/tree/sub",FM_DIR);fake_file("/work/tree/sub/data",220,7); }
        char *paths[]={(char *)source},*bins[]={(char *)stored};struct rb_policy policy;rb_policy_default(&policy);
        assert(!rb_delete_job(j,&fake_vfs,paths,1,&policy,0,0));finish(j);fm_job_destroy(j);
        assert(!(other?fm_job_start(j,&fake_vfs,FM_MOVE,bins,1,"/mnt/d"):rb_restore_job(j,&fake_vfs,bins,1)));
        j->record_undo=1;finish(j);fm_job_destroy(j);
        int original=fake_lookup(output),info=fake_lookup("/RECYCLED/INFO2");assert(original>=0 && info>=0);
        uint64_t original_ino=fake_nodes[original].meta.ino;unsigned info_size=(unsigned)fake_nodes[info].meta.size;
        unsigned char previous[RB_HEADER+RB_RECORD];assert(info_size<=sizeof(previous));memcpy(previous,fake_nodes[info].data,info_size);
        struct fm_vfs fs=undo_info_fs();undo_info_arm(stage,1);assert(!fm_undo_start(j,&fs));undo_info_stop(j);
        assert(!undo_info_armed && fake_lookup(output)>=0 && fake_nodes[fake_lookup(output)].meta.ino==original_ino && fake_lookup(stored)<0);
        info=fake_lookup("/RECYCLED/INFO2");assert(info>=0 && fake_nodes[info].meta.size==info_size && !memcmp(previous,fake_nodes[info].data,info_size));
        if(folder) { char child[FM_PATH];assert(!fm_join(child,output,"sub"));assert(!fm_join(child,child,"data"));int n=fake_lookup(child);assert(n>=0 && fake_nodes[n].meta.size==220 && fake_nodes[n].data[0]==7); }
        fm_job_destroy(j);assert(!fm_undo_start(j,&fake_vfs));finish(j);fm_job_destroy(j);
        assert(fake_lookup(output)<0 && fake_lookup(stored)>=0);struct rb_usage usage;assert(!rb_usage(&fake_vfs,'C',&usage) && usage.items==1);
        assert(!rb_restore_job(j,&fake_vfs,bins,1));finish(j);fm_job_destroy(j);assert(fake_lookup(source)>=0);
        free(j);fake_assert_clean();
    }
    /* Cancelling a partial directory inverse preserves every original file. */
    for(int other=0;other<2;other++) {
        baseline();fake_create("/mnt/d",FM_DIR);fake_create("/work/tree",FM_DIR);fake_file("/work/tree/child",100,9);
        struct fm_job *j=calloc(1,sizeof(*j));assert(j);char *source[]={"/work/tree"},*stored[]={"/RECYCLED/Dc1"};struct rb_policy policy;rb_policy_default(&policy);
        assert(!rb_delete_job(j,&fake_vfs,source,1,&policy,0,0));finish(j);fm_job_destroy(j);
        assert(!(other?fm_job_start(j,&fake_vfs,FM_MOVE,stored,1,"/mnt/d"):rb_restore_job(j,&fake_vfs,stored,1)));j->record_undo=1;finish(j);fm_job_destroy(j);
        assert(!fm_undo_start(j,&fake_vfs));for(unsigned step=0;fake_lookup(stored[0])<0;step++) { assert(step<50000 && j->state==FM_RUNNING);fm_job_step(j); }
        fm_job_cancel(j);undo_info_stop(j);assert(fake_lookup(stored[0])<0 && fake_lookup(other?"/mnt/d/tree/child":"/work/tree/child")>=0);
        fm_job_destroy(j);assert(!fm_undo_start(j,&fake_vfs));finish(j);fm_job_destroy(j);free(j);fake_assert_clean();
    }
    /* A later failure retains only unfinished roots in the persisted journal. */
    baseline();struct fm_job *j=calloc(1,sizeof(*j));assert(j);char *source[]={"/work/a.txt","/work/b.txt"},*stored[]={"/RECYCLED/Dc1.txt","/RECYCLED/Dc2.txt"};struct rb_policy policy;rb_policy_default(&policy);
    fake_file("/work/earlier.txt",8,33);copy_recorded(j,"/work/earlier.txt","/dest");top(1,FM_COPY,0);
    assert(!rb_delete_job(j,&fake_vfs,source,2,&policy,0,0));finish(j);fm_job_destroy(j);
    assert(!rb_restore_job(j,&fake_vfs,stored,2));j->record_undo=1;finish(j);fm_job_destroy(j);
    struct fm_vfs fs=undo_info_fs();undo_info_arm(2,2);assert(!fm_undo_start(j,&fs));undo_info_stop(j);
    assert(fake_lookup(source[0])<0 && fake_lookup(stored[0])>=0 && fake_lookup(source[1])>=0 && fake_lookup(stored[1])<0);
    struct fm_undo_log log;assert(!fm_undo_load(&fake_vfs,&log) && log.levels==2 && log.count==1 && !strcmp(log.entries[0].target,source[1]));fm_undo_free(&log);
    fm_job_destroy(j);assert(!fm_undo_start(j,&fake_vfs));finish(j);fm_job_destroy(j);struct rb_usage usage;assert(!rb_usage(&fake_vfs,'C',&usage) && usage.items==2);
    top(1,FM_COPY,0);undo_level(j);assert(fake_lookup("/dest/earlier.txt")<0 && fake_lookup("/work/earlier.txt")>=0);top(0,0,0);
    free(j);fake_assert_clean();
    /* A concurrent edit is retained before committing or deleting its source. */
    baseline();j=calloc(1,sizeof(*j));assert(j);
    assert(!rb_delete_job(j,&fake_vfs,source,1,&policy,0,0));finish(j);fm_job_destroy(j);
    assert(!rb_restore_job(j,&fake_vfs,stored,1));j->record_undo=1;finish(j);fm_job_destroy(j);
    undo_info_armed=0;undo_info_edit=1;fs=undo_info_fs();assert(!fm_undo_start(j,&fs));undo_info_stop(j);
    assert(j->error==EBUSY && !undo_info_edit && fake_lookup(stored[0])<0 && fake_nodes[fake_lookup(source[0])].data[0]==(11^64));
    fm_job_destroy(j);assert(!fm_undo_start(j,&fake_vfs));finish(j);fm_job_destroy(j);assert(fake_nodes[fake_lookup(stored[0])].data[0]==(11^64));free(j);fake_assert_clean();
    /* INFO2 remains validated inside the merged multilevel format. */
    baseline();j=calloc(1,sizeof(*j));assert(j);
    assert(!rb_delete_job(j,&fake_vfs,source,1,&policy,0,0));finish(j);fm_job_destroy(j);
    assert(!rb_restore_job(j,&fake_vfs,stored,1));j->record_undo=1;finish(j);fm_job_destroy(j);
    int malformed=fake_lookup(FM_UNDO_FILE);assert(malformed>=0);
    unsigned original_a=desk_link_get32(fake_nodes[malformed].data+32),original_b=desk_link_get32(fake_nodes[malformed].data+36);
    unsigned info_at=48+original_a+original_b;unsigned char *record=fake_nodes[malformed].data+info_at;
    uint32_t old_index=desk_link_get32(record+260);desk_link_put32(record+260,old_index+1);
    assert(fm_undo_load(&fake_vfs,&log)==-EINVAL);desk_link_put32(record+260,old_index);
    unsigned char old_drive=record[0];record[0]='D';assert(fm_undo_load(&fake_vfs,&log)==-EINVAL);record[0]=old_drive;
    char *extension=strrchr((char *)record,'.');assert(extension);char old_ext=extension[1];extension[1]='b';
    assert(fm_undo_load(&fake_vfs,&log)==-EINVAL);extension[1]=old_ext;
    /* A genuine fm2 single-level journal retains its INFO2 on inverse. */
    unsigned full=(unsigned)fake_nodes[malformed].meta.size;
    unsigned char *fm2=calloc(1,full-16);assert(fm2);memcpy(fm2,"CIUKUND2",8);
    desk_link_put32(fm2+8,FM_MOVE);desk_link_put32(fm2+12,1);
    memcpy(fm2+16,fake_nodes[malformed].data+32,full-32);
    assert(!fake_vfs.unlink(NULL,FM_UNDO_FILE) && !fm_write_new(&fake_vfs,FM_UNDO_FILE,fm2,full-16));free(fm2);
    assert(!fm_undo_load(&fake_vfs,&log) && log.levels==1 && !strcmp((char *)log.entries[0].info2,"C:\\work\\a.txt"));fm_undo_free(&log);
    assert(!fm_undo_start(j,&fake_vfs));finish(j);fm_job_destroy(j);free(j);fake_assert_clean();

    for(unsigned format=0;format<3;format++) {
    baseline();j=calloc(1,sizeof(*j));assert(j);assert(!fm_job_start(j,&fake_vfs,FM_COPY,source,1,"/dest"));j->record_undo=1;finish(j);fm_job_destroy(j);
    int history=fake_lookup(FM_UNDO_FILE);assert(history>=0);unsigned length=(unsigned)fake_nodes[history].meta.size;
    unsigned a=desk_link_get32(fake_nodes[history].data+32),b=desk_link_get32(fake_nodes[history].data+36),end=32+a+b;
    assert(length==16+end+RB_RECORD);
    unsigned bytes=end+(format==1?16:format==2?RB_RECORD:0);
    unsigned char *legacy=calloc(1,bytes);assert(legacy);memcpy(legacy,format?"CIUKUND2":"CIUKUNDO",8);
    if(format==1) { desk_link_put32(legacy+8,1);desk_link_put32(legacy+16,FM_COPY);desk_link_put32(legacy+24,1); }
    else { desk_link_put32(legacy+8,FM_COPY);desk_link_put32(legacy+12,1); }
    memcpy(legacy+(format==1?32:16),fake_nodes[history].data+32,end-16+(format==2?RB_RECORD:0));
    assert(!fake_vfs.unlink(NULL,FM_UNDO_FILE) && !fm_write_new(&fake_vfs,FM_UNDO_FILE,legacy,bytes));free(legacy);
    assert(!fm_undo_load(&fake_vfs,&log) && log.count==1 && !log.entries[0].applied);fm_undo_free(&log);
    assert(!fm_undo_start(j,&fake_vfs));finish(j);fm_job_destroy(j);assert(fake_lookup("/dest/a.txt")<0 && fake_lookup("/work/a.txt")>=0);free(j);fake_assert_clean();
    }
    /* A pre-merge fm1 stack keeps both levels when a new level is appended. */
    baseline();fake_create("/second",FM_DIR);fake_create("/third",FM_DIR);j=calloc(1,sizeof(*j));assert(j);
    copy_recorded(j,"/work/a.txt","/dest");copy_recorded(j,"/work/b.txt","/second");top(2,FM_COPY,0);
    int history=fake_lookup(FM_UNDO_FILE);assert(history>=0);
    unsigned length=(unsigned)fake_nodes[history].meta.size;unsigned char *stack=calloc(1,length);assert(stack);
    memcpy(stack,"CIUKUND2",8);desk_link_put32(stack+8,2);unsigned from=16,to=16;
    for(unsigned level=0;level<2;level++) {
        memcpy(stack+to,fake_nodes[history].data+from,16);from+=16;to+=16;
        unsigned a=desk_link_get32(fake_nodes[history].data+from),b=desk_link_get32(fake_nodes[history].data+from+4),entry=16+a+b;
        memcpy(stack+to,fake_nodes[history].data+from,entry);from+=entry+RB_RECORD;to+=entry;
    }
    assert(!fake_vfs.unlink(NULL,FM_UNDO_FILE) && !fm_write_new(&fake_vfs,FM_UNDO_FILE,stack,to));free(stack);
    copy_recorded(j,"/work/a.txt","/third");top(3,FM_COPY,0);
    undo_level(j);top(2,FM_COPY,0);undo_level(j);top(1,FM_COPY,0);undo_level(j);top(0,0,0);
    assert(fake_lookup("/dest/a.txt")<0 && fake_lookup("/second/b.txt")<0 && fake_lookup("/third/a.txt")<0);free(j);fake_assert_clean();
    /* A dense valid legacy stack may grow past the merged byte bound.
     * Loading retains the newest fitting levels instead of losing all Undo. */
    baseline();unsigned stride=16+FM_UNDO_ITEMS*20,bytes=16+FM_UNDO_LEVELS*stride;
    stack=calloc(1,bytes);assert(stack);memcpy(stack,"CIUKUND2",8);desk_link_put32(stack+8,FM_UNDO_LEVELS);
    for(unsigned l=0;l<FM_UNDO_LEVELS;l++) {
        unsigned at=16+l*stride;desk_link_put32(stack+at,FM_COPY);desk_link_put32(stack+at+8,FM_UNDO_ITEMS);at+=16;
        for(unsigned i=0;i<FM_UNDO_ITEMS;i++,at+=20) {
            desk_link_put32(stack+at,2);desk_link_put32(stack+at+4,2);desk_link_put32(stack+at+8,l);
            memcpy(stack+at+16,"/s/t",4);
        }
    }
    struct undo_dense dense={.bytes=stack,.size=bytes};
    struct fm_vfs dense_fs={.ctx=&dense,.stat_path=undo_dense_stat,.open=undo_dense_open,.read=undo_dense_read,.close=undo_dense_close};
    unsigned limit=16+FM_UNDO_ITEMS*(16+RB_RECORD+2*FM_PATH),level_bytes=16+FM_UNDO_ITEMS*(20+RB_RECORD);
    unsigned fitting=(limit-16)/level_bytes;assert(fitting && fitting<FM_UNDO_LEVELS);
    assert(!fm_undo_load(&dense_fs,&log) && log.levels==fitting && log.count==FM_UNDO_ITEMS);
    assert(log.entries[0].stamp==FM_UNDO_LEVELS-1 && log.entries[FM_UNDO_ITEMS-1].stamp==FM_UNDO_LEVELS-1);fm_undo_free(&log);
    assert(dense.at==bytes);free(stack);fake_assert_clean();
    puts("PASS integ27 Undo migration: CIUKUNDO, both CIUKUND2 layouts, append/pop of old stacks, newest levels retained at byte bound, older level retained after partial INFO2 inverse");
    puts("PASS metadata Undo: INFO2 open/write/sync/rename failures preserve named files/folders and exact metadata; same/cross-volume retry, cancellation and partial-batch journal pruning");
}
