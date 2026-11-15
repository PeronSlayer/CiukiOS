/* Files model -> native syscall -> production retained-subject policy/FAT.
 * Included by file_enforcement_test.c; no host filesystem permissions substitute
 * for the kernel's OWNER/SEALED/SHARED decisions. SPDX-License-Identifier: MIT */
static int files_stat(void *ctx,const char *path,struct fm_meta *out)
{
    struct actor *a=ctx; int e=sys1(a,CIUKI_SYS_STAT,path,DATA,0);
    if(e)return e;
    struct ciuki_stat s; CHECK(!ua_read(a->p->memory,&s,DATA,sizeof(s)));
    *out=(struct fm_meta){.type=(s.st_mode&S_IFMT)==S_IFDIR?FM_DIR:FM_FILE,
        .ino=s.st_ino,.dev=s.st_dev,.size=(uint64_t)s.st_size,.modified=s.st_mtim.tv_sec,
        .uid=s.st_uid,.owner_known=s.st_uid!=UINT32_MAX};
    return 0;
}
static int files_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    (void)flags;struct actor *a=ctx;
    int fd=sys_open(a,path,O_RDONLY|O_DIRECTORY);if(fd<0)return fd;
    int e=0,n;
    while((n=sys_getdents(a,fd))>0) {
        struct ciuki_dirent d;CHECK(n==(int)sizeof(d));CHECK(!ua_read(a->p->memory,&d,DATA,sizeof(d)));
        struct fm_meta m={.type=d.d_type==4?FM_DIR:FM_FILE,.ino=d.d_ino,.dev=2,
            .size=d.d_size,.modified=d.d_mtime,.attributes=d.d_attributes};
        e=emit(d.d_name,&m,arg);if(e)break;
    }
    if(n<0)e=n;
    int close=sys_close(a,fd);return e?e:close;
}
static int files_mkdir(void *ctx,const char *path) { return sys1(ctx,CIUKI_SYS_MKDIR,path,0777,0); }
static int files_rename(void *ctx,const char *a,const char *b) { return sys_rename(ctx,a,b); }
static int files_unlink(void *ctx,const char *path) { return sys1(ctx,CIUKI_SYS_UNLINK,path,0,0); }
static int files_rmdir(void *ctx,const char *path) { return sys1(ctx,CIUKI_SYS_RMDIR,path,0,0); }
static int files_open(void *ctx,const char *path,int create)
{ return sys_open(ctx,path,create?O_WRONLY|O_CREAT|O_EXCL:O_RDONLY); }
static int files_read(void *ctx,int fd,void *bytes,unsigned n)
{
    struct actor *a=ctx;if(n>1024)n=1024;
    int r=sys_rw(a,fd,false,0,n);if(r>0)CHECK(!ua_read(a->p->memory,bytes,DATA,(unsigned)r));return r;
}
static int files_write(void *ctx,int fd,const void *bytes,unsigned n)
{ if(n>1024)n=1024;return sys_rw(ctx,fd,true,bytes,n); }
static int files_sync(void *ctx,int fd)
{ as(ctx);return call(CIUKI_SYS_FSYNC,(uint32_t)fd,0,0,0,0); }
static int files_close(void *ctx,int fd) { return sys_close(ctx,fd); }
static struct fm_vfs files_policy_vfs(struct actor *a)
{
    return (struct fm_vfs){.ctx=a,.list=files_list,.stat_path=files_stat,.mkdir=files_mkdir,.rename=files_rename,
        .unlink=files_unlink,.rmdir=files_rmdir,.open=files_open,.read=files_read,.write=files_write,
        .sync=files_sync,.close=files_close};
}
static void test_files_profile_operations(void)
{
    struct actor *users[]={&admin,&bob};
    const char *homes[]={ADMIN_HOME "/Documents",BOB_HOME "/Documents"};
    for(unsigned u=0;u<2;u++) {
        struct fm_vfs fs=files_policy_vfs(users[u]);
        struct fm_model *m=calloc(1,sizeof(*m));CHECK(m);fm_init(m,&fs);
        CHECK(!fm_navigate(m,homes[u]));
        char name[FM_NAME];CHECK(!fm_unique(m,"New Folder","",name));
        int e=fm_create(m,name,1);printf("fx-filesops %s create=%d\n",users[u]->name,e);CHECK(!e);
        CHECK(!fm_unique(m,"New Folder","",name)&&!strcmp(name,"New Folder (2)"));
        CHECK(!fm_create(m,name,1));
        e=fm_rename(m,m->active,"Renamed");printf("fx-filesops %s rename=%d\n",users[u]->name,e);CHECK(!e);
        CHECK(!fm_rename(m,m->active,"RENAMED"));
        CHECK(!strcmp(m->entries[m->active].name,"RENAMED"));
        CHECK(!fm_rename(m,m->active,"\xc3\xa9"));
        CHECK(!fm_rename(m,m->active,"\xc3\x89"));
        CHECK(!strcmp(m->entries[m->active].name,"\xc3\x89"));
        CHECK(!fm_rename(m,m->active,"\xc3\x88")); /* fx-doscp850: È is in OEM code page 850 (Italian). */
        CHECK(!strcmp(m->entries[m->active].name,"\xc3\x88"));
        CHECK(!fm_rename(m,m->active,"\xc3\x89"));
        CHECK(fm_rename(m,m->active,"\xe2\x82\xac")==-EILSEQ); /* F1 rejects names outside the OEM code page (euro sign: neither 437 nor 850). */
        CHECK(!strcmp(m->entries[m->active].name,"\xc3\x89"));
        CHECK(!fm_rename(m,m->active,"RENAMED"));
        CHECK(fm_rename(m,m->active,"bad:name")==-EINVAL);
        fm_destroy(m);free(m);
    }
    CHECK(sys1(&bob,CIUKI_SYS_MKDIR,ADMIN_HOME "/Documents/Denied",0777,0)==-EACCES);
    CHECK(sys1(&admin,CIUKI_SYS_MKDIR,"/System/Drivers/Denied",0777,0)==-EACCES);
    CHECK(!sys1(&bob,CIUKI_SYS_MKDIR,"/Documents/Shared Folder",0777,0));
    const char *source=BOB_HOME "/Documents/profile-move.txt",*target="/Documents/Shared Folder/profile-move.txt";
    int fd=sys_open(&bob,source,O_CREAT|O_WRONLY|O_EXCL);CHECK(fd>=0);
    CHECK(sys_rw(&bob,fd,true,"move data",9)==9 && !sys_close(&bob,fd));
    CHECK(sys_rename(&bob,source,target)==-EACCES); /* policy relabel is forbidden */
    struct fm_vfs fs=files_policy_vfs(&bob);struct fm_job *job=calloc(1,sizeof(*job));CHECK(job);
    char *paths[]={(char *)source};CHECK(!fm_job_start(job,&fs,FM_MOVE,paths,1,"/Documents/Shared Folder"));
    for(unsigned step=0;job->state==FM_RUNNING && step<1000;step++)fm_job_step(job);
    CHECK(job->state==FM_DONE && !job->kept);
    struct fm_meta moved;CHECK(files_stat(&bob,source,&moved)==-ENOENT);
    CHECK(!files_stat(&bob,target,&moved) && moved.size==9);
    fd=sys_open(&bob,target,O_RDONLY);CHECK(fd>=0);char data[9];CHECK(files_read(&bob,fd,data,9)==9);
    CHECK(!memcmp(data,"move data",9) && !sys_close(&bob,fd));
    fm_job_destroy(job);free(job);
    puts("fx-filesops production same-volume profile -> SHARED move: rename EACCES, copy/publish/remove succeeds with the standard user's own subject PASS");
    /* The old shared bin stays restricted after the private-bin transition. */
    CHECK(sys_open(&bob,"/RECYCLED/INFO2.lck",O_WRONLY|O_CREAT|O_EXCL)==-EACCES);
    CHECK(sys_rename(&bob,BOB_HOME "/Documents/RENAMED","/RECYCLED/DC1")==-EACCES);
    puts("fx-recyclebin legacy managed RECYCLED: standard user lock and move denied PASS");
    puts("fx-filesops production Files profile create/rename: administrator, standard owner, case-only, collision, invalid name, foreign profile, SEALED and SHARED PASS");
}

/* Full Files jobs against the real kernel policy and FAT, not fake chmod. */
static struct actor *recycle_actor;
static int recycle_managed=1;
static int recycle_context(char drive,uint32_t *uid,int *is_admin)
{
    const struct ciuki_credential *c=security_subject_credential(recycle_actor->p->subject);
    *uid=c->uid; *is_admin=recycle_actor==&admin;
    return drive=='C' && recycle_managed;
}
static uint64_t recycle_capacity(char drive) { (void)drive;return 1000000; }
static void recycle_run(struct fm_job *j)
{
    for(unsigned i=0;i<100000 && j->state==FM_RUNNING;i++) fm_job_step(j);
    if(j->state!=FM_DONE) printf("recycle state=%d error=%d cleanup=%d\n",j->state,j->error,j->cleanup_error);
    CHECK(j->state==FM_DONE);
}
static void test_private_recycle(void)
{
    rb_context_hook=recycle_context; rb_capacity_hook=recycle_capacity;
    struct actor *users[]={&admin,&bob};
    const char *homes[]={ADMIN_HOME,BOB_HOME};
    char *stored[]={"/RECYCLER/u000003e8/Dc1.txt","/RECYCLER/u000003e9/Dc1.txt"};
    CHECK(sys_open(&bob,"/RECYCLER",O_WRONLY|O_CREAT|O_EXCL)==-EACCES);
    for(unsigned u=0;u<2;u++) {
        recycle_actor=users[u];struct fm_vfs fs=files_policy_vfs(users[u]);
        char source[FM_PATH];snprintf(source,sizeof(source),"%s/Documents/recycle.txt",homes[u]);
        int fd=sys_open(users[u],source,O_WRONLY|O_CREAT|O_EXCL);CHECK(fd>=0);
        CHECK(sys_rw(users[u],fd,true,"private",7)==7 && !sys_close(users[u],fd));
        struct rb_policy policy;rb_policy_default(&policy);
        struct fm_job *j=calloc(1,sizeof(*j));CHECK(j);char *paths[]={source};
        CHECK(!rb_delete_job(j,&fs,paths,1,&policy,1u<<2,0));recycle_run(j);
        CHECK(kernel_exists(stored[u]) && !kernel_exists(source));
        CHECK(rb_full(&fs,1u<<2));
        struct rb_usage usage;CHECK(!rb_usage(&fs,'C',&usage) && usage.items==1 && usage.bytes==7);
        struct fm_model *m=calloc(1,sizeof(*m));CHECK(m);fm_init(m,&fs);
        CHECK(!fm_navigate(m,FM_RECYCLE) && m->count==1);
        char path[FM_PATH];CHECK(!fm_entry_path(m,0,path) && !strcmp(path,stored[u]));
        fm_destroy(m);free(m);fm_job_destroy(j);free(j);
    }
    /* Guessed paths, long names, 8.3 aliases and '..' all retain authority. */
    CHECK(sys_open(&bob,stored[0],O_RDONLY)==-EACCES);
    CHECK(sys_open(&bob,"/RECYCLER/u000003e8/INFO2",O_RDONLY)==-EACCES);
    CHECK(sys_open(&alice,stored[1],O_RDONLY)==-EACCES);
    int rootfd=sys_open(&bob,"/RECYCLER",O_RDONLY|O_DIRECTORY);CHECK(rootfd>=0);
    CHECK(sys_getdents(&bob,rootfd)==-EACCES && !sys_close(&bob,rootfd));
    rootfd=sys_open(&admin,"/RECYCLER",O_RDONLY|O_DIRECTORY);CHECK(rootfd>=0);
    as(&bob);vfs_lock(&vfs,0);struct ciuki_dirent inherited;
    CHECK(px_getdents_locked(file_fd(admin.p,rootfd),&inherited)==-EACCES);
    vfs_unlock(&vfs);CHECK(!sys_close(&admin,rootfd));
    CHECK(sys1(&bob,CIUKI_SYS_MKDIR,"/RECYCLER/u000003ef",0777,0)==-EACCES);
    CHECK(sys_rename(&bob,"/RECYCLER/u000003e9","/Documents/stolen-bin")==-EACCES);
    CHECK(sys_open(&bob,"/recycler/U000003E8/Dc1.txt",O_RDONLY)==-EACCES);
    CHECK(sys_open(&bob,"/RECYCLER/u000003e9/../u000003e8/Dc1.txt",O_RDONLY)==-EACCES);
    struct vfs_table table;CHECK(!vfs_table_init_subject(&vfs,&table,2,bob.p->subject));
    struct vfs_find find;struct fat_entry entry;
    CHECK(vfs_find_first(&table,"C:/RECYCLER/*.*",0x37,&find,&entry)==-FS_EACCES);
    CHECK(vfs_find_first(&table,"C:/RECYCLER/u000003e8/*.*",0x37,&find,&entry)==-FS_EACCES);
    vfs_table_destroy(&table);
    uint32_t handle;CHECK(w32(&alice,W32_F_OPEN,"C:\\RECYCLER\\u000003e9\\Dc1.txt",0x80000000u,3,&handle)==5);
    for(unsigned u=0;u<2;u++) {
        recycle_actor=users[u];struct fm_vfs fs=files_policy_vfs(users[u]);
        struct fm_job *j=calloc(1,sizeof(*j));CHECK(j);
        CHECK(!rb_restore_job(j,&fs,&stored[u],1));recycle_run(j);
        char source[FM_PATH];snprintf(source,sizeof(source),"%s/Documents/recycle.txt",homes[u]);
        CHECK(kernel_exists(source) && !kernel_exists(stored[u]));
        CHECK(!rb_full(&fs,1u<<2));fm_job_destroy(j);free(j);
    }
    /* Seed an old shared record as administrator, then migrate using the
     * committed OWNER uid (Alice's profile name intentionally spells uid 3). */
    recycle_actor=&admin;recycle_managed=0;
    struct fm_vfs legacy=files_policy_vfs(&admin);
    const char *original=ALICE_HOME "/legacy.txt";
    int fd=sys_open(&admin,original,O_WRONLY|O_CREAT|O_EXCL);CHECK(fd>=0);
    CHECK(sys_rw(&admin,fd,true,"legacy",6)==6 && !sys_close(&admin,fd));
    struct fm_job *migration=calloc(1,sizeof(*migration));CHECK(migration);
    struct rb_policy defaults;rb_policy_default(&defaults);char *oldpaths[]={(char *)original};
    CHECK(!rb_delete_job(migration,&legacy,oldpaths,1,&defaults,1u<<2,0));recycle_run(migration);
    fm_job_destroy(migration);free(migration);CHECK(kernel_exists("/RECYCLED/Dc1.txt"));
    recycle_managed=1;CHECK(!rb_migrate(&legacy));
    CHECK(!kernel_exists("/RECYCLED/Dc1.txt") && kernel_exists("/RECYCLER/u000003ef/Dc1.txt"));
    CHECK(sys_open(&bob,"/RECYCLER/u000003ef/Dc1.txt",O_RDONLY)==-EACCES);
    recycle_actor=&alice;struct fm_vfs own=files_policy_vfs(&alice);
    char *migrated[]={"/RECYCLER/u000003ef/Dc1.txt"};
    migration=calloc(1,sizeof(*migration));CHECK(migration);
    CHECK(!rb_restore_job(migration,&own,migrated,1));recycle_run(migration);
    CHECK(kernel_exists(original));fm_job_destroy(migration);free(migration);
    puts("fx-recyclebin production migration: old INFO2 -> committed profile owner, owner differs from basename, other standard user denied, owner restores original path PASS");
    policy.readonly=true;policy.epoch++;
    struct fm_meta root_meta,info_meta;
    CHECK(!files_stat(&bob,"/",&root_meta) && root_meta.owner_known && root_meta.uid==0);
    CHECK(!files_stat(&bob,"/RECYCLER/u000003e9/INFO2",&info_meta) && info_meta.uid==1001);
    policy.readonly=false;policy.epoch++;
    rb_context_hook=NULL;rb_capacity_hook=NULL;
    puts("fx-recyclebin production Files: administrator and standard user private delete, INFO2, per-user icon/list/quota, original-folder restore; foreign bins unreadable/invisible across native and Win32 PASS");
}
