/* Files model -> native syscall -> production retained-subject policy/FAT.
 * Included by file_enforcement_test.c; no host filesystem permissions substitute
 * for the kernel's OWNER/SEALED/SHARED decisions. SPDX-License-Identifier: MIT */
static int files_stat(void *ctx,const char *path,struct fm_meta *out)
{
    struct actor *a=ctx; int e=sys1(a,CIUKI_SYS_STAT,path,DATA,0);
    if(e)return e;
    struct ciuki_stat s; CHECK(!ua_read(a->p->memory,&s,DATA,sizeof(s)));
    *out=(struct fm_meta){.type=(s.st_mode&S_IFMT)==S_IFDIR?FM_DIR:FM_FILE,
        .ino=s.st_ino,.dev=s.st_dev,.size=(uint64_t)s.st_size,.modified=s.st_mtim.tv_sec};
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
        CHECK(fm_rename(m,m->active,"\xc3\x88")==-EILSEQ); /* F1 explicitly rejects unmappable CP437 names. */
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
    /* Audit evidence, not a relaxation of profile confidentiality: the old
     * volume-global bin cannot accept this user's private profile items. */
    CHECK(sys_open(&bob,"/RECYCLED/INFO2.lck",O_WRONLY|O_CREAT|O_EXCL)==-EACCES);
    CHECK(sys_rename(&bob,BOB_HOME "/Documents/RENAMED","/RECYCLED/DC1")==-EACCES);
    puts("fx-filesops OPEN DESIGN ITEM: standard profile -> volume-global RECYCLED denied by production OWNER policy; INFO2 lock EACCES, rename EACCES");
    puts("fx-filesops production Files profile create/rename: administrator, standard owner, case-only, collision, invalid name, foreign profile, SEALED and SHARED PASS");
}
