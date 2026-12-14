/* H04: production native syscalls, fd table, POSIX namespace, legacy VFS
 * tables, Win32 drive service, executable snapshots and the managed-volume
 * policy/OWNER code on the real FAT/VFS with a fake block device. The only
 * fakes are the disk, the OWNER storage blobs and the Win32 handle table.
 * Expected results are literal (independent of the implementation's labels).
 * SPDX-License-Identifier: GPL-2.0-only */
#define FD_TABLE_STACK_TEST
#include "../proc/files_test.c"
#include <ciuki/w32_core.h>
#include <ciuki/w32_objects.h>
#include "../../../src/kernel/fs/owner_internal.h"
#include "../../../src/kernel/fs/owner_vfs.h"
#include "../../../apps/files/model.h"

/* ---- Win32 object table stub (same shape as kernel32_files.c) ---------- */
void w32_refusal_queue(struct process *p,uint32_t why,const char *name,uint32_t error){(void)p;(void)why;(void)name;(void)error;}
static struct w32_object *handles[64];
static unsigned core_allocations;
void *w32_alloc(uint32_t n) { void *p = calloc(1, n); if (p) core_allocations++; return p; }
void w32_free(void *p, uint32_t n) { (void)n; if (p) { core_allocations--; free(p); } }
struct w32_object *w32_object_new(uint32_t type)
{ struct w32_object *o = w32_alloc(sizeof(*o)); if (o) { o->type = type; o->refs = 1; } return o; }
void w32_retain(struct w32_object *o) { if (o) o->refs++; }
extern void w32_find_destroy(struct w32_object *);
void w32_release(struct w32_object *o)
{
    if (o && !--o->refs) {
        if (o->type == W32_OBJ_FILE && o->u.file.description) o->u.file.description->object.release(&o->u.file.description->object);
        if (o->type == W32_OBJ_FIND) w32_find_destroy(o);
        w32_free(o, sizeof(*o));
    }
}
struct w32_object *w32_lookup(struct proc_thread *t, uint32_t h, uint32_t type)
{ (void)t; struct w32_object *o = h && !(h & 3) && h / 4 < 64 ? handles[h / 4] : 0; return o && o->type == type ? o : 0; }
uint32_t w32_handle_install(struct process *p, struct w32_object *o, uint32_t access, bool inherit, uint32_t *h)
{
    (void)p; (void)access; (void)inherit;
    for (unsigned i = 1; i < 64; i++) if (!handles[i]) { handles[i] = o; w32_retain(o); *h = i * 4; return 0; }
    return 4;
}
static void w32_close(uint32_t h) { CHECK(h / 4 < 64 && handles[h / 4]); struct w32_object *o = handles[h / 4]; handles[h / 4] = 0; w32_release(o); }
#include "../../../src/kernel/proc/win32/files.c"

/* ---- OWNER storage: in-memory blobs, the only OWNER boundary fake ------ */
struct blob { uint8_t *data; size_t bytes; };
static struct blob owner_files[5];
static void blob_put(struct blob *b,const void *v,size_t n)
{ free(b->data); b->data=malloc(n?n:1); CHECK(b->data); memcpy(b->data,v,n); b->bytes=n; }
static int o_read(void *c,unsigned i,void *p,size_t cap,size_t *n)
{ (void)c; if(!owner_files[i].data) return -ENOENT; if(cap<owner_files[i].bytes) return -ENOSPC; *n=owner_files[i].bytes; memcpy(p,owner_files[i].data,*n); return 0; }
static int o_write(void *c,unsigned i,const void *p,size_t n) { (void)c; blob_put(&owner_files[i],p,n); return 0; }
static int o_flush(void *c,unsigned i) { (void)c; (void)i; return 0; }
static int o_barrier(void *c) { (void)c; return 0; }
static int o_manifest(void *c,uint64_t g,bool cp,void *p,size_t cap,size_t *n) { (void)c;(void)g;(void)cp;(void)p;(void)cap;(void)n; return -ENOENT; }
static int o_tree(void *c,uint64_t g,uint32_t uid,uint8_t d[32]) { (void)c;(void)g;(void)uid; memset(d,1,32); return 0; }
static int o_reserve(void *c,const struct owner_request *q,struct owner_record *r,bool re) { (void)c;(void)q;(void)r;(void)re; return -EIO; }
static int o_publish(void *c,const struct owner_request *q,struct owner_record *r) { (void)c;(void)q;(void)r; return -EIO; }
static int o_release(void *c,const struct owner_request *q,bool done) { (void)c;(void)q;(void)done; return 0; }
static int o_intent(void *c,const struct owner_request *q) { (void)c;(void)q; return 0; }
static int o_current(void *c,uint64_t *g,uint8_t d[32]) { (void)c; *g=0; memset(d,0,32); return 0; }
static int o_marker(void *c,const struct owner_request *q,uint64_t h,uint32_t u) { (void)c;(void)q;(void)h;(void)u; return -ENOENT; }
static int o_import(void *c,uint64_t g,uint32_t o,uint32_t u,const char *p,const char *d) { (void)c;(void)g;(void)o;(void)u;(void)p;(void)d; return -EACCES; }
static int o_occupied(void *c,const char *root) { (void)c;(void)root; return 0; }
static int o_verify(void *c,const struct owner_record *r) { (void)c; return ozero(r->proof,32)?-EIO:0; }
static const uint32_t sid[3]={17,31,99};

/* ---- identities --------------------------------------------------------- */
struct actor { struct process *p; struct proc_thread *t; const char *name; };
static struct actor alice, bob, admin, guest, systemp, remote, member;
static void identity(struct actor *a,const char *name,uint32_t uid,unsigned count,uint32_t g0,uint32_t g1)
{
    a->t=make_process(proc_supervisor(),&a->p); a->name=name;
    CHECK(a->p->cwd==space->root); /* inherited from PID 1 (files_bootstrap), retained by proc_prepare */
    struct ciuki_credential *c=&a->p->subject->credential;
    if(uid) { c->uid=uid; c->primary_gid=g0==544?545:g0; c->group_count=count; c->groups[0]=g0; c->groups[1]=count>1?g1:0; c->flags=1; }
}
static void as(struct actor *a) { g_current=a->t->task; g_current->state=T_RUNNING; }
static void aput(struct actor *a,uint32_t va,const char *s) { CHECK(!ua_write(a->p->memory,va,s,(uint32_t)strlen(s)+1)); }
#define PATH2 (USER + 512)
#define DATA (USER + 1536)
static int32_t sys1(struct actor *a,uint32_t nr,const char *path,uint32_t c,uint32_t d)
{ as(a); aput(a,USER,path); return call(nr,USER,c,d,0,0); }
static int32_t sys_open(struct actor *a,const char *path,uint32_t flags) { return sys1(a,CIUKI_SYS_OPEN,path,flags,0666); }
static int32_t sys_rename(struct actor *a,const char *from,const char *to)
{ as(a); aput(a,USER,from); aput(a,PATH2,to); return call(CIUKI_SYS_RENAME,USER,PATH2,0,0,0); }
static int32_t sys_rw(struct actor *a,int32_t fd,bool write,const char *data,uint32_t n)
{ as(a); if(write) CHECK(!ua_write(a->p->memory,DATA,data,n)); return call(write?CIUKI_SYS_WRITE:CIUKI_SYS_READ,(uint32_t)fd,DATA,n,0,0); }
static int32_t sys_close(struct actor *a,int32_t fd) { as(a); return call(CIUKI_SYS_CLOSE,(uint32_t)fd,0,0,0,0); }
static int32_t sys_info_set(struct actor *a,const char *path,uint32_t mask,uint32_t attributes)
{
    as(a); aput(a,USER,path);
    struct ciuki_file_info record={.version=CIUKI_FILE_INFO_VERSION,.size=sizeof(record),.operation=CIUKI_FILE_INFO_SET,
        .mask=mask,.attributes=attributes,.created=946684800};
    CHECK(!ua_write(a->p->memory,DATA,&record,sizeof(record)));
    return call(CIUKI_SYS_FILE_INFO,USER,DATA,sizeof(record),0,0);
}
static int32_t sys_remove_check(struct actor *a,const char *path)
{
    as(a);aput(a,USER,path);
    struct ciuki_file_info record={.version=CIUKI_FILE_INFO_VERSION,.size=sizeof(record),.operation=CIUKI_FILE_INFO_CHECK_REMOVE};
    CHECK(!ua_write(a->p->memory,DATA,&record,sizeof(record)));
    return call(CIUKI_SYS_FILE_INFO,USER,DATA,sizeof(record),0,0);
}
static int32_t sys_getdents(struct actor *a,int32_t fd) { as(a); return call(CIUKI_SYS_GETDENTS,(uint32_t)fd,DATA,sizeof(struct ciuki_dirent),0,0); }
static uint32_t w32(struct actor *a,unsigned action,const char *path,uint32_t access,unsigned disposition,uint32_t *result)
{
    as(a); aput(a,USER,path);
    struct ciuki_w32_file_args args={.action=action,.path=USER,.access=access,.share=7,.disposition=disposition,
        .buffer=DATA,.bytes=action==W32_F_FIRST || action==W32_F_STAT ? sizeof(struct ciuki_w32_file_info) : 260};
    CHECK(!w32_file_call(a->t,&args));
    if(result) *result=args.result;
    return args.error;
}
static uint32_t w32_move(struct actor *a,const char *from,const char *to)
{
    as(a); aput(a,USER,from); aput(a,PATH2,to);
    struct ciuki_w32_file_args args={.action=W32_F_MOVE,.path=USER,.path2=PATH2};
    CHECK(!w32_file_call(a->t,&args)); return args.error;
}
static void kernel_file(const char *path,const char *data)
{
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
    int fd=vfs_open(&t,path,VFS_CREATE|VFS_WRITE|VFS_TRUNCATE,VFS_DENY_NONE,0); CHECK(fd>=0);
    size_t n; CHECK(!vfs_write(&t,fd,data,strlen(data),&n) && n==strlen(data)); CHECK(!vfs_close(&t,fd));
    vfs_table_destroy(&t);
}
static uint32_t kernel_size(const char *path)
{
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2)); struct fat_entry e;
    int r=vfs_stat(&t,path,&e); vfs_table_destroy(&t); return r?UINT32_MAX:e.size;
}
static bool kernel_exists(const char *path) { return kernel_size(path)!=UINT32_MAX; }

/* ---- spy: device I/O issued while denied operations run ------------------ */
static int (*real_read)(struct blkdev *,uint64_t,uint32_t,void *);
static int (*real_write)(struct blkdev *,uint64_t,uint32_t,const void *);
static bool spying; static uint64_t private_lo[4], private_hi[4]; static unsigned private_count, private_reads, spy_writes;
static int spy_read(struct blkdev *d,uint64_t lba,uint32_t n,void *buf)
{
    if(spying) for(unsigned i=0;i<private_count;i++) if(lba<private_hi[i] && lba+n>private_lo[i]) private_reads++;
    return real_read(d,lba,n,buf);
}
static int spy_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *buf)
{ if(spying) spy_writes++; return real_write(d,lba,n,buf); }
static void private_cluster(uint32_t cluster)
{
    struct fat_volume *v=&volumes[0]; CHECK(private_count<4 && cluster>=2);
    private_lo[private_count]=v->start+v->data_sector+(uint64_t)(cluster-2)*v->spc;
    private_hi[private_count]=private_lo[private_count]+v->spc; private_count++;
}
static void spy_begin(void)
{
    vfs_lock(&vfs,0); vfs_reserve_locked(&vfs,vfs_drive_mask(2)); vfs_unlock(&vfs);
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2)); CHECK(!vfs_flush_drive(&t,2)); vfs_table_destroy(&t);
    cache_invalidate(&cache,&disk[0].dev,false); private_reads=spy_writes=0; spying=true;
}
static void spy_end(const char *what)
{
    spying=false;
    if(private_reads || spy_writes) printf("spy %s: private reads=%u writes=%u\n",what,private_reads,spy_writes);
    CHECK(!private_reads && !spy_writes);
}

static struct owner_store *owners;
static struct policy_volume policy;
#define ALICE_HOME "/Windows/Profiles/u00000003"
#define BOB_HOME "/Windows/Profiles/u000003e9"
#define ADMIN_HOME "/Windows/Profiles/u000003e8"
static void profile_record(unsigned index,uint32_t uid,const char *path)
{
    struct px_path r; vfs_lock(&vfs,0); CHECK(!px_resolve_locked(space,space->root,path,false,&r));
    struct owner_record *o=&owners->profiles[index]; memset(o,0,sizeof(*o));
    o->binding=(struct owner_binding){.uid=uid,.action=OWNER_CREATE,.volume=31,.key=100+index,.locator=100+index,.generation=1};
    memcpy(o->binding.path,path,strlen(path)+1); CHECK(!px_object_proof_locked(r.node,o->proof)); vfs_unlock(&vfs);
}
static void layout(void)
{
    const char *dirs[]={"/Windows","/Windows/Profiles",ALICE_HOME,BOB_HOME,"/Program Files","/Documents","/System",
        "/System/Win32","/System/Security","/OLDGAME",
        /* fx-ota ssh: the kernel-protected names of the remote-session regressions */
        "/System/Logs","/System/Settings","/System/Drivers",ALICE_HOME "/Settings",ALICE_HOME "/Settings/Registry",
        "/System/PrintDrivers","/System/PrintDrivers/package",
        ADMIN_HOME,ADMIN_HOME "/Documents",BOB_HOME "/Documents","/RECYCLED"};
    for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) { int e=make_dir(dirs[i]); CHECK(!e || e==-EEXIST); }
    kernel_file("C:" ALICE_HOME "/private.txt","alice private data");
    kernel_file("C:" ALICE_HOME "/a.txt","alice movable");
    kernel_file("C:" ALICE_HOME "/app.elf","\177ELF not really an image");
    kernel_file("C:" BOB_HOME "/bob.txt","bob private data");
    kernel_file("C:/Program Files/tool.exe","program bytes");
    kernel_file("C:/Documents/shared.txt","shared data");
    kernel_file("C:/System/Win32/kernel32.dll","builtin");
    kernel_file("C:/System/other.dat","machine data");
    kernel_file("C:/System/PrintDrivers/package/driver.drv","immutable driver bytes");
    kernel_file("C:/System/Security/secret.dat","secret");
    kernel_file("C:/OLDGAME/data.dat","unowned public root data");
    kernel_file("D:/disk.txt","fixed unmanaged volume");
    kernel_file("C:/System/VMM.ELF","kernel image");
    kernel_file("C:/Windows/USER.CRG","default user hive");
    kernel_file("C:/Windows/SYSTEM.CRG","machine hive");
    kernel_file("C:/System/Logs/BOOT.LOG","boot log");
    kernel_file("C:/System/HWPROF.CFG","hardware profile");
    kernel_file("C:/System/Settings/performance.cfg","boot input");
    kernel_file("C:" ALICE_HOME "/USER.CRG","alice hive");
    kernel_file("C:" ALICE_HOME "/Settings/Registry/hive.dat","alice registry");
}
#include "files_operations_test.inc"
#include "desktop_operations_test.inc"
static void bind_policy(void)
{
    owners=calloc(1,sizeof(*owners)); CHECK(owners);
    struct owner_backend io={0,o_read,o_write,o_flush,o_barrier,o_manifest,o_tree,o_reserve,o_publish,o_release,
        o_intent,o_current,o_marker,o_import,o_occupied,o_verify};
    CHECK(!owner_open(owners,&io,sid,31,true));
    owners->profile_count=3; profile_record(0,1007,ALICE_HOME); profile_record(1,1001,BOB_HOME);
    profile_record(2,1000,ADMIN_HOME); owners->sequence++;
    CHECK(!policy_init(&policy,31,1,true,false,false,owners));
    vfs_lock(&vfs,0); CHECK(!policy_bind_locked(&vfs,2,&policy)); vfs_unlock(&vfs);
}

/* K-Q4 before binding: the unmanaged system volume keeps the Win32 ban. */
static void test_unbound_win32_ban(void)
{
    uint32_t h;
    CHECK(w32(&admin,W32_F_OPEN,"C:\\System\\other.dat",0xc0000000u,3,&h)==5);
    CHECK(!w32(&admin,W32_F_OPEN,"C:\\System\\other.dat",0x80000000u,3,&h)); w32_close(h);
    CHECK(sys_open(&bob,"/Documents/shared.txt",O_WRONLY)==-EACCES); /* unmanaged fixed: Standard read-only */
    int32_t fd=sys_open(&admin,"/Documents/shared.txt",O_WRONLY); CHECK(fd>=0); CHECK(!sys_close(&admin,fd));
    puts("H04 unmanaged system volume: Win32 all-System write ban retained, Standard read-only, administrator writes PASS");
}
static void test_profiles_native(void)
{
    struct actor *readers[]={&alice,&admin,&systemp}, *denied[]={&bob,&guest};
    for(unsigned i=0;i<3;i++) { int32_t fd=sys_open(readers[i],ALICE_HOME "/private.txt",O_RDONLY); CHECK(fd>=0);
        CHECK(sys_rw(readers[i],fd,false,0,18)==18); CHECK(!sys_close(readers[i],fd)); }
    struct fat_entry home; struct vfs_table kt; CHECK(!vfs_table_init(&vfs,&kt,2)); CHECK(!vfs_stat(&kt,"C:" ALICE_HOME,&home));
    struct fat_entry file; CHECK(!vfs_stat(&kt,"C:" ALICE_HOME "/private.txt",&file)); vfs_table_destroy(&kt);
    private_cluster(home.first); private_cluster(file.first);
    char alias[128]; ksnprintf(alias,sizeof(alias),"/Windows/Profiles/%s/private.txt",home.alias);
    char dotdot[128]; ksnprintf(dotdot,sizeof(dotdot),BOB_HOME "/../u00000003/private.txt");
    spy_begin();
    for(unsigned i=0;i<2;i++) {
        struct actor *a=denied[i];
        CHECK(sys_open(a,ALICE_HOME "/private.txt",O_RDONLY)==-EACCES);
        CHECK(sys_open(a,alias,O_RDONLY)==-EACCES);
        CHECK(sys_open(a,ALICE_HOME "/new.txt",O_CREAT|O_RDWR)==-EACCES);
        CHECK(sys_open(a,ALICE_HOME "/private.txt",O_WRONLY|O_TRUNC)==-EACCES);
        as(a); aput(a,USER,ALICE_HOME "/private.txt"); CHECK(call(CIUKI_SYS_STAT,USER,DATA,0,0,0)==-EACCES);
        CHECK(sys1(a,CIUKI_SYS_UNLINK,ALICE_HOME "/private.txt",0,0)==-EACCES);
        CHECK(sys1(a,CIUKI_SYS_MKDIR,ALICE_HOME "/sub",0777,0)==-EACCES);
        CHECK(sys1(a,CIUKI_SYS_CHDIR,ALICE_HOME,0,0)==-EACCES);
        CHECK(sys_rename(a,ALICE_HOME "/private.txt","/Documents/stolen.txt")==-EACCES);
        CHECK(sys_info_set(a,ALICE_HOME "/private.txt",CIUKI_FILE_INFO_ATTRIBUTES,0)==-EACCES);
        CHECK(proc_get_file_ops()->open(a->p->cwd,ALICE_HOME "/app.elf",&(struct ciuki_file){0})==-EACCES);
        CHECK(file_stream_open_as(a->p->cwd,a->p->subject,ALICE_HOME "/private.txt",&(struct ciuki_file){0})==-EACCES);
        CHECK(file_stream_open_as(a->p->cwd,a->p->subject,alias,&(struct ciuki_file){0})==-EACCES);
    }
    CHECK(sys_open(&bob,dotdot,O_RDONLY)==-EACCES); /* not collapsed before traversal */
    spy_end("profile denial");
    CHECK(!kernel_exists("C:/Documents/stolen.txt") && kernel_size("C:" ALICE_HOME "/private.txt")==18);
    struct ciuki_file image={0}; as(&alice);
    CHECK(!proc_get_file_ops()->open(alice.p->cwd,ALICE_HOME "/app.elf",&image)); image.close(image.cookie);
    CHECK(!file_stream_open_as(alice.p->cwd,alice.p->subject,ALICE_HOME "/private.txt",&image));
    char stream_bytes[4];
    CHECK(!image.read(image.cookie,0,stream_bytes,sizeof(stream_bytes)));
    alice.p->subject->live=false;
    CHECK(image.read(image.cookie,0,stream_bytes,sizeof(stream_bytes))==-EACCES);
    alice.p->subject->live=true;
    as(&bob); CHECK(image.read(image.cookie,0,stream_bytes,sizeof(stream_bytes))==-EACCES);
    image.close(image.cookie);
    struct process *child; CHECK(!proc_prepare(bob.p,&child)); CHECK(child->cwd==space->root);
    CHECK(security_exec_open(child,ALICE_HOME "/app.elf",&image)==-EACCES);
    CHECK(!security_exec_open(child,"/Program Files/tool.exe",&image)); image.close(image.cookie);
    proc_discard(child);
    puts("H04 profiles: Bob/Guest open/alias/dotdot/create/O_TRUNC/stat/unlink/mkdir/chdir/rename/attributes/exec denied; spy: no private read, no write PASS");
}
static void test_descriptions(void)
{
    int32_t fd=sys_open(&admin,"/Program Files/tool.exe",O_RDONLY); CHECK(fd>=0);
    CHECK(sys_rw(&admin,fd,true,"x",1)==-EBADF);
    as(&admin); CHECK(call(CIUKI_SYS_FTRUNCATE,(uint32_t)fd,0,0,0,0)==-EBADF);
    CHECK(!sys_close(&admin,fd));
    spy_begin();
    CHECK(sys_open(&bob,"/Program Files/tool.exe",O_WRONLY|O_TRUNC)==-EACCES);
    CHECK(sys_open(&bob,"/Program Files/new.exe",O_CREAT|O_WRONLY)==-EACCES);
    CHECK(sys_info_set(&bob,"/Program Files/tool.exe",CIUKI_FILE_INFO_ATTRIBUTES,0)==-EACCES);
    spy_end("program denial");
    CHECK(kernel_size("C:/Program Files/tool.exe")==13);
    /* A retained description of a stopping/closed subject gets no fresh I/O. */
    fd=sys_open(&alice,ALICE_HOME "/private.txt",O_RDWR); CHECK(fd>=0);
    alice.p->subject->live=false; CHECK(sys_rw(&alice,fd,false,0,4)==-EACCES); CHECK(sys_rw(&alice,fd,true,"x",1)==-EACCES);
    alice.p->subject->live=true; CHECK(sys_rw(&alice,fd,false,0,4)==4);
    /* Rights only shrink: a description used by another credential checks
     * that caller's own current permission. */
    struct file_description *d=file_fd(alice.p,fd); CHECK(d && d->subject==alice.p->subject);
    CHECK(d->granted&POLICY_WRITE); as(&bob); vfs_lock(&vfs,0);
    CHECK(file_description_authorize_locked(d,POLICY_READ)==-EACCES); vfs_unlock(&vfs);
    as(&admin); vfs_lock(&vfs,0); CHECK(!file_description_authorize_locked(d,POLICY_READ)); vfs_unlock(&vfs);
    /* Warm description checks are generation-checked labels: no storage I/O. */
    as(&alice); unsigned warm_reads=disk[0].read_calls; vfs_lock(&vfs,0);
    for(unsigned i=0;i<100000;i++) CHECK(!file_description_authorize_locked(d,POLICY_READ|POLICY_WRITE));
    vfs_unlock(&vfs); CHECK(disk[0].read_calls==warm_reads);
    /* Mapped-section paging/writeback: the original admission only. */
    size_t done=0; char page[8]; vfs_lock(&vfs,0);
    CHECK(!file_section_io_locked(d,page,4,false,true,0,&done) && done==4); vfs_unlock(&vfs);
    CHECK(!sys_close(&alice,fd));
    fd=sys_open(&alice,ALICE_HOME "/private.txt",O_RDONLY); CHECK(fd>=0); d=file_fd(alice.p,fd);
    CHECK(!(d->granted&POLICY_WRITE)); vfs_lock(&vfs,0);
    CHECK(file_section_io_locked(d,page,1,true,true,0,&done)==-EBADF); d->flags=O_RDWR;
    CHECK(file_section_io_locked(d,page,1,true,true,0,&done)==-EACCES); d->flags=O_RDONLY; vfs_unlock(&vfs);
    CHECK(!sys_close(&alice,fd));
    fd=sys_open(&alice,ALICE_HOME,O_RDONLY|O_DIRECTORY); CHECK(fd>=0);
    int32_t listed=sys_getdents(&alice,fd); if(listed<=0) printf("getdents=%d\n",listed); CHECK(listed>0); CHECK(!sys_close(&alice,fd));
    puts("H04 descriptions: read-only fd never writable, O_TRUNC/create/attributes denied with no write, dead subject no I/O, caller rights per call, section admission bounded PASS");
}
static void test_creator_roots(void)
{
    CHECK(!sys1(&alice,CIUKI_SYS_MKDIR,"/GAME",0777,0));
    CHECK(owners->root_count==1 && owners->roots[0].binding.uid==1007 && !owners->roots[0].pending && !owners->root_key);
    int32_t fd=sys_open(&alice,"/GAME/save.dat",O_CREAT|O_RDWR); CHECK(fd>=0);
    CHECK(sys_rw(&alice,fd,true,"save",4)==4); CHECK(!sys_close(&alice,fd));
    fd=sys_open(&bob,"/GAME/save.dat",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&bob,fd));
    fd=sys_open(&guest,"/GAME/save.dat",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&guest,fd));
    CHECK(sys_open(&bob,"/GAME/save.dat",O_WRONLY)==-EACCES);
    CHECK(sys1(&bob,CIUKI_SYS_UNLINK,"/GAME/save.dat",0,0)==-EACCES);
    CHECK(sys1(&bob,CIUKI_SYS_MKDIR,"/GAME/mods",0777,0)==-EACCES);
    CHECK(sys1(&guest,CIUKI_SYS_MKDIR,"/GUESTROOT",0777,0)==-EACCES);
    fd=sys_open(&admin,"/GAME/save.dat",O_WRONLY); CHECK(fd>=0); CHECK(!sys_close(&admin,fd));
    CHECK(sys_rename(&bob,"/GAME","/GAME2")==-EACCES);
    CHECK(!sys_rename(&alice,"/GAME","/GAME2"));
    CHECK(!strcmp(owners->roots[0].binding.path,"/GAME2") && !owners->roots[0].pending && !owners->root_key);
    fd=sys_open(&alice,"/GAME2/save.dat",O_RDWR); CHECK(fd>=0); CHECK(!sys_close(&alice,fd));
    CHECK(!sys1(&bob,CIUKI_SYS_MKDIR,"/GAME",0777,0)); /* freed name: Bob's own creator root */
    CHECK(owners->root_count==2 && owners->roots[1].binding.uid==1001);
    CHECK(sys_open(&alice,"/GAME/x",O_CREAT|O_RDWR)==-EACCES);
    /* Root files: creator record, open entry cannot be deleted, deletion
     * retires the record and the name stays a tombstone. */
    fd=sys_open(&alice,"/notes.txt",O_CREAT|O_RDWR); CHECK(fd>=0);
    CHECK(owners->root_count==3 && owners->roots[2].binding.uid==1007);
    CHECK(sys1(&alice,CIUKI_SYS_UNLINK,"/notes.txt",0,0)==-EBUSY);
    CHECK(!sys_close(&alice,fd));
    CHECK(sys1(&bob,CIUKI_SYS_UNLINK,"/notes.txt",0,0)==-EACCES);
    CHECK(!sys1(&alice,CIUKI_SYS_UNLINK,"/notes.txt",0,0)); CHECK(owners->roots[2].retired && !kernel_exists("C:/notes.txt"));
    CHECK(sys_open(&alice,"/notes.txt",O_CREAT|O_RDWR)==-EEXIST);
    CHECK(sys_open(&admin,"/notes.txt",O_CREAT|O_RDWR)==-EEXIST);
    /* FAT slot reuse after deletion: a new name in the same slot is a fresh
     * unowned entry, never the retired creator's object. */
    fd=sys_open(&admin,"/slot-reuse.txt",O_CREAT|O_RDWR); CHECK(fd>=0); CHECK(!sys_close(&admin,fd));
    CHECK(owners->root_count==3);
    CHECK(sys_open(&alice,"/slot-reuse.txt",O_WRONLY)==-EACCES);
    fd=sys_open(&alice,"/slot-reuse.txt",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&alice,fd));
    CHECK(sys1(&alice,CIUKI_SYS_RMDIR,"/GAME2",0,0)==-ENOTEMPTY);
    CHECK(!sys1(&alice,CIUKI_SYS_UNLINK,"/GAME2/save.dat",0,0));
    CHECK(!sys1(&alice,CIUKI_SYS_RMDIR,"/GAME2",0,0)); CHECK(owners->roots[0].retired);
    /* Installed/reserved names are not creator roots; ownerless public root
     * data stays administrator-writable. */
    CHECK(sys1(&alice,CIUKI_SYS_MKDIR,"/Programs",0777,0)==-EACCES);
    CHECK(sys_open(&alice,"/OLDGAME/data.dat",O_WRONLY)==-EACCES);
    fd=sys_open(&admin,"/OLDGAME/data.dat",O_WRONLY); CHECK(fd>=0); CHECK(!sys_close(&admin,fd));
    CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,"/ADMINROOT",0777,0) && owners->root_count==3);
    /* Interrupted creator intents (crash between reserve/change and finish)
     * are reconciled from namespace evidence by the next root mutation. */
    struct owner_record crashed; uint8_t proof[32]; memset(proof,0x5a,32);
    CHECK(!owner_root_reserve(owners,alice.p->subject,"/CRASHED",proof,&crashed) && owners->root_key);
    CHECK(!sys1(&bob,CIUKI_SYS_MKDIR,"/BOBROOT",0777,0));
    CHECK(!owners->root_key && owners->roots[3].retired && !strcmp(owners->roots[4].binding.path,"/BOBROOT"));
    CHECK(sys1(&alice,CIUKI_SYS_MKDIR,"/CRASHED",0777,0)==-EEXIST);
    CHECK(!owner_root_change(owners,bob.p->subject,owners->roots[1].binding.key,"/GAMEX",owners->roots[1].proof));
    CHECK(!rename_path("/GAME","/GAMEX")); /* the namespace step completed, its finish was lost */
    CHECK(!sys1(&alice,CIUKI_SYS_MKDIR,"/ALICE2",0777,0));
    CHECK(!owners->root_key && !strcmp(owners->roots[1].binding.path,"/GAMEX") && !owners->roots[1].pending);
    fd=sys_open(&bob,"/GAMEX/after-crash.txt",O_CREAT|O_RDWR); CHECK(fd>=0); CHECK(!sys_close(&bob,fd));
    CHECK(sys_open(&alice,"/GAMEX/after-crash.txt",O_WRONLY)==-EACCES);
    puts("H04 creator roots: Standard mkdir/create commit OWNER records, other Users read, Guest read-only, owner/admin rename transaction, open-entry EBUSY, retire, tombstone, slot reuse unowned, interrupted create/rename reconciled PASS");
}
static void test_printer_store(void)
{
    const char *driver="/System/PrintDrivers/package/driver.drv";
    kernel_file("C:/Documents/pointprint-input.dat","input");
    struct vfs_table kernel;struct fat_entry entry;
    CHECK(!vfs_table_init(&vfs,&kernel,2));CHECK(!vfs_stat(&kernel,"C:/System/PrintDrivers",&entry));
    vfs_table_destroy(&kernel);
    char alias[128];ksnprintf(alias,sizeof(alias),"/System/%s/package/driver.drv",entry.alias);
    struct actor *clients[]={&admin,&alice,&bob,&guest,&remote,&member};
    for(unsigned i=0;i<sizeof(clients)/sizeof(*clients);i++) {
        struct actor *a=clients[i];int fd=sys_open(a,driver,O_RDONLY);CHECK(fd>=0);CHECK(!sys_close(a,fd));
        fd=sys_open(a,alias,O_RDONLY);CHECK(fd>=0);CHECK(!sys_close(a,fd));
        CHECK(sys_open(a,driver,O_WRONLY|O_TRUNC)==-EACCES);
        CHECK(sys_open(a,alias,O_RDWR)==-EACCES);
        CHECK(sys_open(a,"/System/PrintDrivers/new.drv",O_CREAT|O_WRONLY)==-EACCES);
        CHECK(sys1(a,CIUKI_SYS_UNLINK,driver,0,0)==-EACCES);
        CHECK(sys1(a,CIUKI_SYS_MKDIR,"/System/PrintDrivers/new",0777,0)==-EACCES);
        CHECK(sys1(a,CIUKI_SYS_RMDIR,"/System/PrintDrivers/package",0,0)==-EACCES);
        CHECK(sys_rename(a,driver,"/Documents/stolen.drv")==-EACCES);
        CHECK(sys_rename(a,"/Documents/pointprint-input.dat","/System/PrintDrivers/incoming.drv")==-EACCES);
        CHECK(sys_rename(a,"/System/PrintDrivers","/System/OtherDrivers")==-EACCES);
        CHECK(sys_info_set(a,driver,CIUKI_FILE_INFO_ATTRIBUTES,0)==-EACCES);
        CHECK(w32(a,W32_F_OPEN,"C:/System/PrintDrivers/package/driver.drv",0x40000000u,3,NULL)==5);
        CHECK(w32(a,W32_F_OPEN,"C:/System/PrintDrivers/new.drv",0x40000000u,2,NULL)==5);
        CHECK(w32(a,W32_F_DELETE,"C:/System/PrintDrivers/package/driver.drv",0,0,NULL)==5);
        struct vfs_table dos;CHECK(!vfs_table_init_subject(&vfs,&dos,2,a->p->subject));
        as(a);
        CHECK(vfs_open(&dos,"C:/System/PrintDrivers/package/driver.drv",VFS_WRITE,VFS_DENY_NONE,0)==-FS_EACCES);
        CHECK(vfs_delete(&dos,"C:/System/PrintDrivers/package/driver.drv")==-FS_EACCES);
        CHECK(vfs_rename(&dos,"C:/System/PrintDrivers/package/driver.drv","C:/Documents/stolen.drv")==-FS_EACCES);
        vfs_table_destroy(&dos);
    }
    CHECK(kernel_size("C:/System/PrintDrivers/package/driver.drv")==22);
    CHECK(kernel_exists("C:/Documents/pointprint-input.dat") && !kernel_exists("C:/System/PrintDrivers/new.drv"));
    int fd=sys_open(&systemp,"/System/PrintDrivers/broker.drv",O_CREAT|O_WRONLY);CHECK(fd>=0);
    CHECK(sys_rw(&systemp,fd,true,"broker",6)==6);CHECK(!sys_close(&systemp,fd));
    CHECK(!sys1(&systemp,CIUKI_SYS_UNLINK,"/System/PrintDrivers/broker.drv",0,0));
    puts("H04 Point and Print store: SYSTEM writes; Administrator/Standard/Guest/REMOTE native, Win32, DOS and resolved alias mutations denied PASS");
}
/* fx-pointprint continuation 18 (decisions 3-5): the paths of apps/printbroker/main.c under the production path
 * policy. The SYSTEM role (uid 0, session 0) creates the SECRET journal tree and the SEALED store, and reads the
 * staging directory the consenting user made in the profile string the kernel's consent CHECK returns
 * (security_session_profile: the same string the session's USERPROFILE carries); no other subject touches them. */
static void test_printer_broker_paths(void)
{
    const char *stage=ALICE_HOME "/Temp/pp-0123456789abcdef", *state="/System/Security/PrintDrivers";
    CHECK(!sys1(&alice,CIUKI_SYS_MKDIR,ALICE_HOME "/Temp",0777,0));
    CHECK(!sys1(&alice,CIUKI_SYS_MKDIR,stage,0777,0));
    int fd=sys_open(&alice,ALICE_HOME "/Temp/pp-0123456789abcdef/manifest.pp",O_CREAT|O_WRONLY);CHECK(fd>=0);
    CHECK(sys_rw(&alice,fd,true,"MANIFEST",8)==8);CHECK(!sys_close(&alice,fd));
    /* SYSTEM's view of the user's profile: the string is opened as given; reading is allowed, other users' stages too
     * (the broker's own pps_stage_allowed refuses a stage outside the consenting profile, tested in the channel test). */
    fd=sys_open(&systemp,ALICE_HOME "/Temp/pp-0123456789abcdef/manifest.pp",O_RDONLY);CHECK(fd>=0);
    CHECK(sys_rw(&systemp,fd,false,0,8)==8);
    uint8_t got[8];CHECK(!ua_read(systemp.p->memory,got,DATA,8));CHECK(!memcmp(got,"MANIFEST",8));CHECK(!sys_close(&systemp,fd));
    CHECK(sys_open(&bob,ALICE_HOME "/Temp/pp-0123456789abcdef/manifest.pp",O_RDONLY)==-EACCES);
    /* The broker's state root: SYSTEM creates, replaces and removes; nobody else can even open it. */
    CHECK(!sys1(&systemp,CIUKI_SYS_MKDIR,state,0700,0));
    CHECK(!sys1(&systemp,CIUKI_SYS_MKDIR,"/System/Security/PrintDrivers/refs",0700,0));
    fd=sys_open(&systemp,"/System/Security/PrintDrivers/journal.new",O_CREAT|O_WRONLY);CHECK(fd>=0);
    CHECK(sys_rw(&systemp,fd,true,"JOURNAL",7)==7);CHECK(!sys_close(&systemp,fd));
    CHECK(!sys_rename(&systemp,"/System/Security/PrintDrivers/journal.new","/System/Security/PrintDrivers/journal"));
    struct actor *others[]={&admin,&alice,&bob,&guest,&remote,&member};
    for(unsigned i=0;i<sizeof(others)/sizeof(*others);i++) {
        struct actor *a=others[i];
        CHECK(sys_open(a,"/System/Security/PrintDrivers/journal",O_RDONLY)==-EACCES);
        CHECK(sys_open(a,"/System/Security/PrintDrivers/journal",O_WRONLY|O_TRUNC)==-EACCES);
        CHECK(sys_open(a,"/System/Security/PrintDrivers/new",O_CREAT|O_WRONLY)==-EACCES);
        CHECK(sys1(a,CIUKI_SYS_MKDIR,"/System/Security/PrintDrivers/mine",0777,0)==-EACCES);
        CHECK(sys1(a,CIUKI_SYS_UNLINK,"/System/Security/PrintDrivers/journal",0,0)==-EACCES);
        CHECK(sys_rename(a,"/System/Security/PrintDrivers/journal","/Documents/stolen.jnl")==-EACCES);
        CHECK(w32(a,W32_F_OPEN,"C:/System/Security/PrintDrivers/journal",0x80000000u,3,NULL)==5);
    }
    /* The sealed store: SYSTEM builds a generation directory, every subject reads it, none changes it. */
    CHECK(!sys1(&systemp,CIUKI_SYS_MKDIR,"/System/PrintDrivers/store",0755,0));
    CHECK(!sys1(&systemp,CIUKI_SYS_MKDIR,"/System/PrintDrivers/store/g-0001",0755,0));
    fd=sys_open(&systemp,"/System/PrintDrivers/store/g-0001/UNIDRV.DLL",O_CREAT|O_WRONLY);CHECK(fd>=0);
    CHECK(sys_rw(&systemp,fd,true,"unidrv",6)==6);CHECK(!sys_close(&systemp,fd));
    for(unsigned i=0;i<sizeof(others)/sizeof(*others);i++) {
        struct actor *a=others[i];
        fd=sys_open(a,"/System/PrintDrivers/store/g-0001/UNIDRV.DLL",O_RDONLY);CHECK(fd>=0);CHECK(!sys_close(a,fd));
        CHECK(sys_open(a,"/System/PrintDrivers/store/g-0001/UNIDRV.DLL",O_WRONLY|O_TRUNC)==-EACCES);
        CHECK(sys1(a,CIUKI_SYS_MKDIR,"/System/PrintDrivers/store/g-0002",0777,0)==-EACCES);
        CHECK(sys1(a,CIUKI_SYS_UNLINK,"/System/PrintDrivers/store/g-0001/UNIDRV.DLL",0,0)==-EACCES);
    }
    CHECK(!sys1(&systemp,CIUKI_SYS_UNLINK,"/System/PrintDrivers/store/g-0001/UNIDRV.DLL",0,0));
    CHECK(!sys1(&systemp,CIUKI_SYS_RMDIR,"/System/PrintDrivers/store/g-0001",0,0));
    CHECK(!sys1(&systemp,CIUKI_SYS_RMDIR,"/System/PrintDrivers/store",0,0));
    CHECK(!sys1(&systemp,CIUKI_SYS_UNLINK,"/System/Security/PrintDrivers/journal",0,0));
    CHECK(!sys1(&systemp,CIUKI_SYS_RMDIR,"/System/Security/PrintDrivers/refs",0,0));
    CHECK(!sys1(&systemp,CIUKI_SYS_RMDIR,state,0,0));
    CHECK(!sys1(&alice,CIUKI_SYS_UNLINK,ALICE_HOME "/Temp/pp-0123456789abcdef/manifest.pp",0,0));
    CHECK(!sys1(&alice,CIUKI_SYS_RMDIR,stage,0,0));CHECK(!sys1(&alice,CIUKI_SYS_RMDIR,ALICE_HOME "/Temp",0,0));
    /* The printer configuration is the machine's C:\WINDOWS\SPOOL\printers (apps/libprint/print.c config_base); the path policy
     * lets only an administrator or SYSTEM change it, as its comment says. Recorded for the lead (continuation 18, decision 2):
     * a Standard user's own Printers process cannot create or change it, so the user-side printer creation of the Point and
     * Print commit and the printer deletion need a per-user printer configuration or an administrator. */
    CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,"/Windows/SPOOL",0755,0));
    fd=sys_open(&admin,"/Windows/SPOOL/printers",O_CREAT|O_WRONLY);CHECK(fd>=0);CHECK(sys_rw(&admin,fd,true,"cfg",3)==3);CHECK(!sys_close(&admin,fd));
    CHECK(sys_open(&alice,"/Windows/SPOOL/printers",O_WRONLY|O_TRUNC)==-EACCES);
    CHECK(sys_open(&alice,"/Windows/SPOOL/printers.tmp",O_CREAT|O_WRONLY)==-EACCES);
    CHECK(sys_open(&alice,"/Windows/SPOOL/config.lock",O_CREAT|O_WRONLY)==-EACCES);
    fd=sys_open(&alice,"/Windows/SPOOL/printers",O_RDONLY);CHECK(fd>=0);CHECK(!sys_close(&alice,fd));
    CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,"/Windows/SPOOL/printers",0,0));CHECK(!sys1(&admin,CIUKI_SYS_RMDIR,"/Windows/SPOOL",0,0));
    puts("H04 Point and Print broker paths: SYSTEM creates /System/Security/PrintDrivers and the sealed store, reads the consenting user's staging directory; no other subject opens the state or changes the store PASS");
}
static void test_moves(void)
{
    CHECK(sys_rename(&alice,ALICE_HOME "/a.txt","/Documents/a.txt")==-EACCES);
    CHECK(sys_rename(&bob,"/Documents/shared.txt","/Program Files/shared.txt")==-EACCES);
    CHECK(sys_rename(&bob,"/Program Files/tool.exe","/Documents/tool.exe")==-EACCES);
    CHECK(!sys_rename(&alice,"/Documents/shared.txt","/Documents/shared2.txt"));
    CHECK(sys_rename(&alice,"/Documents/shared2.txt",ALICE_HOME "/shared2.txt")==-EACCES);
    int32_t fd=sys_open(&alice,ALICE_HOME "/a.txt",O_RDWR); CHECK(fd>=0);
    CHECK(sys_rename(&admin,ALICE_HOME "/a.txt","/Documents/a.txt")==-EBUSY);
    CHECK(kernel_exists("C:" ALICE_HOME "/a.txt") && !kernel_exists("C:/Documents/a.txt"));
    CHECK(sys_rw(&alice,fd,false,0,5)==5); CHECK(!sys_close(&alice,fd));
    CHECK(!sys_rename(&admin,ALICE_HOME "/a.txt","/Documents/a.txt"));
    int32_t other=sys_open(&bob,"/Documents/a.txt",O_RDWR); CHECK(other>=0); CHECK(!sys_close(&bob,other));
    CHECK(sys_rename(&admin,"/Documents/a.txt","/System/Security/a.txt")==-EACCES);
    CHECK(sys_rename(&admin,"/Documents/a.txt","/Windows/USER.CRG")==-EACCES);
    CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,BOB_HOME "/moved",0777,0));
    CHECK(sys1(&admin,CIUKI_SYS_CHDIR,BOB_HOME "/moved",0,0)==0);
    CHECK(sys_rename(&admin,BOB_HOME "/moved","/Documents/moved")==-EBUSY); /* admin cwd inside */
    CHECK(!sys1(&admin,CIUKI_SYS_CHDIR,"/",0,0));
    puts("H04 rename endpoints: source/destination/name rules, cross-root move Standard EACCES, administrator EBUSY unchanged while open or cwd PASS");
}
/* ---- fx-inuse: what keeps a folder "in use" -------------------------------
 * The trial machine (boot 90): a 3,993-file archive extracted into the
 * administrator's Documents, a DOS program run with its current directory in
 * GAMES\DUKE3D, the extracting Files process ended from Task Manager, then
 * every Cut/Paste of a folder from the profile to C:\ refused "in use" -
 * also a folder nothing had touched, while renames inside the profile
 * worked. The kernel's boot log keeps a file open through a kernel VFS table
 * for the whole session; such a node has no native identity and used to
 * make every folder of the volume busy for a move across the profile
 * boundary. Windows refuses only open files and current directories inside
 * the folder (fastfat FatSetRenameInfo / FatIsHandleCountZero), and its
 * change notifications hold nothing. */
#define INUSE_GAMES ADMIN_HOME "/Documents/Retro/Games"
#define INUSE_DUKE INUSE_GAMES "/DUKE3D"
#define INUSE_SKY INUSE_GAMES "/SKYROADS"
static struct actor files24;
static int32_t sys_holder(struct actor *a,const char *path,struct ciuki_file_holder *out)
{
    as(a); aput(a,USER,path);
    struct ciuki_file_holder h={.version=CIUKI_FILE_INFO_VERSION,.size=sizeof(h),.operation=CIUKI_FILE_INFO_HOLDER,.kind=99,.pid=99};
    CHECK(!ua_write(a->p->memory,DATA,&h,sizeof(h)));
    int32_t r=call(CIUKI_SYS_FILE_INFO,USER,DATA,sizeof(h),0,0);
    CHECK(!ua_read(a->p->memory,out,DATA,sizeof(*out)));
    return r;
}
static void holder_is(struct actor *a,const char *path,unsigned kind,unsigned owner,const char *object)
{
    struct ciuki_file_holder h; int32_t r=sys_holder(a,path,&h);
    if(r || h.kind!=kind || h.owner!=owner || (object && strcmp(h.object,object)))
        printf("holder %s: r=%d kind=%u owner=%u pid=%u process=%s object=%s\n",path,r,h.kind,h.owner,h.pid,h.process,h.object);
    CHECK(!r && h.kind==kind && h.owner==owner && (!object || !strcmp(h.object,object)));
}
static void inuse_file(const char *path,const char *data)
{
    int32_t fd=sys_open(&admin,path,O_CREAT|O_RDWR); CHECK(fd>=0);
    CHECK(sys_rw(&admin,fd,true,data,(uint32_t)strlen(data))==(int32_t)strlen(data)); CHECK(!sys_close(&admin,fd));
}
static void move_round_trip(const char *from,const char *to)
{
    int32_t r=sys_rename(&admin,from,to);
    if(r) printf("move %s -> %s: %d\n",from,to,r);
    CHECK(!r); CHECK(!sys_rename(&admin,to,from));
}
static void test_inuse(void)
{
    const char *dirs[]={ADMIN_HOME "/Documents/Retro",INUSE_GAMES,INUSE_DUKE,INUSE_SKY};
    for(unsigned i=0;i<4;i++) CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,dirs[i],0777,0));
    inuse_file(INUSE_DUKE "/DUKE3D.EXE","MZ duke"); inuse_file(INUSE_DUKE "/DUKE3D.GRP","group");
    inuse_file(INUSE_SKY "/SKYROADS.EXE","MZ sky");
    /* The boot log: a kernel table keeps its file open for the session. */
    kernel_file("C:/System/Logs/INUSE.LOG","boot log");
    struct vfs_table bootlog; as(&admin); CHECK(!vfs_table_init(&vfs,&bootlog,2));
    int log=vfs_open(&bootlog,"C:/System/Logs/INUSE.LOG",VFS_READ|VFS_WRITE,VFS_DENY_WRITE,0); CHECK(log>=0);
#ifdef INUSE_BEFORE_FIX
    printf("INUSE-BEFORE unrelated folder move=%d\n",sys_rename(&admin,INUSE_SKY,"/SKYROADS"));
    printf("INUSE-BEFORE DUKE3D move=%d\n",sys_rename(&admin,INUSE_DUKE,"/DUKE3D"));
    CHECK(!vfs_close(&bootlog,log)); vfs_table_destroy(&bootlog);
    printf("INUSE-BEFORE unrelated folder move without the open kernel file=%d\n",sys_rename(&admin,INUSE_SKY,"/SKYROADS"));
    exit(0);
#endif
    /* Addendum 1: an unrelated folder (and DUKE3D itself) moves to C:\ and
     * back while the boot log stays open; nothing holds them. */
    holder_is(&admin,INUSE_SKY,CIUKI_HOLDER_NONE,CIUKI_HOLDER_OWNER_UNKNOWN,"");
    move_round_trip(INUSE_SKY,"/SKYROADS"); move_round_trip(INUSE_DUKE,"/DUKE3D");
    move_round_trip(INUSE_GAMES,"/Games");   /* the whole extracted tree */
    /* Files pid 24: an open file and its current directory inside DUKE3D
     * refuse the move, as Windows does, and name the holder ... */
    identity(&files24,"files",1000,2,544,545);
    int32_t fd=sys_open(&files24,INUSE_DUKE "/DUKE3D.GRP",O_RDWR); CHECK(fd>=0);
    CHECK(!sys1(&files24,CIUKI_SYS_CHDIR,INUSE_DUKE,0,0));
    CHECK(sys_rename(&admin,INUSE_DUKE,"/DUKE3D")==-EBUSY);
    CHECK(sys_rename(&admin,INUSE_GAMES,"/Games")==-EBUSY);       /* an ancestor of the open file too */
    holder_is(&admin,INUSE_DUKE,CIUKI_HOLDER_OPEN,CIUKI_HOLDER_OWNER_NATIVE,"DUKE3D.GRP");
    CHECK(!sys_close(&files24,fd));
    CHECK(sys_rename(&admin,INUSE_DUKE,"/DUKE3D")==-EBUSY);
    struct ciuki_file_holder h; CHECK(!sys_holder(&admin,INUSE_DUKE,&h));
    CHECK(h.kind==CIUKI_HOLDER_CWD && h.pid==files24.p->pid && !strcmp(h.process,files24.p->name) && !strcmp(h.object,"DUKE3D"));
    /* ... while the sibling folder stays free. */
    move_round_trip(INUSE_SKY,"/SKYROADS");
    /* End Task with the file open and the directory current: process
     * teardown closes both, and the folder moves. */
    fd=sys_open(&files24,INUSE_DUKE "/DUKE3D.GRP",O_RDWR); CHECK(fd>=0);
    stop_collect(files24.p);
    holder_is(&admin,INUSE_DUKE,CIUKI_HOLDER_NONE,CIUKI_HOLDER_OWNER_UNKNOWN,"");
    move_round_trip(INUSE_DUKE,"/DUKE3D");
    /* The DOS VM: its subject table's current directory, then an open file,
     * hold the folder; the VM's end (table teardown with both) frees it. */
    struct vfs_table dos; CHECK(!vfs_table_init_subject(&vfs,&dos,2,admin.p->subject));
    CHECK(!vfs_table_set_owner(&dos,VFS_OWNER_DOS,1));
    as(&admin); CHECK(!vfs_chdir(&dos,"C:" INUSE_DUKE));
    CHECK(sys_rename(&admin,INUSE_DUKE,"/DUKE3D")==-EBUSY);
    holder_is(&admin,INUSE_DUKE,CIUKI_HOLDER_LEGACY_CWD,CIUKI_HOLDER_OWNER_DOS,"DUKE3D");
    move_round_trip(INUSE_SKY,"/SKYROADS");
    as(&admin); CHECK(!vfs_chdir(&dos,"C:/"));
    int exe=vfs_open(&dos,"C:" INUSE_DUKE "/DUKE3D.EXE",VFS_READ,VFS_DENY_NONE,0); CHECK(exe>=0);
    CHECK(sys_rename(&admin,INUSE_DUKE,"/DUKE3D")==-EBUSY);
    holder_is(&admin,INUSE_DUKE,CIUKI_HOLDER_LEGACY,CIUKI_HOLDER_OWNER_DOS,"DUKE3D.EXE");
    as(&admin); CHECK(!vfs_chdir(&dos,"C:" INUSE_DUKE));
    vfs_table_destroy(&dos);
    move_round_trip(INUSE_DUKE,"/DUKE3D");
    /* A kernel-table file without any native identity inside the folder is
     * located on disk and holds it; the boot log outside never does. */
    kernel_file("C:" INUSE_DUKE "/LEGACY.DAT","kernel data");
    struct vfs_table kernel; as(&admin); CHECK(!vfs_table_init(&vfs,&kernel,2));
    int held=vfs_open(&kernel,"C:" INUSE_DUKE "/LEGACY.DAT",VFS_READ,VFS_DENY_NONE,0); CHECK(held>=0);
    CHECK(sys_rename(&admin,INUSE_DUKE,"/DUKE3D")==-EBUSY);
    CHECK(sys_rename(&admin,INUSE_GAMES,"/Games")==-EBUSY);
    holder_is(&admin,INUSE_GAMES,CIUKI_HOLDER_LEGACY,CIUKI_HOLDER_OWNER_KERNEL,"LEGACY.DAT");
    move_round_trip(INUSE_SKY,"/SKYROADS");
    as(&admin); CHECK(!vfs_close(&kernel,held)); vfs_table_destroy(&kernel);
    move_round_trip(INUSE_DUKE,"/DUKE3D");
    /* An open directory handle holds the folder; once it only carries a
     * change notification (Explorer's folder watch) it does not, and the
     * watch follows the moved folder. */
    fd=sys_open(&admin,INUSE_DUKE,O_RDONLY|O_DIRECTORY); CHECK(fd>=0);
    CHECK(sys_rename(&admin,INUSE_DUKE,"/DUKE3D")==-EBUSY);
    holder_is(&admin,INUSE_DUKE,CIUKI_HOLDER_OPEN,CIUKI_HOLDER_OWNER_NATIVE,"DUKE3D");
    struct ciuki_dir_watch w={.version=CIUKI_DIR_WATCH_VERSION,.size=sizeof(w),
        .filter=CIUKI_DIR_NOTIFY_FILE_NAME|CIUKI_DIR_NOTIFY_DIR_NAME,.subtree=1};
    as(&admin); CHECK(!ua_write(admin.p->memory,DATA,&w,sizeof(w)));
    CHECK(!call(CIUKI_SYS_DEVCTL,(uint32_t)fd,CIUKI_DIR_WATCH,DATA,sizeof(w),0));
    CHECK(!sys_rename(&admin,INUSE_DUKE,"/DUKE3D"));
    struct file_description *watched=file_fd(admin.p,fd); CHECK(watched && watched->dir_watch && !file_dir_watch_events(watched));
    inuse_file("/DUKE3D/NEW.TXT","new"); CHECK(file_dir_watch_events(watched)==POLLIN);
    CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,"/DUKE3D/NEW.TXT",0,0));
    CHECK(!sys_rename(&admin,"/DUKE3D",INUSE_DUKE)); CHECK(!sys_close(&admin,fd));
    /* The holder's identity is the same user's or an administrator's to
     * see: Bob learns that a current directory holds the public folder, not
     * whose. */
    CHECK(!sys_rename(&admin,INUSE_DUKE,"/DUKE3D"));
    CHECK(!sys1(&admin,CIUKI_SYS_CHDIR,"/DUKE3D",0,0));
    CHECK(!sys_holder(&bob,"/DUKE3D",&h) && h.kind==CIUKI_HOLDER_CWD && !h.pid && !h.process[0] && !strcmp(h.object,"DUKE3D"));
    CHECK(!sys_holder(&admin,"/DUKE3D",&h) && h.kind==CIUKI_HOLDER_CWD && h.pid==admin.p->pid);
    CHECK(!sys1(&admin,CIUKI_SYS_CHDIR,"/",0,0));
    CHECK(!sys_rename(&admin,"/DUKE3D",INUSE_DUKE));
    /* A malformed record is refused before the path is resolved. */
    struct ciuki_file_holder bad={.version=CIUKI_FILE_INFO_VERSION,.size=sizeof(bad)-4,.operation=CIUKI_FILE_INFO_HOLDER};
    as(&admin); aput(&admin,USER,INUSE_DUKE); CHECK(!ua_write(admin.p->memory,DATA,&bad,sizeof(bad)));
    CHECK(call(CIUKI_SYS_FILE_INFO,USER,DATA,sizeof(bad),0,0)==-EINVAL);
    CHECK(sys_holder(&admin,INUSE_GAMES "/MISSING",&h)==-ENOENT);
    as(&admin); CHECK(!vfs_close(&bootlog,log)); vfs_table_destroy(&bootlog);
    puts("H04 fx-inuse: an open kernel-table file elsewhere (the boot log) no longer holds every folder; open files, current "
         "directories, DOS VM current directory and handles, and kernel files located on disk inside hold it and are named; "
         "End Task and the VM's end free it; a change notification does not hold it and follows the move; holder identity "
         "same-user/administrator only PASS");
}
static void test_unmanaged_and_guest(void)
{
    int32_t fd=sys_open(&bob,"/mnt/d/disk.txt",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&bob,fd));
    CHECK(sys_open(&bob,"/mnt/d/bob.txt",O_CREAT|O_RDWR)==-EACCES);
    fd=sys_open(&admin,"/mnt/d/admin.txt",O_CREAT|O_RDWR); CHECK(fd>=0); CHECK(!sys_close(&admin,fd));
    vfs.drive_flags[3]|=VFS_DRIVE_REMOVABLE;
    fd=sys_open(&bob,"/mnt/d/bob.txt",O_CREAT|O_RDWR); CHECK(fd>=0); CHECK(!sys_close(&bob,fd));
    CHECK(sys_open(&guest,"/mnt/d/guest.txt",O_CREAT|O_RDWR)==-EACCES);
    fd=sys_open(&guest,"/mnt/d/disk.txt",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&guest,fd));
    vfs.drive_flags[3]&=~VFS_DRIVE_REMOVABLE;
    fd=sys_open(&guest,"/Documents/shared2.txt",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&guest,fd));
    CHECK(sys_open(&guest,"/Documents/shared2.txt",O_WRONLY)==-EACCES);
    fd=sys_open(&bob,"/Documents/shared2.txt",O_WRONLY); CHECK(fd>=0); CHECK(!sys_close(&bob,fd));
    CHECK(sys_open(&admin,"/System/Security/secret.dat",O_RDONLY)==-EACCES);
    fd=sys_open(&systemp,"/System/Security/secret.dat",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&systemp,fd));
    fd=sys_open(&bob,"/dev/null",O_RDWR); CHECK(fd>=0); CHECK(!sys_close(&bob,fd));
    puts("H04 unmanaged/removable/Guest/SECRET/devices: fixed unmanaged admin-writable, removable user-writable, Guest read-only, SYSTEM-only secrets PASS");
}
static void test_win32(void)
{
    uint32_t h;
    /* Write sharing is independent of delete sharing. Both ordinary O_RDWR
     * probes succeed, but CHECK_REMOVE must refuse B without mutating A/B. */
    int a=sys_open(&bob,"/Documents/delete-a.txt",O_CREAT|O_RDWR);CHECK(a>=0 && !sys_close(&bob,a));
    int b=sys_open(&bob,"/Documents/delete-b.txt",O_CREAT|O_RDWR);CHECK(b>=0 && !sys_close(&bob,b));
    as(&bob);aput(&bob,USER,"C:\\Documents\\delete-b.txt");
    struct ciuki_w32_file_args held={.action=W32_F_OPEN,.path=USER,.access=0x80000000u,.share=3,.disposition=3};
    CHECK(!w32_file_call(bob.t,&held) && !held.error);h=held.result;
    b=sys_open(&bob,"/Documents/delete-b.txt",O_RDWR);CHECK(b>=0 && !sys_close(&bob,b));
    CHECK(!sys_remove_check(&bob,"/Documents/delete-a.txt"));
    CHECK(sys_remove_check(&bob,"/Documents/delete-b.txt")==-EACCES);
    CHECK(sys1(&bob,CIUKI_SYS_UNLINK,"/Documents/delete-b.txt",0,0)==-EACCES);
    CHECK(kernel_exists("C:/Documents/delete-a.txt") && kernel_exists("C:/Documents/delete-b.txt"));
    w32_close(h);CHECK(!sys_remove_check(&bob,"/Documents/delete-b.txt"));
    CHECK(!sys_info_set(&bob,"/Documents/delete-b.txt",CIUKI_FILE_INFO_ATTRIBUTES,CIUKI_ATTR_READONLY));
    CHECK(sys_remove_check(&bob,"/Documents/delete-b.txt")==-EACCES);
    CHECK(!sys_info_set(&bob,"/Documents/delete-b.txt",CIUKI_FILE_INFO_ATTRIBUTES,0));
    CHECK(sys_remove_check(&bob,"/Program Files/tool.exe")==-EACCES);
    kernel_file("C:/Documents/delete-protected.txt","write allowed, remove denied");
    /* A small temporary production rule table: the normal system table is
     * intentionally full. This exact leaf permits WRITE but anchors REMOVE. */
    struct policy_volume previous=policy;
    vfs_lock(&vfs,0);policy.count=1;policy.epoch++;
    CHECK(!policy_rule_add(&policy,"/Documents/delete-protected.txt",POLICY_SHARED));vfs_unlock(&vfs);
    a=sys_open(&admin,"/Documents/delete-protected.txt",O_RDWR);CHECK(a>=0 && !sys_close(&admin,a));
    spy_begin();
    CHECK(sys_remove_check(&admin,"/Documents/delete-protected.txt")==-EACCES);
    CHECK(sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/delete-protected.txt",0,0)==-EACCES);
    spy_end("delete preflight permission denial");
    CHECK(kernel_exists("C:/Documents/delete-protected.txt"));
    vfs_lock(&vfs,0);uint64_t restored_epoch=policy.epoch+1;policy=previous;policy.epoch=restored_epoch;vfs_unlock(&vfs);
    CHECK(!sys1(&bob,CIUKI_SYS_UNLINK,"/Documents/delete-a.txt",0,0));
    CHECK(!sys1(&bob,CIUKI_SYS_UNLINK,"/Documents/delete-b.txt",0,0));
    spy_begin();
    CHECK(w32(&bob,W32_F_OPEN,"C:\\Windows\\Profiles\\u00000003\\private.txt",0x80000000u,3,&h)==5);
    CHECK(w32(&bob,W32_F_FIRST,"C:\\Windows\\Profiles\\u00000003\\*.*",0,0,&h)==5);
    CHECK(w32(&bob,W32_F_STAT,"C:\\Windows\\Profiles\\u00000003\\private.txt",0,0,0)==5);
    CHECK(w32(&bob,W32_F_DELETE,"C:\\Windows\\Profiles\\u00000003\\private.txt",0,0,0)==5);
    CHECK(w32(&bob,W32_F_MKDIR,"C:\\Windows\\Profiles\\u00000003\\X",0,0,0)==5);
    CHECK(w32(&bob,W32_F_ATTR,"C:\\Program Files\\tool.exe",0,0,0)==5);
    CHECK(w32_move(&bob,"C:\\Program Files\\tool.exe","C:\\Documents\\tool.exe")==5);
    as(&bob); aput(&bob,USER,"C:\\Windows\\Profiles\\u00000003\\private.txt");
    struct ciuki_w32_file_args full={.action=W32_F_FULLPATH,.flags=1,.path=USER,.buffer=DATA,.bytes=260};
    CHECK(!w32_file_call(bob.t,&full) && full.error==5);
    spy_end("Win32 denial");
    CHECK(!w32(&alice,W32_F_OPEN,"C:\\Windows\\Profiles\\u00000003\\private.txt",0x80000000u,3,&h)); w32_close(h);
    CHECK(!w32(&alice,W32_F_FIRST,"C:\\Windows\\Profiles\\u00000003\\*.*",0,0,&h)); w32_close(h);
    /* K-Q4: managed volume, common policy for C:\System, builtin store and
     * Standard denial retained. */
    CHECK(!w32(&admin,W32_F_OPEN,"C:\\System\\other.dat",0xc0000000u,3,&h)); w32_close(h);
    CHECK(w32(&admin,W32_F_OPEN,"C:\\System\\Win32\\kernel32.dll",0xc0000000u,3,&h)==5);
    CHECK(w32(&admin,W32_F_OPEN,"C:\\System\\Win32\\new.dll",0xc0000000u,1,&h)==5);
    CHECK(w32(&bob,W32_F_OPEN,"C:\\System\\other.dat",0xc0000000u,3,&h)==5);
    /* DELETE access (delete-on-close) needs REMOVE at open. */
    CHECK(w32(&bob,W32_F_OPEN,"C:\\Program Files\\tool.exe",0x80010000u,3,&h)==5);
    /* Win32 DeleteFile: authorized intent, deferred to the last close of the
     * same identity. */
    int32_t fd=sys_open(&bob,"/Documents/later.txt",O_CREAT|O_RDWR); CHECK(fd>=0);
    CHECK(!w32(&bob,W32_F_DELETE,"C:\\Documents\\later.txt",0,0,0)); CHECK(kernel_exists("C:/Documents/later.txt"));
    CHECK(!sys_close(&bob,fd)); CHECK(!kernel_exists("C:/Documents/later.txt"));
    CHECK(!core_allocations);
    puts("H04 Win32: open/find/stat/delete/mkdir/attr/move/fullpath denied as Bob, allowed as Alice, K-Q4 builtin store, DELETE access needs REMOVE, deferred delete by identity PASS");
}
static void test_legacy_tables(void)
{
    struct vfs_table tb,ta,tadm; CHECK(vfs_table_init_subject(&vfs,&tb,2,0)==-FS_EACCES);
    CHECK(!vfs_table_init_subject(&vfs,&tb,2,bob.p->subject)); CHECK(!vfs_table_init_subject(&vfs,&ta,2,alice.p->subject));
    CHECK(!vfs_table_init_subject(&vfs,&tadm,2,admin.p->subject));
    struct fat_entry e; struct vfs_find f;
    as(&bob); spy_begin();
    CHECK(vfs_open(&tb,"C:" ALICE_HOME "/private.txt",VFS_READ,VFS_DENY_NONE,0)==-FS_EACCES);
    CHECK(vfs_stat(&tb,"C:" ALICE_HOME "/private.txt",&e)==-FS_EACCES);
    CHECK(vfs_find_first(&tb,"C:" ALICE_HOME "/*.*",0x37,&f,&e)==-FS_EACCES);
    CHECK(vfs_delete(&tb,"C:" ALICE_HOME "/private.txt")==-FS_EACCES);
    CHECK(vfs_rename(&tb,"C:/Program Files/tool.exe","C:/Documents/t.exe")==-FS_EACCES);
    CHECK(vfs_mkdir(&tb,"C:/DOSROOT",0)==-FS_EACCES);
    CHECK(vfs_attrib(&tb,"C:/Program Files/tool.exe",0)==-FS_EACCES);
    CHECK(vfs_chdir(&tb,"C:" ALICE_HOME)==-FS_EACCES);
    CHECK(vfs_open(&tb,"C:/Program Files/tool.exe",VFS_WRITE,VFS_DENY_NONE,0)==-FS_EACCES);
    spy_end("legacy denial");
    int h=vfs_open(&tb,"C:/Program Files/tool.exe",VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    size_t n; CHECK(vfs_write(&tb,h,"x",1,&n)==-FS_EACCES); CHECK(vfs_handle_times(&tb,h,0x2821,0)==-FS_EACCES);
    CHECK(vfs_dup(&tb,h,&ta,-1)==-FS_EACCES); CHECK(!vfs_close(&tb,h));
    as(&alice);
    h=vfs_open(&ta,"C:" ALICE_HOME "/private.txt",VFS_READ,VFS_DENY_NONE,0); CHECK(h>=0);
    char data[32]; CHECK(!vfs_read(&ta,h,data,4,&n) && n==4);
    CHECK(!vfs_handle_times(&ta,h,0x2821,0)); /* META decided at open */
    alice.p->subject->live=false; CHECK(vfs_read(&ta,h,data,4,&n)==-FS_EACCES); alice.p->subject->live=true;
    CHECK(!vfs_close(&ta,h));
    CHECK(!vfs_find_first(&ta,"C:" ALICE_HOME "/*.*",0x37,&f,&e));
    CHECK(!vfs_chdir(&ta,"C:" ALICE_HOME)); CHECK(!vfs_stat(&ta,"private.txt",&e));
    CHECK(vfs_mkdir(&ta,"C:/DOSROOT",0)==-FS_EACCES); /* creator roots: native/Win32 only */
    as(&admin); CHECK(!vfs_mkdir(&tadm,"C:/DOSADMIN",0));
    CHECK(vfs_log_reserve(&tadm,0,4096)==-FS_EACCES);
    vfs_table_destroy(&tb); vfs_table_destroy(&ta); vfs_table_destroy(&tadm);
    puts("H04 legacy tables: subject required, Bob denied open/stat/find/delete/rename/mkdir/attrib/chdir/write/times/dup, Alice allowed, dead subject no I/O, kernel-only interfaces refused PASS");
}
static void test_lease(void)
{
    struct owner_vfs *lease=calloc(1,sizeof(*lease)); CHECK(lease);
    lease->sealed_g=7; lease->request.count=1; memcpy(lease->request.bindings[0].path,BOB_HOME,strlen(BOB_HOME)+1);
    policy.lease=lease;
    CHECK(sys_open(&systemp,BOB_HOME "/held.txt",O_CREAT|O_RDWR)==-EBUSY);
    CHECK(sys1(&admin,CIUKI_SYS_UNLINK,BOB_HOME "/bob.txt",0,0)==-EBUSY);
    CHECK(sys_remove_check(&admin,BOB_HOME "/bob.txt")==-EBUSY);
    CHECK(sys_rename(&admin,BOB_HOME "/bob.txt","/Documents/bob.txt")==-EBUSY);
    int32_t fd=sys_open(&systemp,"/Documents/free.txt",O_CREAT|O_RDWR); CHECK(fd>=0); CHECK(!sys_close(&systemp,fd));
    policy.lease=0; free(lease);
    fd=sys_open(&bob,BOB_HOME "/held.txt",O_CREAT|O_RDWR); CHECK(fd>=0); CHECK(!sys_close(&bob,fd));
    puts("H04 OWNER lease: profile batch fences SYSTEM/administrator create/delete/rename of reserved names, siblings free PASS");
}
static void test_missing_subject(void)
{
    struct file_description *d=file_description_new(O_RDONLY); CHECK(d);
    vfs_lock(&vfs,0);
    CHECK(px_open_as_locked(space,space->root,"/Documents/shared2.txt",O_RDONLY,d,0)==-EACCES);
    struct px_path r; CHECK(px_resolve_as_locked(space,space->root,"/Documents",false,0,&r)==-EACCES);
    CHECK(px_mkdir_as_locked(space,space->root,"/Documents/n",0777,0)==-EACCES);
    CHECK(px_remove_as_locked(space,space->root,"/Documents/shared2.txt",false,0)==-EACCES);
    CHECK(px_rename_as_locked(space,space->root,"/Documents/shared2.txt","/Documents/z",0)==-EACCES);
    vfs_unlock(&vfs); CHECK(!file_description_close(d));
    CHECK(file_image_open_as(space->root,0,"/Program Files/tool.exe",false,&(struct ciuki_file){0})==-EACCES);
    puts("H04 missing subject: every attributed entry point denies, never SYSTEM PASS");
}
/* fx-ota ssh (review B): the remote session's token. CIUKI_SECURITY_SPAWN_REMOTE
 * starts the remote shell, scp and every program they run under the
 * authenticated administrator's own credential: uid, Administrators+Users,
 * no session, no interactive flag. The file policy must refuse every bypass
 * the shell allow-list missed (SCP upper case, scp -r -f /System, a
 * backslash record name, a USER.CRG write, a /Programs program writing
 * /System/Logs, 8.3 aliases), exactly as for the administrator at the console;
 * on 853cc0aec those ran as SYSTEM, which these same calls let through. */
static void remote_same(const char *path,uint32_t flags,int32_t expected)
{
    struct actor *both[]={&remote,&admin};
    for(unsigned i=0;i<2;i++) {
        int32_t fd=sys_open(both[i],path,flags);
        if(expected<0) { if(fd!=expected) printf("remote %s %s flags=%x: %d expected %d\n",both[i]->name,path,flags,fd,expected); CHECK(fd==expected); }
        else { CHECK(fd>=0); CHECK(!sys_close(both[i],fd)); }
    }
}
static void test_remote_administrator(void)
{
    const struct ciuki_credential *c=&remote.p->subject->credential;
    CHECK(c->uid==1000 && c->group_count==2 && c->groups[0]==544 && c->groups[1]==545 && !c->session_id && !c->flags);
    uint32_t kernel=kernel_size("C:/System/VMM.ELF"), hive=kernel_size("C:/Windows/USER.CRG");
    /* SEALED: readable, never written (scp -t, a /Programs program, any spelling). */
    remote_same("/System/VMM.ELF",O_RDONLY,0);
    remote_same("/System/VMM.ELF",O_WRONLY,-EACCES);
    remote_same("/system/vmm.elf",O_WRONLY|O_TRUNC,-EACCES);           /* SCP/scp: case never matters */
    remote_same("/System/HWPROF.CFG",O_WRONLY,-EACCES);                 /* boot_input() */
    remote_same("/System/Settings/performance.cfg",O_WRONLY,-EACCES);
    remote_same("/System/Settings/PERFOR~1.CFG",O_WRONLY,-EACCES);      /* 8.3 alias of a sealed name */
    /* The scp record `C0644 4 ..\..\System\VMM.ELF` in /Documents. */
    int32_t fd=sys_open(&remote,"/Documents/..\\..\\System\\VMM.ELF",O_CREAT|O_WRONLY|O_TRUNC);
    if(fd>=0) { sys_close(&remote,fd); }
    CHECK(fd<0); printf("fx-ota ssh H04 backslash record name in /Documents: %d\n",fd);
    remote_same("/Documents/../System/VMM.ELF",O_WRONLY|O_TRUNC,-EACCES);
    /* The kernel's drive paths do split on '\\' (fs/path.c): still SEALED. */
    uint32_t h=0;
    CHECK(w32(&remote,W32_F_OPEN,"C:\\Documents\\..\\System\\VMM.ELF",0xc0000000u,3,&h)==5);
    CHECK(w32(&admin,W32_F_OPEN,"C:\\Documents\\..\\System\\VMM.ELF",0xc0000000u,3,&h)==5);
    CHECK(w32(&remote,W32_F_OPEN,"C:\\WINDOWS\\USER.CRG",0x80000000u,3,&h)==5);
    CHECK(!w32(&remote,W32_F_OPEN,"C:\\Documents\\..\\System\\VMM.ELF",0x80000000u,3,&h)); w32_close(h);
    /* SECRET: neither read nor written (USER.CRG, registry, logs, security). */
    remote_same("/Windows/USER.CRG",O_WRONLY,-EACCES);
    remote_same("/Windows/USER.CRG",O_RDONLY,-EACCES);
    remote_same("/WINDOWS/user.crg",O_RDONLY,-EACCES);
    remote_same("/Windows/SYSTEM.CRG",O_RDONLY,-EACCES);
    remote_same(ALICE_HOME "/USER.CRG",O_WRONLY,-EACCES);
    remote_same(ALICE_HOME "/Settings/Registry/hive.dat",O_RDONLY,-EACCES);
    remote_same("/System/Logs/BOOT.LOG",O_RDONLY,-EACCES);              /* ciuki-logs goes through call 99 */
    remote_same("/System/Logs/BOOT.LOG",O_WRONLY|O_APPEND,-EACCES);     /* a /Programs program writing the logs */
    remote_same("/System/Logs/EVIL.LOG",O_CREAT|O_WRONLY,-EACCES);
    remote_same("/System/Security/secret.dat",O_RDONLY,-EACCES);
    remote_same("/System/Security",O_RDONLY|O_DIRECTORY,-EACCES);       /* scp -r -f /System stops here */
    CHECK(kernel_size("C:/System/VMM.ELF")==kernel && kernel_size("C:/Windows/USER.CRG")==hive);
    CHECK(!kernel_exists("C:/System/Logs/EVIL.LOG"));
    /* What the administrator may do at the console, the remote session may do. */
    fd=sys_open(&remote,"/Documents/remote-upload.cup",O_CREAT|O_WRONLY); CHECK(fd>=0); CHECK(!sys_close(&remote,fd));
    fd=sys_open(&remote,ALICE_HOME "/private.txt",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&remote,fd));
    /* SYSTEM (the 853cc0aec session token) is let through by the same calls. */
    fd=sys_open(&systemp,"/System/Logs/BOOT.LOG",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&systemp,fd));
    fd=sys_open(&systemp,"/Windows/USER.CRG",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&systemp,fd));
    puts("fx-ota ssh H04 remote administrator token: SEALED read-only, SECRET refused, case/backslash/8.3/.. spellings refused as for the console administrator PASS");
}
/* fx-sshfix (review gap): a member of a REMOTE logon session (fx-sshcmd)
 * carries a session id, with no console session record. A session id grants
 * no path: SEALED stays read-only and SECRET refused exactly as for the
 * sessionless remote template and the console administrator; once the
 * session starts ending (L1) the member holds no rights at all. The REMOTE
 * record is the kernel's own table entry (security.c), set here as
 * remote_create would set it for an authenticated connection. */
static void member_same(const char *path,uint32_t flags,int32_t expected)
{
    int32_t fd=sys_open(&member,path,flags);
    if(fd!=expected && !(expected>=0 && fd>=0)) printf("remote member %s flags=%x: %d expected %d\n",path,flags,fd,expected);
    if(expected<0) CHECK(fd==expected); else { CHECK(fd>=0); CHECK(!sys_close(&member,fd)); }
    remote_same(path,flags,expected);
}
static void test_remote_session_member(void)
{
    struct remote_session *r=&remote_sessions[0];
    CHECK(!r->state);
    const char *why=0;
    memset(r,0,sizeof(*r));
    r->credential=(struct ciuki_credential){ .version=1, .size=64, .uid=1000, .primary_gid=545, .group_count=2, .groups={544,545} };
    r->credential.session_id=++session_high_water;
    CHECK(!security_remote_profile(1000,&r->profile,&why));
    r->state=CIUKI_SECURITY_SESSION_ACTIVE; r->creator_pid=1;
    struct ciuki_credential *c=&member.p->subject->credential;
    *c=r->credential;
    CHECK(c->session_id && !c->flags && !member.p->subject->session && security_process_live(member.p));
    uint32_t kind=0; CHECK(security_process_session(member.p,&kind)==c->session_id && kind==CIUKI_SECURITY_SESSION_KIND_REMOTE);
    uint32_t kernel=kernel_size("C:/System/VMM.ELF"), hive=kernel_size("C:/Windows/USER.CRG");
    member_same("/System/VMM.ELF",O_RDONLY,0);
    member_same("/System/VMM.ELF",O_WRONLY,-EACCES);
    member_same("/system/vmm.elf",O_WRONLY|O_TRUNC,-EACCES);
    member_same("/System/Settings/PERFOR~1.CFG",O_WRONLY,-EACCES);
    member_same("/Documents/../System/VMM.ELF",O_WRONLY|O_TRUNC,-EACCES);
    member_same("/Windows/USER.CRG",O_RDONLY,-EACCES);
    member_same("/WINDOWS/user.crg",O_WRONLY,-EACCES);
    member_same(ALICE_HOME "/USER.CRG",O_WRONLY,-EACCES);
    member_same(ALICE_HOME "/Settings/Registry/hive.dat",O_RDONLY,-EACCES);
    member_same("/System/Logs/BOOT.LOG",O_RDONLY,-EACCES);
    member_same("/System/Logs/EVIL.LOG",O_CREAT|O_WRONLY,-EACCES);
    member_same("/System/Security/secret.dat",O_RDONLY,-EACCES);
    member_same("/System/Security",O_RDONLY|O_DIRECTORY,-EACCES);
    CHECK(kernel_size("C:/System/VMM.ELF")==kernel && kernel_size("C:/Windows/USER.CRG")==hive);
    CHECK(!kernel_exists("C:/System/Logs/EVIL.LOG"));
    int32_t fd=sys_open(&member,"/Documents/member-upload.cup",O_CREAT|O_WRONLY); CHECK(fd>=0); CHECK(!sys_close(&member,fd));
    fd=sys_open(&member,ALICE_HOME "/private.txt",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&member,fd));
    /* L1: the session is ending: no rights, not even what was allowed. */
    r->state=CIUKI_SECURITY_SESSION_CLOSING;
    CHECK(!security_process_live(member.p));
    CHECK(sys_open(&member,"/Documents/member-upload.cup",O_RDONLY)<0);
    CHECK(sys_open(&member,"/System/VMM.ELF",O_RDONLY)<0);
    /* The record decides while it exists; the kernel ends every member
     * (STOPPING, subject revoked) before it frees the record (credentials
     * fx-sshfix H01). */
    memset(r,0,sizeof(*r));
    puts("fx-sshfix H04 REMOTE session member: a session id grants no path (SEALED read-only, SECRET refused as for the console administrator), no rights once the session ends PASS");
}
/* fx-instacc round 4 (finding 1): call 101 CIUKI_SECURITY_PATH_CHECK, the
 * kernel's resolved access decision as an account, on the real FAT/VFS and
 * policy: an 8.3 alias of a hive slot resolves to the slot (SECRET), the
 * identity of one object is the same under both names, a profile names its
 * owner, a missing leaf is answered with its parent. Only REGISTRY asks. */
static struct security_subject *path_subject(uint32_t uid,unsigned count,uint32_t g0,uint32_t g1)
{
    struct security_subject *s=kzalloc(sizeof(*s)); CHECK(s);
    s->credential=(struct ciuki_credential){.version=1,.size=64,.uid=uid,.primary_gid=g0,.group_count=count,.groups={g0,g1}};
    s->refs=1; s->live=true; return s;
}
static struct ciuki_security_path_check path_ask(struct security_subject *as,const char *path,uint32_t access,uint32_t parent,uint32_t flags)
{
    struct ciuki_security_path_check r; memset(&r,0,sizeof(r));
    r.version=CIUKI_SECURITY_PATH_CHECK_VERSION; r.size=sizeof(r); r.access=access; r.parent_access=parent; r.flags=flags; r.uid=as->credential.uid;
    r.group_count=as->credential.group_count; memcpy(r.groups,as->credential.groups,sizeof(r.groups));
    snprintf(r.path,sizeof(r.path),"%s",path);
    CHECK(!px_path_check(systemp.p,path,as,&r)); return r;
}
/* the record 672 bytes at DATA, the reply at DATA+1024 (one page at USER) */
static int32_t path_call(struct actor *a,const struct ciuki_security_path_check *in,struct ciuki_security_path_check *out)
{
    as(a);
    struct ciuki_security_args args={.version=1,.size=64,.operation=CIUKI_SECURITY_PATH_CHECK,.spawn_address=DATA,
        .output_address=DATA+1024,.output_bytes=sizeof(*in)};
    CHECK(!ua_write(a->p->memory,USER,&args,sizeof(args))); CHECK(!ua_write(a->p->memory,DATA,in,sizeof(*in)));
    CHECK(!ua_write(a->p->memory,DATA+1024,"",1));
    struct trap_frame tf={.eax=CIUKI_SYS_SECURITY,.ebx=USER,.ecx=64};
    int32_t r=security_syscall(&tf);
    if(!r) CHECK(!ua_read(a->p->memory,out,DATA+1024,sizeof(*out)));
    return r;
}
/* fx-instacc round 5 (D2): call 101 operation 24 */
static int32_t pins_call(struct actor *a,uint32_t action,uint32_t *count)
{
    as(a);
    struct ciuki_security_path_pins in={CIUKI_SECURITY_PATH_PINS_VERSION,sizeof(in),action,0},got;
    struct ciuki_security_args args={.version=1,.size=64,.operation=CIUKI_SECURITY_PATH_PINS,.spawn_address=DATA,
        .output_address=DATA+1024,.output_bytes=sizeof(in)};
    CHECK(!ua_write(a->p->memory,USER,&args,sizeof(args))); CHECK(!ua_write(a->p->memory,DATA,&in,sizeof(in)));
    struct trap_frame tf={.eax=CIUKI_SYS_SECURITY,.ebx=USER,.ecx=64};
    int32_t r=security_syscall(&tf);
    if(!r) { CHECK(!ua_read(a->p->memory,&got,DATA+1024,sizeof(got))); if(count) *count=got.count; }
    return r;
}
static bool zero_bytes(const void *p,size_t n){const uint8_t *b=p;for(size_t i=0;i<n;i++)if(b[i])return false;return true;}
/* D4: a refused decision carries nothing but the decision */
static bool decision_only(const struct ciuki_security_path_check *r)
{ return r->result && !r->kind && r->profile_uid==CIUKI_UID_INVALID && !r->state && zero_bytes(r->object,32) && zero_bytes(r->parent,32) && !r->physical[0]; }
static void test_path_check(void)
{
    kernel_file("C:/Windows/SYSTEM.CRG.0","machine hive slot");
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2)); struct fat_entry e;
    CHECK(!vfs_stat(&t,"C:/Windows/SYSTEM.CRG.0",&e)); vfs_table_destroy(&t);
    char alias[64]; snprintf(alias,sizeof(alias),"/Windows/%s",e.alias);
    CHECK(e.alias[0] && strcasecmp(e.alias,"SYSTEM.CRG.0") && strncasecmp(e.alias,"SYSTEM.CR",9));   /* the name a string list misses */
    struct security_subject *adm=path_subject(1000,2,544,545),*std=path_subject(1001,1,545,0);
    struct ciuki_security_path_check slot=path_ask(adm,"/Windows/SYSTEM.CRG.0",CIUKI_PATH_ACCESS_REMOVE,0,0);
    struct ciuki_security_path_check via=path_ask(adm,alias,CIUKI_PATH_ACCESS_REMOVE,0,0);
    printf("path check: alias %s result=%d (long name result=%d)\n",alias,via.result,slot.result);
    /* the alias resolves to the SECRET slot: refused like the long name; round 5 (D4): nothing but the decision */
    CHECK(slot.result==-EACCES && decision_only(&slot));
    CHECK(via.result==-EACCES && decision_only(&via));
    via=path_ask(adm,"/windows/system.crg.0",CIUKI_PATH_ACCESS_RENAME,0,0);
    CHECK(via.result==-EACCES && decision_only(&via));
    /* a granted object: identity, profile, physical path (the entry names as stored) */
    struct ciuki_security_path_check tool=path_ask(adm,"/Program Files/tool.exe",CIUKI_PATH_ACCESS_REMOVE|CIUKI_PATH_ACCESS_RENAME,0,0);
    CHECK(tool.kind==CIUKI_PATH_KIND_FILE && !tool.result && tool.profile_uid==CIUKI_UID_INVALID && !zero_bytes(tool.object,32));
    CHECK(!strcmp(tool.physical,"/Program Files/tool.exe"));
    struct ciuki_security_path_check denied=path_ask(std,"/Program Files/tool.exe",CIUKI_PATH_ACCESS_REMOVE,0,0);
    CHECK(denied.result==-EACCES && decision_only(&denied));
    struct ciuki_security_path_check readable=path_ask(std,"/Program Files/tool.exe",CIUKI_PATH_ACCESS_READ|CIUKI_PATH_ACCESS_EXEC,0,0);
    CHECK(!readable.result && !memcmp(readable.object,tool.object,32) && !strcmp(readable.physical,tool.physical));
    /* an 8.3 alias of a directory names the same physical object */
    CHECK(!vfs_table_init(&vfs,&t,2)); CHECK(!vfs_stat(&t,"C:/Program Files",&e)); vfs_table_destroy(&t);
    char short_tool[64]; snprintf(short_tool,sizeof(short_tool),"/%s/tool.exe",e.alias);
    struct ciuki_security_path_check aliased=path_ask(adm,short_tool,CIUKI_PATH_ACCESS_READ,0,0);
    printf("path check: %s -> physical %s\n",short_tool,aliased.physical);
    CHECK(!aliased.result && !memcmp(aliased.object,tool.object,32) && !strcmp(aliased.physical,"/Program Files/tool.exe"));
    /* a missing leaf: kind 0, its parent's identity and right, the physical path it would get */
    struct ciuki_security_path_check dir=path_ask(adm,"/Program Files",CIUKI_PATH_ACCESS_READ,0,0);
    struct ciuki_security_path_check fresh=path_ask(adm,"/Program Files/new.dll",CIUKI_PATH_ACCESS_REMOVE,CIUKI_PATH_ACCESS_ADD,CIUKI_SECURITY_PATH_CHECK_MISSING);
    printf("path check: dir kind=%u result=%d physical=%s; fresh kind=%u result=%d physical=%s\n",dir.kind,dir.result,dir.physical,
           fresh.kind,fresh.result,fresh.physical);
    CHECK(dir.kind==CIUKI_PATH_KIND_DIRECTORY && !fresh.kind && !fresh.result && !memcmp(fresh.parent,dir.object,32));
    CHECK(!strcmp(fresh.physical,"/Program Files/new.dll"));
    CHECK(path_ask(adm,"/Program Files/new.dll",CIUKI_PATH_ACCESS_READ,0,0).result==-ENOENT);
    CHECK(path_ask(std,"/Program Files/new.dll",0,CIUKI_PATH_ACCESS_ADD,CIUKI_SECURITY_PATH_CHECK_MISSING).result==-EACCES);
    /* profiles: the owner is reported (the broker refuses another user's), secrets stay secret */
    struct ciuki_security_path_check prof=path_ask(adm,ALICE_HOME "/private.txt",CIUKI_PATH_ACCESS_READ,0,0);
    CHECK(prof.kind==CIUKI_PATH_KIND_FILE && prof.profile_uid==1007 && !strcmp(prof.physical,ALICE_HOME "/private.txt"));
    CHECK(path_ask(adm,"/System/Security/secret.dat",CIUKI_PATH_ACCESS_READ,0,0).result==-EACCES);
    CHECK(path_ask(adm,"/System/VMM.ELF",CIUKI_PATH_ACCESS_REMOVE,0,0).result==-EACCES);
    /* a name deleted and created again elsewhere in the directory is another object */
    kernel_file("C:/Documents/again.dat","first");
    struct ciuki_security_path_check before=path_ask(adm,"/Documents/again.dat",CIUKI_PATH_ACCESS_READ,0,0);
    struct vfs_table u; CHECK(!vfs_table_init(&vfs,&u,2)); CHECK(!vfs_delete(&u,"C:/Documents/again.dat")); vfs_table_destroy(&u);
    kernel_file("C:/Documents/spacer.dat","takes the freed allocation first");
    kernel_file("C:/Documents/again.dat","first");
    struct ciuki_security_path_check after=path_ask(adm,"/Documents/again.dat",CIUKI_PATH_ACCESS_READ,0,0);
    CHECK(before.kind==1 && after.kind==1 && memcmp(before.object,after.object,32));

    /* ---- fx-instacc round 5 (D2): restart pins --------------------------------------- */
    uint32_t saved=systemp.p->subject->role; systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;
    /* immediate allocation reuse with the creation stamp restored: FAT gives the same identity back; the
     * touched set still tells the replacement (the slot was removed since the volume was mounted) */
    kernel_file("C:/Documents/reuse.dat","original");
    CHECK(!sys_info_set(&admin,"/Documents/reuse.dat",CIUKI_FILE_INFO_CREATED,0));
    struct ciuki_security_path_check original=path_ask(adm,"/Documents/reuse.dat",CIUKI_PATH_ACCESS_READ,0,0);
    CHECK(!original.result && !(original.state&CIUKI_PATH_STATE_OBJECT_TOUCHED) && !(original.state&CIUKI_PATH_STATE_OBJECT_PINNED));
    CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/reuse.dat",0,0));
    kernel_file("C:/Documents/reuse.dat","replacement data");
    CHECK(!sys_info_set(&admin,"/Documents/reuse.dat",CIUKI_FILE_INFO_CREATED,0));
    struct ciuki_security_path_check reused=path_ask(adm,"/Documents/reuse.dat",CIUKI_PATH_ACCESS_READ,0,0);
    int same_identity=!memcmp(original.object,reused.object,32);
    printf("path check: delete and create again with the creation stamp restored: identity %s, touched=%u\n",
           same_identity?"reproduced":"changed",(reused.state&CIUKI_PATH_STATE_OBJECT_TOUCHED)!=0);
    CHECK(!reused.result && (reused.state&CIUKI_PATH_STATE_OBJECT_TOUCHED));
    /* a pinned object: every caller but REGISTRY is fenced (native, Win32, legacy table); REGISTRY's change releases it */
    kernel_file("C:/Documents/pinned.dat","bound");
    struct ciuki_security_path_check pin=path_ask(adm,"/Documents/pinned.dat",CIUKI_PATH_ACCESS_REMOVE,0,CIUKI_SECURITY_PATH_CHECK_PIN|CIUKI_SECURITY_PATH_CHECK_PIN_PARENT);
    CHECK(!pin.result && !(pin.state&CIUKI_PATH_STATE_OBJECT_PINNED));
    struct ciuki_security_path_check again=path_ask(adm,"/Documents/pinned.dat",0,0,0);
    CHECK(!again.result && (again.state&CIUKI_PATH_STATE_OBJECT_PINNED) && (again.state&CIUKI_PATH_STATE_PARENT_PINNED) &&
          !memcmp(again.object,pin.object,32));
    CHECK(sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/pinned.dat",0,0)==-EBUSY);
    CHECK(sys_rename(&admin,"/Documents/pinned.dat","/Documents/moved.dat")==-EBUSY);
    CHECK(sys_rename(&admin,"/Documents/again.dat","/Documents/pinned.dat")==-EBUSY);   /* replacing it is refused too */
    CHECK(w32(&admin,W32_F_DELETE,"C:\\Documents\\pinned.dat",0,0,0)!=0);
    as(&admin); CHECK(!vfs_table_init(&vfs,&u,2)); CHECK(vfs_delete(&u,"C:/Documents/pinned.dat")!=0); vfs_table_destroy(&u);
    CHECK(kernel_exists("C:/Documents/pinned.dat") && kernel_size("C:/Documents/pinned.dat")==5);
    CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,"/Documents/pdir",0777,0));             /* a pinned (empty) directory stays too */
    CHECK(!path_ask(adm,"/Documents/pdir",CIUKI_PATH_ACCESS_REMOVE,0,CIUKI_SECURITY_PATH_CHECK_PIN).result);
    CHECK(sys1(&admin,CIUKI_SYS_RMDIR,"/Documents/pdir",0,0)==-EBUSY);
    /* the marking generation: what the broker does not mark again is released */
    kernel_file("C:/Documents/kept.dat","kept");
    CHECK(!path_ask(adm,"/Documents/kept.dat",CIUKI_PATH_ACCESS_READ,0,CIUKI_SECURITY_PATH_CHECK_PIN).result);
    uint32_t held=0;
    CHECK(pins_call(&admin,CIUKI_SECURITY_PATH_PINS_BEGIN,&held)==-EPERM);   /* REGISTRY only */
    systemp.p->subject->role=saved; CHECK(pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_BEGIN,&held)==-EPERM);
    systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;
    CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_BEGIN,&held) && held==4);   /* pinned.dat, Documents, pdir, kept.dat */
    CHECK(!path_ask(adm,"/Documents/pinned.dat",0,0,CIUKI_SECURITY_PATH_CHECK_PIN|CIUKI_SECURITY_PATH_CHECK_PIN_PARENT).result);
    CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_COMMIT,&held) && held==2);
    CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/kept.dat",0,0));            /* released */
    CHECK(!sys1(&admin,CIUKI_SYS_RMDIR,"/Documents/pdir",0,0));
    CHECK(sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/pinned.dat",0,0)==-EBUSY);   /* still marked */
    /* REGISTRY may change it, and that change releases the pin */
    CHECK(!sys_rename(&systemp,"/Documents/pinned.dat","/Documents/applied.dat"));
    struct ciuki_security_path_check moved=path_ask(adm,"/Documents/applied.dat",0,0,0);
    CHECK(!moved.result && !(moved.state&CIUKI_PATH_STATE_OBJECT_PINNED));
    CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/applied.dat",0,0));
    CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_BEGIN,&held));CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_COMMIT,&held) && !held);
    /* a refused check pins nothing */
    CHECK(path_ask(std,"/Program Files/tool.exe",CIUKI_PATH_ACCESS_REMOVE,0,CIUKI_SECURITY_PATH_CHECK_PIN).result==-EACCES);
    CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_BEGIN,&held) && !held);

    /* ---- fx-instacc round 6 (third review, items 1 and 3) ------------------------------------ */
    const uint32_t missing_pins=CIUKI_SECURITY_PATH_CHECK_MISSING|CIUKI_SECURITY_PATH_CHECK_PIN|CIUKI_SECURITY_PATH_CHECK_PIN_PARENT;
    /* item 1: an absent rename destination (the broker's MISSING|PIN|PIN_PARENT): nothing to pin for the object,
     * its directory pinned (round 5: EINVAL, the WININIT line refused) */
    CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,"/Documents/r6",0777,0));
    struct ciuki_security_path_check dest=path_ask(adm,"/Documents/r6/new.dat",CIUKI_PATH_ACCESS_REMOVE,CIUKI_PATH_ACCESS_ADD,missing_pins);
    printf("path check round 6: absent destination with PIN|PIN_PARENT result=%d kind=%u\n",dest.result,dest.kind);
    CHECK(!dest.result && !dest.kind && !strcmp(dest.physical,"/Documents/r6/new.dat"));
    struct ciuki_security_path_check probe=path_ask(adm,"/Documents/r6/new.dat",0,0,CIUKI_SECURITY_PATH_CHECK_MISSING);
    CHECK(!probe.result && (probe.state&CIUKI_PATH_STATE_PARENT_PINNED) && !(probe.state&CIUKI_PATH_STATE_OBJECT_PINNED));
    CHECK(sys1(&admin,CIUKI_SYS_RMDIR,"/Documents/r6",0,0)==-EBUSY);           /* the destination's directory stays */
    /* item 1: a recovery source already removed (an interrupted move: REGISTRY's own change took it, and its pin) */
    kernel_file("C:/Documents/r6/src.dat","source");
    CHECK(!path_ask(adm,"/Documents/r6/src.dat",CIUKI_PATH_ACCESS_RENAME,0,CIUKI_SECURITY_PATH_CHECK_PIN).result);
    CHECK(!sys1(&systemp,CIUKI_SYS_UNLINK,"/Documents/r6/src.dat",0,0));
    struct ciuki_security_path_check gone=path_ask(adm,"/Documents/r6/src.dat",0,0,CIUKI_SECURITY_PATH_CHECK_MISSING|CIUKI_SECURITY_PATH_CHECK_PIN);
    printf("path check round 6: removed recovery source with MISSING|PIN result=%d kind=%u\n",gone.result,gone.kind);
    CHECK(!gone.result && !gone.kind);
    /* item 3: the pins of one check, both or neither. The table is filled to exactly one free entry. */
    CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_BEGIN,&held));CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_COMMIT,&held) && !held);
    CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,"/Documents/fill",0777,0));
    for(unsigned i=0;i+1<CIUKI_PATH_PINS_MAX;i++){
        char host[64],native[64]; snprintf(host,sizeof(host),"C:/Documents/fill/F%03u.DAT",i); snprintf(native,sizeof(native),"/Documents/fill/F%03u.DAT",i);
        kernel_file(host,"x"); CHECK(!path_ask(adm,native,CIUKI_PATH_ACCESS_READ,0,CIUKI_SECURITY_PATH_CHECK_PIN).result);
    }
    CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_BEGIN,&held) && held==CIUKI_PATH_PINS_MAX-1);
    kernel_file("C:/Documents/r6/two.dat","two");                              /* its directory is unpinned now */
    struct ciuki_security_path_check full=path_ask(adm,"/Documents/r6/two.dat",CIUKI_PATH_ACCESS_REMOVE,0,
                                                   CIUKI_SECURITY_PATH_CHECK_PIN|CIUKI_SECURITY_PATH_CHECK_PIN_PARENT);
    uint32_t pins_now=0; CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_BEGIN,&pins_now));
    printf("path check round 6: object and parent with one free entry result=%d, pins %u -> %u\n",full.result,held,pins_now);
    CHECK(full.result==-ENOSPC && decision_only(&full) && pins_now==held);          /* round 5: the object kept the last entry */
    CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/r6/two.dat",0,0));          /* not fenced */
    /* the last entry still serves a check that needs one: an absent leaf's directory */
    CHECK(!path_ask(adm,"/Documents/r6/none.dat",0,CIUKI_PATH_ACCESS_ADD,missing_pins).result);
    CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_BEGIN,&pins_now) && pins_now==CIUKI_PATH_PINS_MAX);
    CHECK(path_ask(adm,"/Documents/fill",0,0,CIUKI_SECURITY_PATH_CHECK_PIN).result==-ENOSPC);   /* full: refused, nothing changed */
    CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_BEGIN,&pins_now) && pins_now==CIUKI_PATH_PINS_MAX);
    CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_COMMIT,&held) && !held);   /* released: the tree is cleaned up */
    for(unsigned i=0;i+1<CIUKI_PATH_PINS_MAX;i++){
        char native[64]; snprintf(native,sizeof(native),"/Documents/fill/F%03u.DAT",i); CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,native,0,0));
    }
    CHECK(!sys1(&admin,CIUKI_SYS_RMDIR,"/Documents/fill",0,0) && !sys1(&admin,CIUKI_SYS_RMDIR,"/Documents/r6",0,0));
    systemp.p->subject->role=saved;

    /* the call: REGISTRY (a SYSTEM process with that role) only; malformed records refused */
    struct ciuki_security_path_check in; memset(&in,0,sizeof(in)); in.version=CIUKI_SECURITY_PATH_CHECK_VERSION; in.size=sizeof(in);
    in.access=CIUKI_PATH_ACCESS_REMOVE; in.uid=1000; in.group_count=2; in.groups[0]=544; in.groups[1]=545; snprintf(in.path,sizeof(in.path),"%s",alias);
    struct ciuki_security_path_check got;
    CHECK(path_call(&admin,&in,&got)==-EPERM);                  /* an administrator's own process */
    CHECK(path_call(&systemp,&in,&got)==-EPERM);                /* SYSTEM without the REGISTRY role */
    systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;
    CHECK(!path_call(&systemp,&in,&got) && got.result==-EACCES && decision_only(&got));
    struct ciuki_security_path_check ok=in; snprintf(ok.path,sizeof(ok.path),"/Program Files/tool.exe");
    CHECK(!path_call(&systemp,&ok,&got) && !got.result && !strcmp(got.physical,"/Program Files/tool.exe") && !memcmp(got.object,tool.object,32));
    struct ciuki_security_path_check bad=in; bad.version=1; CHECK(path_call(&systemp,&bad,&got)==-EOPNOTSUPP);   /* round 4's record */
    bad=in; bad.path[0]='W'; CHECK(path_call(&systemp,&bad,&got)==-EINVAL);           /* relative */
    bad=in; bad.uid=0; CHECK(path_call(&systemp,&bad,&got)==-EINVAL);                /* never as SYSTEM */
    bad=in; bad.groups[5]=7; CHECK(path_call(&systemp,&bad,&got)==-EINVAL);          /* unused group entry */
    bad=in; bad.result=-1; CHECK(path_call(&systemp,&bad,&got)==-EINVAL);            /* output fields zero */
    bad=in; bad.state=1; CHECK(path_call(&systemp,&bad,&got)==-EINVAL);
    bad=in; bad.physical[3]='x'; CHECK(path_call(&systemp,&bad,&got)==-EINVAL);
    bad=in; bad.flags=8; CHECK(path_call(&systemp,&bad,&got)==-EINVAL);              /* unknown flag */
    bad=in; memset(bad.path,'a',sizeof(bad.path)); CHECK(path_call(&systemp,&bad,&got)==-EINVAL);   /* no NUL */
    systemp.p->subject->role=saved;
    kfree(adm); kfree(std);
    puts("H04 fx-instacc path check: an 8.3 alias of SYSTEM.CRG.0 refused with nothing but the decision, program files by role, "
         "physical paths (aliases resolved), a missing leaf with its parent, profile owner reported, a recreated name is another object PASS");
    puts("H04 fx-instacc round 5 restart pins: delete-and-create with the stamp restored marked touched, a pinned object fenced for "
         "native/Win32/legacy callers and its directory kept, marking generations release unmarked pins, REGISTRY's own change "
         "releases its pin, a refused check pins nothing, REGISTRY role only PASS");
    puts("H04 fx-instacc round 6 restart pins: an absent destination pins its directory only, a removed recovery source "
         "is answered absent, one check's pins all or none with one free entry (ENOSPC, nothing installed) PASS");
}
/* fx-inuse round 2: the restart pins are keyed on the object. A pin left on
 * a slot that now holds another entry (a slot rewritten outside the
 * namespace's transactions) blocks nothing and goes with the next allowed
 * change.
 * fx-inuse round 3 (lead decisions 2026-11-29): defragmentation leaves a
 * pinned file and the directory trees holding a pinned folder or the folder
 * of a pinned entry where they are (their identities, which a pending
 * restart job binds, are unchanged), while unpinned files and folders
 * beside them still move; once the pins are released the same objects
 * move. The native layout migration's relocation (an entry published at
 * another slot outside the namespace's transactions) carries the pins of
 * the relocated folder: the folder and the file in it keep their
 * identities and stay fenced at the new place, and a stale pin on the slot
 * the folder now occupies goes. The path check walks C: (the namespace
 * root volume); a pinned_dir hook keeps every other directory tree of C: in
 * place, so only the test's directories can relocate. */
static uint32_t pin_test_dirs[2];
static bool pin_test_keep(void *ctx,const struct fat_volume *v,uint32_t first)
{ (void)ctx; (void)v; return first!=pin_test_dirs[0] && first!=pin_test_dirs[1]; }
static struct fat_entry d_stat(const char *path)
{
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2)); struct fat_entry e; memset(&e,0,sizeof(e));
    CHECK(!vfs_stat(&t,path,&e)); vfs_table_destroy(&t); return e;
}
static uint32_t pins_held(void) { uint32_t n=0; CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_BEGIN,&n)); return n; }
static void pins_clear(void)
{ uint32_t n=0; CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_BEGIN,&n)); CHECK(!pins_call(&systemp,CIUKI_SECURITY_PATH_PINS_COMMIT,&n) && !n); }
/* One whole defragmentation pass as storage_defrag runs it, a step at a
 * time; recorded: the most pins one step's record held. */
static unsigned defrag_pass(unsigned *recorded)
{
    unsigned moves=0; *recorded=0;
    vfs_lock(&vfs,0); vfs_reserve_locked(&vfs,vfs_drive_mask(2));
    /* storage_defrag's preconditions */
    CHECK(!px_volume_busy(&vfs,&volumes[0]) && !vfs_identity_busy(&vfs,&volumes[0]) && !vfs_chains_pinned_locked(&vfs,&volumes[0]));
    for(unsigned i=0;i<VFS_TABLES;i++) CHECK(!vfs.tables[i] || !vfs.tables[i]->cwd_cluster[2]);
    for(uint32_t ordinal=0;ordinal<4096;ordinal++) {
        bool moved=false; CHECK(vfs_relocation_locked(&vfs,&volumes[0],true));
        if(volumes[0].pin_slots && volumes[0].pin_slot_count>*recorded) *recorded=volumes[0].pin_slot_count;
        int e=VFS_IO(&vfs,fat_defrag_step(&volumes[0],ordinal,volumes[0].mutation_sequence,&moved));
        if(moved) vfs_chains_moved_locked(&vfs,&volumes[0]);
        CHECK(vfs_relocation_locked(&vfs,&volumes[0],false) && !volumes[0].pin_slots);
        if(e==1) break;
        CHECK(!e);
        moves+=moved;
    }
    vfs_unlock(&vfs);
    return moves;
}
static void file_is(const char *path,unsigned clusters,char base)
{
    uint32_t cluster=(uint32_t)volumes[0].spc*512u; char *chunk=malloc(cluster); CHECK(chunk);
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2)); int fd=vfs_open(&t,path,VFS_READ,VFS_DENY_NONE,0); CHECK(fd>=0);
    for(unsigned i=0;i<clusters;i++) { size_t n=0; CHECK(!vfs_read(&t,fd,chunk,cluster,&n) && n==cluster);
        for(uint32_t k=0;k<cluster;k++) if(chunk[k]!=base+(int)i) { CHECK(0); break; } }
    CHECK(!vfs_close(&t,fd)); vfs_table_destroy(&t); free(chunk);
}
static void test_pin_identity(void)
{
    uint32_t saved=systemp.p->subject->role; systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;
    struct security_subject *adm=path_subject(1000,2,544,545);
    pins_clear();
    /* 1. a reused slot is not blocked */
    CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,"/Documents/PINS",0777,0));
    kernel_file("C:/Documents/PINS/OLD.DAT","pinned object data");
    CHECK(!path_ask(adm,"/Documents/PINS/OLD.DAT",CIUKI_PATH_ACCESS_REMOVE,0,CIUKI_SECURITY_PATH_CHECK_PIN).result);
    CHECK(sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/PINS/OLD.DAT",0,0)==-EBUSY);
    struct fat_entry old=d_stat("C:/Documents/PINS/OLD.DAT");
    vfs_lock(&vfs,0); vfs_reserve_locked(&vfs,vfs_drive_mask(2));   /* outside the namespace's transactions */
    CHECK(!VFS_IO(&vfs,fat_remove(&volumes[0],&old,false)));
    vfs_chains_moved_locked(&vfs,&volumes[0]);
    vfs_unlock(&vfs);
    kernel_file("C:/Documents/PINS/NEW.DAT","");                                   /* empty: no first cluster */
    struct fat_entry reused=d_stat("C:/Documents/PINS/NEW.DAT");
    printf("pins: stale pin slot %u/%u first %u, new entry slot %u/%u first %u\n",old.parent,old.index,old.first,
           reused.parent,reused.index,reused.first);
    CHECK(reused.parent==old.parent && reused.index==old.index && reused.first!=old.first);
    uint32_t before=pins_held();
    struct ciuki_security_path_check st=path_ask(adm,"/Documents/PINS/NEW.DAT",0,0,0);
    CHECK(!st.result && !(st.state&CIUKI_PATH_STATE_OBJECT_PINNED));
    struct ciuki_file_holder h; memset(&h,0,sizeof(h));
    CHECK(!sys_holder(&admin,"/Documents/PINS/NEW.DAT",&h) && h.kind==CIUKI_HOLDER_NONE);
    int32_t renamed=sys_rename(&admin,"/Documents/PINS/NEW.DAT","/Documents/PINS/MOVED.DAT");
    uint32_t after=pins_held();
    printf("pins: rename of the entry a stale pin's slot holds result=%d, pins %u -> %u\n",renamed,before,after);
    CHECK(!renamed && before==1 && after==0);                            /* allowed; the stale pin went with it */
    CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/PINS/MOVED.DAT",0,0));
    /* 2. defragmentation leaves the pinned file and its pinned folder in place (identities unchanged, still
     * fenced) and moves the unpinned file beside them and an unpinned folder */
    CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,"/Documents/PINS/DIR",0777,0) && !sys1(&admin,CIUKI_SYS_MKDIR,"/Documents/PINS/DIR2",0777,0));
    uint32_t cluster=(uint32_t)volumes[0].spc*512u; char *chunk=malloc(cluster); CHECK(chunk);
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
    int keep=vfs_open(&t,"C:/Documents/PINS/DIR/KEEP.DAT",VFS_CREATE|VFS_WRITE|VFS_TRUNCATE,VFS_DENY_NONE,0);
    int other=vfs_open(&t,"C:/Documents/PINS/DIR/OTHER.DAT",VFS_CREATE|VFS_WRITE|VFS_TRUNCATE,VFS_DENY_NONE,0);
    int fill=vfs_open(&t,"C:/Documents/FILL.DAT",VFS_CREATE|VFS_WRITE|VFS_TRUNCATE,VFS_DENY_NONE,0); CHECK(keep>=0 && other>=0 && fill>=0);
    size_t n;
    for(unsigned i=0;i<6;i++) {                                         /* interleaved: KEEP.DAT and OTHER.DAT are fragmented */
        memset(chunk,'A'+(int)i,cluster); CHECK(!vfs_write(&t,keep,chunk,cluster,&n) && n==cluster);
        memset(chunk,'a'+(int)i,cluster); CHECK(!vfs_write(&t,other,chunk,cluster,&n) && n==cluster);
        memset(chunk,'f',cluster); CHECK(!vfs_write(&t,fill,chunk,cluster,&n) && n==cluster);
    }
    unsigned per_cluster=cluster/32u;
    for(unsigned i=0;i<per_cluster+8;i++) {                             /* both directories grow past one cluster, fragmented */
        char name[40]; snprintf(name,sizeof(name),"C:/Documents/PINS/DIR/F%03u.DAT",i); kernel_file(name,"");
        CHECK(!vfs_write(&t,fill,chunk,cluster,&n) && n==cluster);
        snprintf(name,sizeof(name),"C:/Documents/PINS/DIR2/G%03u.DAT",i); kernel_file(name,"");
        CHECK(!vfs_write(&t,fill,chunk,cluster,&n) && n==cluster);
    }
    CHECK(!vfs_close(&t,keep) && !vfs_close(&t,other) && !vfs_close(&t,fill)); vfs_table_destroy(&t);
    CHECK(!path_ask(adm,"/Documents/PINS/DIR",CIUKI_PATH_ACCESS_REMOVE,0,CIUKI_SECURITY_PATH_CHECK_PIN).result);
    CHECK(!path_ask(adm,"/Documents/PINS/DIR/KEEP.DAT",CIUKI_PATH_ACCESS_REMOVE,0,CIUKI_SECURITY_PATH_CHECK_PIN|CIUKI_SECURITY_PATH_CHECK_PIN_PARENT).result);
    CHECK(pins_held()==2);
    struct ciuki_security_path_check id_dir=path_ask(adm,"/Documents/PINS/DIR",0,0,0),id_keep=path_ask(adm,"/Documents/PINS/DIR/KEEP.DAT",0,0,0);
    struct fat_entry dir0=d_stat("C:/Documents/PINS/DIR"),keep0=d_stat("C:/Documents/PINS/DIR/KEEP.DAT"),
                     other0=d_stat("C:/Documents/PINS/DIR/OTHER.DAT"),dir20=d_stat("C:/Documents/PINS/DIR2");
    pin_test_dirs[0]=dir0.first; pin_test_dirs[1]=dir20.first; volumes[0].pinned_dir=pin_test_keep; volumes[0].pinned_ctx=0;
    unsigned recorded=0,moves=defrag_pass(&recorded);
    struct fat_entry dir1=d_stat("C:/Documents/PINS/DIR"),keep1=d_stat("C:/Documents/PINS/DIR/KEEP.DAT"),
                     other1=d_stat("C:/Documents/PINS/DIR/OTHER.DAT"),dir21=d_stat("C:/Documents/PINS/DIR2");
    printf("pins: defragmentation with pins recorded=%u moves=%u DIR first %u -> %u, KEEP.DAT first %u -> %u, "
           "OTHER.DAT first %u -> %u, DIR2 first %u -> %u\n",recorded,moves,dir0.first,dir1.first,keep0.first,keep1.first,
           other0.first,other1.first,dir20.first,dir21.first);
    CHECK(recorded==2 && moves>=2);
    CHECK(dir1.first==dir0.first && keep1.first==keep0.first && keep1.parent==keep0.parent && keep1.index==keep0.index);
    CHECK(other1.first!=other0.first && dir21.first!=dir20.first);   /* the unpinned neighbours did move */
    st=path_ask(adm,"/Documents/PINS/DIR",0,0,0);
    CHECK(!st.result && (st.state&CIUKI_PATH_STATE_OBJECT_PINNED) && !memcmp(st.object,id_dir.object,32));
    st=path_ask(adm,"/Documents/PINS/DIR/KEEP.DAT",0,0,0);
    CHECK(!st.result && (st.state&CIUKI_PATH_STATE_OBJECT_PINNED) && (st.state&CIUKI_PATH_STATE_PARENT_PINNED));
    CHECK(!memcmp(st.object,id_keep.object,32) && !memcmp(st.parent,id_keep.parent,32));   /* the bound identity survives */
    int32_t gone=sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/PINS/DIR/KEEP.DAT",0,0);
    int32_t away=sys_rename(&admin,"/Documents/PINS/DIR","/Documents/PINS/DIR3");
    printf("pins: after defragmentation unlink KEEP.DAT=%d rename DIR=%d\n",gone,away);
    CHECK(gone==-EBUSY && away==-EBUSY);
    CHECK(sys_rename(&admin,"/Documents/PINS/DIR/KEEP.DAT","/Documents/PINS/DIR/K2.DAT")==-EBUSY);
    as(&admin); CHECK(!vfs_table_init(&vfs,&t,2)); CHECK(vfs_delete(&t,"C:/Documents/PINS/DIR/KEEP.DAT")!=0); vfs_table_destroy(&t);
    memset(&h,0,sizeof(h));
    CHECK(!sys_holder(&admin,"/Documents/PINS/DIR/KEEP.DAT",&h) && h.kind==CIUKI_HOLDER_PIN);
    file_is("C:/Documents/PINS/DIR/KEEP.DAT",6,'A'); file_is("C:/Documents/PINS/DIR/OTHER.DAT",6,'a');
    /* 3. released, the same objects move: the pins alone kept them in place */
    CHECK(pins_held()==2); pins_clear();
    moves=defrag_pass(&recorded);
    struct fat_entry dir2=d_stat("C:/Documents/PINS/DIR"),keep2=d_stat("C:/Documents/PINS/DIR/KEEP.DAT");
    printf("pins: defragmentation without pins recorded=%u moves=%u DIR first %u -> %u, KEEP.DAT first %u -> %u parent %u -> %u\n",
           recorded,moves,dir1.first,dir2.first,keep1.first,keep2.first,keep1.parent,keep2.parent);
    CHECK(!recorded && dir2.first!=dir1.first && keep2.first!=keep1.first && keep2.parent==dir2.first);
    file_is("C:/Documents/PINS/DIR/KEEP.DAT",6,'A');
    volumes[0].pinned_dir=0;
    CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/PINS/DIR/KEEP.DAT",0,0) && !sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/PINS/DIR/OTHER.DAT",0,0));
    for(unsigned i=0;i<per_cluster+8;i++) {
        char name[48]; snprintf(name,sizeof(name),"/Documents/PINS/DIR/F%03u.DAT",i); CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,name,0,0));
        snprintf(name,sizeof(name),"/Documents/PINS/DIR2/G%03u.DAT",i); CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,name,0,0));
    }
    CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/FILL.DAT",0,0));
    CHECK(!sys1(&admin,CIUKI_SYS_RMDIR,"/Documents/PINS/DIR",0,0) && !sys1(&admin,CIUKI_SYS_RMDIR,"/Documents/PINS/DIR2",0,0));
    /* 4. the layout migration's relocation carries the pins of the folder it moves */
    CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,"/Documents/PINS/MIG",0777,0) && !sys1(&admin,CIUKI_SYS_MKDIR,"/Documents/PINS/TO",0777,0));
    kernel_file("C:/Documents/PINS/MIG/F.DAT","bound by a restart job");
    kernel_file("C:/Documents/PINS/Z.DAT","unpinned, relocated too");
    struct fat_entry to=d_stat("C:/Documents/PINS/TO"),q;
    /* a folder renamed into TO under the destination's name: the relocated entry takes the same slot (a
     * folder: the namespace caches a node per slot and keeps its kind, see the round 3 record) */
    CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,"/Documents/PINS/MIGNEW",0777,0)); q=d_stat("C:/Documents/PINS/MIGNEW");
    vfs_lock(&vfs,0); vfs_reserve_locked(&vfs,vfs_drive_mask(2));
    CHECK(!VFS_IO(&vfs,fat_rename(&volumes[0],&q,to.first,"MIGNEW")) && !VFS_IO(&vfs,fat_commit(&volumes[0])));
    vfs_chains_moved_locked(&vfs,&volumes[0]); vfs_lookup_changed_locked(&vfs);
    vfs_unlock(&vfs);
    CHECK(!path_ask(adm,"/Documents/PINS/TO/MIGNEW",CIUKI_PATH_ACCESS_REMOVE,0,CIUKI_SECURITY_PATH_CHECK_PIN).result);
    vfs_lock(&vfs,0); vfs_reserve_locked(&vfs,vfs_drive_mask(2));   /* it goes outside the transactions: its pin is stale */
    CHECK(!VFS_IO(&vfs,fat_remove(&volumes[0],&q,true)) && !VFS_IO(&vfs,fat_commit(&volumes[0])));
    vfs_chains_moved_locked(&vfs,&volumes[0]);
    vfs_unlock(&vfs);
    CHECK(!path_ask(adm,"/Documents/PINS/MIG",CIUKI_PATH_ACCESS_REMOVE,0,CIUKI_SECURITY_PATH_CHECK_PIN).result);
    CHECK(!path_ask(adm,"/Documents/PINS/MIG/F.DAT",CIUKI_PATH_ACCESS_REMOVE,0,CIUKI_SECURITY_PATH_CHECK_PIN|CIUKI_SECURITY_PATH_CHECK_PIN_PARENT).result);
    CHECK(pins_held()==3);
    struct ciuki_security_path_check id_mig=path_ask(adm,"/Documents/PINS/MIG",0,0,0),id_f=path_ask(adm,"/Documents/PINS/MIG/F.DAT",0,0,0);
    struct fat_entry mig=d_stat("C:/Documents/PINS/MIG"),z=d_stat("C:/Documents/PINS/Z.DAT");
    struct fat_entry mig_before=mig,z_before=z;
    vfs_lock(&vfs,0); vfs_reserve_locked(&vfs,vfs_drive_mask(2));   /* as native_executor.c locked_run and relocate */
    CHECK(vfs_relocation_locked(&vfs,&volumes[0],true) && volumes[0].pin_slots && volumes[0].pin_slot_count==3);
    CHECK(!VFS_IO(&vfs,fat_rename(&volumes[0],&mig,to.first,"MIGNEW")) && !VFS_IO(&vfs,fat_commit(&volumes[0])));
    fat_pin_moved(&volumes[0],&mig_before,&mig);
    CHECK(!VFS_IO(&vfs,fat_rename(&volumes[0],&z,to.first,"Z.DAT")) && !VFS_IO(&vfs,fat_commit(&volumes[0])));
    fat_pin_moved(&volumes[0],&z_before,&z);
    vfs_chains_moved_locked(&vfs,&volumes[0]); vfs_lookup_changed_locked(&vfs);
    CHECK(vfs_relocation_locked(&vfs,&volumes[0],false) && !volumes[0].pin_slots);
    vfs_unlock(&vfs);
    printf("pins: migration relocation MIG slot %u/%u -> %u/%u first %u -> %u (stale pin slot %u/%u), pins held %u\n",
           mig_before.parent,mig_before.index,mig.parent,mig.index,mig_before.first,mig.first,q.parent,q.index,pins_held());
    CHECK(mig.first==mig_before.first && mig.parent==q.parent && mig.index==q.index);   /* it took the stale pin's slot */
    CHECK(pins_held()==2);                                                          /* carried; the stale pin went; Z.DAT none */
    st=path_ask(adm,"/Documents/PINS/TO/MIGNEW",0,0,0);
    printf("pins: MIGNEW result=%d state=%#x identity %s\n",(int)st.result,(unsigned)st.state,memcmp(st.object,id_mig.object,32)?"changed":"kept");
    CHECK(!st.result && (st.state&CIUKI_PATH_STATE_OBJECT_PINNED) && !memcmp(st.object,id_mig.object,32));
    st=path_ask(adm,"/Documents/PINS/TO/MIGNEW/F.DAT",0,0,0);
    CHECK(!st.result && (st.state&CIUKI_PATH_STATE_OBJECT_PINNED) && (st.state&CIUKI_PATH_STATE_PARENT_PINNED));
    CHECK(!memcmp(st.object,id_f.object,32) && !memcmp(st.parent,id_f.parent,32));   /* a job bound to F.DAT stays valid */
    st=path_ask(adm,"/Documents/PINS/TO/Z.DAT",0,0,0); CHECK(!st.result && !(st.state&CIUKI_PATH_STATE_OBJECT_PINNED));
    gone=sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/PINS/TO/MIGNEW/F.DAT",0,0);
    away=sys_rename(&admin,"/Documents/PINS/TO/MIGNEW","/Documents/PINS/MIG2");
    printf("pins: after the relocation unlink F.DAT=%d rename MIGNEW=%d\n",gone,away);
    CHECK(gone==-EBUSY && away==-EBUSY);
    CHECK(!sys_holder(&admin,"/Documents/PINS/TO/MIGNEW",&h) && h.kind==CIUKI_HOLDER_PIN);
    pins_clear();
    CHECK(!sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/PINS/TO/MIGNEW/F.DAT",0,0) && !sys1(&admin,CIUKI_SYS_UNLINK,"/Documents/PINS/TO/Z.DAT",0,0));
    CHECK(!sys1(&admin,CIUKI_SYS_RMDIR,"/Documents/PINS/TO/MIGNEW",0,0) && !sys1(&admin,CIUKI_SYS_RMDIR,"/Documents/PINS/TO",0,0));
    CHECK(!sys1(&admin,CIUKI_SYS_RMDIR,"/Documents/PINS",0,0));
    pins_clear();
    free(chunk); kfree(adm);
    systemp.p->subject->role=saved;
    puts("H04 fx-inuse round 2 restart pins: a stale pin on a reused slot blocks nothing and goes with the allowed change PASS");
    puts("H04 fx-inuse round 3 restart pins: defragmentation leaves a pinned file and its pinned folder in place (identities "
         "unchanged, still fenced, content intact) while the unpinned file beside them and an unpinned folder move, and moves "
         "them once released; the layout migration's relocation carries the pins of the folder it moves (folder and file keep "
         "their identities and stay fenced, the stale pin of the slot it took goes, an unpinned neighbour gets none) PASS");
}
#ifdef CIUKI_ISORESIZE_TEST
#define RESIZE_PHYSICAL "/System/fatresz"
#define RESIZE_LEGACY_LAYOUT
#include "resize_helper_test.inc"
#endif
int main(int argc,char **argv)
{
    /* fx-deskbasics: argv[3] "--desktop-standard" / "--desktop-administrator"
     * runs one profile session's desktop operations (one per process). */
    CHECK(argc==3 || argc==4); setvbuf(stdout,0,_IONBF,0);
    int desktop_mode=argc==4 ? !strcmp(argv[3],"--desktop-standard") ? 1 : !strcmp(argv[3],"--desktop-administrator") ? 2 : -1 : 0;
    CHECK(desktop_mode>=0);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!fake_open(&disk[0],argv[1]) && !fake_open(&disk[1],argv[2])); disk[0].undo_enabled=disk[1].undo_enabled=true;
    real_read=disk[0].dev.read; real_write=disk[0].dev.write; disk[0].dev.read=spy_read; disk[0].dev.write=spy_write;
    CHECK(!cache_init(&cache,0)); vfs_init(&vfs);
    for(unsigned i=0;i<2;i++) { CHECK(!fat_mount(&volumes[i],&cache,&disk[i].dev,0,disk[i].dev.capacity,true)); CHECK(!vfs_attach(&vfs,volume_drive(i),&volumes[i])); }
    CHECK(!files_attach(&vfs,&space)); CHECK(!files_bootstrap(&vfs)); /* production executable ops */
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    CHECK(client->cwd==space->root);
    layout();
    if (desktop_mode) desktop_layout();
    identity(&alice,"alice",1007,1,545,0); identity(&bob,"bob",1001,1,545,0); identity(&admin,"admin",1000,2,544,545);
    identity(&guest,"guest",501,1,546,0); identity(&systemp,"system",0,0,0,0);
    identity(&remote,"remote",1000,2,544,545); remote.p->subject->credential.flags=0; /* fx-ota ssh: SPAWN_REMOTE's template */
    identity(&member,"member",1000,2,544,545); member.p->subject->credential.flags=0; /* fx-sshfix: a REMOTE session member */
    if (desktop_mode) {
        bind_policy();
        if (desktop_mode==1) test_desktop_session(&bob,BOB_HOME,0); else test_desktop_session(&admin,ADMIN_HOME,1);
    } else {
    test_unbound_win32_ban();
    bind_policy();
#ifdef CIUKI_ISORESIZE_TEST
    test_resize_helper();
#endif
    test_files_profile_operations();
    test_private_recycle();
    test_profiles_native(); test_descriptions(); test_creator_roots(); test_moves(); test_inuse(); test_unmanaged_and_guest();
    test_printer_store(); test_printer_broker_paths();
    test_win32(); test_legacy_tables(); test_lease(); test_missing_subject(); test_remote_administrator();
    test_remote_session_member();
    test_path_check();   /* fx-instacc round 4 */
    test_pin_identity();   /* fx-inuse round 2 */
    }
    struct actor *all[]={&alice,&bob,&admin,&guest,&systemp,&remote,&member};
    for(unsigned i=0;i<7;i++) { as(all[i]); for(int fd=0;fd<CIUKI_OPEN_MAX;fd++) if(all[i]->p->fds[fd].object) file_close(all[i]->p,fd); stop_collect(all[i]->p); }
    g_current=client_thread->task; all_closed(); stop_collect(client);
    for(int fd=0;fd<3;fd++) if(file_fd_object(proc_supervisor(),fd)) CHECK(!file_close(proc_supervisor(),fd));
    px_release(proc_supervisor()->cwd); proc_supervisor()->cwd=0;
    struct file_ledger ledger; files_snapshot(space,&ledger);
    if(ledger.descriptions || ledger.pins) {
        printf("ledger descriptions=%u pins=%u\n",ledger.descriptions,ledger.pins);
        for(struct px_node *n=space->nodes;n;n=n->next) if(n->refs) printf("pinned %s refs=%u linked=%d\n",n->entry.name,n->refs,n->linked);
        for(struct file_description *d=space->descriptions;d;d=d->next) printf("open %s refs=%u\n",d->node->entry.name,d->references);
    }
    CHECK(!ledger.descriptions && !ledger.pins);
    vfs_lock(&vfs,0); policy_unbind_locked(&vfs,2); vfs_unlock(&vfs);
    owner_close(owners); free(owners); for(unsigned i=0;i<5;i++) free(owner_files[i].data);
    for(unsigned i=0;i<2;i++) CHECK(!vfs_detach(&vfs,volume_drive(i)));
    vfs_destroy(&vfs); cache_destroy(&cache);
    disk[0].dev.read=real_read; disk[0].dev.write=real_write;
    for(unsigned i=0;i<2;i++) { fake_reset(&disk[i]); fake_close(&disk[i]); }
    kfree(supervisor_task); supervisor_task=0;
    CHECK(!pages_used); free(ram);
    printf("H04 file enforcement: production native/Win32/legacy/exec/OWNER paths, checks=%u PASS\n",checks);
    return 0;
}
