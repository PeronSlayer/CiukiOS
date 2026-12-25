/* fx-isoresize Round 2: production file policy, ELF snapshot, worker launch,
 * credentials, syscall dispatch and private block grant. Only scheduling,
 * physical RAM and disk I/O are supplied by the containing H04/L3 fixture.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../src/kernel/fs/resize_program.h"
struct ciuki_boot_info g_boot;
void klog(const char *format,...) { (void)format; }

/* F0 endpoints unused by the worker. A forbidden call must be refused before
 * reaching any of these, including the alternate personality entry points. */
void task_yield(void) { CHECK(false); }
bool as_range_ok(const struct aspace *a,uint32_t v,uint32_t n,bool write)
{ (void)a; return ua_range(proc_current()->memory,v,n,write ? PROT_WRITE : PROT_READ); }
bool supervisor_report(struct task *t,const void *s,uint32_t n)
{ (void)t;(void)s;(void)n; CHECK(false); return false; }
void probe_user_report(struct task *t,const char *s,uint32_t n)
{ (void)t;(void)s;(void)n; CHECK(false); }
int32_t desktop_syscall(struct trap_frame *tf) { (void)tf; CHECK(false); return -ENOSYS; }
/* Ordinary memory calls pass this optional fd frontend before proc_syscall. */
bool desktop_fd_syscall(struct trap_frame *tf) { (void)tf; return false; }

static unsigned resize_started, resize_io_calls;
static uint32_t resize_last_pid;
static int resize_grant_io(void *ctx,struct ciuki_block_job *j,void *buffer)
{
    CHECK(ctx==&resize_started && j->operation==CIUKI_BLOCK_JOB_READ);
    CHECK(j->sector==17 && j->count==1 && buffer);
    memset(buffer,0x52,512); resize_io_calls++; return 0;
}
static int32_t resize_syscall(uint32_t nr,uint32_t b,uint32_t c)
{
    struct trap_frame tf={.eax=nr,.ebx=b,.ecx=c};
    syscall_dispatch(&tf); return (int32_t)tf.eax;
}
static int32_t resize_info_set(const char *path)
{
    as(&admin); aput(&admin,USER,path);
    struct ciuki_file_info record={.version=CIUKI_FILE_INFO_VERSION,.size=sizeof(record),
        .operation=CIUKI_FILE_INFO_SET,.mask=CIUKI_FILE_INFO_ATTRIBUTES};
    CHECK(!ua_write(admin.p->memory,DATA,&record,sizeof(record)));
    return call(CIUKI_SYS_FILE_INFO,USER,DATA,sizeof(record),0,0);
}
static void resize_run_worker(void)
{
    struct task *saved=g_current;
    struct process *p=0;
    for (unsigned i=1;i<CIUKI_PROCESS_MAX;i++) {
        struct process *candidate=proc_at_slot(i);
        if (candidate && !strcmp(candidate->name,"fatresz")) { CHECK(!p); p=candidate; }
    }
    CHECK(p && p->state==PROC_LIVE && p->threads && p->pid!=resize_last_pid);
    resize_last_pid=p->pid; resize_started++;
    const struct ciuki_credential *c=security_credential(p);
    CHECK(c && c->uid==CIUKI_UID_GUEST && c->primary_gid==CIUKI_GID_GUESTS);
    CHECK(!c->session_id && !c->flags && c->group_count==1 && c->groups[0]==CIUKI_GID_GUESTS);
    CHECK(!security_system(p) && !security_admin(p) && !security_role(p) && !p->cwd);
    for (unsigned i=0;i<CIUKI_OPEN_MAX;i++) CHECK(!p->fds[i].object);
    uint8_t marker;
    CHECK(!ua_read(p->memory,&marker,CIUKI_IMAGE_BASE,1) && marker==0x37);
    struct proc_thread *thread=0;
    for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) {
        struct proc_thread *candidate=proc_thread_slot(i);
        if (candidate && candidate->process==p) { CHECK(!thread); thread=candidate; }
    }
    CHECK(thread); g_current=thread->task; g_current->state=T_RUNNING;
    /* All native/Win32/DOS/device/file/network/process entry points outside
     * the fixed allowlist deny even malformed buffers before dispatch. */
    for (unsigned nr=0;nr<=CIUKI_SYS_BLOCK_JOB+16;nr++) {
        bool allowed=nr==CIUKI_SYS_EXIT || nr==CIUKI_SYS_BRK || nr==CIUKI_SYS_MMAP ||
            nr==CIUKI_SYS_MUNMAP || nr==CIUKI_SYS_WAIT_WORD || nr==CIUKI_SYS_WAKE_WORD ||
            nr==CIUKI_SYS_BLOCK_JOB;
        CHECK(security_syscall_permitted(p,nr)==allowed);
        if (!allowed) CHECK(resize_syscall(nr,0,0)==-EPERM);
    }
    CHECK(resize_syscall(UINT32_MAX,0,0)==-EPERM);
    CHECK(resize_syscall(CIUKI_SYS_BRK,0,0)>0); /* real runtime heap endpoint */
    struct ciuki_block_job j={.version=CIUKI_BLOCK_JOB_VERSION,.size=sizeof(j),.operation=CIUKI_BLOCK_JOB_START};
    CHECK(!ua_write(p->memory,USER,&j,sizeof(j)));
    CHECK(!resize_syscall(CIUKI_SYS_BLOCK_JOB,USER,sizeof(j)));
    CHECK(!ua_read(p->memory,&j,USER,sizeof(j)) && j.disk_sectors==100 && j.old_start==17);
    /* Neither the initiating administrator nor a different task inherits
     * this grant; out-of-volume sectors never reach the I/O callback. */
    as(&admin); CHECK(resize_syscall(CIUKI_SYS_BLOCK_JOB,USER,sizeof(j))==-EPERM);
    g_current=thread->task;
    j.operation=CIUKI_BLOCK_JOB_READ; j.sector=100; j.count=1; j.buffer=DATA;
    CHECK(!ua_write(p->memory,USER,&j,sizeof(j)));
    CHECK(resize_syscall(CIUKI_SYS_BLOCK_JOB,USER,sizeof(j))==-EINVAL && !resize_io_calls);
    j.sector=17;
    CHECK(!ua_write(p->memory,USER,&j,sizeof(j)));
    CHECK(!resize_syscall(CIUKI_SYS_BLOCK_JOB,USER,sizeof(j)) && resize_io_calls==1);
    CHECK(!ua_read(p->memory,&marker,DATA,1) && marker==0x52);
    j.operation=CIUKI_BLOCK_JOB_DONE; j.result=0;
    CHECK(!ua_write(p->memory,USER,&j,sizeof(j)));
    CHECK(!resize_syscall(CIUKI_SYS_BLOCK_JOB,USER,sizeof(j)));
    CHECK(resize_syscall(CIUKI_SYS_BLOCK_JOB,USER,sizeof(j))==-EPERM);
    g_current=saved;
    proc_stop(p,0,0); proc_collect();
    CHECK(!proc_find(resize_last_pid));
}
static void resize_install_fixture(const char *path)
{
    struct ciuki_file elf=fixture_file();
    CHECK(elf.bytes==sizeof(fixture));
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
    int fd=vfs_open(&t,path,VFS_CREATE|VFS_WRITE|VFS_TRUNCATE,VFS_DENY_NONE,0); CHECK(fd>=0);
    size_t n; CHECK(!vfs_write(&t,fd,fixture,sizeof(fixture),&n) && n==sizeof(fixture));
    CHECK(!vfs_close(&t,fd)); vfs_table_destroy(&t);
}
static void test_resize_helper(void)
{
    /* The replacement ELF is valid (different text marker), so a failure
     * must be authorization, never an accidentally invalid executable. */
    struct ciuki_file elf=fixture_file(); fixture[PAGE_SIZE]=0x99;
    struct elf_image image; CHECK(!elf_validate(&elf,&image));
#ifdef RESIZE_LEGACY_LAYOUT
    /* Raw startup probes the native spelling before the legacy spelling,
     * even on layout 0. An absent alternate path must also be sealed. */
    CHECK(!make_dir("/CiukiOS")); CHECK(!make_dir("/CiukiOS/System"));
    CHECK(sys_open(&admin,"/CiukiOS/System/fatresz",O_CREAT|O_WRONLY|O_TRUNC)==-EACCES);
#endif
    resize_started=resize_io_calls=0; on_schedule=resize_run_worker;
    struct ciuki_block_job j={.version=CIUKI_BLOCK_JOB_VERSION,.size=sizeof(j),
        .disk_sectors=100,.old_start=17,.old_count=40,.mode=CIUKI_BLOCK_JOB_QUERY};
    CHECK(sys_open(&admin,RESIZE_PHYSICAL,O_CREAT|O_WRONLY|O_TRUNC)==-EACCES);
    as(&admin);
    CHECK(resize_program_run(0,&j,resize_grant_io,&resize_started)==-ENOENT);
    CHECK(!resize_started && !resize_io_calls); /* refused to run replacement */
    on_schedule=0;
    resize_install_fixture("C:" RESIZE_PHYSICAL);
    resize_install_fixture("C:/Documents/replacement.elf");
    const char *names[]={RESIZE_PHYSICAL,"/System/fatresz","/System/FATRESZ"};
    for (unsigned i=0;i<sizeof(names)/sizeof(*names);i++) {
        int32_t attempt=sys_open(&admin,names[i],O_WRONLY|O_TRUNC);
        if (attempt!=-EACCES) printf("helper replacement %s returned %d\n",names[i],attempt);
        CHECK(attempt==-EACCES);
        CHECK(sys1(&admin,CIUKI_SYS_UNLINK,names[i],0,0)==-EACCES);
        CHECK(sys_rename(&admin,"/Documents/replacement.elf",names[i])==-EACCES);
        CHECK(sys_rename(&admin,names[i],"/Documents/stolen.elf")==-EACCES);
        CHECK(resize_info_set(names[i])==-EACCES);
    }
    uint32_t handle;
    CHECK(w32(&admin,W32_F_OPEN,"C:" RESIZE_PHYSICAL,0x40000000u,2,&handle)==5);
    CHECK(sys_rename(&admin,"/System","/Documents/stolen-system")==-EACCES);
    /* Missing helper refuses above; after failed replacements resize loads
     * only the original bytes and runs with the private scoped block grant. */
    as(&admin); on_schedule=resize_run_worker;
    CHECK(!resize_program_run(0,&j,resize_grant_io,&resize_started));
    on_schedule=0; CHECK(resize_started==1 && resize_io_calls==1);
    CHECK(resize_syscall(CIUKI_SYS_BLOCK_JOB,USER,sizeof(j))==-EPERM);
    CHECK(!sys1(&systemp,CIUKI_SYS_UNLINK,RESIZE_PHYSICAL,0,0));
    CHECK(!sys1(&systemp,CIUKI_SYS_UNLINK,"/Documents/replacement.elf",0,0));
#ifdef RESIZE_LEGACY_LAYOUT
    CHECK(!sys1(&systemp,CIUKI_SYS_RMDIR,"/CiukiOS/System",0,0));
    CHECK(!sys1(&systemp,CIUKI_SYS_RMDIR,"/CiukiOS",0,0));
#endif
    puts("fx-isoresize Round 2: administrator replacement refused; original ELF only; Guest worker, no ambient handles/namespace; syscall and block grants enforced PASS");
}
