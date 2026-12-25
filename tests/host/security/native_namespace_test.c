#include "../boot_buffers_fixture.h"
/* fx-layout L3: the layout-1 view table under the production resolvers.
 * Native syscalls, the Win32 drive service and legacy VFS tables on the real
 * FAT/VFS with the native policy table; fakes are the disk, the OWNER blobs,
 * the Win32 handle table and the session descriptor (--wrap).
 * SPDX-License-Identifier: GPL-2.0-only */
#define FD_TABLE_STACK_TEST
#include "../proc/files_test.c"
#include <ciuki/w32_core.h>
#include <ciuki/w32_objects.h>
#include "../../../src/kernel/fs/owner_internal.h"
#include "../../../src/kernel/fs/owner_vfs.h"
#include "../../../apps/files/model.h"
#include "../../../src/kernel/vm/dos_identity.h"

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

#include "../../../src/kernel/fs/native_namespace.h"
static struct actor alice, bob, admin, guest, systemp;
static struct owner_store *owners;
static struct policy_volume policy;
static const struct nl_namespace *views;
#define USERS "/CiukiOS/Users"
#define SYS "/CiukiOS/System"
#define SHARED "/CiukiOS/Shared"
/* The committed session descriptor (kernel state, not the environment). */
int __wrap_security_session_profile(uint32_t id,struct ciuki_security_profile *out)
{
    static const struct { uint32_t id,uid; const char *path; } sessions[]={
        {11,1007,USERS "/Alice"},{12,1001,USERS "/Bob"},{13,1000,USERS "/Admin"}};
    for(unsigned i=0;i<3;i++) if(sessions[i].id==id) {
        memset(out,0,sizeof(*out)); out->uid=sessions[i].uid;
        memcpy(out->path,sessions[i].path,strlen(sessions[i].path)); return 0;
    }
    return -ENOENT;
}
static void profile_record(unsigned index,uint32_t uid,const char *path)
{
    struct px_path r; vfs_lock(&vfs,0); CHECK(!px_resolve_locked(space,space->root,path,false,&r));
    struct owner_record *o=&owners->profiles[index]; memset(o,0,sizeof(*o));
    o->binding=(struct owner_binding){.uid=uid,.action=OWNER_CREATE,.volume=31,.key=100+index,.locator=100+index,.generation=1};
    memcpy(o->binding.path,path,strlen(path)+1); CHECK(!px_object_proof_locked(r.node,o->proof)); vfs_unlock(&vfs);
}
static void tree(void)
{
    const char *dirs[]={"/CiukiOS",USERS,USERS "/Alice",USERS "/Bob",USERS "/Admin",USERS "/Alice/AppData",
        USERS "/Alice/AppData/Local",USERS "/Alice/AppData/Local/Temp",USERS "/Bob/AppData",USERS "/Bob/AppData/Local",
        USERS "/Bob/AppData/Local/Temp",USERS "/Alice/Desktop",SHARED,SHARED "/Desktop",SHARED "/Documents",
        SHARED "/Start Menu",SYS,SYS "/Settings",SYS "/Security",SYS "/Logs",SYS "/Temp",SYS "/Compat",SYS "/Win32",
        SYS "/Compat/Windows",SYS "/Compat/Windows/SYSTEM",SYS "/Compat/Windows/TEMP",SYS "/Applications",
        SYS "/Applications/terminal",SYS "/Profiles",SYS "/Profiles/Default","/Programs","/Programs/Tool",
        "/System","/System/Update","/RECYCLER"};
    for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) { int e=make_dir(dirs[i]); CHECK(!e || e==-EEXIST); }
    kernel_file("C:" USERS "/Alice/private.txt","alice private data");
    kernel_file("C:" USERS "/Bob/bob.txt","bob private data");
    kernel_file("C:" SHARED "/Documents/shared.txt","shared data");
    kernel_file("C:" SYS "/Settings/desk.cfg","machine setting");
    kernel_file("C:" SYS "/Security/secret.dat","secret");
    kernel_file("C:" SYS "/Compat/Windows/SYSTEM/kernel32.dll","builtin");
    kernel_file("C:" SYS "/Compat/Windows/WIN.INI","[windows]");
    kernel_file("C:" SYS "/Applications/terminal/terminal","native app");
    kernel_file("C:" SYS "/Applications/files","files app");
    kernel_file("C:" SYS "/Applications/shadow","view app");
    kernel_file("C:/Programs/shadow","physical app");
    kernel_file("C:" SYS "/Applications/hidden","not a view");
    kernel_file("C:/Programs/Tool/tool.exe","program bytes");
    kernel_file("C:" SYS "/Win32/kernel32.dll","builtin store");
    kernel_file("C:/System/VMM.ELF","kernel image");
    kernel_file("C:/System/Update/pending.cup","staged package");
}
static void bind(void)
{
    static const char marker[]="CIUKI-NATIVE-LAYOUT 1\n"
        "view\t/PROGRA~1\t/Programs\n"
        "view\t/Programs/terminal\t" SYS "/Applications/terminal\n"
        "view\t/Programs/files\t" SYS "/Applications/files\n"
        "view\t/Programs/gone\t" SYS "/Applications/gone\n"
        "view\t/Programs/shadow\t" SYS "/Applications/shadow\n"
        "end\n";
    /* The boot decision (R3-4): no marker is layout 0; the builder's marker on a complete native tree
     * selects layout 1 with the built-in views plus the marker's. */
    { int pr=native_layout_probe(&vfs,2); if(pr) printf("probe=%d\n",pr); CHECK(!pr && !native_layout_active()); }
    kernel_file("C:" NL_NS_MARKER,marker);
    CHECK(native_layout_probe(&vfs,2)==1 && native_layout_active());
    CHECK(native_layout_probe(&vfs,2)==1); /* idempotent */
    views=native_layout_views(&vfs,2); CHECK(views && views->generation==1);
    CHECK(!native_layout_views(&vfs,3));
    CHECK(native_layout_bind(&vfs,2,views)==-EBUSY);
    owners=calloc(1,sizeof(*owners)); CHECK(owners);
    struct owner_backend io={0,o_read,o_write,o_flush,o_barrier,o_manifest,o_tree,o_reserve,o_publish,o_release,
        o_intent,o_current,o_marker,o_import,o_occupied,o_verify};
    CHECK(!owner_open(owners,&io,sid,31,true));
    owners->profile_count=3; profile_record(0,1000,USERS "/Admin"); profile_record(1,1001,USERS "/Bob");
    profile_record(2,1007,USERS "/Alice"); owners->sequence++;
    CHECK(!policy_native_prepare(&policy,31,1,owners)); CHECK(policy.count==52 && !policy.ready);   /* round 8: /System/Update */
    policy.ready=true;
    vfs_lock(&vfs,0); CHECK(!policy_bind_locked(&vfs,2,&policy)); vfs_unlock(&vfs);
}
static void expect(struct actor *a,const char *path,const char *content)
{
    int32_t fd=sys_open(a,path,O_RDONLY);
    if(fd<0) { printf("open %s as %s = %d\n",path,a->name,fd); CHECK(fd>=0); }
    as(a); int32_t n=call(CIUKI_SYS_READ,(uint32_t)fd,DATA,64,0,0); CHECK(n==(int32_t)strlen(content));
    char got[65]={0}; CHECK(!ua_read(a->p->memory,got,DATA,(uint32_t)n)); CHECK(!strcmp(got,content));
    CHECK(!sys_close(a,fd));
}
static void create(struct actor *a,const char *path,const char *content)
{
    int32_t fd=sys_open(a,path,O_WRONLY|O_CREAT|O_TRUNC);
    if(fd<0) { printf("create %s as %s = %d\n",path,a->name,fd); CHECK(fd>=0); }
    CHECK(sys_rw(a,fd,true,content,(uint32_t)strlen(content))==(int32_t)strlen(content)); CHECK(!sys_close(a,fd));
}
static void physical(const char *path,const char *content)
{ CHECK(kernel_size(path)==strlen(content)); }

static void test_table(void)
{
    char out[NL_NS_PATH]; bool dot;
    CHECK(!nl_namespace_join("/","Windows/./SYSTEM/../x",out,sizeof(out),&dot) && !strcmp(out,"/Windows/x") && !dot);
    CHECK(!nl_namespace_join("/Windows","..",out,sizeof(out),&dot) && !strcmp(out,"/") && dot);
    CHECK(!nl_namespace_join("/a/b","\\c\\..\\..\\..",out,sizeof(out),&dot) && !strcmp(out,"/") && dot);
    CHECK(!nl_namespace_join("/a/b/","c\\d/",out,sizeof(out),&dot) && !strcmp(out,"/a/b/c/d") && !dot);
    CHECK(nl_namespace_join("/a",USERS USERS USERS USERS USERS USERS USERS USERS USERS USERS USERS USERS,out,sizeof(out),&dot)==-ENAMETOOLONG);
    CHECK(nl_namespace_map(views,0,0,"/windows/system/x",out,sizeof(out))==1 && !strcmp(out,SYS "/Compat/Windows/system/x"));
    CHECK(nl_namespace_map(views,0,0,"/WindowsX/y",out,sizeof(out))==0 && !strcmp(out,"/WindowsX/y"));
    CHECK(nl_namespace_map(views,0,0,"/",out,sizeof(out))==0 && !strcmp(out,"/"));
    /* Pinned loader inputs are views onto themselves; the canonical spelling reaches the anchor. */
    CHECK(nl_namespace_map(views,0,0,"/System/Update/a",out,sizeof(out))==1 && !strcmp(out,"/System/Update/a"));
    CHECK(nl_namespace_map(views,0,0,SYS "/Update/a",out,sizeof(out))==1 && !strcmp(out,"/System/Update/a"));
    CHECK(nl_namespace_map(views,0,0,"/System/Updates",out,sizeof(out))==1 && !strcmp(out,SYS "/Updates"));
    CHECK(nl_namespace_map(views,0,0,"/Documents/Desktop/a.lnk",out,sizeof(out))==1 && !strcmp(out,SHARED "/Desktop/a.lnk"));
    CHECK(nl_namespace_map(views,0,0,"/Windows/Profiles/All Users/Desktop",out,sizeof(out))==1 && !strcmp(out,SHARED "/Desktop"));
    /* Session views need a committed session; without one the machine view applies. */
    CHECK(nl_namespace_map(views,1007,USERS "/Alice","/Windows/TEMP/x",out,sizeof(out))==1 &&
          !strcmp(out,USERS "/Alice/AppData/Local/Temp/x"));
    CHECK(nl_namespace_map(views,0,0,"/Windows/TEMP/x",out,sizeof(out))==1 && !strcmp(out,SYS "/Compat/Windows/TEMP/x"));
    CHECK(nl_namespace_map(views,0,0,"/Windows/TEMP/x",out,20)==-ENAMETOOLONG);
    /* Construction refuses what the resolver could not serve unambiguously. */
    struct nl_namespace *n=calloc(1,sizeof(*n)); CHECK(n); nl_namespace_init(n,1);
    CHECK(nl_namespace_add(n,"Windows","/x",1,0,0,false)==-EINVAL);
    CHECK(nl_namespace_add(n,"/Windows/","/x",1,0,0,false)==-EINVAL);
    CHECK(nl_namespace_add(n,"/Windows/../x","/x",1,0,0,false)==-EINVAL);
    CHECK(nl_namespace_add(n,"/a","/b/./c",1,0,0,false)==-EINVAL);
    CHECK(nl_namespace_add(n,"/a","{profile}/b",1,0,0,false)==-EINVAL);
    CHECK(nl_namespace_add(n,"/a","/b",2,0,0,false)==-EINVAL);
    CHECK(nl_namespace_add(n,"/a","/b",1,7,0,false)==-EINVAL);
    CHECK(nl_namespace_add(n,"/a/b","/c",1,0,0,true)==-EINVAL);
    CHECK(!nl_namespace_add(n,"/a","/b",1,0,0,false));
    CHECK(nl_namespace_add(n,"/A","/c",1,0,0,false)==-EEXIST);
    CHECK(!nl_namespace_add(n,"/a","/own",2,1007,0,false));
    CHECK(!nl_namespace_add(n,"/old","/gone",2,1001,NL_NS_TOMBSTONE,false));
    CHECK(nl_namespace_map(n,1007,0,"/a/x",out,sizeof(out))==1 && !strcmp(out,"/own/x"));
    CHECK(nl_namespace_map(n,1001,0,"/a/x",out,sizeof(out))==1 && !strcmp(out,"/b/x"));
    CHECK(nl_namespace_map(n,1001,0,"/old/x",out,sizeof(out))==-EACCES);
    CHECK(nl_namespace_map(n,1007,0,"/old/x",out,sizeof(out))==0);
    CHECK(!nl_namespace_add(n,"/Programs/shared",SHARED "/Desktop",NL_NS_MACHINE,0,0,false));
    CHECK(nl_namespace_entry_kind(n,"/Programs","shared")==NL_NS_DATA);
    CHECK(!nl_namespace_add(n,"/Programs/native",SYS "/Applications/native",NL_NS_MACHINE,0,0,false));
    CHECK(nl_namespace_entry_kind(n,"/Programs","native")==NL_NS_COMPAT);
    CHECK(!nl_namespace_add(n,"/Programs/unknown","/unmanaged",NL_NS_MACHINE,0,0,false));
    CHECK(nl_namespace_entry_kind(n,"/Programs","unknown")==NL_NS_DATA);
    static const char *const bad[]={"CIUKI-NATIVE-LAYOUT 2\nend\n","CIUKI-NATIVE-LAYOUT 1\nview\t/q\t/r\n",
        "CIUKI-NATIVE-LAYOUT 1\nview\t/q\t/r\nend\nx","CIUKI-NATIVE-LAYOUT 1\nview\t/q\n end\n",
        "CIUKI-NATIVE-LAYOUT 1\nview\t/q\t{profile}/r\nend\n","CIUKI-NATIVE-LAYOUT 1\nview\t/a\t/z\nend\n",
        "CIUKI-NATIVE-LAYOUT 1\nlink\t/q\t/r\nend\n","CIUKI-NATIVE-LAYOUT 1\nview\t/q\t/r\t/s\nend\n"};
    unsigned count=n->count;
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) { CHECK(nl_namespace_marker(n,bad[i],strlen(bad[i]))==-EINVAL); CHECK(n->count==count); }
    CHECK(!nl_namespace_marker(n,"CIUKI-NATIVE-LAYOUT 1\nend\n",26) && n->count==count);
    nl_namespace_free(n); free(n);
    CHECK(!strcmp(nl_namespace_root_view(views,0),"Program Files") && !strcmp(nl_namespace_root_view(views,1),"Windows") &&
          !nl_namespace_root_view(views,2));
    CHECK(nl_namespace_root_hidden(views,"SYSTEM") && !nl_namespace_root_hidden(views,"Programs") && !nl_namespace_root_hidden(views,"CiukiOS"));
    puts("L3 view table: join, longest complete-component match, case, pinned anchors, session/user/tombstone scopes, marker refusals PASS");
}
static void test_layout_zero(void)
{
    CHECK(sys_open(&admin,"/Windows/SYSTEM/kernel32.dll",O_RDONLY)==-ENOENT);
    CHECK(sys_open(&admin,"/Documents/shared.txt",O_RDONLY)==-ENOENT);
    expect(&admin,"/System/VMM.ELF","kernel image");
    expect(&admin,SYS "/Settings/desk.cfg","machine setting");
    puts("L3 no view table bound: legacy spellings are plain physical names PASS");
}
static void test_native(void)
{
    expect(&bob,"/Windows/SYSTEM/kernel32.dll","builtin");
    expect(&bob,"/WINDOWS/system/KERNEL32.DLL","builtin");
    expect(&bob,"/System/Settings/desk.cfg","machine setting");
    expect(&bob,SYS "/Settings/desk.cfg","machine setting");
    expect(&bob,"/Documents/shared.txt","shared data");
    expect(&bob,"/Program Files/Tool/tool.exe","program bytes");
    expect(&bob,"/PROGRA~1/Tool/tool.exe","program bytes");
    expect(&bob,"/Programs/files","files app");
    expect(&bob,"/Programs/terminal/terminal","native app");
    expect(&bob,"/Programs/Tool/tool.exe","program bytes");
    expect(&bob,"/Windows/../Programs/Tool/tool.exe","program bytes"); /* logical parent of the view */
    expect(&bob,"/Windows/SYSTEM/../../Documents/./shared.txt","shared data");
    expect(&systemp,"/System/VMM.ELF","kernel image"); /* the pinned anchor, by either spelling */
    expect(&systemp,SYS "/VMM.ELF","kernel image");
    expect(&systemp,"/System/Update/pending.cup","staged package");
    expect(&systemp,SYS "/Update/pending.cup","staged package");
    expect(&alice,"/Windows/Profiles/Alice/private.txt","alice private data");
    CHECK(sys_open(&bob,"/Windows/Nothing/x",O_RDONLY)==-ENOENT);
    int32_t fd=sys_open(&bob,"/Windows/SYSTEM/",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&bob,fd));
    CHECK(sys_open(&bob,"/Windows/WIN.INI/",O_RDONLY)==-ENOTDIR);
    /* /mnt and /dev stay synthetic. */
    fd=sys_open(&bob,"/mnt/d/disk.txt",O_RDONLY); CHECK(fd>=0); CHECK(!sys_close(&bob,fd));
    /* A cwd is a physical object; names below it resolve as before. */
    CHECK(!px_chdir(bob.p,"/Windows")); expect(&bob,"SYSTEM/kernel32.dll","builtin"); expect(&bob,"WIN.INI","[windows]");
    char cwd[CIUKI_PATH_MAX]; vfs_lock(&vfs,0); CHECK(!px_getcwd_locked(bob.p->cwd,cwd)); vfs_unlock(&vfs);
    CHECK(!strcmp(cwd,SYS "/Compat/Windows"));
    expect(&bob,"/Documents/shared.txt","shared data");
    CHECK(!px_chdir(bob.p,"/"));
    expect(&bob,"Windows/SYSTEM/kernel32.dll","builtin"); /* relative to the root: the view still applies */
    puts("L3 native resolver: root/nested/case/short-name/bundled views, logical '..', pinned anchor, cwd-relative PASS");
}
/* img53L: a listing of a logical folder shows its nested views (the desktop's
 * program inventory opendir("/Programs") found no bundled program on the
 * first layout-1 image: AutoPlay "pid=-2", Control Panel never launched). */
static unsigned list_names(struct actor *a,const char *path,char names[][64],unsigned capacity)
{
    int32_t fd=sys_open(a,path,O_RDONLY); if(fd<0) { printf("open %s = %d\n",path,fd); CHECK(fd>=0); return 0; }
    unsigned count=0;
    for(;;) {
        int32_t n=sys_getdents(a,fd); CHECK(n>=0); if(n<=0) break;
        struct ciuki_dirent entry; CHECK(!ua_read(a->p->memory,&entry,DATA,sizeof(entry)));
        CHECK(entry.d_namlen<64);
        if(count<capacity) { memcpy(names[count],entry.d_name,entry.d_namlen); names[count][entry.d_namlen]=0; }
        count++;
    }
    CHECK(!sys_close(a,fd));
    return count;
}
static unsigned listed(char names[][64],unsigned count,const char *name)
{ unsigned k=0; for(unsigned i=0;i<count;i++) if(!strcmp(names[i],name)) k++; return k; }
static unsigned w32_list_names(struct actor *a,const char *pattern,char names[][64],unsigned capacity)
{
    uint32_t h=0,error=w32(a,W32_F_FIRST,pattern,0,0,&h); unsigned count=0;
    if(error==2) return 0;
    CHECK(!error && h);
    while(!error) {
        struct ciuki_w32_file_info info; CHECK(!ua_read(a->p->memory,&info,DATA,sizeof(info)));
        CHECK(count<capacity && strlen(info.name)<64);
        strcpy(names[count++],info.name);
        if(!strcmp(info.name,"files")) CHECK(!(info.attributes&FAT_ATTR_DIR) && info.size_low==9 && !strcmp(info.alias,"FILES"));
        if(!strcmp(info.name,"shadow")) CHECK(!(info.attributes&FAT_ATTR_DIR) && info.size_low==8);
        if(!strcmp(info.name,"terminal")) CHECK((info.attributes&FAT_ATTR_DIR) && !strcmp(info.alias,"TERMINAL"));
        struct ciuki_w32_file_args next={.action=W32_F_NEXT,.handle=h,.buffer=DATA,.bytes=sizeof(info)};
        CHECK(!w32_file_call(a->t,&next)); error=next.error;
    }
    CHECK(error==18); w32_close(h); return count;
}
static void test_legacy_view_listing(void)
{
    char names[64][64];
    const char *patterns[]={"C:\\Program Files\\*","C:\\PROGRA~1\\*","C:\\Programs\\*"};
    for(unsigned i=0;i<3;i++) {
        unsigned n=w32_list_names(&bob,patterns[i],names,64);
        CHECK(listed(names,n,"Tool")==1 && listed(names,n,"terminal")==1 && listed(names,n,"files")==1);
        CHECK(listed(names,n,"shadow")==1 && !listed(names,n,"gone") && !listed(names,n,"hidden"));
    }
    unsigned n=w32_list_names(&bob,"C:\\WINDOWS\\*",names,64);
    CHECK(!listed(names,n,"Desktop") && !listed(names,n,"Start Menu") && !listed(names,n,"Profiles"));
    CHECK(!listed(names,n,"TEMP") && listed(names,n,"SYSTEM")==1); /* session placeholder is a data link */
    n=w32_list_names(&bob,"C:\\WINDOWS\\Desktop",names,64);
    CHECK(n==1 && listed(names,n,"Desktop")==1); /* exact name stays accessible */
    n=w32_list_names(&bob,"C:\\WINDOWS\\TEMP",names,64);
    CHECK(n==1 && listed(names,n,"TEMP")==1);
    n=w32_list_names(&systemp,"C:\\System\\*",names,64);
    CHECK(listed(names,n,"Update")==1 && listed(names,n,"VMM.ELF")==1);
    n=w32_list_names(&bob,"C:\\WINDOWS\\Start Menu\\*",names,64);
    CHECK(n==2 && listed(names,n,".")==1 && listed(names,n,"..")==1);
    n=w32_list_names(&bob,"C:\\*",names,64);
    CHECK(listed(names,n,"Windows")==1 && listed(names,n,"Program Files")==1 && !listed(names,n,"System"));
    n=w32_list_names(&bob,"C:\\Program Files\\Tool\\*",names,64);
    CHECK(n==3 && listed(names,n,"tool.exe")==1);
    n=w32_list_names(&bob,"C:\\CiukiOS\\Shared\\DOCUME~1\\*",names,64);
    CHECK(!listed(names,n,"Desktop") && listed(names,n,"shared.txt")==1);
    n=w32_list_names(&bob,"C:\\Documents\\D*",names,64); CHECK(!n);
    n=w32_list_names(&bob,"C:\\Documents\\Desktop",names,64);
    CHECK(n==1 && listed(names,n,"Desktop")==1);
    n=w32_list_names(&bob,"C:\\Documents",names,64);
    CHECK(n==1 && listed(names,n,"Documents")==1); /* hidden root data alias, exact name */
    /* A search retains its original parent when the table later changes cwd. */
    struct vfs_table t; struct vfs_find f; struct fat_entry e;
    CHECK(!vfs_table_init_subject(&vfs,&t,2,bob.p->subject)); as(&bob);
    CHECK(!vfs_chdir(&t,"C:\\Program Files"));
    int r=vfs_find_first(&t,"*",0x37,&f,&e); unsigned files=0,shadow=0;
    CHECK(!r && !strcmp(f.view_parent,"/Programs")); CHECK(!vfs_chdir(&t,"C:\\Windows"));
    for(unsigned count=0;!r;r=vfs_find_next(&t,&f,&e)) {
        CHECK(++count<64); files+=!strcmp(e.name,"files"); shadow+=!strcmp(e.name,"shadow");
    }
    CHECK(r==-FS_ENOENT && files==1 && shadow==1 && vfs_find_next(&t,&f,&e)==-FS_ENOENT);
    vfs_table_destroy(&t);
    puts("L3 Win32 FindFirst/Next: nested file/directory views, metadata, aliases, shadowing, missing targets, root and pinned deduplication PASS");
}
static void test_view_listing(void)
{
    char names[32][64]; unsigned count=list_names(&bob,"/",names,32);
    CHECK(count<=32 && listed(names,count,"Windows")==1 && listed(names,count,"Program Files")==1);
    CHECK(listed(names,count,"Programs")==1 && !listed(names,count,"System"));
    count=list_names(&bob,"/Programs",names,32);
    CHECK(count<=32);
    CHECK(listed(names,count,"Tool")==1);     /* the physical program folder */
    CHECK(listed(names,count,"terminal")==1); /* bundled directory entry */
    CHECK(listed(names,count,"files")==1);    /* bundled file entry (the desktop's ELF) */
    CHECK(listed(names,count,"shadow")==1);   /* a physical name behind a view: listed once */
    CHECK(!listed(names,count,"gone"));       /* a view without its target */
    CHECK(!listed(names,count,"hidden"));     /* Applications content that is not a view */
    /* Each listed name opens and stats through the same views (desk scan_inventory). */
    expect(&bob,"/Programs/shadow","view app");
    expect(&bob,"/Programs/files","files app");
    /* The physical folder of a view lists only its own entries; a folder
     * without nested views is unchanged. */
    count=list_names(&bob,SYS "/Applications",names,32);
    CHECK(listed(names,count,"files")==1 && listed(names,count,"hidden")==1 && !listed(names,count,"Tool"));
    count=list_names(&bob,"/Programs/Tool",names,32);
    CHECK(count==3 && listed(names,count,"tool.exe")==1);
    /* The legacy alias of the folder lists the same names. */
    count=list_names(&bob,"/Program Files",names,32);
    CHECK(listed(names,count,"files")==1 && listed(names,count,"terminal")==1 && listed(names,count,"Tool")==1);
    /* The table helpers directly. */
    const char *target=0;
    CHECK(nl_namespace_child_hidden(views,"/Programs","SHADOW") && !nl_namespace_child_hidden(views,"/Programs","Tool"));
    CHECK(!nl_namespace_child_hidden(views,SYS "/Applications","files"));
    unsigned seen=0; for(unsigned i=0;nl_namespace_child_view(views,"/programs",i,&target);i++) seen++;
    CHECK(seen==4 && target);
    /* Built-in nested views: /System/Update (pinned) and the anchor spelling
     * name one folder; it is listed once under the system folder. */
    unsigned updates=0;
    for(unsigned i=0;;i++) { const char *leaf=nl_namespace_child_view(views,SYS,i,&target); if(!leaf) break; if(!strcmp(leaf,"Update")) updates++; }
    CHECK(updates==1);
    count=list_names(&systemp,"/System",names,32);
    CHECK(count<=32 && listed(names,count,"Update")==1 && listed(names,count,"VMM.ELF")==1 && listed(names,count,"Settings")==1);
    puts("L3 view listing: nested views listed under their logical folder, shadowing, missing targets, aliases PASS");
}
/* The real namespace enumeration feeds the production Files delete job.
 * The root is explicitly chosen as the walk root; descendants use the
 * flags emitted by GETDENTS. No directory-name heuristic is involved. */
static int walk_stat(void *ctx,const char *path,struct fm_meta *m)
{
    struct actor *a=ctx; int e=sys1(a,CIUKI_SYS_STAT,path,DATA,0); if(e)return e;
    struct ciuki_stat st; CHECK(!ua_read(a->p->memory,&st,DATA,sizeof(st)));
    *m=(struct fm_meta){.type=(st.st_mode&S_IFMT)==S_IFDIR?FM_DIR:FM_FILE,
        .size=(uint64_t)st.st_size,.ino=st.st_ino,.dev=st.st_dev}; return 0;
}
static int walk_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    (void)flags; struct actor *a=ctx; int fd=sys_open(a,path,O_RDONLY); if(fd<0)return fd;
    int e=0;
    for(;;) {
        e=sys_getdents(a,fd); if(e<=0)break;
        struct ciuki_dirent entry; CHECK(!ua_read(a->p->memory,&entry,DATA,sizeof(entry)));
        struct fm_meta meta={.type=entry.d_type==DT_DIR?FM_DIR:FM_FILE,.size=entry.d_size,
            .ino=entry.d_ino,.attributes=entry.d_flags&CIUKI_DIRENT_VIEW?FM_ATTR_VIEW:0};
        e=emit(entry.d_name,&meta,arg); if(e)break;
    }
    int closed=sys_close(a,fd); return e<0?e:closed;
}
static int walk_unlink(void *ctx,const char *path) { return sys1(ctx,CIUKI_SYS_UNLINK,path,0,0); }
static int walk_rmdir(void *ctx,const char *path) { return sys1(ctx,CIUKI_SYS_RMDIR,path,0,0); }
static void test_recursive_documents(void)
{
    CHECK(nl_namespace_entry_kind(views,"/", "Windows")==NL_NS_COMPAT);
    CHECK(nl_namespace_entry_kind(views,"/Programs", "terminal")==NL_NS_COMPAT);
    CHECK(nl_namespace_entry_kind(views,SHARED "/Documents", "Desktop")==NL_NS_DATA);
    CHECK(nl_namespace_entry_kind(views,SYS "/Compat/Windows", "TEMP")==NL_NS_DATA);
    /* The native browser retains the physical session placeholder as a link. */
    int fd=sys_open(&bob,"/Windows",O_RDONLY); CHECK(fd>=0); unsigned temp=0;
    while(sys_getdents(&bob,fd)>0) {
        struct ciuki_dirent entry; CHECK(!ua_read(bob.p->memory,&entry,DATA,sizeof(entry)));
        if(path_equal(entry.d_name,"TEMP")) { CHECK(entry.d_flags&CIUKI_DIRENT_VIEW); temp++; }
    }
    CHECK(temp==1); CHECK(!sys_close(&bob,fd));
    kernel_file("C:" SHARED "/Desktop/keep.txt","shared desktop sentinel");
    struct fm_vfs fs={.ctx=&admin,.list=walk_list,.stat_path=walk_stat,.unlink=walk_unlink,.rmdir=walk_rmdir};
    struct fm_job *job=calloc(1,sizeof(*job)); CHECK(job);
    char *paths[]={"/Documents"}; CHECK(!fm_job_start(job,&fs,FM_DELETE,paths,1,0));
    for(unsigned i=0;i<10000 && job->state==FM_RUNNING;i++)fm_job_step(job);
    CHECK(job->state!=FM_RUNNING);
    CHECK(kernel_exists("C:" SHARED "/Desktop/keep.txt"));
    CHECK(!kernel_exists("C:" SHARED "/Documents/shared.txt")); /* ordinary descendants were deleted */
    fm_job_destroy(job); free(job);
    kernel_file("C:" SHARED "/Documents/shared.txt","shared data");
    /* GET also identifies an explicit final alias, but not its descendants. */
    struct ciuki_file_info info={.version=CIUKI_FILE_INFO_VERSION,.size=sizeof(info)};
    as(&admin); aput(&admin,USER,"/Documents"); CHECK(!ua_write(admin.p->memory,DATA,&info,sizeof(info)));
    CHECK(!call(CIUKI_SYS_FILE_INFO,USER,DATA,sizeof(info),0,0)); CHECK(!ua_read(admin.p->memory,&info,DATA,sizeof(info)));
    CHECK(info.flags&CIUKI_FILE_INFO_NAMESPACE_VIEW);
    info=(struct ciuki_file_info){.version=CIUKI_FILE_INFO_VERSION,.size=sizeof(info)};
    aput(&admin,USER,"/Documents/shared.txt"); CHECK(!ua_write(admin.p->memory,DATA,&info,sizeof(info)));
    CHECK(!call(CIUKI_SYS_FILE_INFO,USER,DATA,sizeof(info),0,0)); CHECK(!ua_read(admin.p->memory,&info,DATA,sizeof(info)));
    CHECK(!(info.flags&CIUKI_FILE_INFO_NAMESPACE_VIEW));
    CHECK(!w32(&admin,W32_F_STAT,"C:\\Documents",0,0,0));
    struct ciuki_w32_file_info wi; CHECK(!ua_read(admin.p->memory,&wi,DATA,sizeof(wi)));
    CHECK((wi.attributes&(16|CIUKI_FILE_ATTRIBUTE_REPARSE_POINT))==(16|CIUKI_FILE_ATTRIBUTE_REPARSE_POINT));
    uint32_t wh=0; CHECK(!w32(&admin,W32_F_FIRST,"C:\\WINDOWS",0,0,&wh));
    CHECK(!ua_read(admin.p->memory,&wi,DATA,sizeof(wi)) && (wi.attributes&CIUKI_FILE_ATTRIBUTE_REPARSE_POINT));
    w32_close(wh);
    CHECK(!w32(&admin,W32_F_STAT,"C:\\Programs\\files",0,0,0));
    CHECK(!ua_read(admin.p->memory,&wi,DATA,sizeof(wi)));
    CHECK((wi.attributes&CIUKI_FILE_ATTRIBUTE_REPARSE_POINT) && !(wi.attributes&(16|128)));
    struct vfs_table table; vfs_table_init(&vfs,&table,2); struct vfs_find find; struct fat_entry ent;
    unsigned windows=0,programs=0;
    for(int e=vfs_find_first(&table,"C:\\*.*",VFS_FIND_DOS|0x37,&find,&ent);!e;e=vfs_find_next(&table,&find,&ent)) {
        windows+=path_equal(ent.name,"Windows"); programs+=path_equal(ent.name,"Program Files");
    }
    CHECK(windows==1 && programs==1);
    CHECK(!vfs_find_first(&table,"C:\\WINDOWS",VFS_FIND_DOS|0x10,&find,&ent));
    const uint8_t modes[]={VFS_FIND_DOS,VFS_FIND_LFN};
    for(unsigned i=0;i<2;i++) {
        for(int e=vfs_find_first(&table,"C:\\Documents\\*.*",modes[i]|0x37,&find,&ent);!e;e=vfs_find_next(&table,&find,&ent))
            CHECK(!path_equal(ent.name,"Desktop"));
        CHECK(!vfs_find_first(&table,"C:\\Documents\\Desktop",modes[i]|0x10,&find,&ent));
        CHECK(path_equal(ent.name,"Desktop") && find.namespace_view);
        CHECK(!vfs_find_first(&table,i ? "C:\\Documents" : "C:\\DOCUME~1",modes[i]|0x10,&find,&ent));
        CHECK(path_equal(ent.name,"Documents") && find.namespace_view);
    }
    vfs_table_destroy(&table);
    puts("PASS recursive /Documents delete: ordinary file removed, shared Desktop sentinel retained; machine views listed, data wildcard views skipped");
}

static void test_native_dos_stores(void)
{
    struct actor *actors[]={&alice,&bob};
    const char *roots[]={USERS "/Alice",USERS "/Bob"};
    for(unsigned i=0;i<2;i++) {
        struct dos_identity id={.subject=actors[i]->p->subject};
        id.credential=*security_subject_credential(id.subject);
        memcpy(id.profile,roots[i],strlen(roots[i])+1);
        struct vfs_table table;CHECK(!vfs_table_init_subject(&vfs,&table,2,id.subject));
        char root[DOS_IDENTITY_PATH],file[DOS_IDENTITY_PATH+16];
        as(actors[i]);
        CHECK(!dos_identity_root(&id,DOS_ROOT_STORE,root,sizeof(root)));
        CHECK(!dos_identity_prepare(&id,&table,DOS_ROOT_STORE));
        CHECK(strstr(root,"\\Settings\\DOS") && !strstr(root,"\\System\\DOS"));
        snprintf(file,sizeof(file),"%s\\PRIVATE.COW",root);
        int fd=vfs_open(&table,file,VFS_CREATE|VFS_WRITE,VFS_DENY_NONE,0);CHECK(fd>=0);CHECK(!vfs_close(&table,fd));
        CHECK(!dos_identity_prepare(&id,&table,DOS_ROOT_EXPORT));
        const char *other=i?"C:" USERS "/Alice/Settings/DOS/PRIVATE.COW":"C:" USERS "/Bob/private.txt";
        CHECK(vfs_open(&table,other,VFS_READ,VFS_DENY_NONE,0)==-FS_EACCES);
        vfs_table_destroy(&table);
    }
    as(&systemp);
    struct dos_identity internal={.system=true};char root[DOS_IDENTITY_PATH];
    struct vfs_table table;CHECK(!vfs_table_init(&vfs,&table,2));
    CHECK(!dos_identity_prepare(&internal,&table,DOS_ROOT_STORE));
    CHECK(!dos_identity_root(&internal,DOS_ROOT_STORE,root,sizeof(root)) && !strcmp(root,"C:\\CiukiOS\\System\\Temp\\DOS\\Saves"));
    struct dos_identity bootstrap={.admin=true};
    CHECK(dos_identity_root(&bootstrap,DOS_ROOT_STORE,root,sizeof(root))==-FS_EACCES && !root[0]);
    vfs_table_destroy(&table);
    puts("L3 DOS stores: native profiles stay private; internal overlays use System/Temp; profile-less interactive store refused PASS");
}
static void test_policy(void)
{
    /* The target's policy decides, by either spelling. */
    CHECK(sys_open(&bob,"/Windows/Profiles/Alice/private.txt",O_RDONLY)==-EACCES);
    CHECK(sys_open(&bob,USERS "/Alice/private.txt",O_RDONLY)==-EACCES);
    CHECK(sys_open(&guest,"/Windows/Profiles/Alice/private.txt",O_RDONLY)==-EACCES);
    expect(&admin,"/Windows/Profiles/Alice/private.txt","alice private data");
    CHECK(sys_open(&bob,"/System/Security/secret.dat",O_RDONLY)==-EACCES);
    CHECK(sys_open(&admin,"/System/Security/secret.dat",O_RDONLY)==-EACCES);
    expect(&systemp,"/System/Security/secret.dat","secret");
    CHECK(sys_open(&bob,"/System/Settings/desk.cfg",O_WRONLY)==-EACCES);
    CHECK(sys_open(&bob,"/Windows/WIN.INI",O_WRONLY)==-EACCES);
    CHECK(sys_open(&bob,"/Windows/new.ini",O_WRONLY|O_CREAT)==-EACCES);
    create(&admin,"/Windows/new.ini","[x]"); physical("C:" SYS "/Compat/Windows/new.ini","[x]");
    /* The sealed anchor: nobody but SYSTEM changes loader inputs, by any spelling. */
    CHECK(sys_open(&admin,"/System/VMM.ELF",O_WRONLY)==-EACCES);
    CHECK(sys_open(&admin,SYS "/VMM.ELF",O_WRONLY)==-EACCES);
    CHECK(sys_open(&admin,"/System/Update/evil.cup",O_WRONLY|O_CREAT)==-EACCES);
    create(&systemp,"/System/Update/next.cup","pkg"); physical("C:/System/Update/next.cup","pkg");
    /* Shared documents: Standard users write, Guest does not. */
    create(&bob,"/Documents/note.txt","bob note"); physical("C:" SHARED "/Documents/note.txt","bob note");
    CHECK(sys_open(&guest,"/Documents/guest.txt",O_WRONLY|O_CREAT)==-EACCES);
    CHECK(sys_open(&bob,"/Documents/Desktop/x.lnk",O_WRONLY|O_CREAT)==-EACCES); /* common Desktop is PROGRAM */
    create(&admin,"/Windows/Desktop/x.lnk","link"); physical("C:" SHARED "/Desktop/x.lnk","link");
    /* No creator root appears under a view name: the root itself has no "Windows". */
    CHECK(sys1(&bob,CIUKI_SYS_MKDIR,"/Windows/Private",0755,0)==-EACCES);
    CHECK(!sys1(&admin,CIUKI_SYS_MKDIR,"/Windows/NewApp",0755,0));
    CHECK(!sys_rename(&admin,"/Windows/NewApp","/Windows/NewApp2"));
    CHECK(kernel_exists("C:" SYS "/Compat/Windows/NewApp2") && !kernel_exists("C:" SYS "/Compat/Windows/NewApp"));
    CHECK(sys_rename(&admin,"/Windows","/Windows2")==-EACCES); /* a view's backing anchor is not renamed */
    puts("L3 policy through views: profile owner/administrator/Guest, SECRET, PROGRAM, sealed anchor, SHARED, no bypass by spelling PASS");
}
/* fx-updatedist round 8 (review r7 finding 1): on layout 1, the layout of
 * every canonical image, the update folder is the physical C:\System\Update,
 * a pinned view onto itself under both /System/Update and
 * /CiukiOS/System/Update. Its entries are SYSTEM-only (POLICY_SECRET) there
 * as on layout 0: administrators, standard users and Guest cannot open
 * FEED.TXT or Cache\PACKAGE.CUP by either spelling (any case, the Win32 and
 * VFS paths too) or create a file in it; NATIVE.LAY stays readable; SYSTEM
 * opens everything. Round 7 matched the folder only under /CiukiOS, so every
 * session could open these files on a layout-1 volume. Also round 8 (the
 * same class): op UPDATE STAGE's cache check (px_update_cache_member) knows
 * the physical cache folder of layout 1. */
static struct ciuki_security_path_check path_as(uint32_t,uint32_t,const char *,uint32_t);
static void dir_readable(struct actor *,const char *);
static void test_update_secret_native(void)
{
    { struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
      int e=vfs_mkdir(&t,"C:/System/Update/Cache",0); CHECK(!e || e==-FS_EEXIST);
      vfs_table_destroy(&t); }
    kernel_file("C:/System/Update/FEED.TXT","format=1\nchannel=beta\n");
    kernel_file("C:/System/Update/Cache/PACKAGE.CUP","CUP1 download");
    struct actor *sessions[]={&admin,&bob,&alice,&guest};
    static const char *const secret[]={"/System/Update/FEED.TXT",SYS "/Update/FEED.TXT","/SYSTEM/UPDATE/feed.txt",
        "/ciukios/system/update/FEED.TXT","/System/Update/Cache/PACKAGE.CUP",SYS "/Update/Cache/PACKAGE.CUP",
        "/system/update/cache/package.cup","/System/Update/./Cache/../Cache/PACKAGE.CUP","/System/Update/next.cup"};
    static const char *const created[]={"/System/Update/EVIL.TXT",SYS "/Update/EVIL.TXT","/System/Update/Cache/EVIL.CUP",
        SYS "/Update/Cache/EVIL.CUP"};
    static const char *const w32_secret[]={"C:\\SYSTEM\\UPDATE\\FEED.TXT","C:\\CiukiOS\\System\\Update\\FEED.TXT",
        "C:\\System\\Update\\Cache\\PACKAGE.CUP"};
    for(unsigned a=0;a<sizeof(sessions)/sizeof(*sessions);a++) {
        struct actor *who=sessions[a];
        for(unsigned i=0;i<sizeof(secret)/sizeof(*secret);i++) {
            int32_t fd=sys_open(who,secret[i],O_RDONLY);
            if(fd!=-EACCES) { printf("round 8 layout 1: %s opened %s = %d\n",who->name,secret[i],fd); if(fd>=0) (void)sys_close(who,fd); }
            CHECK(fd==-EACCES);
            CHECK(sys_open(who,secret[i],O_WRONLY)==-EACCES);
        }
        for(unsigned i=0;i<sizeof(created)/sizeof(*created);i++) {
            int32_t fd=sys_open(who,created[i],O_WRONLY|O_CREAT);
            if(fd!=-EACCES) { printf("round 8 layout 1: %s created %s = %d\n",who->name,created[i],fd); if(fd>=0) (void)sys_close(who,fd); }
            CHECK(fd==-EACCES);
        }
        CHECK(sys1(who,CIUKI_SYS_MKDIR,"/System/Update/Sub",0755,0)==-EACCES);
        CHECK(sys1(who,CIUKI_SYS_UNLINK,"/System/Update/FEED.TXT",0,0)==-EACCES);
        CHECK(sys_rename(who,"/System/Update/FEED.TXT","/System/Update/OLD.TXT")==-EACCES);
        for(unsigned i=0;i<sizeof(w32_secret)/sizeof(*w32_secret);i++) {
            uint32_t h=0,err=w32(who,W32_F_OPEN,w32_secret[i],0x80000000u,3,&h);
            if(err!=5) { printf("round 8 layout 1 Win32: %s opened %s = %u\n",who->name,w32_secret[i],err); if(!err) w32_close(h); }
            CHECK(err==5);
        }
        /* the legacy VFS table of the session: the same physical files */
        struct vfs_table t; struct fat_entry e; CHECK(!vfs_table_init_subject(&vfs,&t,2,who->p->subject)); as(who);
        CHECK(vfs_open(&t,"C:/System/Update/FEED.TXT",VFS_READ,VFS_DENY_ALL,0)==-FS_EACCES);
        CHECK(vfs_open(&t,"C:/CiukiOS/System/Update/Cache/PACKAGE.CUP",VFS_READ,VFS_DENY_ALL,0)==-FS_EACCES);
        CHECK(vfs_stat(&t,"C:/System/Update/FEED.TXT",&e)==-FS_EACCES);
        vfs_table_destroy(&t);
        /* NATIVE.LAY, the layout marker DOSBox and account creation read as the user, and the folder itself */
        int32_t fd=sys_open(who,NL_NS_MARKER,O_RDONLY);
        if(fd<0) printf("round 8 layout 1: %s NATIVE.LAY = %d\n",who->name,fd);
        CHECK(fd>=0); if(fd>=0) CHECK(!sys_close(who,fd));
        fd=sys_open(who,SYS "/Update/NATIVE.LAY",O_RDONLY); CHECK(fd>=0); if(fd>=0) CHECK(!sys_close(who,fd));
        CHECK(sys_open(who,NL_NS_MARKER,O_WRONLY)==-EACCES);
        dir_readable(who,"/System/Update"); dir_readable(who,SYS "/Update");
    }
    /* SYSTEM: every file, by either spelling */
    expect(&systemp,"/System/Update/FEED.TXT","format=1\nchannel=beta\n");
    expect(&systemp,SYS "/Update/FEED.TXT","format=1\nchannel=beta\n");
    expect(&systemp,"/System/Update/Cache/PACKAGE.CUP","CUP1 download");
    expect(&systemp,SYS "/Update/Cache/PACKAGE.CUP","CUP1 download");
    create(&systemp,SYS "/Update/Cache/NEXT.CUP","next"); physical("C:/System/Update/Cache/NEXT.CUP","next");
    CHECK(!sys1(&systemp,CIUKI_SYS_UNLINK,"/System/Update/Cache/NEXT.CUP",0,0) && !kernel_exists("C:/System/Update/Cache/NEXT.CUP"));
    /* the label the policy computes, through the path check of call 101 (the REGISTRY service asking as an account) */
    { uint32_t saved=systemp.p->subject->role; systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;
      struct ciuki_security_path_check got=path_as(1000,544,"/System/Update/FEED.TXT",CIUKI_PATH_ACCESS_READ);
      CHECK(got.result==-EACCES);
      got=path_as(1000,544,"/System/Update/NATIVE.LAY",CIUKI_PATH_ACCESS_READ); CHECK(!got.result);
      systemp.p->subject->role=saved; }
    /* op UPDATE STAGE's cache check (proc/posixpath.c): the physical cache folder of layout 1, by either spelling */
    static const char *const in_cache[]={"/System/Update/Cache/PACKAGE.CUP",SYS "/Update/Cache/PACKAGE.CUP",
        "/SYSTEM/UPDATE/CACHE/PACKAGE.CUP","/System/Update/Cache/../Cache/PACKAGE.CUP"};
    for(unsigned i=0;i<sizeof(in_cache)/sizeof(*in_cache);i++) {
        struct px_path r; vfs_lock(&vfs,0); int e=px_resolve_locked(space,space->root,in_cache[i],false,&r);
        bool inside=!e && r.node && px_update_cache_member(r.node); vfs_unlock(&vfs);
        if(!inside) printf("round 8 layout 1 cache member: %s resolve=%d\n",in_cache[i],e);
        CHECK(inside);
    }
    { struct px_path r; vfs_lock(&vfs,0); CHECK(!px_resolve_locked(space,space->root,"/System/Update/FEED.TXT",false,&r));
      CHECK(!px_update_cache_member(r.node)); CHECK(!px_resolve_locked(space,space->root,"/Documents/shared.txt",false,&r));
      CHECK(!px_update_cache_member(r.node)); vfs_unlock(&vfs); }
    { struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
      CHECK(!vfs_delete(&t,"C:/System/Update/FEED.TXT")); CHECK(!vfs_delete(&t,"C:/System/Update/Cache/PACKAGE.CUP"));
      CHECK(!vfs_rmdir(&t,"C:/System/Update/Cache")); vfs_table_destroy(&t); }
    puts("PASS fx-updatedist round 8 layout 1: C:\\System\\Update's files SYSTEM-only by /System/Update and "
         "/CiukiOS/System/Update (administrator, standard user, Guest: open, create, delete, rename, Win32, VFS refused; "
         "NATIVE.LAY and the folder readable; SYSTEM allowed); op UPDATE STAGE's cache check finds the layout-1 cache");
}
static void test_sessions(void)
{
    create(&alice,"/Windows/TEMP/a.tmp","alice temp"); physical("C:" USERS "/Alice/AppData/Local/Temp/a.tmp","alice temp");
    create(&bob,"/Windows/TEMP/a.tmp","bob temp!"); physical("C:" USERS "/Bob/AppData/Local/Temp/a.tmp","bob temp!");
    expect(&alice,"/Windows/TEMP/a.tmp","alice temp"); expect(&bob,"/Windows/TEMP/a.tmp","bob temp!");
    create(&systemp,"/Windows/TEMP/s.tmp","system"); physical("C:" SYS "/Compat/Windows/TEMP/s.tmp","system");
    CHECK(sys_open(&alice,"/Windows/TEMP/s.tmp",O_RDONLY)==-ENOENT);
    /* A caller-made descriptor is not consulted: Guest has no committed session here. */
    CHECK(sys_open(&guest,"/Windows/TEMP/a.tmp",O_RDONLY)==-ENOENT);
    puts("L3 session views: C:\\WINDOWS\\TEMP is each session's private Temp, SYSTEM keeps the machine backing PASS");
}
/* fx-instacc round 5 (D1): OWNER's committed profile of an account
 * (owner_system.c owner_system_profile on CiukiOS; this harness keeps its
 * OWNER records in `owners`). security_remote_profile reads it for the
 * transient subject of call 101 CIUKI_SECURITY_PATH_CHECK. */
int owner_system_profile(uint32_t uid,struct ciuki_security_profile *out)
{
    for(unsigned i=0;owners && i<owners->profile_count;i++) if(owners->profiles[i].binding.uid==uid) {
        size_t n=strlen(owners->profiles[i].binding.path); if(!n || n>=sizeof(out->path)) return -EIO;
        memset(out,0,sizeof(*out)); out->version=1; out->size=112; out->uid=uid;
        memcpy(out->path,owners->profiles[i].binding.path,n); out->path_bytes=(uint32_t)n+1; return 0;
    }
    return -ENOENT;
}
static int32_t path_call(struct actor *a,const struct ciuki_security_path_check *in,struct ciuki_security_path_check *out)
{
    as(a);
    struct ciuki_security_args args={.version=1,.size=64,.operation=CIUKI_SECURITY_PATH_CHECK,.spawn_address=DATA,
        .output_address=DATA+1024,.output_bytes=sizeof(*in)};
    CHECK(!ua_write(a->p->memory,USER,&args,sizeof(args))); CHECK(!ua_write(a->p->memory,DATA,in,sizeof(*in)));
    struct trap_frame tf={.eax=CIUKI_SYS_SECURITY,.ebx=USER,.ecx=64};
    int32_t r=security_syscall(&tf);
    if(!r) CHECK(!ua_read(a->p->memory,out,DATA+1024,sizeof(*out)));
    return r;
}
static struct ciuki_security_path_check path_as(uint32_t uid,uint32_t group,const char *path,uint32_t access)
{
    struct ciuki_security_path_check in,got; memset(&in,0,sizeof(in));
    in.version=CIUKI_SECURITY_PATH_CHECK_VERSION; in.size=sizeof(in); in.access=access; in.uid=uid; in.group_count=1; in.groups[0]=group;
    snprintf(in.path,sizeof(in.path),"%s",path);
    CHECK(!path_call(&systemp,&in,&got)); return got;
}
/* The REGISTRY service asks, without any session, as an account: the
 * account's committed profile gives its session views, and the physical
 * path returned is the one walked (the SYSTEM service's own name for
 * C:\WINDOWS\TEMP is the machine Temp, another file). */
static void test_path_check_views(void)
{
    kernel_file("C:" USERS "/Bob/AppData/Local/Temp/resume.exe","bob resume");
    kernel_file("C:" SYS "/Compat/Windows/TEMP/resume.exe","machine decoy");
    uint32_t saved=systemp.p->subject->role; systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;
    struct ciuki_security_path_check bob_view=path_as(1001,545,"/Windows/TEMP/resume.exe",CIUKI_PATH_ACCESS_READ|CIUKI_PATH_ACCESS_EXEC);
    printf("L3 path check as Bob: /Windows/TEMP/resume.exe result=%d physical=%s profile=%u\n",bob_view.result,bob_view.physical,bob_view.profile_uid);
    CHECK(!bob_view.result && bob_view.kind==CIUKI_PATH_KIND_FILE && bob_view.profile_uid==1001 &&
          !strcmp(bob_view.physical,USERS "/Bob/AppData/Local/Temp/resume.exe"));
    struct ciuki_security_path_check alice_view=path_as(1007,545,"/Windows/TEMP/resume.exe",CIUKI_PATH_ACCESS_READ);
    CHECK(alice_view.result==-ENOENT && !alice_view.physical[0]);   /* Alice's own Temp has none */
    /* the logical name resolved by the SYSTEM service is the machine Temp's decoy */
    expect(&systemp,"/Windows/TEMP/resume.exe","machine decoy");
    /* the physical path names Bob's file for SYSTEM too */
    expect(&systemp,USERS "/Bob/AppData/Local/Temp/resume.exe","bob resume");
    /* a logical machine path: the physical spelling of the layout-1 tree */
    struct ciuki_security_path_check dll=path_as(1000,544,"/Windows/SYSTEM/kernel32.dll",CIUKI_PATH_ACCESS_READ);
    CHECK(!dll.result && !strcmp(dll.physical,SYS "/Compat/Windows/SYSTEM/kernel32.dll"));
    /* an account without a committed profile has no namespace to be evaluated in */
    struct ciuki_security_path_check nobody=path_as(1234,545,"/Windows/TEMP/resume.exe",CIUKI_PATH_ACCESS_READ);
    CHECK(nobody.result==-EACCES && !nobody.kind && !nobody.physical[0]);
    systemp.p->subject->role=saved;
    puts("L3 fx-instacc round 5 path check: a sessionless check as Bob resolves C:\\WINDOWS\\TEMP to his private Temp "
         "(physical path returned), not the SYSTEM service's machine Temp; no committed profile, refused PASS");
}
static void test_win32_and_tables(void)
{
    uint32_t h;
    CHECK(!w32(&bob,W32_F_OPEN,"C:\\WINDOWS\\SYSTEM\\KERNEL32.DLL",0x80000000u,3,&h)); w32_close(h);
    CHECK(!w32(&bob,W32_F_OPEN,"C:\\Program Files\\Tool\\tool.exe",0x80000000u,3,&h)); w32_close(h);
    CHECK(!w32(&bob,W32_F_OPEN,"C:\\WINDOWS\\..\\Program Files\\Tool\\tool.exe",0x80000000u,3,&h)); w32_close(h);
    CHECK(!w32(&bob,W32_F_OPEN,"C:\\CiukiOS\\System\\Compat\\Windows\\WIN.INI",0x80000000u,3,&h)); w32_close(h);
    CHECK(w32(&bob,W32_F_OPEN,"C:\\WINDOWS\\WIN.INI",0xc0000000u,3,&h)==5);
    CHECK(w32(&bob,W32_F_OPEN,"C:\\WINDOWS\\Profiles\\Alice\\private.txt",0x80000000u,3,&h)==5);
    { uint32_t err=w32(&admin,W32_F_OPEN,"C:\\WINDOWS\\SYSTEM\\NEW.DLL",0xc0000000u,1,&h); if(err) printf("w32 create error %u\n",err); CHECK(!err); } w32_close(h);
    CHECK(kernel_exists("C:" SYS "/Compat/Windows/SYSTEM/NEW.DLL"));
    CHECK(!w32(&alice,W32_F_OPEN,"C:\\WINDOWS\\TEMP\\W.TMP",0xc0000000u,1,&h)); w32_close(h);
    CHECK(kernel_exists("C:" USERS "/Alice/AppData/Local/Temp/W.TMP"));
    /* F5 W14 by resolved object: the builtin store stays read-only to Win32 by either spelling, and
     * C:\WINDOWS (its backing directory) cannot be moved away. */
    CHECK(w32(&admin,W32_F_OPEN,"C:\\System\\Win32\\kernel32.dll",0xc0000000u,3,&h)==5);
    CHECK(w32(&admin,W32_F_OPEN,"C:\\CiukiOS\\System\\Win32\\kernel32.dll",0xc0000000u,3,&h)==5);
    CHECK(w32(&admin,W32_F_OPEN,"C:\\System\\Win32\\evil.dll",0xc0000000u,1,&h)==5);
    CHECK(!w32(&admin,W32_F_OPEN,"C:\\System\\Win32\\kernel32.dll",0x80000000u,3,&h)); w32_close(h);
    CHECK(w32_move(&admin,"C:\\WINDOWS","C:\\WINDOWS2")==5);
    CHECK(w32_move(&admin,"C:\\CiukiOS\\System\\Compat\\Windows","C:\\CiukiOS\\System\\Compat\\W2")==5);
    struct vfs_table tb,ta; struct fat_entry e;
    CHECK(!vfs_table_init_subject(&vfs,&tb,2,bob.p->subject)); CHECK(!vfs_table_init_subject(&vfs,&ta,2,alice.p->subject));
    as(&bob);
    int fd=vfs_open(&tb,"C:/WINDOWS/SYSTEM/KERNEL32.DLL",VFS_READ,VFS_DENY_NONE,0); CHECK(fd>=0); CHECK(!vfs_close(&tb,fd));
    CHECK(!vfs_stat(&tb,"C:\\PROGRA~1\\TOOL\\TOOL.EXE",&e) && e.size==13);
    CHECK(vfs_open(&tb,"C:/WINDOWS/WIN.INI",VFS_WRITE,VFS_DENY_NONE,0)==-FS_EACCES);
    CHECK(vfs_stat(&tb,"C:/WINDOWS/Profiles/Alice/private.txt",&e)==-FS_EACCES);
    CHECK(vfs_mkdir(&tb,"C:/WINDOWS/BOBDIR",0)==-FS_EACCES);
    /* The table's cwd text stays logical: '..' leaves the view by that text. */
    CHECK(!vfs_chdir(&tb,"C:\\WINDOWS")); CHECK(!strcmp(tb.cwd[2],"/WINDOWS"));
    CHECK(!vfs_stat(&tb,"SYSTEM\\KERNEL32.DLL",&e) && e.size==7);
    CHECK(!vfs_stat(&tb,"WIN.INI",&e) && e.size==9);
    CHECK(!vfs_stat(&tb,"..\\Programs\\Tool\\tool.exe",&e) && e.size==13);
    CHECK(!vfs_stat(&tb,"..\\Documents\\shared.txt",&e) && e.size==11);
    CHECK(vfs_stat(&tb,"..\\Compat",&e)==-FS_ENOENT); /* not the backing directory's parent */
    CHECK(!vfs_chdir(&tb,"..")); CHECK(!strcmp(tb.cwd[2],"/"));
    struct vfs_find f; CHECK(!vfs_find_first(&tb,"C:\\WINDOWS\\SYSTEM\\*.DLL",0x37,&f,&e));
    /* R3-7: the root lists the two compatibility views once, after the physical entries, under their
     * own names; the bootstrap anchor is not listed; a directory search finds C:\WINDOWS. */
    unsigned windows=0,program_files=0,ciukios=0,programs=0,anchor=0,total=0;
    for(int r=vfs_find_first(&tb,"C:\\*.*",0x37,&f,&e);!r;r=vfs_find_next(&tb,&f,&e)) {
        total++; CHECK(total<64);
        windows+=!strcmp(e.name,"Windows"); program_files+=!strcmp(e.name,"Program Files");
        ciukios+=path_equal(e.name,"CiukiOS"); programs+=path_equal(e.name,"Programs"); anchor+=path_equal(e.name,"System");
        if(!strcmp(e.name,"Program Files")) CHECK(!strcmp(e.alias,"PROGRA~1") && (e.attr&FAT_ATTR_DIR));
        if(!strcmp(e.name,"Windows")) CHECK(!strcmp(e.alias,"WINDOWS") && (e.attr&FAT_ATTR_DIR));
    }
    CHECK(windows==1 && program_files==1 && ciukios==1 && programs==1 && !anchor);
    /* fx-sshchk round 6: a Win32 listing of C:\ (FindFirstFile's mask 0x37, src/kernel/proc/win32/files.c)
     * never returns the POSIX mount points dev and mnt (synthetic nodes of the native namespace,
     * src/kernel/proc/posixpath.c) nor the /tmp view; the Recycle Bin's folder comes with its attributes
     * on disk, so Wine's shell views and Open dialogs hide it by Folder Options once it is hidden+system
     * (apps/files/recycle.inc rb_mark_system), and a search without the hidden/system bits skips it. */
    {
        unsigned internal=0,recycler=0; uint8_t recycler_attr=0;
        for(int r=vfs_find_first(&tb,"C:\\*.*",0x37,&f,&e);!r;r=vfs_find_next(&tb,&f,&e)) {
            internal+=path_equal(e.name,"dev")||path_equal(e.name,"mnt")||path_equal(e.name,"tmp");
            if(path_equal(e.name,"RECYCLER")) { recycler++; recycler_attr=e.attr; }
        }
        CHECK(!internal && recycler==1 && recycler_attr==FAT_ATTR_DIR);
        struct vfs_table kernel; CHECK(!vfs_table_init(&vfs,&kernel,2));   /* as the bin's writer leaves it */
        CHECK(!vfs_attrib(&kernel,"C:/RECYCLER",FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM));
        vfs_table_destroy(&kernel);
        recycler=0;
        for(int r=vfs_find_first(&tb,"C:\\*.*",0x37,&f,&e);!r;r=vfs_find_next(&tb,&f,&e))
            if(path_equal(e.name,"RECYCLER")) { recycler++; recycler_attr=e.attr; }
        CHECK(recycler==1 && recycler_attr==(FAT_ATTR_DIR|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM));
        recycler=0;
        for(int r=vfs_find_first(&tb,"C:\\*.*",0x10,&f,&e);!r;r=vfs_find_next(&tb,&f,&e))
            recycler+=path_equal(e.name,"RECYCLER");
        CHECK(!recycler);
        puts("L3 Win32 listing of C:\\: no dev, mnt or tmp; the Recycle Bin folder with its hidden+system attributes PASS");
    }
    CHECK(!vfs_find_first(&tb,"C:\\WINDOWS",0x10,&f,&e) && !strcmp(e.name,"Windows"));
    CHECK(vfs_find_next(&tb,&f,&e)==-FS_ENOENT);
    CHECK(!vfs_find_first(&tb,"C:\\PROGRA~1",0x10,&f,&e) && !strcmp(e.name,"Program Files"));
    CHECK(vfs_find_first(&tb,"C:\\WINDOWS",0x00,&f,&e)==-FS_ENOENT); /* files only: a directory does not match */
    CHECK(vfs_find_first(&tb,"C:\\SYSTEM",0x16,&f,&e)==-FS_ENOENT);
    CHECK(!vfs_find_first(&tb,"C:\\WINDOWS\\*.INI",0x37,&f,&e)); /* below the root nothing changes */
    as(&alice);
    fd=vfs_open(&ta,"C:\\WINDOWS\\TEMP\\D.TMP",VFS_CREATE|VFS_WRITE,VFS_DENY_NONE,0); CHECK(fd>=0); CHECK(!vfs_close(&ta,fd));
    CHECK(kernel_exists("C:" USERS "/Alice/AppData/Local/Temp/D.TMP"));
    CHECK(!vfs_stat(&ta,"C:/WINDOWS/Profiles/Alice/private.txt",&e) && e.size==18);
    vfs_table_destroy(&tb); vfs_table_destroy(&ta);
    /* Kernel tables (drivers, logs, OWNER backend) see the same views. */
    CHECK(kernel_size("C:/System/Settings/desk.cfg")==15 && kernel_size("C:/System/VMM.ELF")==12 &&
          kernel_size("C:/Windows/SYSTEM/kernel32.dll")==7);
    puts("L3 Win32 drive service and legacy tables: views, logical cwd and '..', per-session Temp, same policy PASS");
}
/* A marker on a tree that is not a complete native volume, or a damaged marker, withholds the volume:
 * it is never served with the legacy policy (profiles would be unmanaged). Run on D:, last. */
static void test_refused_marker(void)
{
    struct vfs_table t; struct fat_entry e; CHECK(!vfs_table_init(&vfs,&t,3));
    CHECK(!vfs_mkdir(&t,"D:/System",0) && !vfs_mkdir(&t,"D:/System/Update",0));
    CHECK(!vfs_mkdir(&t,"D:/CiukiOS",0) && !vfs_mkdir(&t,"D:/CiukiOS/System",0) && !vfs_mkdir(&t,"D:/CiukiOS/Users",0) &&
          !vfs_mkdir(&t,"D:/CiukiOS/Shared",0));
    int fd=vfs_open(&t,"D:" NL_NS_MARKER,VFS_CREATE|VFS_WRITE|VFS_TRUNCATE,VFS_DENY_NONE,0); CHECK(fd>=0);
    static const char damaged[]="CIUKI-NATIVE-LAYOUT 1\nview\t/Programs/x\t../escape\nend\n"; size_t n;
    CHECK(!vfs_write(&t,fd,damaged,sizeof(damaged)-1,&n) && !vfs_close(&t,fd));
    CHECK(!vfs_stat(&t,"D:/disk.txt",&e));
    native_layout_release(&vfs); /* the probe below must not find C:'s table bound */
    CHECK(native_layout_probe(&vfs,3)==-EINVAL && !native_layout_active());
    CHECK(vfs_stat(&t,"D:/disk.txt",&e)==-FS_EUCLEAN); /* withheld, not layout 0 */
    volumes[1].layout_recovery=false; /* teardown only */
    vfs_table_destroy(&t);
    puts("L3 boot decision: no marker = layout 0, marker on a native tree = layout 1, damaged marker withholds the volume PASS");
}
/* img53L: every location the session desktop and shell read at logon, by
 * the spellings they use on layout 1 (profile_machine_folder, profile_folder,
 * the compatibility views of config/native-layout-folders.json), opened for
 * reading by a Standard user, an administrator and Guest exactly as on
 * layout 0 (Windows XP: All Users Start Menu readable by every user,
 * writable by administrators; each profile private to its owner). */
static void dir_readable(struct actor *a,const char *path)
{
    int32_t fd=sys_open(a,path,O_RDONLY);
    if(fd<0) { printf("logon dir %s as %s = %d\n",path,a->name,fd); CHECK(fd>=0); return; }
    CHECK(!sys_close(a,fd));
}
static void test_logon_paths(void)
{
    static const char *const machine_dirs[]={SHARED "/Start Menu/Programs",SHARED "/Start Menu/Programs/StartUp",
        SHARED "/Favorites",SHARED "/Templates",SYS "/Wallpapers",SYS "/Fonts",SYS "/Icons",SYS "/Sounds",SYS "/Cursors",
        SYS "/Locale",SYS "/Assets"};
    for(unsigned i=0;i<sizeof(machine_dirs)/sizeof(*machine_dirs);i++) { int e=make_dir(machine_dirs[i]); CHECK(!e || e==-EEXIST); }
    static const char *const leaves[]={"/Desktop","/Start Menu","/Start Menu/Programs","/Start Menu/Programs/StartUp",
        "/Recent","/SendTo","/Favorites","/Templates","/Settings","/Documents","/AppData","/AppData/Roaming"};
    const char *roots[]={USERS "/Bob",USERS "/Admin"};
    char path[160];
    for(unsigned r=0;r<2;r++) for(unsigned i=0;i<sizeof(leaves)/sizeof(*leaves);i++) {
        snprintf(path,sizeof(path),"%s%s",roots[r],leaves[i]); int e=make_dir(path); CHECK(!e || e==-EEXIST);
    }
    kernel_file("C:" SHARED "/Start Menu/Programs/StartUp/common.lnk","common startup");
    kernel_file("C:" SYS "/Wallpapers/ciuki.bmp","wallpaper");
    kernel_file("C:" SYS "/Fonts/ciuki.fnt","font");
    kernel_file("C:" USERS "/Bob/Start Menu/Programs/StartUp/bob.lnk","bob startup");
    kernel_file("C:" USERS "/Bob/Settings/Desktop.reg","bob desktop root");
    kernel_file("C:" USERS "/Admin/Settings/Desktop.reg","admin desktop root");
    /* Machine folders: native spelling and the layout-0 spelling the views keep. */
    static const char *const shared_dirs[]={SHARED "/Start Menu/Programs/StartUp","/WINDOWS/Start Menu/Programs/StartUp",
        SHARED "/Start Menu",SHARED "/Start Menu/Programs","/Windows/Start Menu/Programs",SHARED "/Desktop","/Windows/Desktop",
        SHARED "/Favorites",SHARED "/Templates",SYS "/Wallpapers","/System/Wallpapers",SYS "/Fonts","/System/Fonts",
        SYS "/Icons",SYS "/Sounds",SYS "/Cursors",SYS "/Locale",SYS "/Assets",SYS "/Settings"};
    struct actor *everyone[]={&bob,&admin,&guest};
    for(unsigned a=0;a<3;a++) {
        for(unsigned i=0;i<sizeof(shared_dirs)/sizeof(*shared_dirs);i++) dir_readable(everyone[a],shared_dirs[i]);
        expect(everyone[a],SHARED "/Start Menu/Programs/StartUp/common.lnk","common startup");
        expect(everyone[a],"/WINDOWS/Start Menu/Programs/StartUp/common.lnk","common startup");
        expect(everyone[a],"/System/Wallpapers/ciuki.bmp","wallpaper");
        expect(everyone[a],SYS "/Fonts/ciuki.fnt","font");
        /* All Users StartUp: administrators add, everyone else reads. */
        int32_t fd=sys_open(everyone[a],SHARED "/Start Menu/Programs/StartUp/new.lnk",O_WRONLY|O_CREAT);
        if(everyone[a]==&admin) { CHECK(fd>=0); CHECK(!sys_close(everyone[a],fd)); }
        else CHECK(fd==-EACCES);
    }
    /* Each profile's own folders, for its owner (and the administrator). */
    struct actor *owners_[]={&bob,&admin};
    for(unsigned r=0;r<2;r++) for(unsigned i=0;i<sizeof(leaves)/sizeof(*leaves);i++) {
        snprintf(path,sizeof(path),"%s%s",roots[r],leaves[i]); dir_readable(owners_[r],path);
    }
    expect(&bob,USERS "/Bob/Start Menu/Programs/StartUp/bob.lnk","bob startup");
    expect(&bob,USERS "/Bob/Settings/Desktop.reg","bob desktop root");
    expect(&admin,USERS "/Admin/Settings/Desktop.reg","admin desktop root");
    create(&bob,USERS "/Bob/Settings/Desktop.reg","bob saved"); physical("C:" USERS "/Bob/Settings/Desktop.reg","bob saved");
    CHECK(sys_open(&guest,USERS "/Bob/Start Menu/Programs/StartUp/bob.lnk",O_RDONLY)==-EACCES);
    CHECK(sys_open(&bob,USERS "/Admin/Settings/Desktop.reg",O_RDONLY)==-EACCES);
    puts("L3 logon paths: shared/own StartUp, Start Menu, Desktop, Recent, SendTo, Favorites, Templates, Desktop root, wallpapers, fonts for Standard/administrator/Guest PASS");
}
#ifdef CIUKI_ISORESIZE_TEST
#define RESIZE_PHYSICAL "/CiukiOS/System/fatresz"
#include "resize_helper_test.inc"
#endif
int main(int argc,char **argv)
{
    CHECK(argc==3); setvbuf(stdout,0,_IONBF,0);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!fake_open(&disk[0],argv[1]) && !fake_open(&disk[1],argv[2])); disk[0].undo_enabled=disk[1].undo_enabled=true;
    CHECK(!cache_init(&cache,0)); vfs_init(&vfs);
    for(unsigned i=0;i<2;i++) { CHECK(!fat_mount(&volumes[i],&cache,&disk[i].dev,0,disk[i].dev.capacity,true)); CHECK(!vfs_attach(&vfs,volume_drive(i),&volumes[i])); }
    CHECK(!files_attach(&vfs,&space)); CHECK(!files_bootstrap(&vfs));
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    tree(); kernel_file("D:/disk.txt","fixed unmanaged volume");
    identity(&alice,"alice",1007,1,545,0); identity(&bob,"bob",1001,1,545,0); identity(&admin,"admin",1000,2,544,545);
    identity(&guest,"guest",501,1,546,0); identity(&systemp,"system",0,0,0,0);
    alice.p->subject->credential.session_id=11; bob.p->subject->credential.session_id=12;
    admin.p->subject->credential.session_id=13; guest.p->subject->credential.session_id=14;
    test_layout_zero();
    bind();
#ifdef CIUKI_ISORESIZE_TEST
    test_resize_helper();
#endif
    test_table(); test_native(); test_view_listing(); test_legacy_view_listing(); test_recursive_documents();
    test_policy(); test_update_secret_native(); test_sessions(); test_path_check_views(); test_win32_and_tables(); test_native_dos_stores();
    test_logon_paths();
    struct actor *all[]={&alice,&bob,&admin,&guest,&systemp};
    for(unsigned i=0;i<5;i++) { as(all[i]); for(int fd=0;fd<CIUKI_OPEN_MAX;fd++) if(all[i]->p->fds[fd].object) file_close(all[i]->p,fd); stop_collect(all[i]->p); }
    g_current=client_thread->task; all_closed(); stop_collect(client);
    for(int fd=0;fd<3;fd++) if(file_fd_object(proc_supervisor(),fd)) CHECK(!file_close(proc_supervisor(),fd));
    px_release(proc_supervisor()->cwd); proc_supervisor()->cwd=0;
    struct file_ledger ledger; files_snapshot(space,&ledger); CHECK(!ledger.descriptions && !ledger.pins);
    vfs_lock(&vfs,0); policy_unbind_locked(&vfs,2); vfs_unlock(&vfs);
    test_refused_marker();
    native_layout_release(&vfs); CHECK(!native_layout_active());
    owner_close(owners); free(owners); for(unsigned i=0;i<5;i++) free(owner_files[i].data);
    for(unsigned i=0;i<2;i++) CHECK(!vfs_detach(&vfs,volume_drive(i)));
    vfs_destroy(&vfs); cache_destroy(&cache);
    for(unsigned i=0;i<2;i++) { fake_reset(&disk[i]); fake_close(&disk[i]); }
    kfree(supervisor_task); supervisor_task=0;
    CHECK(!pages_used && !core_allocations); free(ram);
    printf("L3 native namespace: production native/Win32/legacy resolvers on a layout-1 tree, checks=%u PASS\n",checks);
    return 0;
}
