#include <ciuki/ipx_config.h>
/* H16 (sec-sysvc): the SYSTEM services of call 99 on the production kernel
 * path: native syscalls, fd table, POSIX namespace, legacy VFS tables, the
 * managed-volume policy and OWNER profile records on the real FAT/VFS. The
 * services (fs/sysvc.c, fs/sysvc_drivers.c) and their call-99 adapter
 * (proc/syscalls_sysvc.c) are production code; the only fakes are the disk,
 * the OWNER blobs and the NDIS device observations. Every service runs as an
 * administrator, a standard user and Guest; the direct file routes stay
 * refused by the policy (K-Q4) while the services work.
 * SPDX-License-Identifier: GPL-2.0-only */
#define FD_TABLE_STACK_TEST
#define FILES_TEST_REAL_CHANNEL
#define FILES_TEST_OWN_PLATFORM
#include "../proc/files_test.c"
#include "../../../src/kernel/proc/channel.c"
uint32_t pmm_alloc_contig(uint32_t count) { return host_alloc_contig(count); }
static bool snapshot_pci_visible;
static struct pci_func snapshot_pci={.bus=0,.dev=3,.fn=0,.class_code=2,.subclass=0,
    .vendor=0x10ec,.device=0x8139,.sub_vendor=0x10ec,.sub_device=0x8139,.revision=0x10};
unsigned pci_count(void) { return snapshot_pci_visible?1:0; }
const struct pci_func *pci_get(unsigned i) { return snapshot_pci_visible && !i?&snapshot_pci:0; }
#include "../../../src/kernel/fs/owner_internal.h"
#include "../../../src/kernel/fs/sysvc.h"
#include "../../../src/kernel/ndis/package.h"
#include "../../../src/kernel/ndis/reg_effects.h"
#include "../ndis/ndp_views.h"
static int component_test_rewrite(const char *,const char *,size_t,size_t);
static int component_test_delete(struct vfs_table *,const char *);
#define sysvc_system_rewrite component_test_rewrite
#define vfs_delete component_test_delete
static void host_flag_sleep(uint32_t ms);   /* fx-updatedist round 6: INFO's wait for the update flag */
#define update_flag_sleep host_flag_sleep
#include "../../../src/kernel/proc/syscalls_sysvc.c"
#undef update_flag_sleep
#undef vfs_delete
#undef sysvc_system_rewrite
#include "../../../src/kernel/fs/component_journal.h"
#include <stdarg.h>
/* The services' kernel log lines ([sysvc] ...) on stdout. */
void klog(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); putchar('\n'); }

/* ---- OWNER storage: in-memory blobs (the H04 fixture) ------------------- */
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

/* ---- identities and sessions --------------------------------------------- */
struct actor { struct process *p; struct proc_thread *t; const char *name; uint32_t data; };
static struct actor alice, bob, admin, guest, interim, systemp;
#define ALICE_HOME "/Windows/Profiles/u000003ef"
#define BOB_HOME "/Windows/Profiles/u000003e9"
#define GUEST_HOME "/Windows/Profiles/u000001f5"
#define ADMIN_HOME "/Windows/Profiles/u000003e8"
#define ALICE_LOGS ALICE_HOME SYSVC_USER_LOGS
static void identity(struct actor *a,const char *name,uint32_t uid,unsigned count,uint32_t g0,uint32_t g1)
{
    a->t=make_process(proc_supervisor(),&a->p); a->name=name;
    /* 256 KiB of anonymous memory for service data (NDP v5 is 159432 bytes). */
    struct ciuki_mmap_args mapping={.size=sizeof(mapping),.length=256*1024,.prot=PROT_READ|PROT_WRITE,.flags=MAP_PRIVATE|MAP_ANONYMOUS,.fd=-1};
    a->data=(uint32_t)ua_mmap(a->p->memory,&mapping); CHECK(a->data>=CIUKI_MMAP_BASE && a->data<CIUKI_MMAP_LIMIT);
    struct ciuki_credential *c=&a->p->subject->credential;
    if(uid) { c->uid=uid; c->primary_gid=g0==544?545:g0; c->group_count=count; c->groups[0]=g0; c->groups[1]=count>1?g1:0; c->flags=1; }
}
/* An active session of this credential, with (path) or without a profile:
 * the session slot the kernel's SESSION_CREATE/bootstrap would hold. */
static void session(struct actor *a,unsigned slot,const char *path)
{
    struct security_session *s=&security_sessions[slot]; struct security_subject *subject=a->p->subject;
    CHECK(!s->state);
    subject->credential.session_id=100+slot;
    s->credential=subject->credential; s->state=CIUKI_SECURITY_SESSION_ACTIVE; s->refs=1; s->generation=1;
    s->profile=(struct ciuki_security_profile){.version=1,.size=112,.uid=subject->credential.uid};
    if(path) { s->profile.path_bytes=(uint32_t)strlen(path)+1; memcpy(s->profile.path,path,strlen(path)); }
    subject->session=s;
}
static void as(struct actor *a) { g_current=a->t->task; g_current->state=T_RUNNING; }

/* ---- kernel-side file access (SYSTEM) ----------------------------------- */
static void kernel_file(const char *path,const void *data,size_t n)
{
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
    int fd=vfs_open(&t,path,VFS_CREATE|VFS_WRITE|VFS_TRUNCATE,VFS_DENY_NONE,0); CHECK(fd>=0);
    size_t done; CHECK(!vfs_write(&t,fd,data,n,&done) && done==n); CHECK(!vfs_close(&t,fd));
    vfs_table_destroy(&t);
}
static int kernel_read(const char *path,void *out,size_t cap,size_t *n)
{
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2)); *n=0;
    int fd=vfs_open(&t,path,VFS_READ,VFS_DENY_NONE,0);
    if(fd<0) { vfs_table_destroy(&t); return fd; }
    int e=vfs_read(&t,fd,out,cap,n); CHECK(!vfs_close(&t,fd)); vfs_table_destroy(&t); return e;
}
static bool kernel_exists(const char *path)
{
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2)); struct fat_entry e;
    int r=vfs_stat(&t,path,&e); vfs_table_destroy(&t); return !r;
}
/* Inject only at the public storage seams, with the real FAT/VFS below them.
 * A torn verification write intentionally leaves a corrupt CMP for replay. */
static unsigned component_cut;
static int component_test_rewrite(const char *path,const char *text,size_t length,size_t keep)
{
    if (component_cut==1 && !strcmp(path,"/System/SFC.CMP")) return -ENOMEM;
    if (component_cut==2 && !strcmp(path,"/System/SFC.CMP")) {
        kernel_file("C:/System/SFC.CMP","torn",4); return -EIO;
    }
    return sysvc_system_rewrite(path,text,length,keep);
}
static int component_test_delete(struct vfs_table *t,const char *path)
{
    if (component_cut==3 && !strcmp(path,"C:/Programs/mines")) return -FS_EIO;
    return vfs_delete(t,path);
}

static struct owner_store *owners;
static struct policy_volume policy;
static void profile_record(unsigned index,uint32_t uid,const char *path)
{
    struct px_path r; vfs_lock(&vfs,0); CHECK(!px_resolve_locked(space,space->root,path,false,&r));
    struct owner_record *o=&owners->profiles[index]; memset(o,0,sizeof(*o));
    o->binding=(struct owner_binding){.uid=uid,.action=OWNER_CREATE,.volume=31,.key=100+index,.locator=100+index,.generation=1};
    memcpy(o->binding.path,path,strlen(path)+1); CHECK(!px_object_proof_locked(r.node,o->proof)); vfs_unlock(&vfs);
}
static void layout(void)
{
    const char *dirs[]={"/Windows","/Windows/Profiles",ALICE_HOME,BOB_HOME,GUEST_HOME,ADMIN_HOME,"/Program Files","/Program Files/pack",
        "/System","/System/Logs","/System/Security","/System/Security/pack","/Documents"};
    for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) { int e=make_dir(dirs[i]); CHECK(!e || e==-EEXIST); }
    const char boot[]="[boot] CiukiOS line 1\n[boot] line 2\n";
    kernel_file("C:/System/Logs/BOOT.LOG",boot,sizeof(boot)-1);
    kernel_file("C:/System/BOOT.CFG","safe=0 serial=1\n",16);
}
static void bind_policy(void)
{
    owners=calloc(1,sizeof(*owners)); CHECK(owners);
    struct owner_backend io={0,o_read,o_write,o_flush,o_barrier,o_manifest,o_tree,o_reserve,o_publish,o_release,
        o_intent,o_current,o_marker,o_import,o_occupied,o_verify};
    CHECK(!owner_open(owners,&io,sid,31,true));
    owners->profile_count=4; profile_record(0,501,GUEST_HOME); profile_record(1,1000,ADMIN_HOME);
    profile_record(2,1001,BOB_HOME); profile_record(3,1007,ALICE_HOME); owners->sequence++;
    CHECK(!policy_init(&policy,31,1,true,false,false,owners));
    vfs_lock(&vfs,0); CHECK(!policy_bind_locked(&vfs,2,&policy)); vfs_unlock(&vfs);
}

/* ---- call 99 through the production adapter ----------------------------- */
#define REC (USER + 2048)
static int32_t service(struct actor *a,uint32_t op,void *record,uint32_t size)
{
    as(a); CHECK(!ua_write(a->p->memory,REC,record,size));
    struct trap_frame tf={.eax=CIUKI_SYS_RECOVERY,.ebx=op,.ecx=REC,.edx=size}; int32_t r=0;
    CHECK(sysvc_syscall(a->p,a->p->subject,&tf,&r));
    CHECK(!ua_read(a->p->memory,record,REC,size));
    return r;
}
static int32_t save_boot(struct actor *a,const char *text)
{
    struct ciuki_boot_config r={.version=1,.size=sizeof(r),.action=CIUKI_BOOT_CONFIG_SET,.length=(uint32_t)strlen(text)};
    memcpy(r.text,text,r.length); return service(a,CIUKI_RECOVERY_BOOT_CONFIG,&r,sizeof(r));
}
static int32_t log_call(struct actor *a,uint32_t action,uint32_t scope,const char *name,uint32_t index,uint32_t offset,
                        const void *data,uint32_t bytes,uint32_t limit,struct ciuki_system_log *out)
{
    struct ciuki_system_log r={.version=1,.size=sizeof(r),.action=action,.scope=scope,.index=index,.offset=offset,
        .buffer=bytes?a->data:0,.bytes=bytes,.limit=limit};
    if(name) snprintf(r.name,sizeof(r.name),"%s",name);
    as(a); if(data && bytes) CHECK(!ua_write(a->p->memory,a->data,data,bytes));
    int32_t e=service(a,CIUKI_RECOVERY_LOG,&r,sizeof(r));
    if(out) *out=r;
    return e;
}
static int32_t log_read(struct actor *a,uint32_t scope,const char *name,char *out,uint32_t cap,uint32_t *total)
{
    struct ciuki_system_log r; int32_t e=log_call(a,CIUKI_SYSTEM_LOG_READ,scope,name,0,0,0,cap,0,&r);
    if(!e) { CHECK(r.bytes<=cap); CHECK(!ua_read(a->p->memory,out,a->data,r.bytes)); out[r.bytes]=0; if(total) *total=r.total; }
    return e;
}
static int32_t log_append(struct actor *a,uint32_t scope,const char *name,const char *text,uint32_t limit)
{ return log_call(a,CIUKI_SYSTEM_LOG_APPEND,scope,name,0,0,text,(uint32_t)strlen(text),limit,0); }
static int32_t sys_open_as(struct actor *a,const char *path,uint32_t flags)
{ as(a); CHECK(!ua_write(a->p->memory,USER,path,(uint32_t)strlen(path)+1)); return call(CIUKI_SYS_OPEN,USER,flags,0666,0,0); }
static void sys_close_as(struct actor *a,int32_t fd) { as(a); CHECK(!call(CIUKI_SYS_CLOSE,(uint32_t)fd,0,0,0,0)); }

static void test_boot_config(void)
{
    /* The sealed file refuses every direct writer, administrators included. */
    CHECK(sys_open_as(&admin,"/System/BOOT.CFG",O_RDWR)==-EACCES);
    int32_t fd=sys_open_as(&alice,"/System/BOOT.CFG",O_RDONLY); CHECK(fd>=0); sys_close_as(&alice,fd);
    CHECK(save_boot(&alice,"serial=0\n")==-EPERM && save_boot(&guest,"serial=0\n")==-EPERM);
    char text[256]; size_t n;
    CHECK(!kernel_read("C:/System/BOOT.CFG",text,sizeof(text),&n) && n==16 && !memcmp(text,"safe=0 serial=1\n",16));
    CHECK(!save_boot(&admin,"safe=0 serial=0 menu=1\n"));
    CHECK(!kernel_read("C:/System/BOOT.CFG",text,sizeof(text),&n) && n==23 && !memcmp(text,"safe=0 serial=0 menu=1\n",23));
    CHECK(!save_boot(&admin,"x\n"));
    CHECK(!kernel_read("C:/System/BOOT.CFG",text,sizeof(text),&n) && n==2 && !memcmp(text,"x\n",2));
    CHECK(save_boot(&admin,"bad\001byte")==-EINVAL);
    struct ciuki_boot_config r={.version=1,.size=sizeof(r),.action=CIUKI_BOOT_CONFIG_SET,.length=128};
    memset(r.text,'a',sizeof(r.text)); CHECK(service(&admin,CIUKI_RECOVERY_BOOT_CONFIG,&r,sizeof(r))==-EINVAL);
    r.length=4; r.version=2; CHECK(service(&admin,CIUKI_RECOVERY_BOOT_CONFIG,&r,sizeof(r))==-EINVAL);
    CHECK(!save_boot(&systemp,"safe=0 serial=1\n"));
    CHECK(!kernel_read("C:/System/BOOT.CFG",text,sizeof(text),&n) && n==16);
    puts("H16 boot configuration: sealed BOOT.CFG refuses direct writes (administrator included); the SYSTEM service saves it for administrators/SYSTEM only, validated text, standard user and Guest EPERM PASS");
}

static unsigned font_notifications;
void w32_fonts_changed(void) { font_notifications++; }
/* fx-sshfix round 3: SETTING POWER tells core/power.c (EVENTS.settings). */
static unsigned power_settings_saves;
void power_settings_changed(void) { power_settings_saves++; }
static int font_call(struct actor *a,unsigned action,const char *source,const char *leaf)
{
    struct ciuki_system_font r={.version=1,.size=sizeof(r),.action=action};
    if(source)snprintf(r.source,sizeof(r.source),"%s",source);
    if(leaf)snprintf(r.leaf,sizeof(r.leaf),"%s",leaf);
    return service(a,CIUKI_RECOVERY_FONT,&r,sizeof(r));
}
static void test_fonts(void)
{
    /* sfnt directory fixture; parser/rasterizer and registry tested separately. */
    uint8_t font[152]={0,1,0,0,0,8};
    static const char tags[][5]={"head","hhea","maxp","hmtx","cmap","glyf","loca","name"};
    for(unsigned i=0;i<8;i++) { memcpy(font+12+16*i,tags[i],4);font[12+16*i+11]=144+i;font[12+16*i+15]=1; }
    kernel_file("C:/System/SAMPLE.TTF",font,sizeof(font));
    for(unsigned action=1;action<=5;action++) {
        CHECK(font_call(&alice,action,"/System/SAMPLE.TTF","ADDED.TTF")==-EPERM);
        CHECK(font_call(&guest,action,"/System/SAMPLE.TTF","ADDED.TTF")==-EPERM);
    }
    CHECK(!font_call(&admin,CIUKI_SYSTEM_FONT_AUTHORIZE,NULL,NULL));
    CHECK(!font_call(&admin,CIUKI_SYSTEM_FONT_CHECK,"/System/SAMPLE.TTF",NULL));
    CHECK(!font_call(&admin,CIUKI_SYSTEM_FONT_INSTALL,"/System/SAMPLE.TTF","ADDED.TTF"));
    uint8_t got[152];size_t n=0;
    CHECK(!kernel_read("C:/WINDOWS/FONTS/ADDED.TTF",got,sizeof(got),&n) && n==sizeof(font) && !memcmp(got,font,n));
    CHECK(font_call(&admin,CIUKI_SYSTEM_FONT_INSTALL,"/System/SAMPLE.TTF","ADDED.TTF")==-EEXIST);
    CHECK(font_call(&admin,CIUKI_SYSTEM_FONT_REMOVE,NULL,"../System/SAMPLE.TTF")==-EINVAL);
    CHECK(font_call(&admin,CIUKI_SYSTEM_FONT_REMOVE,NULL,"C:/System/SAMPLE.TTF")==-EINVAL);
    CHECK(font_call(&admin,CIUKI_SYSTEM_FONT_INSTALL,"/System/BOOT.CFG","BAD.TTF")==-EINVAL);
    CHECK(!kernel_exists("C:/WINDOWS/FONTS/BAD.TTF"));
    CHECK(!font_call(&admin,CIUKI_SYSTEM_FONT_NOTIFY,NULL,NULL) && font_notifications==1);
    CHECK(!font_call(&admin,CIUKI_SYSTEM_FONT_REMOVE,NULL,"ADDED.TTF"));
    CHECK(!kernel_exists("C:/WINDOWS/FONTS/ADDED.TTF") && kernel_exists("C:/System/SAMPLE.TTF"));
    kernel_file("C:/System/Security/PRIVATE.TTF",font,sizeof(font));
    CHECK(font_call(&admin,CIUKI_SYSTEM_FONT_CHECK,"/System/Security/PRIVATE.TTF",NULL)==-EACCES);
    struct ciuki_system_font r={.version=1,.size=sizeof(r),.action=CIUKI_SYSTEM_FONT_NOTIFY,.reserved=1};
    CHECK(service(&admin,CIUKI_RECOVERY_FONT,&r,sizeof(r))==-EINVAL);
    r.reserved=0;memset(r.source,'x',sizeof(r.source));
    CHECK(service(&admin,CIUKI_RECOVERY_FONT,&r,sizeof(r))==-EINVAL);
    CHECK(font_notifications==1);
    puts("H16 Fonts: admin-only install/check/remove/notify, caller-source policy, exclusive copy, protected system paths and malformed requests PASS");
}

static void test_machine_logs(void)
{
    /* SYSTEM-only file: no direct read or enumeration for anyone. */
    CHECK(sys_open_as(&admin,"/System/Logs/BOOT.LOG",O_RDONLY)==-EACCES);
    CHECK(sys_open_as(&alice,"/System/Logs/BOOT.LOG",O_RDONLY)==-EACCES);
    char text[4096]; uint32_t total=0; struct ciuki_system_log r;
    CHECK(!log_read(&admin,CIUKI_SYSTEM_LOG_MACHINE,"BOOT.LOG",text,sizeof(text)-1,&total) && total==36 && strstr(text,"line 2"));
    CHECK(log_read(&alice,CIUKI_SYSTEM_LOG_MACHINE,"BOOT.LOG",text,sizeof(text)-1,&total)==-EPERM);
    CHECK(log_read(&guest,CIUKI_SYSTEM_LOG_MACHINE,"BOOT.LOG",text,sizeof(text)-1,&total)==-EPERM);
    CHECK(!log_read(&systemp,CIUKI_SYSTEM_LOG_MACHINE,"BOOT.LOG",text,sizeof(text)-1,&total));
    /* Offset paging and the size of a zero-byte read. */
    CHECK(!log_call(&admin,CIUKI_SYSTEM_LOG_READ,CIUKI_SYSTEM_LOG_MACHINE,"BOOT.LOG",0,15,0,6,0,&r) && r.bytes==6 && r.total==36);
    CHECK(!ua_read(admin.p->memory,text,admin.data,6) && !memcmp(text,"line 1",6));
    CHECK(!log_call(&admin,CIUKI_SYSTEM_LOG_READ,CIUKI_SYSTEM_LOG_MACHINE,"BOOT.LOG",0,0,0,0,0,&r) && !r.bytes && r.total==36);
    CHECK(log_read(&admin,CIUKI_SYSTEM_LOG_MACHINE,"NONE.LOG",text,16,&total)==-ENOENT);
    /* Names are 8.3 leaves (no traversal, no separators, no long names). */
    static const char *const bad[]={"../BOOT.CFG","Security/x","BOOT.LOGS","LONGNAME12.LOG","A B.LOG",".LOG","Users/u000003e8/../X.LOG","Users/u3e8/X.LOG",""};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) CHECK(log_read(&admin,CIUKI_SYSTEM_LOG_MACHINE,bad[i],text,16,&total)==-EINVAL);
    /* Administrators append the maintenance reports; nothing else. */
    CHECK(!log_append(&admin,CIUKI_SYSTEM_LOG_MACHINE,"SCANDISK.LOG","ScanDisk, drive C:, no errors\n",0));
    CHECK(!log_append(&admin,CIUKI_SYSTEM_LOG_MACHINE,"SFC.LOG","System File Checker: 9 checked\n",0));
    CHECK(log_append(&admin,CIUKI_SYSTEM_LOG_MACHINE,"BOOT.LOG","forged\n",0)==-EPERM);
    CHECK(log_append(&alice,CIUKI_SYSTEM_LOG_MACHINE,"SCANDISK.LOG","x\n",0)==-EPERM);
    CHECK(log_call(&admin,CIUKI_SYSTEM_LOG_REPLACE,CIUKI_SYSTEM_LOG_MACHINE,"SCANDISK.LOG",0,0,"x",1,0,0)==-EPERM);
    CHECK(!log_read(&admin,CIUKI_SYSTEM_LOG_MACHINE,"SCANDISK.LOG",text,sizeof(text)-1,&total) && !strcmp(text,"ScanDisk, drive C:, no errors\n"));
    /* LIST: the system logs, administrators only. */
    char names[8][48]; unsigned count=0;
    while(!log_call(&admin,CIUKI_SYSTEM_LOG_LIST,CIUKI_SYSTEM_LOG_MACHINE,0,count,0,0,0,0,&r)) { CHECK(count<8); memcpy(names[count++],r.name,48); }
    CHECK(count==3);
    bool boot=false,scan=false,sfc=false;
    for(unsigned i=0;i<count;i++) { boot|=!strcmp(names[i],"BOOT.LOG"); scan|=!strcmp(names[i],"SCANDISK.LOG"); sfc|=!strcmp(names[i],"SFC.LOG"); }
    CHECK(boot && scan && sfc);
    CHECK(log_call(&alice,CIUKI_SYSTEM_LOG_LIST,CIUKI_SYSTEM_LOG_MACHINE,0,0,0,0,0,0,&r)==-EPERM);
    CHECK(log_call(&guest,CIUKI_SYSTEM_LOG_LIST,CIUKI_SYSTEM_LOG_MACHINE,0,0,0,0,0,0,&r)==-EPERM);
    /* Malformed records. */
    struct ciuki_system_log bad_record={.version=1,.size=sizeof(bad_record),.action=9,.scope=1};
    CHECK(service(&admin,CIUKI_RECOVERY_LOG,&bad_record,sizeof(bad_record))==-EINVAL);
    bad_record.action=CIUKI_SYSTEM_LOG_READ; bad_record.scope=3; snprintf(bad_record.name,48,"BOOT.LOG");
    CHECK(service(&admin,CIUKI_RECOVERY_LOG,&bad_record,sizeof(bad_record))==-EINVAL);
    bad_record.scope=1; bad_record.bytes=CIUKI_SYSTEM_LOG_DATA_MAX+1; bad_record.buffer=admin.data;
    CHECK(service(&admin,CIUKI_RECOVERY_LOG,&bad_record,sizeof(bad_record))==-EINVAL);
    puts("H16 system logs: C:\\SYSTEM\\LOGS refuses every direct read; administrators/SYSTEM LIST and READ through the service (paging, 8.3 names), append only SCANDISK.LOG/SFC.LOG; standard user and Guest EPERM PASS");
}

static void test_user_logs(void)
{
    char text[8192]; uint32_t total=0; struct ciuki_system_log r;
    /* NetSurf's log is the user's own: <profile>\Local Settings\Application Data\CiukiOS\Logs. */
    CHECK(log_read(&alice,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG",text,64,&total)==-ENOENT);
    CHECK(log_call(&alice,CIUKI_SYSTEM_LOG_LIST,CIUKI_SYSTEM_LOG_USER,0,0,0,0,0,0,&r)==-ENOENT);
    const char *first="2026-10-28T10:00:00Z [netsurf] exit reason=quit\n", *second="2026-10-28T10:01:00Z [netsurf] fetch error\n";
    const uint32_t both=(uint32_t)(strlen(first)+strlen(second));
    CHECK(!log_append(&alice,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG",first,0));
    CHECK(!log_append(&alice,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG",second,0));
    size_t n; CHECK(!kernel_read("C:" ALICE_LOGS "/NETSURF.LOG",text,sizeof(text),&n) && n==both && strstr(text,"fetch error"));
    CHECK(!log_read(&alice,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG",text,sizeof(text)-1,&total) && total==both);
    /* The owner reads it directly as well; another user cannot; an administrator may (PROFILE rule). */
    int32_t fd=sys_open_as(&alice,ALICE_LOGS "/NETSURF.LOG",O_RDONLY); CHECK(fd>=0); sys_close_as(&alice,fd);
    CHECK(sys_open_as(&bob,ALICE_LOGS "/NETSURF.LOG",O_RDONLY)==-EACCES);
    fd=sys_open_as(&admin,ALICE_LOGS "/NETSURF.LOG",O_RDONLY); CHECK(fd>=0); sys_close_as(&admin,fd);
    /* Bob's USER scope is Bob's folder, never Alice's. */
    CHECK(log_read(&bob,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG",text,64,&total)==-ENOENT);
    CHECK(!log_append(&bob,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG","bob\n",0));
    CHECK(!log_read(&alice,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG",text,sizeof(text)-1,&total) && total==both);
    CHECK(kernel_exists("C:" BOB_HOME SYSVC_USER_LOGS "/NETSURF.LOG"));
    /* Crash reports: REPLACE of a slot; LIST of the user's logs. */
    CHECK(!log_call(&alice,CIUKI_SYSTEM_LOG_REPLACE,CIUKI_SYSTEM_LOG_USER,"CRASH0.TXT",0,0,"CiukiOS crash sequence=1\n",25,0,0));
    CHECK(!log_call(&alice,CIUKI_SYSTEM_LOG_REPLACE,CIUKI_SYSTEM_LOG_USER,"CRASH0.TXT",0,0,"CiukiOS crash sequence=2\n",25,0,&r) && r.total==25);
    CHECK(!log_call(&alice,CIUKI_SYSTEM_LOG_REPLACE,CIUKI_SYSTEM_LOG_USER,"WCRASH0.TXT",0,0,"CiukiOS crash sequence=1\n",25,0,0));
    CHECK(log_call(&alice,CIUKI_SYSTEM_LOG_REPLACE,CIUKI_SYSTEM_LOG_USER,"CRASH0.TXT",0,0,"x",1,7,0)==-EINVAL);
    unsigned count=0; bool netsurf=false,crash=false,wcrash=false;
    while(!log_call(&alice,CIUKI_SYSTEM_LOG_LIST,CIUKI_SYSTEM_LOG_USER,0,count,0,0,0,0,&r)) {
        count++; netsurf|=!strcmp(r.name,"NETSURF.LOG") && r.total==both; crash|=!strcmp(r.name,"CRASH0.TXT") && r.total==25; wcrash|=!strcmp(r.name,"WCRASH0.TXT");
    }
    CHECK(count==3 && netsurf && crash && wcrash);
    /* APPEND starts over past the limit (NETSURF.LOG's 64 KiB rule). */
    CHECK(!log_append(&alice,CIUKI_SYSTEM_LOG_USER,"LIMIT.LOG","0123456789",16));
    CHECK(!log_call(&alice,CIUKI_SYSTEM_LOG_APPEND,CIUKI_SYSTEM_LOG_USER,"LIMIT.LOG",0,0,"abcdefgh",8,16,&r) && r.total==8);
    CHECK(log_append(&alice,CIUKI_SYSTEM_LOG_USER,"LIMIT.LOG","0123456789abcdefgh",16)==-EFBIG);
    CHECK(log_append(&alice,CIUKI_SYSTEM_LOG_USER,"LIMIT.LOG","x",CIUKI_SYSTEM_LOG_LIMIT_MAX+1)==-EINVAL);
    /* Guest keeps its own logs in its own profile, Bob cannot read them. */
    CHECK(!log_append(&guest,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG","guest\n",0));
    CHECK(sys_open_as(&bob,GUEST_HOME SYSVC_USER_LOGS "/NETSURF.LOG",O_RDONLY)==-EACCES);
    /* SYSTEM work has no USER scope; a session without a profile that is not
     * an administrator gets none either. */
    CHECK(log_append(&systemp,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG","x\n",0)==-EINVAL);
    puts("H16 user logs: NetSurf and crash logs in <profile>\\Local Settings\\Application Data\\CiukiOS\\Logs written as the caller, owner/administrator readable, other users denied, per-user LIST/REPLACE, APPEND limit start-over PASS");

    /* The interim administrator session of a first boot has no profile: its
     * logs wait with the system logs (SYSTEM-owned) and show in MACHINE LIST. */
    CHECK(!log_append(&interim,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG","first start\n",0));
    CHECK(kernel_exists("C:/System/Logs/Users/u000003e8/NETSURF.LOG"));
    CHECK(sys_open_as(&interim,"/System/Logs/Users/u000003e8/NETSURF.LOG",O_RDONLY)==-EACCES);
    CHECK(!log_read(&interim,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG",text,sizeof(text)-1,&total) && !strcmp(text,"first start\n"));
    CHECK(!log_read(&admin,CIUKI_SYSTEM_LOG_MACHINE,"Users/u000003e8/NETSURF.LOG",text,sizeof(text)-1,&total) && total==12);
    bool held=false; count=0;
    while(!log_call(&admin,CIUKI_SYSTEM_LOG_LIST,CIUKI_SYSTEM_LOG_MACHINE,0,count,0,0,0,0,&r)) { count++; held|=!strcmp(r.name,"Users/u000003e8/NETSURF.LOG"); }
    CHECK(held && count==4);
    /* fx-ota ssh (second re-review): only that bootstrap session reaches the
     * SYSTEM-written hold folder. A sessionless administrator (the remote
     * shell's credential) has no USER scope; a profile-less administrator
     * session that is not the first boot's is refused. Fails on 858dba02b. */
    CHECK(log_append(&admin,CIUKI_SYSTEM_LOG_USER,"REMOTE.LOG","remote\n",0)==-EINVAL);
    CHECK(log_read(&admin,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG",text,sizeof(text)-1,&total)==-EINVAL);
    security_sessions[3].bootstrap=false;
    CHECK(log_append(&interim,CIUKI_SYSTEM_LOG_USER,"OTHER.LOG","not first boot\n",0)==-EACCES);
    CHECK(log_read(&interim,CIUKI_SYSTEM_LOG_USER,"NETSURF.LOG",text,sizeof(text)-1,&total)==-EACCES);
    security_sessions[3].bootstrap=true;
    CHECK(!kernel_exists("C:/System/Logs/Users/u000003e8/OTHER.LOG") && !kernel_exists("C:/System/Logs/Users/u000003e8/REMOTE.LOG"));
    puts("H16 profile-less administrator session: logs held in C:\\SYSTEM\\LOGS\\Users\\u000003e8 (SYSTEM-owned), listed with the system logs PASS");
    puts("fx-ota ssh H16 hold folder: first-boot bootstrap session only; sessionless administrator EINVAL, other profile-less session EACCES PASS");
}

/* ---- driver packs ---- */
static void test_driver_pack_files_suite(void);   /* fx-ndis round 11/12 */
static int32_t sys_unlink_as(struct actor *,const char *);
static int dev_present=1, dev_busy, dev_qualified;
bool ndis_package_busy(const struct pci_func *f) { CHECK(f==&snapshot_pci);return dev_busy!=0; }
/* fx-ndis round 32 (hot binding): the kernel reports a component busy only
 * while one is loading, entering or leaving an NDIS host (installed.c);
 * a loaded, running protocol is not busy. */
static int component_transition;
bool ndis_installed_components_busy(void) { return component_transition!=0; }
bool ndis_qualified_package(const uint8_t hash[32],const struct pci_func *f,const uint8_t seal[32])
{ (void)hash;(void)seal;CHECK(f==&snapshot_pci);return dev_qualified!=0; }
static const char *pack_cut_step;
static bool pack_cut_hit;
static unsigned pack_changed_during_stage;
int sysvc_pack_test_barrier(const char *step)
{
    if (!strcmp(step,"stage-verified")) {
        if (pack_changed_during_stage==1) dev_busy=1;
        if (pack_changed_during_stage==2) dev_present=0;
    }
    if (pack_cut_step && !strcmp(step,pack_cut_step)) pack_cut_hit=true;
    return pack_cut_hit ? -EIO : 0;
}
static int fake_present(void *ctx,const struct ndp_device *d) { (void)ctx; (void)d; return dev_present; }
static int fake_busy(void *ctx,const struct ndp_device *d) { (void)ctx; (void)d; return dev_busy; }
static int fake_qualified(void *ctx,const struct ndp_device *d,const uint8_t h[32],const uint8_t s[32]) { (void)ctx; (void)d; (void)h; (void)s; return dev_qualified; }
/* fx-ndis round 12 (lead decision 1): the mediated driver-host stop. */
static unsigned stop_calls; static int stop_result; static struct ndp_device stop_device;
static int fake_stop(void *ctx,const struct ndp_device *d) { (void)ctx; stop_calls++; stop_device=*d; return stop_result; }
static struct ndp_manifest *manifest;
static char sources[NDP_FILES][192];
static const char driver_bytes[]="MZ fake NT miniport image bytes for the package store";
static const char inf_bytes[]="[Version]\nSignature=\"$Windows NT$\"\nClass=Net\n";
/* fx-ndis round 15: the fixture's values (one DWORD, Speed) and declared
 * effects (zero or one) in the v9 tail, keeping the header; unsealed. */
static void set_values(uint8_t speed,int effect)
{
    struct ndp_build b={0};uint8_t v[4]={speed,0,0,0};
    CHECK(!ndp_build_put(&b,0,"adapter","Speed",NDP_DWORD,v,4));
    if(effect) {
        struct ndp_effect_view e={NDP_HKLM,NDP_REG_SET,0,1,"netdrv.inf","Values",{"Software\\Fixture","Name",NDP_STRING,2,(const uint8_t *)"x"}};
        CHECK(!ndp_build_effect(&b,&e));
    }
    CHECK(!ndp_build_finish_into(&b,manifest,NDP_MANIFEST_MAX));ndp_build_free(&b);
}
static void make_manifest(int enabled)
{
    memset(manifest,0,sizeof(*manifest)); memset(sources,0,sizeof(sources));
    /* A native v10 record (round 15, lead decision 3: the only format a new
     * installation takes; older installed records are planted by
     * plant_legacy). */
    manifest->language=0x0409; manifest->enabled=(uint32_t)enabled; manifest->file_count=2; manifest->binary=0;
    ndp_set_net_class(manifest);   /* fx-ndis round 27 (v10): a miniport package is Net */
    manifest->device=(struct ndp_device){0,3,0,0x10ec,0x8139,0x10ec,0x8139,0x10};
    strcpy(manifest->package,"netpkg"); strcpy(manifest->inf,"netdrv.inf"); strcpy(manifest->service,"netdrv");
    strcpy(manifest->name,"Fixture Fast Ethernet"); strcpy(manifest->provider,"Fixture"); strcpy(manifest->reason,enabled?NDP_QUALIFIED:NDP_DISABLED);
    strcpy(manifest->files[0].name,"netdrv.sys"); manifest->files[0].bytes=sizeof(driver_bytes)-1; sha256(driver_bytes,sizeof(driver_bytes)-1,manifest->files[0].hash);
    strcpy(manifest->files[1].name,"netdrv.inf"); manifest->files[1].bytes=sizeof(inf_bytes)-1; sha256(inf_bytes,sizeof(inf_bytes)-1,manifest->files[1].hash);
    set_values(100,0);
    strcpy(sources[0],"bin/netdrv.sys"); strcpy(sources[1],"netdrv.inf");
    ndp_seal(manifest);
}
static int install(struct actor *a,const char *root,char reason[160])
{
    as(a); struct pack_caller caller={.p=a->p,.s=a->p->subject,.root=root};
    struct sysvc_pack_ops ops={&caller,pack_open,fake_present,fake_busy,fake_qualified,fake_stop,0,pack_release_hosts};   /* round 33: the adapter's release */
    return sysvc_pack_install(a->p->subject,&ops,manifest,(const char (*)[192])sources,reason);
}
/* fx-ndis round 32 (agent H, F's decision 1): the devnode-level busy test. */
static int devnode_busy;static unsigned devnode_asked;static char devnode_asked_id[128];
static int fake_busy_devnode(void *ctx,const struct ndp_device *d,const char *id)
{ (void)ctx;(void)d;devnode_asked++;snprintf(devnode_asked_id,sizeof(devnode_asked_id),"%s",id);return devnode_busy; }
static int install_devnode(struct actor *a,const char *root,char reason[160])
{
    as(a); struct pack_caller caller={.p=a->p,.s=a->p->subject,.root=root};
    struct sysvc_pack_ops ops={&caller,pack_open,fake_present,fake_busy,fake_qualified,fake_stop,fake_busy_devnode,pack_release_hosts};
    return sysvc_pack_install(a->p->subject,&ops,manifest,(const char (*)[192])sources,reason);
}
static int uninstall(struct actor *a,char reason[160])
{
    as(a); struct pack_caller caller={.p=a->p,.s=a->p->subject,.root=""};
    struct sysvc_pack_ops ops={&caller,pack_open,fake_present,fake_busy,fake_qualified,fake_stop,0,pack_release_hosts};   /* round 33: the adapter's release */
    return sysvc_pack_remove(a->p->subject,&ops,&manifest->device,reason);
}
struct store_reader { struct vfs_table t; };
static int verify_read(void *ctx,const char *name,uint32_t offset,void *out,size_t cap,size_t *got)
{
    struct store_reader *r=ctx; char path[160]; snprintf(path,sizeof(path),"C:/System/drivers/netpkg/%s",name);
    int fd=vfs_open(&r->t,path,VFS_READ,VFS_DENY_NONE,0); if(fd<0) return -1;
    uint64_t at; int e=vfs_seek(&r->t,fd,offset,VFS_SEEK_SET,&at); if(!e) e=vfs_read(&r->t,fd,out,cap,got);
    CHECK(!vfs_close(&r->t,fd)); return e?-1:0;
}
static bool installed_valid(void)
{
    struct store_reader *r=calloc(1,sizeof(*r)); CHECK(r); CHECK(!vfs_table_init(&vfs,&r->t,2));
    bool ok=ndp_verify(manifest,&manifest->device,verify_read,r)!=0;
    vfs_table_destroy(&r->t); free(r); return ok;
}
/* fx-ndis round 15: an installed v1-v7 package as an older CiukiOS wrote
 * it (a new installation takes only v9): the fixture installed, then its
 * manifest.ndp and registry.ndp replaced by that version's file images. */
static void plant_legacy(uint32_t version,const char *root,char reason[160])
{
    CHECK(!install(&admin,root,reason));
    struct ndp_manifest_v7 *l=malloc(sizeof(*l));CHECK(l);ndp_test_legacy_image(l,manifest,version);
    char path[192];snprintf(path,sizeof(path),"C:/System/drivers/%s/manifest.ndp",manifest->package);
    kernel_file(path,l,l->size);
    size_t head=l->parameter_count<NDP_LEGACY_PARAMS?l->parameter_count:NDP_LEGACY_PARAMS,tail=l->parameter_count-head;
    uint8_t *registry=malloc((head+tail)*sizeof(struct ndp_parameter)+1);CHECK(registry);
    memcpy(registry,l->parameters,head*sizeof(struct ndp_parameter));
    memcpy(registry+head*sizeof(struct ndp_parameter),l->extra_parameters,tail*sizeof(struct ndp_parameter));
    snprintf(path,sizeof(path),"C:/System/drivers/%s/registry.ndp",manifest->package);
    kernel_file(path,registry,(head+tail)*sizeof(struct ndp_parameter));
    free(registry);free(l);
}
/* A manifest.ndp image of any version reads and converts. */
static bool installed_loads(const void *image,size_t bytes)
{
    size_t cap=bytes<NDP_V7_BYTES?NDP_V7_BYTES:bytes;uint8_t *raw=calloc(1,cap);CHECK(raw);memcpy(raw,image,bytes);
    size_t n=ndp_upgrade_bytes(raw,bytes,cap);struct ndp_manifest *m=n?malloc(n):NULL;
    bool ok=m && ndp_upgrade(raw,bytes,cap,m,n);free(m);free(raw);return ok;
}
static void test_driver_packs(void)
{
    manifest=calloc(1,NDP_MANIFEST_MAX); CHECK(manifest); char reason[160];   /* round 14: room for a v8 record */
    { int made=make_dir("/Program Files/pack/bin"); CHECK(!made || made==-EEXIST); }
    kernel_file("C:/Program Files/pack/bin/netdrv.sys",driver_bytes,sizeof(driver_bytes)-1);
    kernel_file("C:/Program Files/pack/netdrv.inf",inf_bytes,sizeof(inf_bytes)-1);
    make_manifest(0);
    /* Standard user and Guest: refused before anything is read or written. */
    CHECK(install(&alice,"/Program Files/pack",reason)==-EPERM && strstr(reason,"administrator"));
    CHECK(install(&guest,"/Program Files/pack",reason)==-EPERM);
    CHECK(!kernel_exists("C:/System/drivers"));
    /* A sealed v2 preview describes effects but cannot publish them without
     * the live broker participant. It cannot silently install only HKR. */
    set_values(100,1);
    ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest) && manifest->effect_count==1);
    CHECK(install(&admin,"/Program Files/pack",reason)==-EOPNOTSUPP && strstr(reason,"participant"));
    CHECK(install(&alice,"/Program Files/pack",reason)==-EPERM);
    CHECK(!kernel_exists("C:/System/drivers"));
    make_manifest(0);
    /* Administrator: staged, every byte verified, renamed into the sealed store. */
    CHECK(!install(&admin,"/Program Files/pack",reason) && !strcmp(reason,NDP_DISABLED));
    CHECK(kernel_exists("C:/System/drivers/netpkg/manifest.ndp") && kernel_exists("C:/System/drivers/netpkg/registry.ndp"));
    CHECK(!kernel_exists("C:/System/drivers/netpkg.stage") && !kernel_exists("C:/System/drivers/netpkg/transaction.ndp"));
    CHECK(installed_valid());
    /* The store stays sealed to the administrator's own file routes. */
    CHECK(sys_open_as(&admin,"/System/drivers/netpkg/evil.sys",O_CREAT|O_RDWR)==-EACCES);
    CHECK(sys_open_as(&admin,"/System/drivers/netpkg/netdrv.sys",O_RDWR)==-EACCES);
    int32_t fd=sys_open_as(&alice,"/System/drivers/netpkg/netdrv.sys",O_RDONLY); CHECK(fd>=0); sys_close_as(&alice,fd);
    dev_busy=1; CHECK(install(&admin,"/Program Files/pack",reason)==-EBUSY && installed_valid()); dev_busy=0;
    CHECK(!install(&admin,"/Program Files/pack",reason) && strstr(reason,"Driver updated") && installed_valid());
    CHECK(!kernel_exists("C:/System/drivers/netpkg.remove"));
    /* Removal: administrators only, once the host is stopped. */
    CHECK(uninstall(&alice,reason)==-EPERM && kernel_exists("C:/System/drivers/netpkg/manifest.ndp"));
    dev_present=0; CHECK(uninstall(&admin,reason)==-EBUSY && strstr(reason,"Device changed")); dev_present=1;
    CHECK(!uninstall(&admin,reason) && strstr(reason,"Driver package removed") && !kernel_exists("C:/System/drivers/netpkg"));
    CHECK(uninstall(&admin,reason)==-ENOENT && strstr(reason,"No removable package"));
    puts("H16 driver packs: standard user/Guest EPERM, administrator install verified byte for byte into the sealed store, direct writes refused, active replacement refused, disabled update verified, removal checked PASS");

    /* The package folder is read as the caller: a folder the administrator
     * cannot read (SYSTEM-only) is never carried into the store by SYSTEM. */
    kernel_file("C:/System/Security/pack/netdrv.inf",inf_bytes,sizeof(inf_bytes)-1);
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2)); CHECK(!vfs_mkdir(&t,"C:/System/Security/pack/bin",0)); vfs_table_destroy(&t);
    kernel_file("C:/System/Security/pack/bin/netdrv.sys",driver_bytes,sizeof(driver_bytes)-1);
    CHECK(install(&admin,"/System/Security/pack",reason)==-EACCES && strstr(reason,"rolled back"));
    CHECK(!kernel_exists("C:/System/drivers/netpkg") && !kernel_exists("C:/System/drivers/netpkg.stage"));
    CHECK(!install(&systemp,"/System/Security/pack",reason)); /* SYSTEM itself may */
    CHECK(!uninstall(&systemp,reason));
    /* A file that does not match the sealed manifest. */
    const char tampered[]="MZ fake NT miniport image bytes for the package stor!";
    kernel_file("C:/Program Files/pack/bin/netdrv.sys",tampered,sizeof(tampered)-1);
    CHECK(install(&admin,"/Program Files/pack",reason)==-EILSEQ && strstr(reason,"does not match"));
    CHECK(!kernel_exists("C:/System/drivers/netpkg") && !kernel_exists("C:/System/drivers/netpkg.stage"));
    kernel_file("C:/Program Files/pack/bin/netdrv.sys",driver_bytes,sizeof(driver_bytes)-1);
    /* A modified plan (the seal no longer matches) or an unsafe source path. */
    manifest->files[0].bytes++; CHECK(install(&admin,"/Program Files/pack",reason)==-EINVAL); manifest->files[0].bytes--;
    strcpy(sources[1],"../netdrv.inf"); CHECK(install(&admin,"/Program Files/pack",reason)==-EINVAL && strstr(reason,"Unsafe")); strcpy(sources[1],"netdrv.inf");
    /* A qualified (enabled) package needs the qualification and an idle host. */
    make_manifest(1);
    CHECK(install(&admin,"/Program Files/pack",reason)==-EBUSY && strstr(reason,"Device eligibility"));
    dev_qualified=1; dev_busy=1; CHECK(install(&admin,"/Program Files/pack",reason)==-EBUSY);
    dev_busy=0; CHECK(!install(&admin,"/Program Files/pack",reason) && !strcmp(reason,NDP_QUALIFIED) && installed_valid());
    dev_busy=1; CHECK(uninstall(&admin,reason)==-EBUSY && strstr(reason,"host stop") && kernel_exists("C:/System/drivers/netpkg/manifest.ndp"));
    dev_busy=0;
    /* An interrupted removal (remove.ndp written, manifest.ndp gone) is never
     * loaded again and is finished by the next request. */
    CHECK(!vfs_table_init(&vfs,&t,2));
    int out=vfs_open(&t,"C:/System/drivers/netpkg/remove.ndp",VFS_CREATE|VFS_WRITE,VFS_DENY_ALL,0); CHECK(out>=0);
    size_t done; CHECK(!vfs_write(&t,out,manifest,manifest->size,&done) && done==manifest->size); CHECK(!vfs_close(&t,out));
    CHECK(!vfs_delete(&t,"C:/System/drivers/netpkg/manifest.ndp")); vfs_table_destroy(&t);
    CHECK(!install(&admin,"/Program Files/pack",reason) && installed_valid()); /* finishes the removal, then installs */
    CHECK(!vfs_table_init(&vfs,&t,2));
    out=vfs_open(&t,"C:/System/drivers/netpkg/remove.ndp",VFS_CREATE|VFS_WRITE,VFS_DENY_ALL,0); CHECK(out>=0);
    CHECK(!vfs_write(&t,out,manifest,manifest->size,&done)); CHECK(!vfs_close(&t,out));
    CHECK(!vfs_delete(&t,"C:/System/drivers/netpkg/manifest.ndp")); vfs_table_destroy(&t);
    CHECK(!uninstall(&admin,reason) && !strcmp(reason,"Driver package removed.") && !kernel_exists("C:/System/drivers/netpkg"));
    /* An empty folder an interrupted removal left is reused; a foreign file is kept. */
    CHECK(!vfs_table_init(&vfs,&t,2)); CHECK(!vfs_mkdir(&t,"C:/System/drivers/netpkg",0)); vfs_table_destroy(&t);
    CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(!uninstall(&admin,reason));
    CHECK(!vfs_table_init(&vfs,&t,2)); CHECK(!vfs_mkdir(&t,"C:/System/drivers/netpkg",0)); vfs_table_destroy(&t);
    kernel_file("C:/System/drivers/netpkg/foreign.dat","x",1);
    CHECK(install(&admin,"/Program Files/pack",reason)==-EEXIST && kernel_exists("C:/System/drivers/netpkg/foreign.dat"));
    puts("H16 driver packs: caller-read sources (SYSTEM-only folder refused to the administrator), tampered file and modified plan refused with rollback, qualified host busy checks, interrupted removal finished, leftover folders PASS");

    /* The call-99 record through the adapter: validation, administrator check
     * before the device observation (no NIC in this fixture: EBUSY). */
    struct ciuki_driver_pack_job job={.version=1,.size=sizeof(job),.action=CIUKI_DRIVER_PACK_INSTALL,.manifest=alice.data,
        .manifest_bytes=0,.sources=0,.source_bytes=2*192};
    strcpy(job.root,"/Program Files/pack"); make_manifest(0);
    job.manifest_bytes=manifest->size;job.sources=alice.data+manifest->size;
    as(&alice); CHECK(!ua_write(alice.p->memory,alice.data,manifest,manifest->size) && !ua_write(alice.p->memory,alice.data+manifest->size,sources,2*192));
    CHECK(service(&alice,CIUKI_RECOVERY_DRIVER_PACK,&job,sizeof(job))==-EPERM && strstr(job.reason,"administrator"));
    job.manifest=admin.data; job.sources=admin.data+manifest->size;
    as(&admin); CHECK(!ua_write(admin.p->memory,admin.data,manifest,manifest->size) && !ua_write(admin.p->memory,admin.data+manifest->size,sources,2*192));
    memset(job.reason,0,sizeof(job.reason));
    CHECK(service(&admin,CIUKI_RECOVERY_DRIVER_PACK,&job,sizeof(job))==-EBUSY && strstr(job.reason,"Device changed"));
    /* fx-ndis round 15 (lead decision 3): a new installation takes only the
     * current format: a v1 image, and a converted (origin) record, are
     * refused before the device is even looked at. */
    {
        struct ndp_manifest_v7 *legacy=malloc(sizeof(*legacy));CHECK(legacy);ndp_test_legacy_image(legacy,manifest,1);
        job.sources=admin.data+NDP_V1_BYTES;
        CHECK(!ua_write(admin.p->memory,admin.data,legacy,NDP_V1_BYTES) && !ua_write(admin.p->memory,job.sources,sources,2*192));
        job.manifest_bytes=NDP_V1_BYTES;memset(job.reason,0,sizeof(job.reason));
        CHECK(service(&admin,CIUKI_RECOVERY_DRIVER_PACK,&job,sizeof(job))==-EINVAL && !strstr(job.reason,"Device changed"));
        struct ndp_manifest *converted=ndp_test_legacy(manifest,7);CHECK(converted && converted->origin.version==7);
        job.sources=admin.data+converted->size;job.manifest_bytes=converted->size;
        CHECK(!ua_write(admin.p->memory,admin.data,converted,converted->size) && !ua_write(admin.p->memory,job.sources,sources,2*192));
        CHECK(service(&admin,CIUKI_RECOVERY_DRIVER_PACK,&job,sizeof(job))==-EINVAL);
        free(converted);free(legacy);
    }
    /* The transport extent must agree with the sealed record. */
    job.sources=admin.data+manifest->size+4;
    CHECK(!ua_write(admin.p->memory,admin.data,manifest,manifest->size) && !ua_write(admin.p->memory,job.sources,sources,2*192));
    job.manifest_bytes=manifest->size+4;
    CHECK(service(&admin,CIUKI_RECOVERY_DRIVER_PACK,&job,sizeof(job))==-EINVAL);
    job.manifest_bytes=manifest->size+1;
    CHECK(service(&admin,CIUKI_RECOVERY_DRIVER_PACK,&job,sizeof(job))==-EINVAL);
    make_manifest(0);job.manifest_bytes=manifest->size;job.sources=admin.data+manifest->size;
    CHECK(!ua_write(admin.p->memory,admin.data,manifest,manifest->size) && !ua_write(admin.p->memory,job.sources,sources,2*192));
    job.source_bytes=3*192; CHECK(service(&admin,CIUKI_RECOVERY_DRIVER_PACK,&job,sizeof(job))==-EINVAL);
    job.source_bytes=2*192; job.root[0]='x'; CHECK(service(&admin,CIUKI_RECOVERY_DRIVER_PACK,&job,sizeof(job))==-EINVAL);
    struct ciuki_driver_pack_job remove={.version=1,.size=sizeof(remove),.action=CIUKI_DRIVER_PACK_REMOVE,.bus=0,.slot=3,.vendor=0x10ec,.device=0x8139,
        .sub_vendor=0x10ec,.sub_device=0x8139,.revision=0x10};
    CHECK(service(&guest,CIUKI_RECOVERY_DRIVER_PACK,&remove,sizeof(remove))==-EPERM);
    CHECK(service(&admin,CIUKI_RECOVERY_DRIVER_PACK,&remove,sizeof(remove))==-ENOENT && strstr(remove.reason,"No removable"));
    remove.manifest=admin.data; CHECK(service(&admin,CIUKI_RECOVERY_DRIVER_PACK,&remove,sizeof(remove))==-EINVAL);
    CHECK(!vfs_table_init(&vfs,&t,2));
    CHECK(!vfs_delete(&t,"C:/System/drivers/netpkg/foreign.dat"));
    CHECK(!vfs_rmdir(&t,"C:/System/drivers/netpkg"));vfs_table_destroy(&t);
    /* New immutable BEGIN/COMMIT transaction, on the real FAT/VFS. A cut
     * makes recovery I/O unavailable for the rest of that request; reopening
     * the SYSTEM store then replays exactly the durable namespace state. */
    const char *steps[]={"stage-verified","begin-prepared","begin-durable","previous-detached",
        "next-published","apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    struct ndp_manifest *observed=calloc(1,NDP_MANIFEST_MAX); CHECK(observed);
    unsigned replay_cases=0;
    /* Reader/writer exclusion uses actual VFS share modes, not a process-local
     * Boolean: another SYSTEM table cannot mutate this package meanwhile. */
    make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(!vfs_table_init(&vfs,&t,2));
    int catalog=vfs_open(&t,"C:/System/drivers/_ndp.lock",VFS_READ,VFS_DENY_WRITE,0);CHECK(catalog>=0);
    CHECK(install(&admin,"/Program Files/pack",reason)<0 && installed_valid());
    CHECK(uninstall(&admin,reason)<0 && installed_valid());
    CHECK(!vfs_close(&t,catalog));vfs_table_destroy(&t);CHECK(!uninstall(&admin,reason));
    for(unsigned changed=1;changed<=2;changed++) {
        make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason));
        pack_changed_during_stage=changed;
        CHECK(install(&admin,"/Program Files/pack",reason)==-EBUSY && strstr(reason,"during staging"));
        CHECK(installed_valid() && !kernel_exists("C:/System/drivers/_ndp.transaction"));
        pack_changed_during_stage=0;dev_busy=0;dev_present=1;
        CHECK(!uninstall(&admin,reason));
    }
    for(unsigned renamed=0;renamed<2;renamed++) for(unsigned step=0;step<sizeof(steps)/sizeof(steps[0]);step++) {
        make_manifest(0); strcpy(manifest->name,"Previous package"); ndp_seal(manifest);
        CHECK(!install(&admin,"/Program Files/pack",reason));
        strcpy(manifest->name,"Replacement package"); set_values(101,0);
        if(renamed) strcpy(manifest->package,"replacement");
        ndp_seal(manifest); pack_cut_step=steps[step];pack_cut_hit=false;
        CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason));
        CHECK(!sysvc_pack_recover(reason)); /* a second simulated boot is inert */
        bool committed=step>=6;
        const char *selected=committed && renamed?"replacement":"netpkg";
        char installed_path[128]; snprintf(installed_path,sizeof(installed_path),"C:/System/drivers/%s/manifest.ndp",selected);
        size_t count=0; CHECK(!kernel_read(installed_path,observed,NDP_MANIFEST_MAX,&count) && count==observed->size);
        CHECK(ndp_manifest_valid(observed));
        CHECK(!strcmp(observed->name,committed?"Replacement package":"Previous package"));
        CHECK(ndp_value_ref(observed,0)->data[0]==(committed?101:100));
        CHECK(!kernel_exists("C:/System/drivers/_ndp.transaction"));
        CHECK(!kernel_exists("C:/System/drivers/netpkg.remove") && !kernel_exists("C:/System/drivers/netpkg.stage"));
        CHECK(!kernel_exists("C:/System/drivers/replacement.stage"));
        CHECK(!uninstall(&admin,reason)); replay_cases++;
    }
    for(unsigned step=0;step<sizeof(steps)/sizeof(steps[0]);step++) {
        if(!strcmp(steps[step],"stage-verified") || !strcmp(steps[step],"next-published")) continue;
        make_manifest(0); CHECK(!install(&admin,"/Program Files/pack",reason));
        pack_cut_step=steps[step];pack_cut_hit=false;
        CHECK(uninstall(&admin,reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        bool committed=step>=6;
        CHECK(kernel_exists("C:/System/drivers/netpkg/manifest.ndp")==!committed);
        CHECK(!kernel_exists("C:/System/drivers/_ndp.transaction") && !kernel_exists("C:/System/drivers/netpkg.remove"));
        if(!committed) CHECK(!uninstall(&admin,reason));
        replay_cases++;
    }
    for(unsigned step=0;step<sizeof(steps)/sizeof(steps[0]);step++) {
        if(!strcmp(steps[step],"previous-detached")) continue;
        make_manifest(0);pack_cut_step=steps[step];pack_cut_hit=false;
        CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        CHECK(kernel_exists("C:/System/drivers/netpkg/manifest.ndp")== (step>=6));
        CHECK(!kernel_exists("C:/System/drivers/_ndp.transaction") && !kernel_exists("C:/System/drivers/netpkg.stage"));
        if(step>=6) CHECK(!uninstall(&admin,reason));
        replay_cases++;
    }
    /* Corrupt committed metadata never licenses deletion or an invented
     * rollback. Restore the exact saved record, then finish the same replay. */
    for(unsigned commit=0;commit<2;commit++) {
        make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason));
        strcpy(manifest->name,"Corruption fixture replacement");ndp_seal(manifest);
        pack_cut_step=commit?"commit-durable":"begin-durable";pack_cut_hit=false;
        CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        const char *record=commit?"C:/System/drivers/_ndp.transaction/commit.ndp":"C:/System/drivers/_ndp.transaction/begin.ndp";
        uint8_t saved[512],bad[512];size_t n=0;CHECK(!kernel_read(record,saved,sizeof(saved),&n) && n && n<=sizeof(saved));
        memcpy(bad,saved,n);bad[n-1]^=1;kernel_file(record,bad,n);
        CHECK(sysvc_pack_recover(reason)==-EILSEQ && kernel_exists("C:/System/drivers/_ndp.transaction"));
        kernel_file(record,bad,n-1);CHECK(sysvc_pack_recover(reason)==-EINVAL);
        kernel_file(record,saved,n);CHECK(!sysvc_pack_recover(reason));
        CHECK(!kernel_read("C:/System/drivers/netpkg/manifest.ndp",observed,NDP_MANIFEST_MAX,&n));
        CHECK(!strcmp(observed->name,commit?"Corruption fixture replacement":"Fixture Fast Ethernet"));
        CHECK(!uninstall(&admin,reason));replay_cases+=2;
    }
    make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason));
    strcpy(manifest->name,"Verified replacement");ndp_seal(manifest);
    pack_cut_step="commit-durable";pack_cut_hit=false;
    CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
    pack_cut_step=NULL;pack_cut_hit=false;
    kernel_file("C:/System/drivers/netpkg/netdrv.sys","corrupt",7);
    CHECK(sysvc_pack_recover(reason)==-EILSEQ && kernel_exists("C:/System/drivers/netpkg.remove/manifest.ndp"));
    kernel_file("C:/System/drivers/netpkg/netdrv.sys",driver_bytes,sizeof(driver_bytes)-1);
    kernel_file("C:/System/drivers/netpkg.remove/foreign.dat","foreign",7);
    CHECK(sysvc_pack_recover(reason)<0 && kernel_exists("C:/System/drivers/netpkg.remove/foreign.dat"));
    /* Replay after manifest deletion/partial cleanup uses the immutable old
     * inventory, preserving an unlisted occupant rather than deleting it. */
    CHECK(!vfs_table_init(&vfs,&t,2));CHECK(!vfs_delete(&t,"C:/System/drivers/netpkg.remove/foreign.dat"));vfs_table_destroy(&t);
    CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
    CHECK(!uninstall(&admin,reason));replay_cases+=2;
    make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason));
    strcpy(manifest->name,"Uncommitted replacement");ndp_seal(manifest);
    pack_cut_step="next-published";pack_cut_hit=false;
    CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
    pack_cut_step="recovered-rollback";pack_cut_hit=false;
    CHECK(sysvc_pack_recover(reason)==-EIO && pack_cut_hit);
    pack_cut_step=NULL;pack_cut_hit=false;
    CHECK(!sysvc_pack_recover(reason));
    size_t n=0;CHECK(!kernel_read("C:/System/drivers/netpkg/manifest.ndp",observed,NDP_MANIFEST_MAX,&n));
    CHECK(!strcmp(observed->name,"Fixture Fast Ethernet"));CHECK(!uninstall(&admin,reason));replay_cases++;
    /* The historical v1 layout is still readable inside the real publication
     * journal. A v2 replacement rolled back after BEGIN restores that exact
     * short manifest; a committed replacement then advances the schema. */
    make_manifest(0);plant_legacy(1,"/Program Files/pack",reason);
    CHECK(!kernel_read("C:/System/drivers/netpkg/manifest.ndp",observed,NDP_MANIFEST_MAX,&n) && n==NDP_V1_BYTES);
    make_manifest(0);strcpy(manifest->name,"V2 replacement");ndp_seal(manifest);
    pack_cut_step="next-published";pack_cut_hit=false;
    CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
    pack_cut_step=NULL;pack_cut_hit=false;CHECK(!sysvc_pack_recover(reason));
    memset(observed,0,sizeof(*observed));
    CHECK(!kernel_read("C:/System/drivers/netpkg/manifest.ndp",observed,NDP_MANIFEST_MAX,&n) && n==NDP_V1_BYTES);
    CHECK(observed->version==1 && installed_loads(observed,n));
    CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(!kernel_read("C:/System/drivers/netpkg/manifest.ndp",observed,NDP_MANIFEST_MAX,&n) && n==observed->size);
    CHECK(observed->version==NDP_VERSION && ndp_manifest_valid(observed) && !strcmp(observed->name,"V2 replacement"));CHECK(!uninstall(&admin,reason));replay_cases+=2;
    /* fx-ndis round 30 (Intel ANS stage (b)): components installed without a device. A protocol and a
     * virtual-miniport package (the all-zero device, each of its own kind and component ID) coexist with
     * each other and with the adapter's package; installing one again replaces only it. */
    {
        CHECK(!install(&admin,"/Program Files/pack",reason));                         /* the adapter's package */
        static const char *const names[2]={"ansp-iansprotocol","ansm-iansminiport"},*const ids[2]={"iANSProtocol","iANSMiniport"};
        for(unsigned k=0;k<2;k++) {
            make_manifest(0);memset(&manifest->device,0,sizeof(manifest->device));
            manifest->tail.kind=k?NDP_KIND_VIRTUAL:NDP_KIND_PROTOCOL;
            strcpy(manifest->package,names[k]);strcpy(manifest->hardware_id,ids[k]);strcpy(manifest->service,ids[k]);
            if(!k) {
                memset(manifest->class_name,0,sizeof(manifest->class_name));memset(manifest->class_guid,0,sizeof(manifest->class_guid));
                strcpy(manifest->class_name,NDP_NETTRANS_CLASS);strcpy(manifest->class_guid,NDP_NETTRANS_CLASS_GUID);
            }
            ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest));
            int e=install(&admin,"/Program Files/pack",reason);
            if(e) printf("component %s: %d %s\n",names[k],e,reason);
            CHECK(!e);
            char path[96];snprintf(path,sizeof(path),"C:/System/drivers/%s/manifest.ndp",names[k]);CHECK(kernel_exists(path));
        }
        CHECK(kernel_exists("C:/System/drivers/netpkg/manifest.ndp") && kernel_exists("C:/System/drivers/ansp-iansprotocol/manifest.ndp"));
        /* The protocol again: replaces the protocol package only. */
        make_manifest(0);memset(&manifest->device,0,sizeof(manifest->device));manifest->tail.kind=NDP_KIND_PROTOCOL;
        strcpy(manifest->package,"ansp-iansprotocol");strcpy(manifest->hardware_id,"iANSProtocol");strcpy(manifest->service,"iANSProtocol");
        memset(manifest->class_name,0,sizeof(manifest->class_name));memset(manifest->class_guid,0,sizeof(manifest->class_guid));
        strcpy(manifest->class_name,NDP_NETTRANS_CLASS);strcpy(manifest->class_guid,NDP_NETTRANS_CLASS_GUID);
        strcpy(manifest->name,"ANS Protocol v2");ndp_seal(manifest);
        CHECK(!install(&admin,"/Program Files/pack",reason));
        CHECK(!kernel_read("C:/System/drivers/ansp-iansprotocol/manifest.ndp",observed,NDP_MANIFEST_MAX,&n) && !strcmp(observed->name,"ANS Protocol v2"));
        CHECK(kernel_exists("C:/System/drivers/ansm-iansminiport/manifest.ndp") && kernel_exists("C:/System/drivers/netpkg/manifest.ndp"));
        make_manifest(0);CHECK(!uninstall(&admin,reason));
        puts("H16 round 30 components: protocol and virtual-miniport packages without a device beside the adapter's, replaced by kind and component ID PASS");
    }
    /* fx-ndis round 11/12 destination files: their own runner (round 12
     * decision 4, test_driver_pack_files.py, test_driver_pack_files_suite). */
    free(observed);free(manifest); manifest=0;
    printf("H16 driver pack transactions: %u durable cut/reopen/repeated-recovery cases, same-name and renamed updates, removal, exact previous/new values PASS\n",replay_cases);
    puts("H16 driver pack record: adapter validation, administrator check first (standard user/Guest EPERM), device observation, reason returned PASS");
}


/* fx-ndis round 11 (lead decision 5): INF-named destination files (CopyFiles
 * to DIRIDs 11/12, DelFiles of DIRID 10) through the real SYSTEM transaction
 * and FAT/VFS: install, update, removal restoring originals, a durable cut at
 * every boundary with repeated recovery, an in-use target replaced at the
 * next restart (or dropped when the package is removed first), NO_OVERWRITE
 * keeping a target the package then does not own, and a destination the
 * administrator may not write refused with complete rollback. */
extern void sysvc_pack_test_reboot(void);
static const char helper_new[]="MZ helper version two", helper_old[]="old helper bytes", typhoon[]="3Com runtime image";
#define DEST_HELPER "C:/Windows/SYSTEM/Prounstl.exe"
#define DEST_DRIVER "C:/Windows/SYSTEM32/DRIVERS/netdrv.sys"
#define DEST_RUNTIME "C:/Windows/SYSTEM32/DRIVERS/EL99XRUN.OUT"
#define DEST_HELP "C:/Windows/old.hlp"
static const char *dest_helper=helper_new; /* round 12: the helper an update installs */
static void make_dest_manifest(uint32_t helper_flags)
{
    make_manifest(0);
    manifest->file_count=4;
    strcpy(manifest->files[2].name,"Prounstl.exe");manifest->files[2].bytes=(uint32_t)strlen(dest_helper);
    sha256(dest_helper,strlen(dest_helper),manifest->files[2].hash);
    strcpy(manifest->files[3].name,"EL99XRUN.OUT");manifest->files[3].bytes=sizeof(typhoon)-1;
    sha256(typhoon,sizeof(typhoon)-1,manifest->files[3].hash);
    strcpy(sources[2],"Prounstl.exe");strcpy(sources[3],"EL99XRUN.OUT");
    manifest->destinations[0].dirid=12;
    manifest->destinations[2].dirid=11;manifest->destinations[2].flags=helper_flags;
    manifest->destinations[3].dirid=12;
    manifest->delete_count=1;manifest->deletes[0].dirid=10;strcpy(manifest->deletes[0].name,"old.hlp");
    ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest) && ndp_manifest_file_effects(manifest));
}
static bool same_file(const char *path,const void *data,size_t n)
{ uint8_t buf[256];size_t got=0;return !kernel_read(path,buf,sizeof(buf),&got) && got==n && !memcmp(buf,data,n); }
static bool dest_original(void)
{
    return same_file(DEST_HELPER,helper_old,sizeof(helper_old)-1) && same_file(DEST_HELP,"help",4) &&
           !kernel_exists(DEST_DRIVER) && !kernel_exists(DEST_RUNTIME) && !kernel_exists("C:/System/drivers/netpkg") &&
           !kernel_exists("C:/System/drivers/_ndp.transaction") && !kernel_exists("C:/System/drivers/netpkg.stage");
}
static bool dest_installed(void)
{
    return same_file(DEST_HELPER,helper_new,sizeof(helper_new)-1) && !kernel_exists(DEST_HELP) &&
           same_file(DEST_DRIVER,driver_bytes,sizeof(driver_bytes)-1) && same_file(DEST_RUNTIME,typhoon,sizeof(typhoon)-1) &&
           kernel_exists("C:/System/drivers/netpkg/files.ndp") && installed_valid() &&
           !kernel_exists("C:/System/drivers/_ndp.transaction");
}
static void test_driver_pack_files(void)
{
    char reason[160];unsigned cases=0;
    { int e=make_dir("/Windows/SYSTEM");CHECK(!e || e==-EEXIST); }
    kernel_file("C:/Program Files/pack/Prounstl.exe",helper_new,sizeof(helper_new)-1);
    kernel_file("C:/Program Files/pack/EL99XRUN.OUT",typhoon,sizeof(typhoon)-1);
    kernel_file(DEST_HELPER,helper_old,sizeof(helper_old)-1);
    kernel_file(DEST_HELP,"help",4);
    make_dest_manifest(0);
    CHECK(!install(&admin,"/Program Files/pack",reason) && dest_installed());
    /* Owned in file order: the driver (no original), the replaced helper
     * (o01.ndp), the runtime (none), then the deleted help file (o03.ndp). */
    CHECK(!kernel_exists("C:/System/drivers/netpkg/o00.ndp") && same_file("C:/System/drivers/netpkg/o01.ndp",helper_old,sizeof(helper_old)-1));
    CHECK(same_file("C:/System/drivers/netpkg/o03.ndp","help",4));
    /* A same-name update takes over every owned target and its original. */
    CHECK(!install(&admin,"/Program Files/pack",reason) && dest_installed());
    CHECK(!uninstall(&admin,reason) && dest_original());cases+=3;
    /* A durable cut at every boundary of an install, then two recoveries. */
    const char *steps[]={"stage-verified","files-prepared","begin-prepared","begin-durable","next-published",
        "files-applied","apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    for(unsigned step=0;step<sizeof(steps)/sizeof(steps[0]);step++) {
        make_dest_manifest(0);pack_cut_step=steps[step];pack_cut_hit=false;
        CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        bool committed=step>=7;
        if(committed) { CHECK(dest_installed());CHECK(!uninstall(&admin,reason)); }
        CHECK(dest_original());cases++;
    }
    /* The same for a removal. */
    const char *remove_steps[]={"files-prepared","begin-prepared","begin-durable","previous-detached","files-applied",
        "apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    for(unsigned step=0;step<sizeof(remove_steps)/sizeof(remove_steps[0]);step++) {
        make_dest_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason) && dest_installed());
        pack_cut_step=remove_steps[step];pack_cut_hit=false;
        CHECK(uninstall(&admin,reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        bool committed=step>=6;
        if(!committed) { CHECK(dest_installed());CHECK(!uninstall(&admin,reason)); }
        CHECK(dest_original());cases++;
    }
    /* Rollback after the files were applied, interrupted itself once. */
    make_dest_manifest(0);pack_cut_step="files-applied";pack_cut_hit=false;
    CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
    pack_cut_step="files-restored";pack_cut_hit=false;
    CHECK(sysvc_pack_recover(reason)==-EIO && pack_cut_hit);
    pack_cut_step=NULL;pack_cut_hit=false;
    CHECK(!sysvc_pack_recover(reason) && dest_original());cases++;
    /* In use: the helper is replaced at the next restart, not before. */
    make_dest_manifest(0);
    struct vfs_table t;CHECK(!vfs_table_init(&vfs,&t,2));
    int busy=vfs_open(&t,DEST_HELPER,VFS_READ,VFS_DENY_NONE,0);CHECK(busy>=0);
    CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(same_file(DEST_HELPER,helper_old,sizeof(helper_old)-1) && kernel_exists("C:/System/drivers/_ndp.pending"));
    CHECK(same_file(DEST_DRIVER,driver_bytes,sizeof(driver_bytes)-1) && !kernel_exists(DEST_HELP));
    sysvc_pack_test_reboot();CHECK(!sysvc_pack_recover(reason));          /* still open: waits again */
    CHECK(same_file(DEST_HELPER,helper_old,sizeof(helper_old)-1) && kernel_exists("C:/System/drivers/_ndp.pending"));
    CHECK(!vfs_close(&t,busy));
    CHECK(!sysvc_pack_recover(reason) && same_file(DEST_HELPER,helper_old,sizeof(helper_old)-1)); /* not a restart */
    sysvc_pack_test_reboot();CHECK(!sysvc_pack_recover(reason));
    CHECK(same_file(DEST_HELPER,helper_new,sizeof(helper_new)-1) && !kernel_exists("C:/System/drivers/_ndp.pending"));
    CHECK(!uninstall(&admin,reason) && dest_original());cases++;
    /* Removed before the restart: the restart record is dropped. */
    busy=vfs_open(&t,DEST_HELPER,VFS_READ,VFS_DENY_NONE,0);CHECK(busy>=0);
    CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(!vfs_close(&t,busy));
    CHECK(!uninstall(&admin,reason));
    sysvc_pack_test_reboot();CHECK(!sysvc_pack_recover(reason));
    CHECK(dest_original() && !kernel_exists("C:/System/drivers/_ndp.pending"));cases++;
    vfs_table_destroy(&t);
    /* NO_OVERWRITE keeps the existing helper; the package does not own it. */
    make_dest_manifest(NDP_COPYFLG_NO_OVERWRITE);
    CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(same_file(DEST_HELPER,helper_old,sizeof(helper_old)-1) && same_file(DEST_DRIVER,driver_bytes,sizeof(driver_bytes)-1));
    kernel_file(DEST_HELPER,"user replaced",13);
    CHECK(!uninstall(&admin,reason) && same_file(DEST_HELPER,"user replaced",13) && !kernel_exists(DEST_DRIVER));
    CHECK(same_file(DEST_HELP,"help",4));
    kernel_file(DEST_HELPER,helper_old,sizeof(helper_old)-1);cases++;
    /* A foreign change after installation is kept by removal. */
    make_dest_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason) && dest_installed());
    kernel_file(DEST_RUNTIME,"other",5);
    CHECK(!uninstall(&admin,reason) && same_file(DEST_RUNTIME,"other",5));
    { struct vfs_table r;CHECK(!vfs_table_init(&vfs,&r,2));CHECK(!vfs_delete(&r,DEST_RUNTIME));vfs_table_destroy(&r); }
    CHECK(dest_original());cases++;
    /* The destination table is bound to the administrator: SYSTEM writes a
     * target exactly when that administrator's own open could. Another
     * user's profile is decided by the same OWNER policy either way. */
    make_dest_manifest(0);manifest->destinations[3].dirid=10;strcpy(manifest->destinations[3].subdir,"Profiles\\u000003ef");
    ndp_seal(manifest);
    int32_t direct=sys_open_as(&admin,ALICE_HOME "/probe.dat",O_CREAT|O_RDWR);
    if(direct>=0) { sys_close_as(&admin,direct);CHECK(!sys_unlink_as(&admin,ALICE_HOME "/probe.dat")); }
    int profile=install(&admin,"/Program Files/pack",reason);
    printf("fx-ndis round 11 H16 destination in another profile: administrator open=%d install=%d\n",(int)direct,profile);
    CHECK((direct>=0)==(profile==0));
    if(!profile) { CHECK(same_file("C:" ALICE_HOME "/EL99XRUN.OUT",typhoon,sizeof(typhoon)-1));CHECK(!uninstall(&admin,reason)); }
    CHECK(dest_original() && !kernel_exists("C:" ALICE_HOME "/EL99XRUN.OUT"));cases++;
    /* The guest account cannot write that profile: as the bound subject its
     * refusal rolls the whole transaction back (SYSTEM never substitutes
     * its own authority). The SYSTEM route itself installs as SYSTEM. */
    int32_t guest_direct=sys_open_as(&guest,ALICE_HOME "/probe.dat",O_CREAT|O_RDWR);
    CHECK(guest_direct<0);
    /* Round 10 decision 1: DelService of another installed package's
     * service is executed (marker), undone before COMMIT, kept by the
     * deleting package's removal, gone with the deleted package itself. */
    make_manifest(0);manifest->device.slot=4;strcpy(manifest->package,"otherpkg");strcpy(manifest->service,"oldsvc");ndp_seal(manifest);
    CHECK(!install(&admin,"/Program Files/pack",reason));
    struct ndp_manifest other=*manifest;
    const char *marker="C:/System/drivers/otherpkg/deleted.ndp";
    for(unsigned step=0;step<4;step++) {
        make_manifest(0);manifest->service_delete_count=2;
        strcpy(manifest->service_deletes[0].name,"OLDSVC");manifest->service_deletes[0].flags=0x204;
        strcpy(manifest->service_deletes[0].event_type,"System");
        strcpy(manifest->service_deletes[1].name,"absent");ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest));
        static const char *const service_cuts[]={NULL,"files-applied","commit-durable","journal-cleared"};
        pack_cut_step=service_cuts[step];pack_cut_hit=false;
        int r=install(&admin,"/Program Files/pack",reason);
        CHECK(step?r==-EIO && pack_cut_hit:!r);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        bool committed=step!=1;
        CHECK(kernel_exists(marker)==committed && kernel_exists("C:/System/drivers/netpkg/manifest.ndp")==committed);
        if(committed) {
            struct ndp_deleted_marker d;size_t n=0;CHECK(!kernel_read(marker,&d,sizeof(d),&n) && n==sizeof(d));
            CHECK(!memcmp(d.magic,"NDS1",4) && !strcmp(d.by,"netpkg") && !strcmp(d.service,"OLDSVC") && d.flags==0x204 && !strcmp(d.event_type,"System"));
            /* Removing the deleting package does not restore the service. */
            CHECK(!uninstall(&admin,reason) && kernel_exists(marker));
            /* A second deletion of an already deleted service keeps the first record. */
            make_manifest(0);manifest->service_delete_count=1;strcpy(manifest->service_deletes[0].name,"oldsvc");ndp_seal(manifest);
            CHECK(!install(&admin,"/Program Files/pack",reason) && !kernel_read(marker,&d,sizeof(d),&n) && d.flags==0x204);
            CHECK(!uninstall(&admin,reason));
            /* Reinstalling the deleted package re-creates its service. */
            *manifest=other;CHECK(!install(&admin,"/Program Files/pack",reason) && !kernel_exists(marker));
        }
        cases++;
    }
    *manifest=other;CHECK(!uninstall(&admin,reason) && !kernel_exists("C:/System/drivers/otherpkg"));cases++;
    make_manifest(0);
    printf("fx-ndis round 11 H16 driver pack destination files: %u cases (install/update/removal, %u install and %u removal cuts, "
           "interrupted rollback, restart replacement and cancellation, NO_OVERWRITE, foreign change, administrator-bound access, "
           "DelService of an installed package's service across cuts) PASS\n",
           cases,(unsigned)(sizeof(steps)/sizeof(steps[0])),(unsigned)(sizeof(remove_steps)/sizeof(remove_steps[0])));
}
/* fx-ndis round 12. Decision 3: a target's bytes move by rename (the same
 * first cluster before and after, so no size bound applies), and every
 * rename of an install, an update and a removal can be the last before a
 * power cut, as can every rename of the rollback itself. Decision 2:
 * Windows long names (spaces, an ANSI letter) below a DIRID root, and the
 * names Windows rejects. Decision 1: DelService STOPSERVICE stops the
 * deleted package's host once, after COMMIT, whatever the stop returns. */
static unsigned move_count,move_fail_at;
int sysvc_pack_test_move(const char *from,const char *to)
{ (void)from;(void)to; move_count++; return move_fail_at && move_count==move_fail_at; }
static uint32_t cluster_of(const char *path)
{
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2)); struct fat_entry e;
    int r=vfs_stat(&t,path,&e); vfs_table_destroy(&t); CHECK(!r && e.first); return e.first;
}
static const char helper_three[]="MZ helper version three";
static void test_driver_pack_round12(void)
{
    char reason[160]; unsigned cases=0,cuts=0;
    /* Decision 3: the originals are the same allocation, moved. */
    make_dest_manifest(0);
    uint32_t helper=cluster_of(DEST_HELPER),help=cluster_of(DEST_HELP);
    CHECK(!install(&admin,"/Program Files/pack",reason) && dest_installed());
    CHECK(cluster_of("C:/System/drivers/netpkg/o01.ndp")==helper && cluster_of("C:/System/drivers/netpkg/o03.ndp")==help);
    uint32_t installed_helper=cluster_of(DEST_HELPER);
    /* An update keeps the replaced bytes in the journal (b00.ndp) until COMMIT. */
    kernel_file("C:/Program Files/pack/Prounstl.exe",helper_three,sizeof(helper_three)-1);
    dest_helper=helper_three;make_dest_manifest(0);
    pack_cut_step="files-applied";pack_cut_hit=false;
    CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
    /* install's own replay stops at the same cut: the journal remains */
    CHECK(cluster_of("C:/System/drivers/_ndp.transaction/b00.ndp")==installed_helper);
    CHECK(same_file(DEST_HELPER,helper_three,sizeof(helper_three)-1));
    pack_cut_step=NULL;pack_cut_hit=false;CHECK(!sysvc_pack_recover(reason));
    CHECK(cluster_of(DEST_HELPER)==installed_helper && same_file(DEST_HELPER,helper_new,sizeof(helper_new)-1));
    CHECK(!kernel_exists("C:/System/drivers/_ndp.transaction"));
    CHECK(!install(&admin,"/Program Files/pack",reason) && same_file(DEST_HELPER,helper_three,sizeof(helper_three)-1));
    /* The update took the originals over by rename (same clusters). */
    CHECK(same_file("C:/System/drivers/netpkg/o01.ndp",helper_old,sizeof(helper_old)-1));
    CHECK(cluster_of("C:/System/drivers/netpkg/o01.ndp")==helper && cluster_of("C:/System/drivers/netpkg/o03.ndp")==help);
    CHECK(!uninstall(&admin,reason) && dest_original() && cluster_of(DEST_HELP)==help && cluster_of(DEST_HELPER)==helper);cases+=3;
    kernel_file("C:/Program Files/pack/Prounstl.exe",helper_new,sizeof(helper_new)-1);dest_helper=helper_new;
    /* Every rename of an install, an update and a removal, then every rename of
     * the rollback after a cut at files-applied: two recoveries leave exactly
     * the state before (or, for the removal, the installed package). */
    for(unsigned op=0;op<3;op++) {
        unsigned total;
        for(unsigned k=1;;k++) {
            if(op) { dest_helper=helper_new;make_dest_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason)); }
            if(op==1) { kernel_file("C:/Program Files/pack/Prounstl.exe",helper_three,sizeof(helper_three)-1);dest_helper=helper_three; }
            make_dest_manifest(0);
            move_count=0;move_fail_at=k;
            int r=op==2?uninstall(&admin,reason):install(&admin,"/Program Files/pack",reason);
            total=move_count;move_fail_at=0;
            CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
            if(op==1) { kernel_file("C:/Program Files/pack/Prounstl.exe",helper_new,sizeof(helper_new)-1);dest_helper=helper_new; }
            bool done=!r;
            if(op==0) CHECK(done?dest_installed():dest_original());
            if(op==1) CHECK(done?same_file(DEST_HELPER,helper_three,sizeof(helper_three)-1):same_file(DEST_HELPER,helper_new,sizeof(helper_new)-1));
            if(op==2) CHECK(done?dest_original():dest_installed());
            bool present=op==0?done:op==1?true:!done;
            if(present) { make_dest_manifest(0);CHECK(!uninstall(&admin,reason)); }
            CHECK(dest_original());cuts++;
            if(done) break; /* k passed the operation's last rename */
            CHECK(r==-EIO && k<=total);
        }
    }
    for(unsigned k=1;;k++) {
        make_dest_manifest(0);pack_cut_step="files-applied";pack_cut_hit=false;
        CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        /* install's own replay ran with the cut active: the journal is left */
        move_count=0;move_fail_at=k;int r=sysvc_pack_recover(reason);move_fail_at=0;
        CHECK(!sysvc_pack_recover(reason) && dest_original());cuts++;
        if(!r) break;
    }
    cases++;
    /* Decision 2: Windows long names below the DIRID root. */
    { int e=make_dir("/Windows/Old Tools");CHECK(!e || e==-EEXIST); }
    kernel_file("C:/Windows/Old Tools/Read Me.txt","old readme",10);
    make_manifest(0);manifest->file_count=3;
    strcpy(manifest->files[2].name,"lfn02.dat");manifest->files[2].bytes=sizeof(helper_new)-1;
    sha256(helper_new,sizeof(helper_new)-1,manifest->files[2].hash);strcpy(sources[2],"Prounstl.exe");
    manifest->destinations[2].dirid=10;strcpy(manifest->destinations[2].subdir,"Program Files\\Intel Ethernet\\Configuraci\363n");
    strcpy(manifest->destination_names[2],"PROSet Help (v2).exe");
    manifest->delete_count=1;manifest->deletes[0].dirid=10;strcpy(manifest->deletes[0].subdir,"Old Tools");strcpy(manifest->deletes[0].name,"Read Me.txt");
    ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest));
    const char *lfn="C:/Windows/Program Files/Intel Ethernet/Configuraci\303\263n/PROSet Help (v2).exe";
    CHECK(!install(&admin,"/Program Files/pack",reason) && same_file(lfn,helper_new,sizeof(helper_new)-1));
    CHECK(!kernel_exists("C:/Windows/Old Tools/Read Me.txt") && same_file("C:/System/drivers/netpkg/o01.ndp","old readme",10));
    CHECK(kernel_exists("C:/System/drivers/netpkg/lfn02.dat"));
    CHECK(!uninstall(&admin,reason) && !kernel_exists(lfn) && same_file("C:/Windows/Old Tools/Read Me.txt","old readme",10));cases++;
    /* What Windows rejects, what leaves the root, and the canonical form. */
    static const char *const bad_names[]={"bad?.exe","a:b","pipe|x","trail.","trail ","CON","con.txt","LPT1.dat","Aux .x",
        "COM9","tab\tname","PROSet\x7f",".."};
    for(unsigned i=0;i<sizeof(bad_names)/sizeof(*bad_names);i++) {
        strcpy(manifest->destination_names[2],bad_names[i]);ndp_seal(manifest);CHECK(!ndp_manifest_valid(manifest));
    }
    static const char *const good_names[]={"COM10.txt","CONSOLE.sys","LPT0","nul2","Caf\351 Tools.exe"," leading.txt","a.b.c"};
    for(unsigned i=0;i<sizeof(good_names)/sizeof(*good_names);i++) {
        strcpy(manifest->destination_names[2],good_names[i]);ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest));
    }
    strcpy(manifest->destination_names[2],"LFN02.DAT");ndp_seal(manifest);CHECK(!ndp_manifest_valid(manifest));
    /* A strict store name that Windows reads as a device is no destination name either. */
    memset(manifest->destination_names[2],0,64);strcpy(manifest->files[2].name,"CON.dat");ndp_seal(manifest);
    CHECK(!ndp_manifest_valid(manifest));strcpy(manifest->files[2].name,"lfn02.dat");
    strcpy(manifest->destination_names[2],"Help.exe");
    static const char *const bad_dirs[]={"a\\..\\b","..","a\\.\\b","a\\\\b","a\\","x\\trail.","x\\con"};
    for(unsigned i=0;i<sizeof(bad_dirs)/sizeof(*bad_dirs);i++) {
        memset(manifest->destinations[2].subdir,0,64);strcpy(manifest->destinations[2].subdir,bad_dirs[i]);ndp_seal(manifest);
        CHECK(!ndp_manifest_valid(manifest));
    }
    memset(manifest->destinations[2].subdir,0,64);strcpy(manifest->destinations[2].subdir,"\\Program Files\\A B");
    ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest));
    memset(manifest->deletes[0].name,0,64);strcpy(manifest->deletes[0].name,"x<y");ndp_seal(manifest);CHECK(!ndp_manifest_valid(manifest));
    strcpy(manifest->deletes[0].name,"Read Me.txt");
    /* A long name needs a destination; a v5 record keeps v5's strict names. */
    manifest->destinations[2].dirid=0;memset(manifest->destinations[2].subdir,0,64);ndp_seal(manifest);CHECK(!ndp_manifest_valid(manifest));
    manifest->destinations[2].dirid=10;memset(manifest->destination_names[2],0,64);ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest));
    {
        /* A v5 file keeps v5's strict names (read and converted). */
        struct ndp_manifest_v7 *l=malloc(sizeof(*l));CHECK(l);
        ndp_test_legacy_image(l,manifest,5);CHECK(!ndp_test_image_valid(l)); /* "A B" */
        strcpy(manifest->destinations[2].subdir,"Program_Files");ndp_test_legacy_image(l,manifest,5);CHECK(!ndp_test_image_valid(l)); /* "Read Me.txt" */
        strcpy(manifest->deletes[0].name,"ReadMe.txt");ndp_test_legacy_image(l,manifest,5);CHECK(!ndp_test_image_valid(l)); /* "Old Tools" */
        strcpy(manifest->deletes[0].subdir,"Old_Tools");ndp_test_legacy_image(l,manifest,5);CHECK(ndp_test_image_valid(l));cases++;
        free(l);ndp_seal(manifest);
    }
    { struct vfs_table r;CHECK(!vfs_table_init(&vfs,&r,2));CHECK(!vfs_delete(&r,"C:/Windows/Old Tools/Read Me.txt"));vfs_table_destroy(&r); }
    /* Decision 1: STOPSERVICE stops the deleted package's host after COMMIT. */
    make_manifest(0);manifest->device.slot=4;strcpy(manifest->package,"otherpkg");strcpy(manifest->service,"oldsvc");ndp_seal(manifest);
    CHECK(!install(&admin,"/Program Files/pack",reason));
    struct ndp_manifest other=*manifest;
    static const int results[]={0,1,-EIO};
    for(unsigned i=0;i<5;i++) {
        make_manifest(0);manifest->service_delete_count=1;strcpy(manifest->service_deletes[0].name,"oldsvc");
        manifest->service_deletes[0].flags=i==3?0:NDP_SPSVCINST_STOPSERVICE;ndp_seal(manifest);
        stop_calls=0;stop_result=i<3?results[i]:0;memset(&stop_device,0,sizeof(stop_device));
        if(i==4) { pack_cut_step="files-applied";pack_cut_hit=false; }
        int r=install(&admin,"/Program Files/pack",reason);
        pack_cut_step=NULL;pack_cut_hit=false;CHECK(!sysvc_pack_recover(reason));
        if(i<3) CHECK(!r && stop_calls==1 && stop_device.slot==4 && !memcmp(&stop_device,&other.device,sizeof(stop_device)));
        else CHECK(stop_calls==0 && (i==3?!r:r==-EIO));
        CHECK(kernel_exists("C:/System/drivers/otherpkg/deleted.ndp")==(i!=4));
        if(i==0) {
            /* An already deleted service is absent: no second stop. */
            make_manifest(0);strcpy(manifest->package,"netpkg2");manifest->device.slot=5;manifest->service_delete_count=1;
            strcpy(manifest->service_deletes[0].name,"oldsvc");manifest->service_deletes[0].flags=NDP_SPSVCINST_STOPSERVICE;ndp_seal(manifest);
            CHECK(!install(&admin,"/Program Files/pack",reason) && stop_calls==1);
            CHECK(!uninstall(&admin,reason));
        }
        make_manifest(0);
        if(i!=4) CHECK(!uninstall(&admin,reason));
        *manifest=other;if(i!=4) CHECK(!install(&admin,"/Program Files/pack",reason));
        CHECK(!kernel_exists("C:/System/drivers/otherpkg/deleted.ndp"));
        cases++;
    }
    *manifest=other;CHECK(!uninstall(&admin,reason) && !kernel_exists("C:/System/drivers/otherpkg"));
    make_manifest(0);
    printf("fx-ndis round 12 H16 driver pack files: %u cases, %u interrupted renames (install, update, removal, rollback); "
           "originals kept by rename (same cluster), long destination names and Windows-rejected names, "
           "DelService STOPSERVICE after COMMIT (stopped, not active, failed, no flag, rolled back) PASS\n",cases,cuts);
}
/* fx-ndis round 18 (lead decision 3): CopyFiles/DelFiles outside the
 * Windows folder (the drive root, Program Files, DIRID -1) are recorded,
 * kept and rolled back by the same transaction; the driver store is never
 * a target. */
#define R18_HELPER "C:/Program Files/Vendor Tools/Prounstl.exe"
#define R18_ROOT "C:/EL99XRUN.OUT"
#define R18_DELETED "C:/Old Tools/Read Me.txt"
static void make_root_manifest(void)
{
    make_dest_manifest(0);
    manifest->destinations[2].dirid=16422;strcpy(manifest->destinations[2].subdir,"Vendor Tools");
    manifest->destinations[3].dirid=24;
    manifest->deletes[0].dirid=NDP_DIRID_ABSOLUTE;strcpy(manifest->deletes[0].subdir,"Old Tools");strcpy(manifest->deletes[0].name,"Read Me.txt");
    ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest) && ndp_manifest_file_effects(manifest));
}
static bool root_original(void)
{
    return same_file(R18_HELPER,helper_old,sizeof(helper_old)-1) && same_file(R18_DELETED,"note",4) &&
           !kernel_exists(R18_ROOT) && !kernel_exists(DEST_DRIVER) && !kernel_exists("C:/System/drivers/netpkg") &&
           !kernel_exists("C:/System/drivers/_ndp.transaction") && !kernel_exists("C:/System/drivers/netpkg.stage");
}
static bool root_installed(void)
{
    return same_file(R18_HELPER,helper_new,sizeof(helper_new)-1) && !kernel_exists(R18_DELETED) &&
           same_file(R18_ROOT,typhoon,sizeof(typhoon)-1) && same_file(DEST_DRIVER,driver_bytes,sizeof(driver_bytes)-1) &&
           kernel_exists("C:/System/drivers/netpkg/files.ndp") && installed_valid() &&
           !kernel_exists("C:/System/drivers/_ndp.transaction");
}
static void test_driver_pack_round18(void)
{
    char reason[160];unsigned cases=0;
    { int e=make_dir("/Program Files/Vendor Tools");CHECK(!e || e==-EEXIST); }
    { int e=make_dir("/Old Tools");CHECK(!e || e==-EEXIST); }
    kernel_file(R18_HELPER,helper_old,sizeof(helper_old)-1);
    kernel_file(R18_DELETED,"note",4);
    CHECK(root_original());
    make_root_manifest();
    int r=install(&admin,"/Program Files/pack",reason);
    if(r) printf("round 18 root install: %d %s\n",r,reason);
    CHECK(!r && root_installed());
    /* The replaced Program Files helper and the deleted root file are kept
     * as the package's originals (o01, o03), as below the Windows folder. */
    CHECK(same_file("C:/System/drivers/netpkg/o01.ndp",helper_old,sizeof(helper_old)-1) &&
          same_file("C:/System/drivers/netpkg/o03.ndp","note",4) && !kernel_exists("C:/System/drivers/netpkg/o02.ndp"));
    CHECK(!install(&admin,"/Program Files/pack",reason) && root_installed());     /* same-name update */
    CHECK(!uninstall(&admin,reason) && root_original());cases+=3;
    const char *steps[]={"stage-verified","files-prepared","begin-prepared","begin-durable","next-published",
        "files-applied","apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    for(unsigned step=0;step<sizeof(steps)/sizeof(steps[0]);step++) {
        make_root_manifest();pack_cut_step=steps[step];pack_cut_hit=false;
        CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        if(step>=7) { CHECK(root_installed());CHECK(!uninstall(&admin,reason)); }
        CHECK(root_original());cases++;
    }
    const char *remove_steps[]={"files-prepared","begin-prepared","begin-durable","previous-detached","files-applied",
        "apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    for(unsigned step=0;step<sizeof(remove_steps)/sizeof(remove_steps[0]);step++) {
        make_root_manifest();CHECK(!install(&admin,"/Program Files/pack",reason) && root_installed());
        pack_cut_step=remove_steps[step];pack_cut_hit=false;
        CHECK(uninstall(&admin,reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        if(step<6) { CHECK(root_installed());CHECK(!uninstall(&admin,reason)); }
        CHECK(root_original());cases++;
    }
    /* Rollback after the files were applied, itself interrupted once. */
    make_root_manifest();pack_cut_step="files-applied";pack_cut_hit=false;
    CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
    pack_cut_step="files-restored";pack_cut_hit=false;
    CHECK(sysvc_pack_recover(reason)==-EIO && pack_cut_hit);
    pack_cut_step=NULL;pack_cut_hit=false;
    CHECK(!sysvc_pack_recover(reason) && root_original());cases++;
    /* An in-use Program Files target is replaced at the next restart. */
    make_root_manifest();
    struct vfs_table t;CHECK(!vfs_table_init(&vfs,&t,2));
    int busy=vfs_open(&t,R18_HELPER,VFS_READ,VFS_DENY_NONE,0);CHECK(busy>=0);
    CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(same_file(R18_HELPER,helper_old,sizeof(helper_old)-1) && kernel_exists("C:/System/drivers/_ndp.pending"));
    CHECK(!vfs_close(&t,busy));vfs_table_destroy(&t);
    sysvc_pack_test_reboot();CHECK(!sysvc_pack_recover(reason));
    CHECK(same_file(R18_HELPER,helper_new,sizeof(helper_new)-1) && !kernel_exists("C:/System/drivers/_ndp.pending"));
    CHECK(!uninstall(&admin,reason) && root_original());cases++;
    /* A foreign change to a root target after installation is kept. */
    make_root_manifest();CHECK(!install(&admin,"/Program Files/pack",reason) && root_installed());
    kernel_file(R18_ROOT,"other",5);
    CHECK(!uninstall(&admin,reason) && same_file(R18_ROOT,"other",5));
    { struct vfs_table v;CHECK(!vfs_table_init(&vfs,&v,2));CHECK(!vfs_delete(&v,R18_ROOT));vfs_table_destroy(&v); }
    CHECK(root_original());cases++;
    /* The driver store is never a target, through DIRID 24 or -1, in
     * either spelling of its folder: nothing changes. */
    make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason));
    struct ndp_manifest *store_victim=calloc(1,NDP_MANIFEST_MAX);CHECK(store_victim);
    size_t victim_bytes=0;CHECK(!kernel_read("C:/System/drivers/netpkg/manifest.ndp",store_victim,NDP_MANIFEST_MAX,&victim_bytes));
    CHECK(!uninstall(&admin,reason));
    static const struct { uint32_t dirid; const char *subdir; } guarded[]={
        {24,"System\\drivers\\netpkg"},{NDP_DIRID_ABSOLUTE,"SYSTEM\\DRIVERS"},{30,"CiukiOS\\System\\Drivers\\x"},{16420,"..\\System"}};
    for(unsigned i=0;i<sizeof(guarded)/sizeof(*guarded);i++) {
        make_root_manifest();manifest->destinations[3].dirid=guarded[i].dirid;strcpy(manifest->destinations[3].subdir,guarded[i].subdir);
        ndp_seal(manifest);
        if(!ndp_manifest_valid(manifest)) { CHECK(i==3);cases++;continue; }   /* ".." never validates */
        int g=install(&admin,"/Program Files/pack",reason);
        CHECK(g==-EACCES && root_original() && !kernel_exists("C:/System/drivers/netpkg/EL99XRUN.OUT"));cases++;
    }
    free(store_victim);(void)victim_bytes;
    make_manifest(0);
    printf("fx-ndis round 18 H16 driver pack files outside the Windows folder: %u cases (Program Files, drive root and DIRID -1 "
           "copies/deletions with kept originals, %u install and %u removal cuts, interrupted rollback, restart replacement, "
           "foreign change, driver store refused as a target) PASS\n",cases,(unsigned)(sizeof(steps)/sizeof(steps[0])),
           (unsigned)(sizeof(remove_steps)/sizeof(remove_steps[0])));
}
/* fx-ndis round 19 (lead decisions 1 and 2): DIRID -1 on another volume
 * (D:) and DIRID 1, the folder the INF was installed from, on that volume:
 * the originals are kept by copy into the store (a rename cannot cross
 * volumes), restored and rolled back alike; every cut recovers; DIRID 1 on
 * the system volume keeps rename semantics. */
#define R19_TOOL "D:/Vendor Tools/Prounstl.exe"
#define R19_MEDIA "D:/Media/Net/EL99XRUN.OUT"
#define R19_DELETED "D:/Old Tools/Read Me.txt"
static void kernel_mkdir(const char *path)
{
    struct vfs_table t;CHECK(!vfs_table_init(&vfs,&t,2));
    int e=vfs_mkdir(&t,path,0);CHECK(!e || e==-FS_EEXIST);vfs_table_destroy(&t);
}
static void make_volume_manifest(void)
{
    make_dest_manifest(0);
    memset(manifest->media,0,sizeof(manifest->media));strcpy(manifest->media,"D:\\Media\\Net");
    manifest->destinations[2].dirid=NDP_DIRID_ABSOLUTE;strcpy(manifest->destinations[2].subdir,"D:\\Vendor Tools");
    manifest->destinations[3].dirid=1;
    manifest->deletes[0].dirid=NDP_DIRID_ABSOLUTE;strcpy(manifest->deletes[0].subdir,"D:\\Old Tools");strcpy(manifest->deletes[0].name,"Read Me.txt");
    ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest) && ndp_manifest_file_effects(manifest));
}
static bool volume_original(void)
{
    return same_file(R19_TOOL,helper_old,sizeof(helper_old)-1) && same_file(R19_DELETED,"note",4) &&
           !kernel_exists(R19_MEDIA) && !kernel_exists(DEST_DRIVER) && !kernel_exists("C:/System/drivers/netpkg") &&
           !kernel_exists("C:/System/drivers/_ndp.transaction") && !kernel_exists("C:/System/drivers/netpkg.stage");
}
static bool volume_installed(void)
{
    return same_file(R19_TOOL,helper_new,sizeof(helper_new)-1) && !kernel_exists(R19_DELETED) &&
           same_file(R19_MEDIA,typhoon,sizeof(typhoon)-1) && same_file(DEST_DRIVER,driver_bytes,sizeof(driver_bytes)-1) &&
           kernel_exists("C:/System/drivers/netpkg/files.ndp") && installed_valid() &&
           !kernel_exists("C:/System/drivers/_ndp.transaction");
}
/* No ~nd aside or temporary file is left beside a D: target. */
static bool volume_clean(void)
{
    struct vfs_table t;CHECK(!vfs_table_init(&vfs,&t,2));
    static const char *const dirs[]={"D:/Vendor Tools/~nd*","D:/Media/Net/~nd*","D:/Old Tools/~nd*"};
    bool clean=true;
    for(unsigned i=0;i<3;i++) { struct vfs_find f;struct fat_entry e;if(!vfs_find_first(&t,dirs[i],FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,&f,&e)) clean=false; }
    vfs_table_destroy(&t);return clean;
}
static void test_driver_pack_round19(void)
{
    char reason[160];unsigned cases=0;
    kernel_mkdir("D:/Vendor Tools");kernel_mkdir("D:/Media");kernel_mkdir("D:/Media/Net");kernel_mkdir("D:/Old Tools");
    kernel_file(R19_TOOL,helper_old,sizeof(helper_old)-1);
    kernel_file(R19_DELETED,"note",4);
    CHECK(volume_original());
    make_volume_manifest();
    int r=install(&admin,"/Program Files/pack",reason);
    if(r) printf("round 19 volume install: %d %s\n",r,reason);
    CHECK(!r && volume_installed() && volume_clean());
    /* The D: originals are copies in the store (o01 the replaced tool, o03
     * the deleted file), as the system volume's are renamed there. */
    CHECK(same_file("C:/System/drivers/netpkg/o01.ndp",helper_old,sizeof(helper_old)-1) &&
          same_file("C:/System/drivers/netpkg/o03.ndp","note",4) && !kernel_exists("C:/System/drivers/netpkg/o02.ndp"));
    CHECK(!install(&admin,"/Program Files/pack",reason) && volume_installed() && volume_clean());     /* same-name update */
    CHECK(!uninstall(&admin,reason) && volume_original() && volume_clean());cases+=3;
    const char *steps[]={"stage-verified","files-prepared","begin-prepared","begin-durable","next-published",
        "files-applied","apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    for(unsigned step=0;step<sizeof(steps)/sizeof(steps[0]);step++) {
        make_volume_manifest();pack_cut_step=steps[step];pack_cut_hit=false;
        CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        if(step>=7) { CHECK(volume_installed());CHECK(!uninstall(&admin,reason)); }
        CHECK(volume_original() && volume_clean());cases++;
    }
    const char *remove_steps[]={"files-prepared","begin-prepared","begin-durable","previous-detached","files-applied",
        "apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    for(unsigned step=0;step<sizeof(remove_steps)/sizeof(remove_steps[0]);step++) {
        make_volume_manifest();CHECK(!install(&admin,"/Program Files/pack",reason) && volume_installed());
        pack_cut_step=remove_steps[step];pack_cut_hit=false;
        CHECK(uninstall(&admin,reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        if(step<6) { CHECK(volume_installed());CHECK(!uninstall(&admin,reason)); }
        CHECK(volume_original() && volume_clean());cases++;
    }
    /* Rollback after the files were applied, itself interrupted once. */
    make_volume_manifest();pack_cut_step="files-applied";pack_cut_hit=false;
    CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
    pack_cut_step="files-restored";pack_cut_hit=false;
    CHECK(sysvc_pack_recover(reason)==-EIO && pack_cut_hit);
    pack_cut_step=NULL;pack_cut_hit=false;
    CHECK(!sysvc_pack_recover(reason) && volume_original() && volume_clean());cases++;
    /* Every rename of an install and of a removal, and of the rollback after
     * a files-applied cut, interrupted in turn: on D: the store transfers are
     * copies, and an interrupted restore leaves the complete copy beside the
     * target, which the next recovery renames over it. */
    unsigned cuts=0;
    for(unsigned op=0;op<2;op++) {
        for(unsigned k=1;;k++) {
            if(op) { make_volume_manifest();CHECK(!install(&admin,"/Program Files/pack",reason)); }
            make_volume_manifest();
            move_count=0;move_fail_at=k;
            int cut=op?uninstall(&admin,reason):install(&admin,"/Program Files/pack",reason);
            unsigned total=move_count;move_fail_at=0;
            CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
            bool done=!cut;
            if(!op) CHECK(done?volume_installed():volume_original());
            else CHECK(done?volume_original():volume_installed());
            if(op?!done:done) { make_volume_manifest();CHECK(!uninstall(&admin,reason)); }
            CHECK(volume_original() && volume_clean());cuts++;
            if(done) break;
            CHECK(cut==-EIO && k<=total);
        }
    }
    for(unsigned k=1;;k++) {
        make_volume_manifest();pack_cut_step="files-applied";pack_cut_hit=false;
        CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        move_count=0;move_fail_at=k;int cut=sysvc_pack_recover(reason);move_fail_at=0;
        CHECK(!sysvc_pack_recover(reason) && volume_original() && volume_clean());cuts++;
        if(!cut) break;
    }
    cases++;
    /* An in-use D: target is replaced at the next restart; its original is
     * copied into the store then. */
    make_volume_manifest();
    struct vfs_table t;CHECK(!vfs_table_init(&vfs,&t,2));
    int busy=vfs_open(&t,R19_TOOL,VFS_READ,VFS_DENY_NONE,0);CHECK(busy>=0);
    CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(same_file(R19_TOOL,helper_old,sizeof(helper_old)-1) && kernel_exists("C:/System/drivers/_ndp.pending"));
    CHECK(!vfs_close(&t,busy));vfs_table_destroy(&t);
    sysvc_pack_test_reboot();CHECK(!sysvc_pack_recover(reason));
    CHECK(same_file(R19_TOOL,helper_new,sizeof(helper_new)-1) && !kernel_exists("C:/System/drivers/_ndp.pending"));
    CHECK(same_file("C:/System/drivers/netpkg/o01.ndp",helper_old,sizeof(helper_old)-1));
    CHECK(!uninstall(&admin,reason) && volume_original() && volume_clean());cases++;
    /* A foreign change to a D: target after installation is kept. */
    make_volume_manifest();CHECK(!install(&admin,"/Program Files/pack",reason) && volume_installed());
    kernel_file(R19_MEDIA,"other",5);
    CHECK(!uninstall(&admin,reason) && same_file(R19_MEDIA,"other",5));
    { struct vfs_table v;CHECK(!vfs_table_init(&vfs,&v,2));CHECK(!vfs_delete(&v,R19_MEDIA));vfs_table_destroy(&v); }
    CHECK(volume_original());cases++;
    /* DIRID 1 on the system volume: the media folder below C:\, renamed
     * originals as round 18. */
    kernel_mkdir("C:/Media");kernel_mkdir("C:/Media/Net");
    make_volume_manifest();memset(manifest->media,0,sizeof(manifest->media));strcpy(manifest->media,"C:\\Media\\Net");ndp_seal(manifest);
    CHECK(ndp_manifest_valid(manifest));
    CHECK(!install(&admin,"/Program Files/pack",reason) && same_file("C:/Media/Net/EL99XRUN.OUT",typhoon,sizeof(typhoon)-1));
    CHECK(!uninstall(&admin,reason) && !kernel_exists("C:/Media/Net/EL99XRUN.OUT") && volume_original());cases++;
    make_manifest(0);
    printf("fx-ndis round 19 H16 driver pack files on another volume: %u cases (DIRID -1 and DIRID 1 on D:, originals kept by "
           "copy, %u install and %u removal cuts with double recovery, interrupted rollback, %u interrupted renames, restart "
           "replacement, foreign change, DIRID 1 on C:) PASS\n",cases,(unsigned)(sizeof(steps)/sizeof(steps[0])),
           (unsigned)(sizeof(remove_steps)/sizeof(remove_steps[0])),cuts);
}
/* fx-ndis round 21 (lead decision 1): NdisWriteConfiguration's sealed record
 * in the installed package's directory, through the store lock: durable
 * replacement, every cut, the newer valid record after a reboot, removal. */
#include "src/kernel/ndis/config_store.h"
#define R21_CONFIG "C:/System/drivers/netpkg/config.ndp"
#define R21_NEXT "C:/System/drivers/netpkg/config.tmp"
static int r21_entries(void *ctx,unsigned i,struct ndis_config_entry *e)
{
    static const struct ndis_config_entry list[2]={{"adapter/","NetworkAddress",NDP_STRING,13,(const uint8_t *)"00a0c9112233"},
                                                   {"adapter/","Speed",NDP_DWORD,4,(const uint8_t *)"\x64\0\0\0"}};
    (void)ctx;if(i>=2) return 0;*e=list[i];return 1;
}
static size_t r21_record(uint32_t sequence,uint8_t *out,size_t cap)
{ size_t n=0;CHECK(ndis_config_encode(out,cap,sequence,manifest->seal,r21_entries,0,&n));return n; }
static uint32_t r21_loaded(void)
{
    uint8_t out[1024];size_t n=0;uint32_t sequence=0;
    int e=sysvc_pack_config_load("netpkg",manifest->seal,out,sizeof(out),&n);
    if(e) return e==-ENOENT?0:UINT32_MAX;
    CHECK(ndis_config_decode(out,n,manifest->seal,&sequence,0,0));return sequence;
}
static void test_driver_pack_round21(void)
{
    char reason[160];unsigned cases=0;uint8_t record[1024];size_t n;
    make_volume_manifest();
    int r=install(&admin,"/Program Files/pack",reason);
    if(r) printf("round 21 install: %d %s\n",r,reason);
    CHECK(!r && volume_installed());
    CHECK(r21_loaded()==0);                                                          /* first boot: no record */
    n=r21_record(1,record,sizeof(record));
    CHECK(!sysvc_pack_config_store("netpkg",manifest->seal,record,n));
    CHECK(kernel_exists(R21_CONFIG) && !kernel_exists(R21_NEXT) && same_file(R21_CONFIG,record,n) && r21_loaded()==1);cases++;
    /* A cut after the new record is durable, before the replacement: the newer record is read back. */
    n=r21_record(2,record,sizeof(record));pack_cut_step="config-written";pack_cut_hit=false;
    CHECK(sysvc_pack_config_store("netpkg",manifest->seal,record,n)==-EIO && pack_cut_hit);
    pack_cut_step=NULL;pack_cut_hit=false;
    CHECK(kernel_exists(R21_NEXT) && r21_loaded()==2);cases++;
    /* The next store completes over the leftover. */
    n=r21_record(3,record,sizeof(record));
    CHECK(!sysvc_pack_config_store("netpkg",manifest->seal,record,n) && !kernel_exists(R21_NEXT) && r21_loaded()==3);cases++;
    /* A cut after the replacement: already the new state. */
    n=r21_record(4,record,sizeof(record));pack_cut_step="config-replaced";pack_cut_hit=false;
    CHECK(sysvc_pack_config_store("netpkg",manifest->seal,record,n)==-EIO && pack_cut_hit);
    pack_cut_step=NULL;pack_cut_hit=false;CHECK(r21_loaded()==4);cases++;
    /* A cut inside the replacement (config.ndp deleted, the rename not done): config.tmp alone is read. */
    n=r21_record(5,record,sizeof(record));pack_cut_step="config-written";
    CHECK(sysvc_pack_config_store("netpkg",manifest->seal,record,n)==-EIO);pack_cut_step=NULL;pack_cut_hit=false;
    { struct vfs_table t;CHECK(!vfs_table_init(&vfs,&t,2));CHECK(!vfs_delete(&t,R21_CONFIG));vfs_table_destroy(&t); }
    CHECK(!kernel_exists(R21_CONFIG) && r21_loaded()==5);cases++;
    CHECK(!sysvc_pack_config_store("netpkg",manifest->seal,record,n) && r21_loaded()==5 && !kernel_exists(R21_NEXT));cases++;
    /* A torn config.tmp (any byte) never replaces the durable record. */
    n=r21_record(6,record,sizeof(record));record[n/2]^=1;kernel_file(R21_NEXT,record,n);
    CHECK(r21_loaded()==5);kernel_file(R21_NEXT,record,7);CHECK(r21_loaded()==5);cases++;
    /* Refusals: an invalid record, another package's seal, a package transaction in progress. */
    CHECK(sysvc_pack_config_store("netpkg",manifest->seal,record,n)==-EINVAL);
    uint8_t other[32];memcpy(other,manifest->seal,32);other[0]^=1;
    size_t m=0;CHECK(ndis_config_encode(record,sizeof(record),7,other,r21_entries,0,&m));
    CHECK(sysvc_pack_config_store("netpkg",other,record,m)==-ESTALE && r21_loaded()==5);
    n=r21_record(7,record,sizeof(record));
    CHECK(sysvc_pack_config_store("nopkg",manifest->seal,record,n)==-ESTALE);
    CHECK(sysvc_pack_config_store("..",manifest->seal,record,n)==-EINVAL);
    kernel_mkdir("C:/System/drivers/_ndp.transaction");
    CHECK(sysvc_pack_config_store("netpkg",manifest->seal,record,n)==-EBUSY && r21_loaded()==UINT32_MAX);
    { struct vfs_table t;CHECK(!vfs_table_init(&vfs,&t,2));CHECK(!vfs_rmdir(&t,"C:/System/drivers/_ndp.transaction"));vfs_table_destroy(&t); }
    CHECK(r21_loaded()==5);cases+=3;
    /* Removal takes the record (and a leftover config.tmp) with the package. */
    CHECK(!uninstall(&admin,reason) && volume_original() && volume_clean() && !kernel_exists(R21_CONFIG));cases++;
    printf("fx-ndis round 21 H16 driver pack written configuration: %u cases (durable replacement, cuts after the write, "
           "after and inside the replacement, torn temporary, other seal/package, transaction busy, removal) PASS\n",cases);
}
/* fx-ndis round 22 (lead decision 4): an update carries the written
 * configuration to the new package, bound to its seal, inside the update
 * transaction: every cut rolls back to the previous package's own record or
 * forward to the new package's; same-name and renamed updates. */
static bool r22_config_is(const char *package,const uint8_t seal[32],uint32_t sequence)
{
    uint8_t expected[1024],observed[1024];size_t n=0,count=0;char path[96];
    CHECK(ndis_config_encode(expected,sizeof(expected),sequence,seal,r21_entries,0,&n));
    snprintf(path,sizeof(path),"C:/System/drivers/%s/config.ndp",package);
    return !kernel_read(path,observed,sizeof(observed),&count) && count==n && !memcmp(observed,expected,n);
}
static void test_driver_pack_round22(void)
{
    char reason[160];unsigned cases=0;uint8_t record[1024],old_seal[32];size_t n;
    const char *steps[]={"stage-verified","begin-prepared","begin-durable","previous-detached",
        "next-published","apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    const unsigned count=(unsigned)(sizeof(steps)/sizeof(steps[0]));
    for(unsigned renamed=0;renamed<2;renamed++) for(unsigned step=0;step<=count;step++) {
        make_manifest(0);strcpy(manifest->name,"Previous package");ndp_seal(manifest);
        CHECK(!install(&admin,"/Program Files/pack",reason));
        memcpy(old_seal,manifest->seal,32);
        n=r21_record(9,record,sizeof(record));
        CHECK(!sysvc_pack_config_store("netpkg",old_seal,record,n));
        strcpy(manifest->name,"Replacement package");if(renamed) strcpy(manifest->package,"replacement");
        ndp_seal(manifest);CHECK(memcmp(old_seal,manifest->seal,32));
        bool cut=step<count;
        if(cut) {
            pack_cut_step=steps[step];pack_cut_hit=false;
            CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
            pack_cut_step=NULL;pack_cut_hit=false;
            CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        } else CHECK(!install(&admin,"/Program Files/pack",reason) && strstr(reason,"Driver updated"));
        bool committed=!cut || step>=6;
        const char *selected=committed && renamed?"replacement":"netpkg";
        CHECK(r22_config_is(selected,committed?manifest->seal:old_seal,9));
        if(committed && renamed) CHECK(!kernel_exists("C:/System/drivers/netpkg"));
        CHECK(!kernel_exists("C:/System/drivers/netpkg.stage") && !kernel_exists("C:/System/drivers/replacement.stage") &&
              !kernel_exists("C:/System/drivers/netpkg.remove") && !kernel_exists("C:/System/drivers/_ndp.transaction"));
        /* The carried record is read back under the installed package's seal. */
        if(!committed) memcpy(manifest->seal,old_seal,32);
        uint8_t out[1024];size_t got=0;uint32_t sequence=0;
        CHECK(!sysvc_pack_config_load(selected,manifest->seal,out,sizeof(out),&got) &&
              ndis_config_decode(out,got,manifest->seal,&sequence,0,0) && sequence==9);
        if(!committed) { strcpy(manifest->name,"Previous package");strcpy(manifest->package,"netpkg");ndp_seal(manifest); }
        char path[96];snprintf(path,sizeof(path),"C:/System/drivers/%s/config.ndp",selected);
        CHECK(!uninstall(&admin,reason) && !kernel_exists(path));cases++;
    }
    /* No record: nothing carried. A newer valid config.tmp is the one carried;
     * an invalid record is not carried and does not block the update. */
    make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason));
    strcpy(manifest->name,"Replacement package");ndp_seal(manifest);
    CHECK(!install(&admin,"/Program Files/pack",reason) && !kernel_exists(R21_CONFIG));
    CHECK(!uninstall(&admin,reason));cases++;
    make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason));memcpy(old_seal,manifest->seal,32);
    n=r21_record(3,record,sizeof(record));CHECK(!sysvc_pack_config_store("netpkg",old_seal,record,n));
    n=r21_record(4,record,sizeof(record));kernel_file(R21_NEXT,record,n);
    strcpy(manifest->name,"Replacement package");ndp_seal(manifest);
    CHECK(!install(&admin,"/Program Files/pack",reason) && r22_config_is("netpkg",manifest->seal,4) && !kernel_exists(R21_NEXT));
    CHECK(!uninstall(&admin,reason));cases++;
    make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason));
    n=r21_record(5,record,sizeof(record));record[n-1]^=1;kernel_file(R21_CONFIG,record,n);
    strcpy(manifest->name,"Replacement package");ndp_seal(manifest);
    CHECK(!install(&admin,"/Program Files/pack",reason) && !kernel_exists(R21_CONFIG));
    CHECK(!uninstall(&admin,reason));cases++;
    /* The same package reinstalled (same seal) keeps its record. */
    make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason));
    n=r21_record(6,record,sizeof(record));CHECK(!sysvc_pack_config_store("netpkg",manifest->seal,record,n));
    CHECK(!install(&admin,"/Program Files/pack",reason) && r22_config_is("netpkg",manifest->seal,6));
    CHECK(!uninstall(&admin,reason) && !kernel_exists(R21_CONFIG));cases++;
    /* The reseal itself: an invalid record or a wrong previous seal changes nothing. */
    n=r21_record(7,record,sizeof(record));uint8_t copy[1024];memcpy(copy,record,n);uint8_t other[32];
    memcpy(other,manifest->seal,32);other[5]^=0x40;
    CHECK(!ndis_config_reseal(record,n,other,other) && !memcmp(copy,record,n));
    record[60]^=1;memcpy(copy,record,n);CHECK(!ndis_config_reseal(record,n,manifest->seal,other) && !memcmp(copy,record,n));
    record[60]^=1;CHECK(ndis_config_reseal(record,n,manifest->seal,other) && ndis_config_decode(record,n,other,0,0,0) &&
                        !ndis_config_decode(record,n,manifest->seal,0,0,0));cases++;
    make_manifest(0);
    printf("fx-ndis round 22 H16 driver update keeps the written configuration: %u cases (%u cuts x same-name/renamed with "
           "double recovery, no record, newer config.tmp, invalid record, same seal, reseal refusals) PASS\n",cases,count);
}
/* fx-ndis round 30 (round 29 lead decision 2): RenFiles, UpdateInis and
 * UpdateIniFields through the real SYSTEM transaction: the rename and the
 * INI edits applied, recorded (the old name's bytes as the package's
 * original, the INI change log uNN.ndp), undone exactly by removal while a
 * user's and another package's lines stay, carried by a same-name update,
 * rolled back at every durable cut of an install and a removal. */
#define R30_INI "C:/Windows/SYSTEM.INI"
#define R30_OLD "C:/Windows/SYSTEM/chipscpl.cpl"
#define R30_NEW "C:/Windows/SYSTEM/chipscpl.cp0"
static const char r30_base[]="[boot]\r\ndrivers=mmsystem.dll msmixmgr.dll power.drv\r\n\r\n"
    "[386Enh]\r\ndevice=vtbd.386\r\nNetwork=*vnetsup\r\nTimerCriticalSection=5000\r\n";
static const char r30_edited[]="[boot]\r\ndrivers=mmsystem.dll power.drv\r\n\r\n"
    "[386Enh]\r\ndevice=vtbd.386\r\nTimerCriticalSection=10000\r\nNetHeapSize=42\r\n";
static const char r30_cpl[]="MZ chips control panel applet";
static bool r30_text(const char *path,const char *text)
{
    static char buf[4096];size_t got=0;
    bool same=!kernel_read(path,buf,sizeof(buf),&got) && got==strlen(text) && !memcmp(buf,text,got);
    if(!same) printf("round 30: %s is <%.*s>\n",path,(int)got,buf);
    return same;
}
static void r30_manifest(const char *package,unsigned slot,bool other)
{
    make_manifest(0);
    if(package) { strcpy(manifest->package,package);manifest->device.slot=slot; }
    struct ndp_build b={0};CHECK(!ndp_build_load(&b,manifest));
    if(!other) {
        struct ndp_setup_view ren={.kind=NDP_SETUP_RENAME,.dirid=11,.line=1,.inf="netdrv.inf",.section="Ren",.subdir="",.name="chipscpl.cp0",
                                   .fields=1,.field={"chipscpl.cpl"}};
        struct ndp_setup_view add={.kind=NDP_SETUP_INI,.dirid=10,.line=2,.inf="netdrv.inf",.section="Inis",.subdir="",.name="SYSTEM.INI",
                                   .fields=3,.field={"386Enh","","NetHeapSize=42"}};
        struct ndp_setup_view rep=add;rep.line=3;rep.field[1]="TimerCriticalSection=";rep.field[2]="TimerCriticalSection=10000";
        struct ndp_setup_view del=add;del.line=4;del.field[1]="Network=";del.field[2]="";
        struct ndp_setup_view fld={.kind=NDP_SETUP_INI_FIELDS,.dirid=10,.line=5,.inf="netdrv.inf",.section="Fields",.subdir="",
                                   .name="SYSTEM.INI",.fields=4,.field={"boot","drivers","msmixmgr.dll",""}};
        CHECK(!ndp_build_setup(&b,&ren) && !ndp_build_setup(&b,&add) && !ndp_build_setup(&b,&rep) && !ndp_build_setup(&b,&del) &&
              !ndp_build_setup(&b,&fld));
    } else {
        struct ndp_setup_view add={.kind=NDP_SETUP_INI,.dirid=10,.line=2,.inf="netdrv.inf",.section="Inis",.subdir="",.name="SYSTEM.INI",
                                   .fields=3,.field={"386Enh","","device=other.386"}};
        CHECK(!ndp_build_setup(&b,&add));
    }
    CHECK(!ndp_build_finish_into(&b,manifest,NDP_MANIFEST_MAX));ndp_build_free(&b);
    ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest) && ndp_manifest_file_effects(manifest) && ndp_setup_count(manifest)==(other?1u:5u));
}
static bool r30_original(void)
{
    return r30_text(R30_INI,r30_base) && same_file(R30_OLD,r30_cpl,sizeof(r30_cpl)-1) && !kernel_exists(R30_NEW) &&
           !kernel_exists("C:/System/drivers/netpkg") && !kernel_exists("C:/System/drivers/_ndp.transaction") &&
           !kernel_exists("C:/System/drivers/netpkg.stage");
}
static bool r30_installed(void)
{
    return r30_text(R30_INI,r30_edited) && same_file(R30_NEW,r30_cpl,sizeof(r30_cpl)-1) && !kernel_exists(R30_OLD) &&
           kernel_exists("C:/System/drivers/netpkg/files.ndp") && installed_valid() && !kernel_exists("C:/System/drivers/_ndp.transaction");
}
static void test_driver_pack_round30(void)
{
    char reason[160];unsigned cases=0;
    { int e=make_dir("/Windows/SYSTEM");CHECK(!e || e==-EEXIST); }
    kernel_file(R30_INI,r30_base,sizeof(r30_base)-1);kernel_file(R30_OLD,r30_cpl,sizeof(r30_cpl)-1);
    r30_manifest(NULL,0,false);
    int r=install(&admin,"/Program Files/pack",reason);
    if(r) printf("round 30 install: %d %s\n",r,reason);
    CHECK(!r && r30_installed());
    /* Owned in plan order: the new name (no original), the old name (its
     * bytes, o01.ndp), then the INI file's change log (u02.ndp). */
    CHECK(same_file("C:/System/drivers/netpkg/o01.ndp",r30_cpl,sizeof(r30_cpl)-1) && kernel_exists("C:/System/drivers/netpkg/u02.ndp") &&
          !kernel_exists("C:/System/drivers/netpkg/o00.ndp") && !kernel_exists("C:/System/drivers/netpkg/o02.ndp"));
    /* A same-name update keeps the rename and the edits, nothing doubled. */
    CHECK(!install(&admin,"/Program Files/pack",reason) && r30_installed());
    CHECK(!uninstall(&admin,reason) && r30_original());cases+=3;
    /* A user's later line in the same section stays after removal, the
     * package's lines go and its replaced and deleted lines come back. */
    r30_manifest(NULL,0,false);CHECK(!install(&admin,"/Program Files/pack",reason) && r30_installed());
    static char user[512];snprintf(user,sizeof(user),"%sdevice=user.386\r\n",r30_edited);kernel_file(R30_INI,user,strlen(user));
    CHECK(!uninstall(&admin,reason));
    snprintf(user,sizeof(user),"%sdevice=user.386\r\n",r30_base);CHECK(r30_text(R30_INI,user));
    kernel_file(R30_INI,r30_base,sizeof(r30_base)-1);CHECK(r30_original());cases++;
    /* A line the package replaced and the user changed again is the user's. */
    r30_manifest(NULL,0,false);CHECK(!install(&admin,"/Program Files/pack",reason) && r30_installed());
    { static char changed[512];snprintf(changed,sizeof(changed),"%s",r30_edited);char *at=strstr(changed,"=10000");CHECK(at);memcpy(at,"=20000",6);
      kernel_file(R30_INI,changed,strlen(changed));CHECK(!uninstall(&admin,reason));
      snprintf(changed,sizeof(changed),"%s",r30_base);at=strstr(changed,"=5000");CHECK(at);
      memmove(at+6,at+5,strlen(at+5)+1);memcpy(at,"=20000",6);CHECK(r30_text(R30_INI,changed)); }
    kernel_file(R30_INI,r30_base,sizeof(r30_base)-1);CHECK(r30_original());cases++;
    /* Another package editing the same INI file: each removal undoes only
     * its own lines, in either order. */
    r30_manifest(NULL,0,false);CHECK(!install(&admin,"/Program Files/pack",reason));
    r30_manifest("otherpkg",4,true);CHECK(!install(&admin,"/Program Files/pack",reason));
    snprintf(user,sizeof(user),"%sdevice=other.386\r\n",r30_edited);CHECK(r30_text(R30_INI,user));
    struct ndp_manifest *other=malloc(manifest->size);CHECK(other);memcpy(other,manifest,manifest->size);
    r30_manifest(NULL,0,false);CHECK(!uninstall(&admin,reason));
    snprintf(user,sizeof(user),"%sdevice=other.386\r\n",r30_base);CHECK(r30_text(R30_INI,user));
    memcpy(manifest,other,other->size);CHECK(!uninstall(&admin,reason) && r30_text(R30_INI,r30_base));
    CHECK(!kernel_exists("C:/System/drivers/otherpkg"));
    r30_manifest(NULL,0,false);CHECK(!install(&admin,"/Program Files/pack",reason));
    memcpy(manifest,other,other->size);CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(!uninstall(&admin,reason));r30_manifest(NULL,0,false);CHECK(r30_installed());
    CHECK(!uninstall(&admin,reason) && r30_original());free(other);cases+=2;
    /* A rename whose old file is absent is skipped (SetupAPI's default
     * callback skips a failed rename); the INI edits still apply. */
    { struct vfs_table t;CHECK(!vfs_table_init(&vfs,&t,2));CHECK(!vfs_delete(&t,R30_OLD));vfs_table_destroy(&t); }
    r30_manifest(NULL,0,false);CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(r30_text(R30_INI,r30_edited) && !kernel_exists(R30_NEW) && !kernel_exists(R30_OLD));
    CHECK(!uninstall(&admin,reason) && r30_text(R30_INI,r30_base));
    kernel_file(R30_OLD,r30_cpl,sizeof(r30_cpl)-1);CHECK(r30_original());cases++;
    /* A durable cut at every boundary of an install, then two recoveries. */
    const char *steps[]={"stage-verified","files-prepared","begin-prepared","begin-durable","next-published",
        "files-applied","apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    for(unsigned step=0;step<sizeof(steps)/sizeof(steps[0]);step++) {
        r30_manifest(NULL,0,false);pack_cut_step=steps[step];pack_cut_hit=false;
        CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        if(step>=7) { CHECK(r30_installed());CHECK(!uninstall(&admin,reason)); }
        CHECK(r30_original());cases++;
    }
    /* The same for a removal. */
    const char *remove_steps[]={"files-prepared","begin-prepared","begin-durable","previous-detached","files-applied",
        "apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    for(unsigned step=0;step<sizeof(remove_steps)/sizeof(remove_steps[0]);step++) {
        r30_manifest(NULL,0,false);CHECK(!install(&admin,"/Program Files/pack",reason) && r30_installed());
        pack_cut_step=remove_steps[step];pack_cut_hit=false;
        CHECK(uninstall(&admin,reason)==-EIO && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        if(step<6) { CHECK(r30_installed());CHECK(!uninstall(&admin,reason)); }
        CHECK(r30_original());cases++;
    }
    /* Rollback after the files were applied, interrupted itself once. */
    r30_manifest(NULL,0,false);pack_cut_step="files-applied";pack_cut_hit=false;
    CHECK(install(&admin,"/Program Files/pack",reason)==-EIO && pack_cut_hit);
    pack_cut_step="files-restored";pack_cut_hit=false;
    CHECK(sysvc_pack_recover(reason)==-EIO && pack_cut_hit);
    pack_cut_step=NULL;pack_cut_hit=false;
    CHECK(!sysvc_pack_recover(reason) && r30_original());cases++;
    make_manifest(0);
    printf("fx-ndis round 30 H16 driver pack RenFiles and INI edits: %u cases (install, same-name update, removal, a user's "
           "line and a user-changed line kept, another package's lines kept in either removal order, skipped rename, "
           "%u install and %u removal cuts with double recovery, interrupted rollback) PASS\n",
           cases,(unsigned)(sizeof(steps)/sizeof(steps[0])),(unsigned)(sizeof(remove_steps)/sizeof(remove_steps[0])));
}
static void test_driver_pack_round28(void);   /* defined with the live-path helpers */
static void test_driver_pack_round32(void);   /* defined with the live-path helpers */
static void test_driver_pack_round33a(void);   /* fx-ndis round 33 (agent A): r33a_release.inc */
static void test_driver_pack_files_suite(void)
{
    manifest=calloc(1,NDP_MANIFEST_MAX); CHECK(manifest);   /* round 14: room for a v8 record */
    { int made=make_dir("/Program Files/pack/bin"); CHECK(!made || made==-EEXIST); }
    kernel_file("C:/Program Files/pack/bin/netdrv.sys",driver_bytes,sizeof(driver_bytes)-1);
    kernel_file("C:/Program Files/pack/netdrv.inf",inf_bytes,sizeof(inf_bytes)-1);
    test_driver_pack_files();
    test_driver_pack_round12();
    test_driver_pack_round18();
    test_driver_pack_round19();
    test_driver_pack_round21();
    test_driver_pack_round22();
    test_driver_pack_round28();
    test_driver_pack_round30();
    test_driver_pack_round32();
    test_driver_pack_round33a();
    free(manifest); manifest=0;
}
/* Frozen-store calls use real service CONNECT/ACCEPT, retained endpoint leases,
 * production user copies and FAT/VFS. Only PCI hardware remains a fake. */
struct snapshot_link { struct actor *client; struct ciuki_security_link near,far; };
static struct snapshot_link snapshot_link(struct actor *client)
{
    struct snapshot_link l={.client=client};uint32_t result=0;
    struct ciuki_security_link in={.version=1,.size=64,.service=CIUKI_SECURITY_SERVICE_REGISTRY};
    as(client);CHECK(!channel_security_link(client->p,CIUKI_SECURITY_SERVICE_CONNECT,&in,&l.near,&result));
    as(&systemp);CHECK(!channel_security_link(systemp.p,CIUKI_SECURITY_SERVICE_ACCEPT,&in,&l.far,&result));
    return l;
}
static void snapshot_unlink(struct snapshot_link *l)
{
    as(l->client);CHECK(!file_close(l->client->p,l->near.endpoint_fd));
    as(&systemp);CHECK(!file_close(systemp.p,l->far.endpoint_fd));
}
static struct nds_request snapshot_request(struct snapshot_link *l,unsigned action)
{
    return (struct nds_request){.version=1,.size=sizeof(struct nds_request),.action=action,
        .endpoint=l->far.endpoint_fd,.generation=l->far.endpoint_generation};
}
static int snapshot_begin(struct snapshot_link *l,const char *root,struct nds_request *r)
{
    *r=snapshot_request(l,NDS_OPEN);
    r->manifest=systemp.data;r->manifest_bytes=manifest->size;
    r->sources=systemp.data+manifest->size;r->source_bytes=manifest->file_count*192;
    r->root=r->sources+r->source_bytes;r->root_bytes=(uint32_t)strlen(root)+1;
    as(&systemp);CHECK(!ua_write(systemp.p->memory,r->manifest,manifest,manifest->size));
    CHECK(!ua_write(systemp.p->memory,r->sources,sources,r->source_bytes));
    CHECK(!ua_write(systemp.p->memory,r->root,root,r->root_bytes));
    return service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,r,sizeof(*r));
}
static struct nds_request snapshot_access(struct snapshot_link *l,const struct nds_request *opened,unsigned action)
{
    struct nds_request r=snapshot_request(l,action);r.token_lo=opened->token_lo;r.token_hi=opened->token_hi;return r;
}
static int snapshot_end(struct snapshot_link *l,const struct nds_request *opened)
{
    struct nds_request r=snapshot_access(l,opened,NDS_CLOSE);
    return service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r));
}
static unsigned snapshot_watch_refs(void)
{
    unsigned n=0;for(unsigned i=0;i<VFS_VERSION_PINS;i++) n+=vfs.version_watches[i].refs;return n;
}
static void pack_put32(uint8_t *p,uint32_t n)
{ for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(n>>(i*8)); }
/* The kernel transports opaque trusted-broker bytes, not CRG/plan authority.
 * Here the bounded NDJ1 envelope has authored dummy plan/baseline contents;
 * the separate real participant test verifies all nested records and replay. */
#define LIVE_PLAN_BYTES ((uint32_t)(sizeof(struct ndp_reg_plan)+NDP_REG_LEDGER_EMPTY+32u))
/* fx-ndis round 32: the installed package whose manifest is the OLD part
 * (NULL: the fixture's netpkg). */
static const char *envelope_package;
static uint8_t *checkpoint_envelope(const struct nds_request *opened,size_t *bytes)
{
    size_t next=opened->flags&NDS_NEXT?manifest->size:0,old=opened->flags&NDS_OLD?manifest->size:0;
    /* fx-ndis round 15: the smallest v3 plan (header, empty ledger, seal);
     * live_envelope fills it. */
    *bytes=64+360+next+old+LIVE_PLAN_BYTES+64+40+32;
    uint8_t *p=calloc(1,*bytes);CHECK(p);memcpy(p,"NDJ1",4);
    pack_put32(p+4,1);pack_put32(p+8,64);pack_put32(p+12,(uint32_t)*bytes);
    pack_put32(p+16,opened->flags);pack_put32(p+20,1);pack_put32(p+24,(uint32_t)next);
    pack_put32(p+28,(uint32_t)old);pack_put32(p+32,LIVE_PLAN_BYTES);pack_put32(p+36,180);pack_put32(p+40,64);
    pack_put32(p+64,1000);
    if(next) memcpy(p+424,manifest,next);
    if(old) {
        char path[128];snprintf(path,sizeof(path),"C:/System/drivers/%s/manifest.ndp",envelope_package?envelope_package:"netpkg");
        size_t n=0;CHECK(!kernel_read(path,p+424+next,old,&n) && n==old);
    }
    sha256(p,*bytes-32,p+*bytes-32);return p;
}
static int checkpoint_upload_flags(struct snapshot_link *link,const struct nds_request *opened,const uint8_t *data,size_t bytes,unsigned flags)
{
    for(uint32_t at=0;at<bytes;) {
        struct nds_request r=snapshot_access(link,opened,NDS_CHECKPOINT);
        r.manifest_bytes=(uint32_t)bytes;r.offset=at;r.bytes=(uint32_t)bytes-at;if(r.bytes>NDS_PAGE) r.bytes=NDS_PAGE;
        r.buffer=systemp.data;as(&systemp);CHECK(!ua_write(systemp.p->memory,r.buffer,data+at,r.bytes));
        int e=service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r));if(e) return e;at+=r.bytes;
    }
    struct nds_request r=snapshot_access(link,opened,NDS_SEAL);
    r.flags=flags;
    return service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r));
}
static int checkpoint_upload(struct snapshot_link *link,const struct nds_request *opened,const uint8_t *data,size_t bytes)
{ return checkpoint_upload_flags(link,opened,data,bytes,0); }
static struct nds_request checkpoint_recovery(unsigned action,const struct nds_request *opened)
{
    struct nds_request r={.version=1,.size=sizeof(r),.action=action};
    if(opened) { r.token_lo=opened->token_lo;r.token_hi=opened->token_hi; }return r;
}
static void test_checkpoint_journal(struct snapshot_link *link)
{
    const char *cuts[]={NULL,"checkpoint-prepared","checkpoint-durable","recovered-rollback","journal-retired","journal-cleared"};
    char reason[160];make_manifest(0);
    for(unsigned previous=0;previous<2;previous++) for(unsigned cut=0;cut<sizeof(cuts)/sizeof(cuts[0]);cut++) {
        if(previous) CHECK(!install(&admin,"/Program Files/pack",reason));
        struct nds_request opened,r,recovery;
        CHECK(!snapshot_begin(link,"/Program Files/pack",&opened));
        size_t bytes=0;uint8_t *payload=checkpoint_envelope(&opened,&bytes);
        r=snapshot_access(link,&opened,NDS_CHECKPOINT);r.manifest_bytes=(uint32_t)bytes;r.offset=1;r.bytes=1;r.buffer=systemp.data;
        CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EINVAL);
        r.offset=0;r.manifest_bytes=NDS_CHECKPOINT_MAX+1;CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EINVAL);
        if(cut==1 || cut==2) { pack_cut_step=cuts[cut];pack_cut_hit=false; }
        int e=checkpoint_upload(link,&opened,payload,bytes);
        CHECK(e==((cut==1 || cut==2)?-EIO:0));
        if(cut==1 || cut==2) CHECK(pack_cut_hit);
        /* Closing/dying must keep durable BEGIN + stage for broker recovery. */
        CHECK(snapshot_end(link,&opened)<0);
        pack_cut_step=NULL;pack_cut_hit=false;
        if(cut==1) {
            CHECK(!sysvc_pack_recover(reason));
            CHECK(!kernel_exists("C:/System/drivers/_ndp.transaction") && !kernel_exists("C:/System/drivers/netpkg.stage"));
        } else {
            CHECK(sysvc_pack_recover(reason)==-EAGAIN);
            CHECK(kernel_exists("C:/System/drivers/_ndp.transaction/checkpoint.ndp") && kernel_exists("C:/System/drivers/netpkg.stage"));
            if(!previous && !cut) {
                /* A sharing/transport EAGAIN before the durable decision is
                 * known must not be mistaken for the registry-pending marker. */
                uint8_t invalid[32]={0};kernel_file("C:/System/drivers/_ndp.transaction/commit.ndp",invalid,32);
                struct vfs_table *held=calloc(1,sizeof(*held));CHECK(held);CHECK(!vfs_table_init(&vfs,held,2));
                int fd=vfs_open(held,"C:/System/drivers/_ndp.transaction/commit.ndp",VFS_READ,VFS_DENY_ALL,0);CHECK(fd>=0);
                struct nds_request denied=checkpoint_recovery(NDS_RECOVER_OPEN,NULL);
                CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&denied,sizeof(denied))<0 && !(denied.token_lo|denied.token_hi));
                CHECK(!vfs_close(held,fd) && !vfs_delete(held,"C:/System/drivers/_ndp.transaction/commit.ndp"));
                vfs_table_destroy(held);free(held);
            }
            recovery=checkpoint_recovery(NDS_RECOVER_OPEN,NULL);
            CHECK(service(&alice,CIUKI_RECOVERY_DRIVER_PACK,&recovery,sizeof(recovery))==-EPERM);
            CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&recovery,sizeof(recovery)) && !recovery.flags && recovery.manifest_bytes==bytes);
            uint8_t digest[32];sha256(payload,bytes,digest);CHECK(!memcmp(digest,recovery.name,32));
            struct nds_request busy=checkpoint_recovery(NDS_RECOVER_OPEN,NULL);
            CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&busy,sizeof(busy))==-EBUSY);
            CHECK(install(&admin,"/Program Files/pack",reason)<0);
            /* Read exact frozen bytes, short final page/EOF and stale tokens. */
            uint8_t page[NDS_PAGE];
            for(uint32_t at=0;at<bytes;) {
                r=checkpoint_recovery(NDS_RECOVER_READ,&recovery);r.offset=at;r.bytes=NDS_PAGE;r.buffer=systemp.data;
                CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r)) && r.bytes && r.bytes<=bytes-at);
                CHECK(!ua_read(systemp.p->memory,page,r.buffer,r.bytes));CHECK(!memcmp(page,payload+at,r.bytes));at+=r.bytes;
            }
            r=checkpoint_recovery(NDS_RECOVER_READ,&recovery);r.offset=(uint32_t)bytes;r.bytes=1;r.buffer=systemp.data;
            CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r)) && !r.bytes);
            r=checkpoint_recovery(NDS_RECOVER_CLOSE,&recovery);r.token_lo^=0x80000000u;
            CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-ESTALE);
            r=checkpoint_recovery(NDS_RECOVER_CLOSE,&recovery);CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r)));
            CHECK(sysvc_pack_recover(reason)==-EAGAIN); /* CLOSE is no acknowledgement. */
            /* Whole-file and decision tampering both close admission. */
            uint8_t saved=payload[bytes-40];payload[bytes-40]^=1;
            kernel_file("C:/System/drivers/_ndp.transaction/checkpoint.ndp",payload,bytes);
            r=checkpoint_recovery(NDS_RECOVER_OPEN,NULL);CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EILSEQ);
            CHECK(kernel_exists("C:/System/drivers/netpkg.stage/manifest.ndp"));
            payload[bytes-40]=saved;kernel_file("C:/System/drivers/_ndp.transaction/checkpoint.ndp",payload,bytes);
            recovery=checkpoint_recovery(NDS_RECOVER_OPEN,NULL);CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&recovery,sizeof(recovery)));
            if(!previous && !cut) {
                uint8_t begin[272];size_t got=0;CHECK(!kernel_read("C:/System/drivers/_ndp.transaction/begin.ndp",begin,sizeof(begin),&got) && got==sizeof(begin));
                kernel_file("C:/System/drivers/_ndp.transaction/commit.ndp",begin+204,32);
                r=checkpoint_recovery(NDS_RECOVER_FINISH,&recovery);CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-ESTALE);
                struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
                CHECK(!vfs_delete(t,"C:/System/drivers/_ndp.transaction/commit.ndp"));vfs_table_destroy(t);free(t);
                CHECK(kernel_exists("C:/System/drivers/netpkg.stage/manifest.ndp"));
            }
            if(cut>=3) { pack_cut_step=cuts[cut];pack_cut_hit=false; }
            r=checkpoint_recovery(NDS_RECOVER_FINISH,&recovery);e=service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r));
            CHECK(e==(cut>=3?-EIO:0));
            if(cut>=3) {
                CHECK(pack_cut_hit);pack_cut_step=NULL;pack_cut_hit=false;
                r=checkpoint_recovery(NDS_RECOVER_CLOSE,&recovery);CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r)));
                recovery=checkpoint_recovery(NDS_RECOVER_OPEN,NULL);e=service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&recovery,sizeof(recovery));
                if(cut==3) { CHECK(!e);r=checkpoint_recovery(NDS_RECOVER_FINISH,&recovery);CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))); }
                else CHECK(e==-ENOENT);
            }
            CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
            CHECK(!kernel_exists("C:/System/drivers/_ndp.transaction") && !kernel_exists("C:/System/drivers/netpkg.stage"));
        }
        CHECK(kernel_exists("C:/System/drivers/netpkg/manifest.ndp")==!!previous);
        if(previous) CHECK(!uninstall(&admin,reason));free(payload);
    }
    for(unsigned bad=0;bad<5;bad++) {
        struct nds_request opened;CHECK(!snapshot_begin(link,"/Program Files/pack",&opened));
        size_t bytes=0;uint8_t *payload=checkpoint_envelope(&opened,&bytes);
        if(bad==0) payload[0]^=1;
        if(bad==1) pack_put32(payload+64,9999);
        if(bad==2) payload[424+100]^=1;
        if(bad==3) payload[44]=1;
        sha256(payload,bytes-32,payload+bytes-32);if(bad==4) payload[bytes-1]^=1;
        CHECK(checkpoint_upload(link,&opened,payload,bytes)==(bad==1 || bad==2?-ESTALE:-EILSEQ));
        CHECK(!snapshot_end(link,&opened) && !sysvc_pack_recover(reason));
        CHECK(!kernel_exists("C:/System/drivers/_ndp.transaction") && !kernel_exists("C:/System/drivers/netpkg.stage"));free(payload);
    }
    for(unsigned dead_service=0;dead_service<2;dead_service++) {
        struct nds_request opened;CHECK(!snapshot_begin(link,"/Program Files/pack",&opened));
        size_t bytes=0;uint8_t *payload=checkpoint_envelope(&opened,&bytes);
        CHECK(!checkpoint_upload(link,&opened,payload,bytes));
        struct security_subject *dead=dead_service?systemp.p->subject:admin.p->subject;
        dead->live=false;CHECK(sysvc_pack_recover(reason)==-EAGAIN);dead->live=true;
        CHECK(snapshot_end(link,&opened)==-ESTALE); /* old token cannot revive */
        CHECK(kernel_exists("C:/System/drivers/netpkg.stage/manifest.ndp"));
        struct nds_request recovery=checkpoint_recovery(NDS_RECOVER_OPEN,NULL);
        CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&recovery,sizeof(recovery)) && recovery.manifest_bytes==bytes);
        struct nds_request r=checkpoint_recovery(NDS_RECOVER_FINISH,&recovery);
        CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r)) && !sysvc_pack_recover(reason));
        CHECK(!kernel_exists("C:/System/drivers/_ndp.transaction") && !kernel_exists("C:/System/drivers/netpkg.stage"));free(payload);
    }
    {
        /* Author the future writer's already-durable local namespace/COMMIT
         * as SYSTEM. No forward operation or global mutation is exposed. */
        struct nds_request opened;CHECK(!snapshot_begin(link,"/Program Files/pack",&opened));
        size_t bytes=0;uint8_t *payload=checkpoint_envelope(&opened,&bytes);CHECK(!checkpoint_upload(link,&opened,payload,bytes));
        CHECK(snapshot_end(link,&opened)==-EAGAIN);
        uint8_t begin[272];size_t got=0;CHECK(!kernel_read("C:/System/drivers/_ndp.transaction/begin.ndp",begin,sizeof(begin),&got) && got==sizeof(begin));
        struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
        CHECK(!vfs_rename(t,"C:/System/drivers/netpkg.stage","C:/System/drivers/netpkg"));
        kernel_file("C:/System/drivers/_ndp.transaction/commit.ndp",begin+204,32);CHECK(!vfs_flush_drive(t,2));
        vfs_table_destroy(t);free(t);CHECK(sysvc_pack_recover(reason)==-EAGAIN);
        struct nds_request recovery=checkpoint_recovery(NDS_RECOVER_OPEN,NULL);
        CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&recovery,sizeof(recovery)) && recovery.flags==NDS_RECOVER_COMMITTED);
        struct nds_request r=checkpoint_recovery(NDS_RECOVER_FINISH,&recovery);
        CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r)) && installed_valid());
        CHECK(!sysvc_pack_recover(reason) && !kernel_exists("C:/System/drivers/_ndp.transaction"));
        CHECK(!uninstall(&admin,reason));free(payload);
    }
    /* An unrelated folder without manifest.ndp is never transaction-owned. */
    struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
    CHECK(!vfs_mkdir(t,"C:/System/drivers/netpkg",0));kernel_file("C:/System/drivers/netpkg/netdrv.sys","foreign",7);
    struct nds_request opened;CHECK(!snapshot_begin(link,"/Program Files/pack",&opened));
    size_t bytes=0;uint8_t *payload=checkpoint_envelope(&opened,&bytes);
    CHECK(checkpoint_upload(link,&opened,payload,bytes)==-EEXIST);CHECK(!snapshot_end(link,&opened));
    char foreign[7];size_t got=0;CHECK(!kernel_read("C:/System/drivers/netpkg/netdrv.sys",foreign,sizeof(foreign),&got) && got==7 && !memcmp(foreign,"foreign",7));
    CHECK(!vfs_delete(t,"C:/System/drivers/netpkg/netdrv.sys") && !vfs_rmdir(t,"C:/System/drivers/netpkg"));
    vfs_table_destroy(t);free(t);free(payload);
    printf("PASS SYSTEM checkpoint journal: fresh/update, 5 durability cuts, immutable streaming, role/token/exclusion, tamper refusal, repeat recovery; kernel envelope only\n");
}
/* The v3 kernel writer consumes a valid authored ownership ledger inside the
 * sealed envelope. Full INF/CRG validation/replay belongs to the broker tests. */
static uint8_t *live_envelope(const struct nds_request *opened,size_t *bytes,struct ndp_manifest *bound)
{
    uint8_t *p=checkpoint_envelope(opened,bytes);
    size_t next=opened->flags&NDS_NEXT?manifest->size:0,old=opened->flags&NDS_OLD?manifest->size:0;
    struct ndp_reg_plan *plan=(void *)(p+424+next+old);
    plan->version=NDP_REG_VERSION;plan->size=LIVE_PLAN_BYTES;plan->ledger=sizeof(*plan);
    struct ndp_reg_ledger *owned=(struct ndp_reg_ledger *)(plan+1);
    owned->version=NDP_REG_VERSION;owned->size=NDP_REG_LEDGER_EMPTY;owned->uid=1000;owned->owner[0]=1;
    sha256(owned,sizeof(*owned),(uint8_t *)owned+sizeof(*owned));
    sha256(plan,LIVE_PLAN_BYTES-32u,(uint8_t *)plan+LIVE_PLAN_BYTES-32u);
    CHECK(ndp_reg_plan_valid(plan));
    if(bound) { memcpy(bound,manifest,manifest->size);CHECK(!ndp_reg_bind(bound,owned)); }
    sha256(p,*bytes-32,p+*bytes-32);return p;
}
static int live_action(struct snapshot_link *link,const struct nds_request *opened,unsigned action)
{
    struct nds_request r=snapshot_access(link,opened,action);
    return service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r));
}
static int live_remove_begin(struct snapshot_link *link,struct nds_request *opened)
{
    /* fx-ndis round 28: the devnode (function and installed kind). */
    struct ndp_removal removal={manifest->device,manifest->tail.kind};
    *opened=snapshot_request(link,NDS_OPEN);opened->flags=NDS_REMOVE;
    opened->manifest=systemp.data;opened->manifest_bytes=sizeof(removal);
    as(&systemp);CHECK(!ua_write(systemp.p->memory,opened->manifest,&removal,sizeof(removal)));
    return service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,opened,sizeof(*opened));
}
static void live_remove(struct snapshot_link *link)
{
    struct nds_request opened;CHECK(!live_remove_begin(link,&opened));
    size_t bytes=0;uint8_t *payload=live_envelope(&opened,&bytes,NULL);
    CHECK(!checkpoint_upload_flags(link,&opened,payload,bytes,NDS_LIVE));
    CHECK(!live_action(link,&opened,NDS_APPLY));CHECK(!live_action(link,&opened,NDS_COMMIT));
    CHECK(!live_action(link,&opened,NDS_FINISH));CHECK(!snapshot_end(link,&opened));free(payload);
}
/* fx-ndis round 28 (lead decision 2): [ClassInstall32] CopyFiles/DelFiles
 * (NDP_DEST_CLASS_INSTALL) through the live REGISTRY path: applied only with
 * the participant's NDS_CLASS decision (the class not installed), never
 * owned (the package's removal keeps them), rolled back with an interrupted
 * install. EL99XRUN.OUT (DIRID 12) and the DelFiles of old.hlp are the
 * class's; netdrv.sys and Prounstl.exe stay the package's own. */
static void r28_unlink(const char *path)
{
    struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
    int e=vfs_delete(t,path);CHECK(!e || e==-FS_ENOENT);CHECK(!vfs_flush_drive(t,2));vfs_table_destroy(t);free(t);
}
static void r28_baseline(void)
{
    kernel_file(DEST_HELP,"help",4);r28_unlink(DEST_RUNTIME);
    kernel_file(DEST_HELPER,helper_old,sizeof(helper_old)-1);
}
static void r28_class_manifest(void)
{
    make_dest_manifest(0);
    manifest->destinations[3].flags|=NDP_DEST_CLASS_INSTALL;manifest->deletes[0].flags|=NDP_DEST_CLASS_INSTALL;
    ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest));
}
static int r28_live_install(struct snapshot_link *link,unsigned flags,const char *cut)
{
    struct nds_request opened;CHECK(!snapshot_begin(link,"/Program Files/pack",&opened));
    size_t bytes=0;uint8_t *payload=live_envelope(&opened,&bytes,NULL);
    int e=checkpoint_upload_flags(link,&opened,payload,bytes,NDS_LIVE|flags);
    if(!e && cut) { pack_cut_step=cut;pack_cut_hit=false; }
    if(!e) e=live_action(link,&opened,NDS_APPLY);
    if(!e) e=live_action(link,&opened,NDS_COMMIT);
    if(!e) e=live_action(link,&opened,NDS_FINISH);
    (void)snapshot_end(link,&opened);free(payload);return e;
}
static void test_driver_pack_round28(void)
{
    char reason[160];
    systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;snapshot_pci_visible=true;
    struct snapshot_link link=snapshot_link(&admin);
    /* The bit is valid only in v10 records and only beside the COPYFLG_/DELFLG_ sets. */
    r28_class_manifest();manifest->destinations[3].flags|=0x40000000u;ndp_seal(manifest);CHECK(!ndp_manifest_valid(manifest));
    /* The class not installed (NDS_CLASS): the class's copy and deletion happen. */
    r28_baseline();r28_class_manifest();
    CHECK(!r28_live_install(&link,NDS_CLASS,NULL));
    CHECK(same_file(DEST_RUNTIME,typhoon,sizeof(typhoon)-1) && !kernel_exists(DEST_HELP) &&
          same_file(DEST_DRIVER,driver_bytes,sizeof(driver_bytes)-1) && same_file(DEST_HELPER,helper_new,sizeof(helper_new)-1));
    /* The package's removal undoes its own files only: the class's stay as Windows keeps an installed class. */
    live_remove(&link);
    CHECK(same_file(DEST_RUNTIME,typhoon,sizeof(typhoon)-1) && !kernel_exists(DEST_HELP) && !kernel_exists(DEST_DRIVER) &&
          same_file(DEST_HELPER,helper_old,sizeof(helper_old)-1) && !kernel_exists("C:/System/drivers/netpkg"));
    /* The class installed (no NDS_CLASS): [ClassInstall32] is ignored, files included. */
    r28_baseline();r28_class_manifest();
    CHECK(!r28_live_install(&link,0,NULL));
    CHECK(!kernel_exists(DEST_RUNTIME) && same_file(DEST_HELP,"help",4) && same_file(DEST_DRIVER,driver_bytes,sizeof(driver_bytes)-1));
    live_remove(&link);CHECK(!kernel_exists(DEST_DRIVER) && same_file(DEST_HELP,"help",4));
    /* An install interrupted after the files applied rolls the class's changes back too. */
    r28_baseline();r28_class_manifest();
    CHECK(r28_live_install(&link,NDS_CLASS,"files-applied")==-EIO && pack_cut_hit);
    pack_cut_step=NULL;pack_cut_hit=false;
    struct nds_request recovery=checkpoint_recovery(NDS_RECOVER_OPEN,NULL);
    int opened=service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&recovery,sizeof(recovery));
    if(!opened) { struct nds_request finish=checkpoint_recovery(NDS_RECOVER_FINISH,&recovery);
                  CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&finish,sizeof(finish))); }
    CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
    CHECK(!kernel_exists(DEST_RUNTIME) && same_file(DEST_HELP,"help",4) && !kernel_exists(DEST_DRIVER) &&
          same_file(DEST_HELPER,helper_old,sizeof(helper_old)-1) && !kernel_exists("C:/System/drivers/netpkg") &&
          !kernel_exists("C:/System/drivers/_ndp.transaction"));
    /* An unknown SEAL flag is refused. */
    r28_class_manifest();
    { struct nds_request o;CHECK(!snapshot_begin(&link,"/Program Files/pack",&o));size_t bytes=0;uint8_t *payload=live_envelope(&o,&bytes,NULL);
      CHECK(checkpoint_upload_flags(&link,&o,payload,bytes,NDS_LIVE|64u)==-EINVAL);CHECK(!snapshot_end(&link,&o));free(payload); }
    snapshot_unlink(&link);r28_baseline();
    snapshot_pci_visible=false;systemp.p->subject->role=0;
    puts("fx-ndis round 28 H16 driver pack class files: [ClassInstall32] CopyFiles/DelFiles applied only with NDS_CLASS, "
         "never owned (kept at removal), ignored for an installed class, rolled back with an interrupted install, unknown SEAL flags refused PASS");
}
/* ---- fx-ndis round 32: removal naming the package (struct ndp_removal_v2),
 * bus packages on devnodes, a running component's update ---------------- */
static void r32_component(const char *package,const char *id,const char *label)
{
    make_manifest(0);memset(&manifest->device,0,sizeof(manifest->device));manifest->tail.kind=NDP_KIND_PROTOCOL;
    memset(manifest->class_name,0,sizeof(manifest->class_name));memset(manifest->class_guid,0,sizeof(manifest->class_guid));
    strcpy(manifest->class_name,NDP_NETTRANS_CLASS);strcpy(manifest->class_guid,NDP_NETTRANS_CLASS_GUID);
    strcpy(manifest->package,package);strcpy(manifest->hardware_id,id);strcpy(manifest->service,id);strcpy(manifest->name,label);
    manifest->enabled=1;strcpy(manifest->reason,NDP_QUALIFIED);ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest));
}
/* A bus package installed on the devnode id below the fixture's function. */
static void r32_child_bus(const char *package,const char *id)
{
    make_manifest(0);manifest->tail.kind=NDP_KIND_BUS;
    memset(manifest->class_name,0,sizeof(manifest->class_name));memset(manifest->class_guid,0,sizeof(manifest->class_guid));
    strcpy(manifest->class_name,"System");strcpy(manifest->class_guid,"{4D36E97D-E325-11CE-BFC1-08002BE10318}");
    strcpy(manifest->package,package);strcpy(manifest->hardware_id,id);strcpy(manifest->name,"Fixture child bus");
    ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest) && ndp_child_bus(manifest->tail.kind,manifest->hardware_id));
}
static int r32_open_removal(struct snapshot_link *link,const void *record,uint32_t bytes,struct nds_request *opened)
{
    *opened=snapshot_request(link,NDS_OPEN);opened->flags=NDS_REMOVE;
    opened->manifest=systemp.data;opened->manifest_bytes=bytes;
    as(&systemp);CHECK(!ua_write(systemp.p->memory,opened->manifest,record,bytes));
    return service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,opened,sizeof(*opened));
}
static struct ndp_removal_v2 r32_named(const struct ndp_device *d,uint32_t kind,const char *package,const char *id)
{
    struct ndp_removal_v2 r;memset(&r,0,sizeof(r));
    r.devnode=(struct ndp_removal){*d,kind};r.version=NDP_REMOVAL_VERSION;r.size=sizeof(r);
    snprintf(r.package,sizeof(r.package),"%s",package);snprintf(r.hardware_id,sizeof(r.hardware_id),"%s",id);return r;
}
/* The OLD inventory the open froze is package's (its manifest.ndp read
 * through the snapshot, as the broker reads it). */
static bool r32_old_is(struct snapshot_link *link,const struct nds_request *opened,const char *package)
{
    struct nds_request read=snapshot_access(link,opened,NDS_READ);read.which=1;read.bytes=1024;read.buffer=systemp.data;
    strcpy(read.name,"manifest.ndp");
    if(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&read,sizeof(read)) || read.bytes!=1024) return false;
    static uint8_t head[1024];as(&systemp);CHECK(!ua_read(systemp.p->memory,head,systemp.data,sizeof(head)));
    const size_t at=offsetof(struct ndp_manifest,package);CHECK(at+64<=sizeof(head));
    return !strncmp((const char *)head+at,package,64);
}
/* The whole live removal of the package the v2 record names (manifest is
 * that package's record: the envelope's sizes). */
static void r32_live_remove(struct snapshot_link *link,const struct ndp_removal_v2 *named)
{
    struct nds_request opened;CHECK(!r32_open_removal(link,named,sizeof(*named),&opened) && opened.flags==NDS_OLD);
    CHECK(r32_old_is(link,&opened,named->package));
    envelope_package=named->package;
    size_t bytes=0;uint8_t *payload=live_envelope(&opened,&bytes,NULL);envelope_package=NULL;
    CHECK(!checkpoint_upload_flags(link,&opened,payload,bytes,NDS_LIVE));
    CHECK(!live_action(link,&opened,NDS_APPLY));CHECK(!live_action(link,&opened,NDS_COMMIT));
    CHECK(!live_action(link,&opened,NDS_FINISH));CHECK(!snapshot_end(link,&opened));free(payload);
}
static void test_driver_pack_round32(void)
{
    char reason[160];unsigned cases=0;
    systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;snapshot_pci_visible=true;
    struct snapshot_link link=snapshot_link(&admin);
    static const struct ndp_device none;
    const int qualified=dev_qualified;dev_qualified=1;    /* enabled components (the direct path's fake observation) */
    /* Two protocols (one group, one kind): a v1 removal naming only the
     * kind is ambiguous (EEXIST); a v2 removal names each exactly. */
    r32_component("ansp-iansprotocol","iANSProtocol","Intel ANS");CHECK(!install(&admin,"/Program Files/pack",reason));
    r32_component("tcpip-ms_tcpip","MS_TCPIP","Fixture TCP/IP");CHECK(!install(&admin,"/Program Files/pack",reason));
    struct nds_request opened;struct ndp_removal v1={none,NDP_KIND_PROTOCOL};
    CHECK(r32_open_removal(&link,&v1,sizeof(v1),&opened)==-EEXIST);cases++;
    struct ndp_removal_v2 named=r32_named(&none,NDP_KIND_PROTOCOL,"ansp-iansprotocol","iANSProtocol");
    CHECK(!r32_open_removal(&link,&named,sizeof(named),&opened) && opened.flags==NDS_OLD && r32_old_is(&link,&opened,"ansp-iansprotocol"));
    CHECK(!snapshot_end(&link,&opened));
    named=r32_named(&none,NDP_KIND_PROTOCOL,"tcpip-ms_tcpip","MS_TCPIP");
    CHECK(!r32_open_removal(&link,&named,sizeof(named),&opened) && r32_old_is(&link,&opened,"tcpip-ms_tcpip"));
    CHECK(!snapshot_end(&link,&opened));cases+=2;
    /* Refusals: another component's ID, another kind, a tombstone or
     * unterminated name, a v1 version field in a v2-sized record, a device
     * on a component (EINVAL before the store; ENOENT after the selection). */
    named=r32_named(&none,NDP_KIND_PROTOCOL,"tcpip-ms_tcpip","iANSProtocol");
    CHECK(r32_open_removal(&link,&named,sizeof(named),&opened)==-ENOENT);
    named=r32_named(&none,NDP_KIND_VIRTUAL,"tcpip-ms_tcpip","MS_TCPIP");
    CHECK(r32_open_removal(&link,&named,sizeof(named),&opened)==-ENOENT);
    named=r32_named(&none,NDP_KIND_PROTOCOL,"tcpip-ms_tcpip.remove","MS_TCPIP");
    CHECK(r32_open_removal(&link,&named,sizeof(named),&opened)==-EINVAL);
    named=r32_named(&none,NDP_KIND_PROTOCOL,"tcpip-ms_tcpip","MS_TCPIP");memset(named.package,'x',sizeof(named.package));
    CHECK(r32_open_removal(&link,&named,sizeof(named),&opened)==-EINVAL);
    named=r32_named(&none,NDP_KIND_PROTOCOL,"tcpip-ms_tcpip","MS_TCPIP");named.version=1;
    CHECK(r32_open_removal(&link,&named,sizeof(named),&opened)==-EINVAL);
    named=r32_named(&manifest->device,NDP_KIND_PROTOCOL,"tcpip-ms_tcpip","MS_TCPIP");named.devnode.device.slot=3;
    r32_component("tcpip-ms_tcpip","MS_TCPIP","Fixture TCP/IP");named.devnode.device=(struct ndp_device){0,3,0,0x10ec,0x8139,0x10ec,0x8139,0x10};
    CHECK(r32_open_removal(&link,&named,sizeof(named),&opened)==-EINVAL);
    CHECK(r32_open_removal(&link,&named,sizeof(named)-4,&opened)==-EINVAL);cases+=7;
    /* Hot binding: a running protocol is not busy, so its update (a mode-2
     * reconfiguration is an installation of its own package) opens; while
     * a component is in transition the open is refused (EBUSY). */
    r32_component("tcpip-ms_tcpip","MS_TCPIP","Fixture TCP/IP v2");
    component_transition=1;CHECK(snapshot_begin(&link,"/Program Files/pack",&opened)==-EBUSY);
    named=r32_named(&none,NDP_KIND_PROTOCOL,"tcpip-ms_tcpip","MS_TCPIP");
    CHECK(r32_open_removal(&link,&named,sizeof(named),&opened)==-EBUSY);
    component_transition=0;CHECK(!snapshot_begin(&link,"/Program Files/pack",&opened) && (opened.flags&(NDS_OLD|NDS_NEXT))==(NDS_OLD|NDS_NEXT));
    CHECK(!snapshot_end(&link,&opened));cases+=3;
    /* The exact removal of one protocol leaves the other installed. */
    r32_component("ansp-iansprotocol","iANSProtocol","Intel ANS");
    named=r32_named(&none,NDP_KIND_PROTOCOL,"ansp-iansprotocol","iANSProtocol");r32_live_remove(&link,&named);
    CHECK(!kernel_exists("C:/System/drivers/ansp-iansprotocol") && kernel_exists("C:/System/drivers/tcpip-ms_tcpip/manifest.ndp"));
    /* One protocol left: the v1 removal selects it again, as round 28. */
    r32_component("tcpip-ms_tcpip","MS_TCPIP","Fixture TCP/IP");
    CHECK(!r32_open_removal(&link,&v1,sizeof(v1),&opened) && r32_old_is(&link,&opened,"tcpip-ms_tcpip"));CHECK(!snapshot_end(&link,&opened));
    named=r32_named(&none,NDP_KIND_PROTOCOL,"tcpip-ms_tcpip","MS_TCPIP");r32_live_remove(&link,&named);
    CHECK(!kernel_exists("C:/System/drivers/tcpip-ms_tcpip"));cases+=3;
    /* Bus packages on devnodes: beside the function's own package, one per
     * devnode ID (case-insensitive), each replaced alone; a v1 removal of
     * the function's slot never selects them; a v2 removal names each. */
    make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason));
    r32_child_bus("cbus-00-03-0-11111111","NVENUM\\NVBUS");CHECK(!install(&admin,"/Program Files/pack",reason));
    r32_child_bus("cbus-00-03-0-22222222","NVENUM\\OTHERBUS");CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(kernel_exists("C:/System/drivers/netpkg/manifest.ndp") && kernel_exists("C:/System/drivers/cbus-00-03-0-11111111/manifest.ndp") &&
          kernel_exists("C:/System/drivers/cbus-00-03-0-22222222/manifest.ndp"));
    r32_child_bus("cbus-00-03-0-11111111","nvenum\\nvbus");strcpy(manifest->name,"Fixture child bus v2");ndp_seal(manifest);
    CHECK(!install(&admin,"/Program Files/pack",reason));
    size_t n=0;struct ndp_manifest *observed=malloc(NDP_MANIFEST_MAX);CHECK(observed);
    CHECK(!kernel_read("C:/System/drivers/cbus-00-03-0-11111111/manifest.ndp",observed,NDP_MANIFEST_MAX,&n) && !strcmp(observed->name,"Fixture child bus v2"));
    CHECK(kernel_exists("C:/System/drivers/cbus-00-03-0-22222222/manifest.ndp") && kernel_exists("C:/System/drivers/netpkg/manifest.ndp"));
    /* Another package for the same devnode replaces its driver, as Windows
     * installs a new driver on a devnode (a renamed update). */
    r32_child_bus("cbus-00-03-0-33333333","NVENUM\\NVBUS");CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(kernel_exists("C:/System/drivers/cbus-00-03-0-33333333/manifest.ndp") && !kernel_exists("C:/System/drivers/cbus-00-03-0-11111111"));
    CHECK(kernel_exists("C:/System/drivers/cbus-00-03-0-22222222/manifest.ndp"));cases+=4;
    /* Agent H (F's decision 1): an enabled devnode bus package installs while
     * the function's host runs (its network child: the function is busy)
     * when its own devnode is not busy, as Windows changes one devnode's
     * driver without stopping its siblings; refused while that devnode's
     * own driver is in transition or drives it. */
    {
        const int busy=dev_busy,qualified_now=dev_qualified;dev_busy=1;dev_qualified=1;
        r32_child_bus("cbus-00-03-0-44444444","NVENUM\\HOTBUS");manifest->enabled=1;strcpy(manifest->reason,NDP_QUALIFIED);ndp_seal(manifest);
        CHECK(install(&admin,"/Program Files/pack",reason)==-EBUSY);           /* no devnode test: the function's answer */
        devnode_busy=0;devnode_asked=0;CHECK(!install_devnode(&admin,"/Program Files/pack",reason));
        CHECK(devnode_asked && !strcmp(devnode_asked_id,"NVENUM\\HOTBUS") && kernel_exists("C:/System/drivers/cbus-00-03-0-44444444/manifest.ndp"));
        strcpy(manifest->name,"Fixture child bus v3");ndp_seal(manifest);devnode_busy=1;
        CHECK(install_devnode(&admin,"/Program Files/pack",reason)==-EBUSY);
        dev_busy=busy;dev_qualified=qualified_now;devnode_busy=0;
        named=r32_named(&manifest->device,NDP_KIND_BUS,"cbus-00-03-0-44444444","NVENUM\\HOTBUS");
        r32_child_bus("cbus-00-03-0-44444444","NVENUM\\HOTBUS");r32_live_remove(&link,&named);
        CHECK(!kernel_exists("C:/System/drivers/cbus-00-03-0-44444444"));cases+=4;
    }
    make_manifest(0);
    struct ndp_removal fn={manifest->device,NDP_KIND_BUS};
    CHECK(r32_open_removal(&link,&fn,sizeof(fn),&opened)==-ENOENT);            /* the function's own slot is a miniport */
    fn.kind=NDP_KIND_MINIPORT;CHECK(!r32_open_removal(&link,&fn,sizeof(fn),&opened) && r32_old_is(&link,&opened,"netpkg"));
    CHECK(!snapshot_end(&link,&opened));
    named=r32_named(&manifest->device,NDP_KIND_BUS,"cbus-00-03-0-22222222","NVENUM\\OTHERBUS");
    r32_child_bus("cbus-00-03-0-22222222","NVENUM\\OTHERBUS");r32_live_remove(&link,&named);
    CHECK(!kernel_exists("C:/System/drivers/cbus-00-03-0-22222222") && kernel_exists("C:/System/drivers/cbus-00-03-0-33333333/manifest.ndp") &&
          kernel_exists("C:/System/drivers/netpkg/manifest.ndp"));
    named=r32_named(&manifest->device,NDP_KIND_BUS,"cbus-00-03-0-33333333","nvenum\\NVBUS");   /* device IDs compare case-insensitively */
    r32_child_bus("cbus-00-03-0-33333333","NVENUM\\NVBUS");r32_live_remove(&link,&named);
    CHECK(!kernel_exists("C:/System/drivers/cbus-00-03-0-33333333"));
    make_manifest(0);CHECK(!uninstall(&admin,reason) && !kernel_exists("C:/System/drivers/netpkg"));cases+=4;
    free(observed);snapshot_unlink(&link);dev_qualified=qualified;
    snapshot_pci_visible=false;systemp.p->subject->role=0;
    printf("fx-ndis round 32 H16 driver pack exact removal: %u cases (v2 record naming the package beside v1, two protocols, "
           "refusals, a running component's update open and its transition EBUSY, bus packages on devnodes grouped by "
           "devnode ID and removed alone) PASS\n",cases);
}
/* fx-ndis round 33 (lead decisions 2 and 7, agent A). */
#include "r33a_release.inc"
static void test_live_journal(struct snapshot_link *link)
{
    const char *cuts[]={NULL,"ownership-prepared","ownership-unlinked","ownership-published","previous-detached",
        "next-published","apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    unsigned cases=0;char reason[160];struct ndp_manifest *bound=malloc(NDP_MANIFEST_MAX),*actual=malloc(NDP_MANIFEST_MAX);CHECK(bound && actual);
    for(unsigned mode=0;mode<3;mode++) for(unsigned cut=0;cut<sizeof(cuts)/sizeof(cuts[0]);cut++) {
        if((!mode && cut==4) || (mode==2 && cut>=1 && cut<=3)) continue;
        make_manifest(0);if(mode) CHECK(!install(&admin,"/Program Files/pack",reason));
        struct nds_request opened;CHECK(!(mode==2?live_remove_begin(link,&opened):snapshot_begin(link,"/Program Files/pack",&opened)));
        CHECK(live_action(link,&opened,NDS_APPLY)<0); /* no durable BEGIN */
        size_t bytes=0;uint8_t *payload=live_envelope(&opened,&bytes,mode==2?NULL:bound);
        CHECK(!checkpoint_upload_flags(link,&opened,payload,bytes,NDS_LIVE));
        CHECK(live_action(link,&opened,NDS_COMMIT)==-ESTALE && live_action(link,&opened,NDS_FINISH)==-ESTALE);
        if(cut) { pack_cut_step=cuts[cut];pack_cut_hit=false; }
        int e=live_action(link,&opened,NDS_APPLY);
        if(!e) {
            struct nds_request read=snapshot_access(link,&opened,NDS_READ);read.bytes=1;read.buffer=systemp.data;strcpy(read.name,"manifest.ndp");
            CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&read,sizeof(read))<0);
            CHECK(live_action(link,&opened,NDS_APPLY)==-ESTALE);
            if(mode!=2) {
                size_t got=0;CHECK(!kernel_read("C:/System/drivers/netpkg/manifest.ndp",actual,NDP_MANIFEST_MAX,&got));
                CHECK(got==bound->size && !memcmp(actual,bound,bound->size));
                CHECK(kernel_exists("C:/System/drivers/netpkg/ownership.ndp"));
            }
            e=live_action(link,&opened,NDS_COMMIT);
        }
        if(!e) e=live_action(link,&opened,NDS_FINISH);
        CHECK(e==(cut?-EIO:0));if(cut) CHECK(pack_cut_hit);
        if(!cut) CHECK(!snapshot_end(link,&opened));
        else {
            (void)snapshot_end(link,&opened);pack_cut_step=NULL;pack_cut_hit=false;
            struct nds_request recovery=checkpoint_recovery(NDS_RECOVER_OPEN,NULL);
            int opened_recovery=service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&recovery,sizeof(recovery));
            if(cut>=9) CHECK(opened_recovery==-ENOENT);
            else {
                CHECK(!opened_recovery && !!(recovery.flags&NDS_RECOVER_COMMITTED)==(cut>=7));
                struct nds_request finish=checkpoint_recovery(NDS_RECOVER_FINISH,&recovery);
                CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&finish,sizeof(finish)));
            }
        }
        CHECK(!sysvc_pack_recover(reason) && !sysvc_pack_recover(reason));
        CHECK(!kernel_exists("C:/System/drivers/_ndp.transaction") && !kernel_exists("C:/System/drivers/netpkg.stage"));
        CHECK(!kernel_exists("C:/System/drivers/netpkg.remove"));
        int forward=!cut || cut>=7;
        int present=forward?mode!=2:mode!=0;
        CHECK(kernel_exists("C:/System/drivers/netpkg/manifest.ndp")==!!present);
        if(present) {
            if(forward) {
                CHECK(uninstall(&admin,reason)==-EOPNOTSUPP);
                CHECK(install(&admin,"/Program Files/pack",reason)==-EOPNOTSUPP);
                live_remove(link);
            } else CHECK(!uninstall(&admin,reason));
        }
        free(payload);cases++;
    }
    free(bound);free(actual);
    printf("PASS SYSTEM live journal: %u fresh/update/removal cases, ownership switch, durable decision, retirement, repeat recovery; authored kernel envelope\n",cases);
}
#include "ndis_transaction.inc"
static void test_driver_snapshots(void)
{
    manifest=calloc(1,NDP_MANIFEST_MAX);CHECK(manifest);make_manifest(0);   /* round 14: room for a v8 record */
    systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;
    snapshot_pci_visible=true;
    struct snapshot_link link=snapshot_link(&admin),other=snapshot_link(&admin),user=snapshot_link(&alice);
    struct nds_request opened,r;
    /* Demand-fault the caller's complete upload mapping before measuring
     * kernel-owned request resources (including the maximum source list). */
    uint8_t zero_page[PAGE_SIZE]={0};
    for(unsigned at=0;at<256*1024;at+=PAGE_SIZE) CHECK(!ua_write(systemp.p->memory,systemp.data+at,zero_page,PAGE_SIZE));
    /* The joined transaction installs to DIRID 11 (C:\WINDOWS\SYSTEM).
     * The namespace keeps a directory's identity until teardown; create it
     * before the baseline, as the destination-file cases did before they
     * moved to their own runner (fx-ndis round 12 decision 4). */
    { int made=make_dir("/Windows/SYSTEM"); CHECK(!made || made==-EEXIST); }
    /* fx-ndis round 33: the two-package transaction's component installs to
     * DIRID 12 (C:\WINDOWS\SYSTEM32\DRIVERS); the same rule. */
    { int made=make_dir("/Windows/SYSTEM32"); CHECK(!made || made==-EEXIST); }
    { int made=make_dir("/Windows/SYSTEM32/DRIVERS"); CHECK(!made || made==-EEXIST); }
    /* Its sources, read through the file image as the snapshot reads them:
     * the namespace keeps their warmed identities until teardown too. */
    kernel_file("C:/Program Files/pack/fxproto.inf",ndtx_proto_inf,sizeof(ndtx_proto_inf)-1);
    kernel_file("C:/Program Files/pack/fxproto.sys",ndtx_proto_sys,sizeof(ndtx_proto_sys)-1);
    for(unsigned i=0;i<2;i++) {
        struct ciuki_file warmed;CHECK(!file_image_open_as(admin.p->cwd,admin.p->subject,
            i?"/Program Files/pack/fxproto.sys":"/Program Files/pack/fxproto.inf",true,&warmed));warmed.close(warmed.cookie);
    }
    unsigned base_pages=pages_used,base_heap=heap_blocks,base_contig=fs_host_contig_live;
    unsigned base_watches=snapshot_watch_refs();
    CHECK(snapshot_begin(&user,"/Program Files/pack",&opened)==-EPERM);
    systemp.p->subject->role=0;CHECK(snapshot_begin(&link,"/Program Files/pack",&opened)==-EPERM);
    systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;
    CHECK(snapshot_begin(&link,"/System/Security/pack",&opened)==-EACCES);
    CHECK(!kernel_exists("C:/System/drivers/netpkg.stage"));
    void *origin_cwd=admin.p->cwd;admin.p->cwd=NULL;
    CHECK(snapshot_begin(&link,"/Program Files/pack",&opened)==-ESRCH);admin.p->cwd=origin_cwd;
    void *registry_cwd=systemp.p->cwd;systemp.p->cwd=NULL;
    CHECK(!snapshot_begin(&link,"/Program Files/pack",&opened));systemp.p->cwd=registry_cwd;
    CHECK(opened.flags==NDS_NEXT && opened.uid==1000 && (opened.token_lo || opened.token_hi));
    uint64_t token=(uint64_t)opened.token_hi<<32|opened.token_lo;
    CHECK(kernel_exists("C:/System/drivers/netpkg.stage/manifest.ndp") && !kernel_exists("C:/System/drivers/netpkg"));
    CHECK(snapshot_begin(&other,"/Program Files/pack",&r)==-EBUSY);
    char reason[160];CHECK(install(&admin,"/Program Files/pack",reason)<0);
    CHECK(uninstall(&admin,reason)<0 && !sysvc_pack_recover(reason));
    struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
    CHECK(vfs_open(t,"C:/System/drivers/_ndp.lock",VFS_READ,VFS_DENY_WRITE,0)<0);
    CHECK(sys_open_as(&admin,"/System/drivers/netpkg.stage/netdrv.sys",O_RDWR)==-EACCES);
    r=snapshot_access(&link,&opened,NDS_READ);r.buffer=systemp.data;r.bytes=NDS_PAGE;strcpy(r.name,"NETDRV.SYS");
    CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r)) && r.bytes==sizeof(driver_bytes)-1);
    char bytes[sizeof(driver_bytes)];CHECK(!ua_read(systemp.p->memory,bytes,systemp.data,r.bytes));
    CHECK(!memcmp(bytes,driver_bytes,r.bytes));
    r.buffer=0;r.bytes=1;CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EFAULT);
    r.buffer=systemp.data;r.bytes=sizeof(driver_bytes)-1;
    r.offset=r.bytes;r.bytes=1;CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r)) && !r.bytes);
    r.offset++;r.bytes=1;CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EINVAL);
    r.offset=0;r.bytes=1;strcpy(r.name,"foreign.dat");CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-ENOENT);
    strcpy(r.name,"../netdrv.sys");CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EINVAL);
    strcpy(r.name,"netdrv.sys");r.which=1;CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EINVAL);
    r.which=0;r.token_lo^=1;CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-ESTALE);r.token_lo^=1;
    r.generation++;CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EAGAIN);r.generation--;
    r.bytes=NDS_PAGE+1;CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EINVAL);r.bytes=1;
    r.uid=1000;CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EINVAL);r.uid=0;
    CHECK(snapshot_end(&other,&opened)==-EACCES);
    alloc_fail=0;CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-ENOMEM);alloc_fail=-1;
    CHECK(!snapshot_end(&link,&opened));CHECK(snapshot_end(&link,&opened)==-ESTALE);
    CHECK(!kernel_exists("C:/System/drivers/netpkg.stage") && !kernel_exists("C:/System/drivers/netpkg"));
    vfs_table_destroy(t);free(t);
    CHECK(pages_used==base_pages && heap_blocks==base_heap && fs_host_contig_live==base_contig);
    test_checkpoint_journal(&link);
    test_live_journal(&link);
    test_joined_ndis_transaction(&link);
    if(pages_used!=base_pages || heap_blocks!=base_heap || fs_host_contig_live!=base_contig || snapshot_watch_refs()!=base_watches)
        fprintf(stderr,"NDIS resource baseline: pages %u/%u heap %u/%u contiguous %u/%u watches %u/%u\n",
                pages_used,base_pages,heap_blocks,base_heap,fs_host_contig_live,base_contig,snapshot_watch_refs(),base_watches);
    CHECK(pages_used==base_pages && heap_blocks==base_heap && fs_host_contig_live==base_contig && snapshot_watch_refs()==base_watches);
    unsigned heap_cuts=0,contig_cuts=0;
    for(unsigned kind=0;kind<2;kind++) for(unsigned cut=1;;cut++) {
        /* The userspace upload is outside the injected kernel allocation cut. */
        CHECK(!snapshot_begin(&link,"/Program Files/pack",&opened));CHECK(!snapshot_end(&link,&opened));
        r=snapshot_request(&link,NDS_OPEN);r.manifest=systemp.data;r.manifest_bytes=manifest->size;
        r.sources=systemp.data+manifest->size;r.source_bytes=manifest->file_count*192;
        r.root=r.sources+r.source_bytes;r.root_bytes=sizeof("/Program Files/pack");
        if(kind) fs_host_contig_fail=cut;else alloc_fail=(int)cut-1;
        int e=service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r));
        fs_host_contig_fail=0;alloc_fail=-1;
        if(!e) CHECK(!snapshot_end(&link,&r));
        CHECK(pages_used==base_pages && heap_blocks==base_heap && fs_host_contig_live==base_contig);
        CHECK(!kernel_exists("C:/System/drivers/netpkg.stage") && !kernel_exists("C:/System/drivers/netpkg"));
        if(!e) { if(kind) contig_cuts=cut-1;else heap_cuts=cut-1;break; }
        CHECK(cut<128);
    }
    /* Each frozen inventory needs 34 handles. Both must coexist, without
     * consuming a single table's 64-handle allowance. */
    manifest->file_count=NDP_FILES;
    for(unsigned i=2;i<NDP_FILES;i++) {
        snprintf(manifest->files[i].name,64,"extra%02u.bin",i);manifest->files[i].bytes=1;
        sha256("x",1,manifest->files[i].hash);strcpy(sources[i],manifest->files[i].name);
        char path[128];snprintf(path,sizeof(path),"C:/Program Files/pack/%s",sources[i]);kernel_file(path,"x",1);
    }
    ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest));CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(!snapshot_begin(&link,"/Program Files/pack",&opened) && opened.flags==(NDS_NEXT|NDS_OLD));
    CHECK(((uint64_t)opened.token_hi<<32|opened.token_lo)>token);
    for(unsigned which=0;which<2;which++) for(unsigned i=0;i<NDP_FILES;i++) {
        r=snapshot_access(&link,&opened,NDS_READ);r.which=which;r.buffer=systemp.data;r.bytes=NDS_PAGE;
        strcpy(r.name,manifest->files[i].name);CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r)));
        CHECK(r.bytes==manifest->files[i].bytes);
    }
    CHECK(!snapshot_end(&link,&opened) && installed_valid());
    CHECK(snapshot_watch_refs()==base_watches);
    /* Existing users of the shared counter-watch pool keep their capacity.
     * Exhaustion refuses before publication and releases every partial pin. */
    t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
    struct vfs_version_pin pins[25]={0};
    for(unsigned i=0;i<25;i++) {
        char path[128];snprintf(path,sizeof(path),"C:/Program Files/pack/%s",sources[i]);
        int fd=vfs_open(t,path,VFS_READ,VFS_DENY_WRITE,0);CHECK(fd>=0);
        struct vfs_file_version version;CHECK(!vfs_handle_version(t,fd,&version));
        CHECK(!vfs_version_pin(t,fd,&version,&pins[i]));CHECK(!vfs_close(t,fd));
    }
    CHECK(snapshot_begin(&link,"/Program Files/pack",&opened)==-ENOSPC);
    CHECK(snapshot_watch_refs()==base_watches+25 && !kernel_exists("C:/System/drivers/netpkg.stage") && installed_valid());
    for(unsigned i=0;i<25;i++) vfs_version_unpin(&pins[i]);vfs_table_destroy(t);free(t);
    CHECK(snapshot_watch_refs()==base_watches);
    /* A trusted SYSTEM writer bypassing the store lock cannot substitute
     * bytes under a live snapshot. Even an identical-byte rewrite invalidates
     * it, while CLOSE still releases resources and the exact owned stage. */
    for(unsigned which=0;which<2;which++) {
        CHECK(!snapshot_begin(&link,"/Program Files/pack",&opened));
        kernel_file(which?"C:/System/drivers/netpkg/netdrv.sys":"C:/System/drivers/netpkg.stage/netdrv.sys",driver_bytes,sizeof(driver_bytes)-1);
        r=snapshot_access(&link,&opened,NDS_READ);r.bytes=1;r.buffer=systemp.data;strcpy(r.name,"netdrv.inf");
        CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-ESTALE);
        CHECK(!snapshot_end(&link,&opened) && installed_valid());
    }
    /* Ending either link, process or session invalidates authority. The next
     * store operation reaps it; a newly accepted link cannot revive the token. */
    for(unsigned death=0;death<3;death++) {
        struct snapshot_link abandoned=snapshot_link(&interim);
        CHECK(!snapshot_begin(&abandoned,"/Program Files/pack",&opened));
        if(death==0) { as(&interim);CHECK(!file_close(interim.p,abandoned.near.endpoint_fd)); }
        else if(death==1) interim.p->subject->live=false;
        else security_sessions[3].state=CIUKI_SECURITY_SESSION_CLOSING;
        r=snapshot_access(&abandoned,&opened,NDS_READ);r.bytes=1;r.buffer=systemp.data;strcpy(r.name,"netdrv.sys");
        CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))<0);
        CHECK(!sysvc_pack_recover(reason));
        interim.p->subject->live=true;security_sessions[3].state=CIUKI_SECURITY_SESSION_ACTIVE;
        if(death==0) { as(&systemp);CHECK(!file_close(systemp.p,abandoned.far.endpoint_fd)); }
        else snapshot_unlink(&abandoned);
        CHECK(!kernel_exists("C:/System/drivers/netpkg.stage") && installed_valid());
    }
    /* Removal selects the installed package in the kernel; no source/root is
     * accepted, and merely reading it never removes or modifies that package. */
    /* fx-ndis round 28 (lead decision 1): the request names the devnode
     * (struct ndp_removal); the round-27 32-byte form and an unknown kind are
     * refused, and another kind than the installed package's finds nothing. */
    struct ndp_removal removal={manifest->device,manifest->tail.kind};
    r=snapshot_request(&link,NDS_OPEN);r.flags=NDS_REMOVE;r.manifest=systemp.data;r.manifest_bytes=sizeof(manifest->device);
    as(&systemp);CHECK(!ua_write(systemp.p->memory,r.manifest,&removal,sizeof(removal)));
    CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EINVAL);
    /* Round 30: kinds 3 and 4 are the device-less components; 5 is unknown, and a component's kind naming a
     * device is refused. */
    for(uint32_t kind=3;kind<=5;kind++) {
        removal.kind=kind==4?NDP_KIND_PROTOCOL:kind;
        if(kind==4) memset(&removal.device,0,sizeof(removal.device)),removal.kind=NDP_KIND_MINIPORT;   /* a device kind naming no device */
        r=snapshot_request(&link,NDS_OPEN);r.flags=NDS_REMOVE;r.manifest=systemp.data;r.manifest_bytes=sizeof(removal);
        as(&systemp);CHECK(!ua_write(systemp.p->memory,r.manifest,&removal,sizeof(removal)));
        CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-EINVAL);
        removal.device=manifest->device;
    }
    removal.kind=manifest->tail.kind==NDP_KIND_CHILD?NDP_KIND_MINIPORT:NDP_KIND_CHILD;
    r=snapshot_request(&link,NDS_OPEN);r.flags=NDS_REMOVE;r.manifest=systemp.data;r.manifest_bytes=sizeof(removal);
    as(&systemp);CHECK(!ua_write(systemp.p->memory,r.manifest,&removal,sizeof(removal)));
    CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-ENOENT);
    removal.kind=manifest->tail.kind==NDP_KIND_BUS?NDP_KIND_MINIPORT:NDP_KIND_BUS;   /* the function's slot, another kind */
    r=snapshot_request(&link,NDS_OPEN);r.flags=NDS_REMOVE;r.manifest=systemp.data;r.manifest_bytes=sizeof(removal);
    as(&systemp);CHECK(!ua_write(systemp.p->memory,r.manifest,&removal,sizeof(removal)));
    CHECK(service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r))==-ENOENT && installed_valid());
    removal.kind=manifest->tail.kind;
    r=snapshot_request(&link,NDS_OPEN);r.flags=NDS_REMOVE;r.manifest=systemp.data;r.manifest_bytes=sizeof(removal);
    as(&systemp);CHECK(!ua_write(systemp.p->memory,r.manifest,&removal,sizeof(removal)));
    CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&r,sizeof(r)) && r.flags==NDS_OLD);
    CHECK(!snapshot_end(&link,&r) && installed_valid());CHECK(!uninstall(&admin,reason));
    snapshot_unlink(&link);snapshot_unlink(&other);snapshot_unlink(&user);
    CHECK(snapshot_watch_refs()==base_watches);
    snapshot_pci_visible=false;systemp.p->subject->role=0;free(manifest);manifest=0;
    printf("PASS authenticated kernel snapshots: real CONNECT/ACCEPT, %u heap and %u contiguous allocation cuts, maximum inventories, rights/exclusion, stale link/process/session, cleanup, no live effects\n",heap_cuts,contig_cuts);
}

/* ---- System File Checker restore ---- */
static int32_t sfc(struct actor *a,const char *path,const char *source)
{
    struct ciuki_sfc_restore r={.version=1,.size=sizeof(r)};
    snprintf(r.path,sizeof(r.path),"%s",path); snprintf(r.source,sizeof(r.source),"%s",source);
    return service(a,CIUKI_RECOVERY_SFC_RESTORE,&r,sizeof(r));
}
static void test_sfc_restore(void)
{
    static const char original[]="\177ELF the original CiukiOS VMM image bytes";
    uint8_t digest[32]; char hex[65], list[256];
    sha256(original,sizeof(original)-1,digest); sha256_hex(digest,hex);
    int n=snprintf(list,sizeof(list),"; CiukiOS System File Checker baseline: sha256 size path\n%s %u /System/VMM.ELF\n",hex,(unsigned)sizeof(original)-1);
    kernel_file("C:/System/SFC.LST",list,(size_t)n);
    kernel_file("C:/System/VMM.ELF","corrupt",7);
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
    static const char *const dirs[]={"C:/Program Files/cd","C:/Program Files/cd/System","C:/Program Files/bad","C:/Program Files/bad/System","C:/System/Security/cd","C:/System/Security/cd/System"};
    for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) { int e=vfs_mkdir(&t,dirs[i],0); CHECK(!e || e==-FS_EEXIST); }
    vfs_table_destroy(&t);
    kernel_file("C:/Program Files/cd/System/VMM.ELF",original,sizeof(original)-1);
    kernel_file("C:/Program Files/bad/System/VMM.ELF","\177ELF something else entirely, same length!",sizeof(original)-1);
    kernel_file("C:/System/Security/cd/System/VMM.ELF",original,sizeof(original)-1);
    /* The kernel image and the baseline are sealed: no direct writer. */
    CHECK(sys_open_as(&admin,"/System/VMM.ELF",O_RDWR)==-EACCES && sys_open_as(&admin,"/System/SFC.LST",O_RDWR)==-EACCES);
    int32_t fd=sys_open_as(&alice,"/System/SFC.LST",O_RDONLY); CHECK(fd>=0); sys_close_as(&alice,fd);
    CHECK(sfc(&alice,"/System/VMM.ELF","/Program Files/cd")==-EPERM && sfc(&guest,"/System/VMM.ELF","/Program Files/cd")==-EPERM);
    char text[128]; size_t got;
    CHECK(sfc(&admin,"/System/VMM.ELF","/Program Files/bad")==-EILSEQ);
    CHECK(sfc(&admin,"/System/VMM.ELF","/System/Security/cd")==-EACCES); /* read as the administrator */
    CHECK(sfc(&admin,"/System/OTHER.BIN","/Program Files/cd")==-ENOENT);
    CHECK(sfc(&admin,"/System/../System/VMM.ELF","/Program Files/cd")==-EINVAL && sfc(&admin,"System/VMM.ELF","/Program Files/cd")==-EINVAL);
    CHECK(!kernel_read("C:/System/VMM.ELF",text,sizeof(text),&got) && got==7 && !memcmp(text,"corrupt",7));
    CHECK(!kernel_exists("C:/System/VMM.ELF.sfn"));
    CHECK(!sfc(&admin,"/system/vmm.elf","/Program Files/cd"));
    CHECK(!kernel_read("C:/System/VMM.ELF",text,sizeof(text),&got) && got==sizeof(original)-1 && !memcmp(text,original,got));
    CHECK(!kernel_read("C:/System/Helpdesk/SFC/vmm.elf",text,sizeof(text),&got) && got==7 && !memcmp(text,"corrupt",7));
    CHECK(!kernel_exists("C:/System/VMM.ELF.sfn"));
    /* A deleted file comes back; SYSTEM may restore from a folder only it reads. */
    struct vfs_table d; CHECK(!vfs_table_init(&vfs,&d,2)); CHECK(!vfs_delete(&d,"C:/System/VMM.ELF")); vfs_table_destroy(&d);
    CHECK(!sfc(&systemp,"/System/VMM.ELF","/System/Security/cd"));
    CHECK(!kernel_read("C:/System/VMM.ELF",text,sizeof(text),&got) && got==sizeof(original)-1 && !memcmp(text,original,got));
    puts("H16 System File Checker restore: sealed VMM.ELF and SFC.LST refuse direct writes; administrators restore the baseline's original (read as the caller, size and SHA-256 checked, Helpdesk backup, one replacing rename); EPERM for standard user/Guest, EILSEQ/ENOENT/EINVAL PASS");
}

/* ---- Windows Setup SYSTEM job and SFC verification companion ---- */
extern void component_sfc_check(const char *, const uint8_t *, bool);
extern void component_pending_sfc_check(const char *,const struct component_pending *,bool);
static int32_t component_job(struct actor *a, unsigned action, const char *id, const char *path, const char *source)
{
    struct ciuki_component_job r={.version=CIUKI_COMPONENT_VERSION,.size=sizeof(r),.action=action};
    snprintf(r.component,sizeof(r.component),"%s",id); snprintf(r.path,sizeof(r.path),"%s",path);
    snprintf(r.source,sizeof(r.source),"%s",source);
    return service(a,CIUKI_RECOVERY_COMPONENT,&r,sizeof(r));
}
static int32_t sys_unlink_as(struct actor *,const char *);
static void test_components(void)
{
    CHECK(!make_dir("/Programs"));
    const char original[]="test"; uint8_t digest[32],state[2080]; char hex[65],catalog[1024]; size_t got=0;
    sha256(original,4,digest); sha256_hex(digest,hex);
    int n=snprintf(catalog,sizeof(catalog),"CIUKICMP1\nC\tgames-native\tGames\tNative games.\nF\tgames-native\tF0000000.BIN\t4\t%s\t/Programs/mines\n",hex);
    kernel_file("C:/System/SETUP.LST",catalog,(size_t)n);
    kernel_file("C:/Programs/mines",original,4);
    kernel_file("C:/Program Files/cd/mines",original,4);
    CHECK(sys_open_as(&admin,"/System/SETUP.LST",O_RDWR)==-EACCES);
    CHECK(sys_open_as(&admin,"/System/SFC.CMP",O_CREAT|O_WRONLY)==-EACCES);
    CHECK(sys_open_as(&admin,"/System/SFC.PND",O_CREAT|O_WRONLY)==-EACCES);
    CHECK(sys_open_as(&admin,"/System/SFC.PNT",O_CREAT|O_WRONLY)==-EACCES);
    CHECK(sys_open_as(&admin,"/System/SFC.CPN",O_CREAT|O_WRONLY)==-EACCES);
    CHECK(component_job(&alice,CIUKI_COMPONENT_REMOVE,"games-native","/Programs/mines","")==-EPERM);
    CHECK(component_job(&guest,CIUKI_COMPONENT_ADD,"games-native","/Programs/mines","/Program Files/cd/mines")==-EPERM);
    CHECK(kernel_exists("C:/Programs/mines") && !kernel_exists("C:/System/SFC.CMP"));
    CHECK(component_job(&admin,CIUKI_COMPONENT_REMOVE,"games-native","/System/VMM.ELF","")==-ENOENT);
    kernel_file("C:/Programs/mines","changed",7);
    CHECK(component_job(&admin,CIUKI_COMPONENT_REMOVE,"games-native","/Programs/mines","")==-EBUSY);
    CHECK(kernel_exists("C:/Programs/mines") && !kernel_exists("C:/System/SFC.CMP"));
    kernel_file("C:/Programs/mines",original,4);
    /* P1: cuts before deletion, after deletion/allocation failure, and after
     * a torn CMP write. Re-enter with an unrelated (invalid) requested path:
     * recovery must finish the old intent before admitting the new job. */
    const char *regression=getenv("CIUKI_COMPONENT_REGRESSION");
    kernel_file("C:/Documents/component-move",original,4);
    if (!regression || strcmp(regression,"staging")) {
    for (unsigned cut=1;cut<=3;cut++) {
        kernel_file("C:/Programs/mines",original,4);
        component_cut=cut;
        CHECK(component_job(&admin,CIUKI_COMPONENT_REMOVE,"games-native","/Programs/mines","")==(cut==1 ? -ENOMEM : -EIO));
        CHECK(kernel_exists("C:/Programs/mines")== (cut==3));
        struct component_pending pending;
        CHECK(!kernel_read("C:/System/SFC.PND",&pending,sizeof(pending),&got) && got==sizeof(pending));
        CHECK(component_pending_valid(&pending) && pending.index==0 && pending.state[32]==1);
        CHECK(sys_unlink_as(&admin,"/System/SFC.PND")==-EACCES);
        as(&admin); const char from[]="/Documents/component-move",to[]="/System/SFC.PND";
        CHECK(!ua_write(admin.p->memory,USER,from,sizeof(from)));
        CHECK(!ua_write(admin.p->memory,USER2,to,sizeof(to)));
        CHECK(call(CIUKI_SYS_RENAME,USER,USER2,0,0,0)==-EACCES);
        component_pending_sfc_check(catalog,&pending,cut==3);
        component_cut=0;
        if (cut==2) {
            pending.checksum[0]^=1; kernel_file("C:/System/SFC.PND",&pending,sizeof(pending));
            CHECK(component_job(&admin,CIUKI_COMPONENT_REMOVE,"games-native","/Programs/not-in-catalogue","")==-EILSEQ);
            CHECK(kernel_exists("C:/System/SFC.PND") && !kernel_exists("C:/Programs/mines"));
            pending.checksum[0]^=1; kernel_file("C:/System/SFC.PND",&pending,sizeof(pending));
        }
        if (cut==3) {
            kernel_file("C:/Programs/mines","edited",6);
            CHECK(component_job(&admin,CIUKI_COMPONENT_REMOVE,"games-native","/Programs/not-in-catalogue","")==-EBUSY);
            CHECK(kernel_exists("C:/Programs/mines") && kernel_exists("C:/System/SFC.PND"));
            kernel_file("C:/Programs/mines",original,4);
        }
        CHECK(component_job(&admin,CIUKI_COMPONENT_REMOVE,"games-native","/Programs/not-in-catalogue","")==-ENOENT);
        CHECK(!kernel_exists("C:/Programs/mines") && !kernel_exists("C:/System/SFC.PND"));
        CHECK(!kernel_read("C:/System/SFC.CMP",state,sizeof(state),&got) && got==sizeof(state) && state[32]==1);
        CHECK(!component_job(&admin,CIUKI_COMPONENT_ADD,"games-native","/Programs/mines","/Program Files/cd/mines"));
    }
    puts("PASS R4 removal recovery: pending intent before delete, ENOMEM and torn SFC.CMP after delete, SFC consistent before replay, next unrelated job completes exact intent");
    }
    /* P2: a complete legacy adjacent stage and both complete/partial private
     * stages survive interrupted jobs. Preserve unknown adjacent user data. */
    for (unsigned partial=0;partial<2;partial++) {
        CHECK(!component_job(&admin,CIUKI_COMPONENT_REMOVE,"games-native","/Programs/mines",""));
        kernel_file("C:/Programs/mines.cpn",partial ? "user-data" : original,partial ? 9 : 4);
        kernel_file("C:/System/SFC.CPN",original,partial ? 2 : 4);
        CHECK(!component_job(&admin,CIUKI_COMPONENT_ADD,"games-native","/Programs/mines","/Program Files/cd/mines"));
        CHECK(kernel_exists("C:/Programs/mines") && !kernel_exists("C:/System/SFC.CPN"));
        char saved[16];
        CHECK(!kernel_read("C:/Programs/mines.cpn",saved,sizeof(saved),&got) && got==(partial ? 9u : 4u));
        CHECK(!memcmp(saved,partial ? "user-data" : original,got));
    }
    puts("PASS R4 re-add recovery: complete and partial stale staging do not block retries; adjacent user bytes preserved");
    CHECK(!component_job(&admin,CIUKI_COMPONENT_REMOVE,"games-native","/Programs/mines",""));
    CHECK(!kernel_exists("C:/Programs/mines"));
    CHECK(!kernel_read("C:/System/SFC.CMP",state,sizeof(state),&got) && got==sizeof(state) && state[32]==1);
    sha256(catalog,(size_t)n,digest); CHECK(!memcmp(state,digest,32));
    component_sfc_check(catalog,state,true);
    CHECK(sys_open_as(&admin,"/System/SFC.CMP",O_RDWR)==-EACCES);
    CHECK(component_job(&alice,CIUKI_COMPONENT_ADD,"games-native","/Programs/mines","/Program Files/cd/mines")==-EPERM);
    CHECK(component_job(&admin,CIUKI_COMPONENT_ADD,"games-native","/Programs/mines","/System/Security/cd/System/VMM.ELF")==-EACCES);
    CHECK(component_job(&admin,CIUKI_COMPONENT_ADD,"games-native","/Programs/mines","/Program Files/bad/System/VMM.ELF")==-EILSEQ);
    CHECK(!component_job(&admin,CIUKI_COMPONENT_ADD,"games-native","/Programs/mines","/Program Files/cd/mines"));
    CHECK(kernel_exists("C:/Programs/mines"));
    CHECK(!kernel_read("C:/System/SFC.CMP",state,sizeof(state),&got) && got==sizeof(state) && !state[32]);
    component_sfc_check(catalog,state,false);
    {   /* fx-safedisc round 8: a U record names user data (WIN.INI), outside
         * SFC.LST; the production SFC scan accepts it and its bit means nothing. */
        char users[1400]; uint8_t marked[2080];
        int m=snprintf(users,sizeof(users),"%sF\tgames-native\tF0000001.BIN\t4\t%s\t/WINDOWS/WIN.INI\nU\tgames-native\t/WINDOWS/WIN.INI\n",catalog,hex);
        CHECK(m>0 && m<(int)sizeof(users));
        memcpy(marked,state,sizeof(marked)); sha256(users,(size_t)m,marked);
        marked[32]=2; component_sfc_check(users,marked,false);
        marked[32]=3; component_sfc_check(users,marked,true);
        puts("PASS fx-safedisc round 8 SFC: a catalogue U record (user data) is accepted and never scanned");
    }
    /* Wrong-build or truncated state must fail before deleting a file. */
    state[0]^=1; kernel_file("C:/System/SFC.CMP",state,sizeof(state));
    CHECK(component_job(&admin,CIUKI_COMPONENT_REMOVE,"games-native","/Programs/mines","")==-EILSEQ && kernel_exists("C:/Programs/mines"));
    state[0]^=1; kernel_file("C:/System/SFC.CMP",state,8);
    CHECK(component_job(&admin,CIUKI_COMPONENT_REMOVE,"games-native","/Programs/mines","")==-EILSEQ && kernel_exists("C:/Programs/mines"));
    kernel_file("C:/System/SFC.CMP",state,sizeof(state));
    puts("H16 CIUKI_RECOVERY_COMPONENT CIUKI_COMPONENT_REMOVE CIUKI_COMPONENT_ADD: SYSTEM removal/re-add updates sealed SFC baseline; actual SFC reports removed-component Games with zero changed/deleted, restore clears state; standard/Guest refused, modified files and wrong state preserved PASS");
}

/* ---- sec-sysvc2: SYSTEM jobs, sealed boot settings, Registry Checker's
 * SYSTEM-only backups (fs/sysvc_jobs.c, fs/security_policy.c) ---- */
#define SCANDISK_TEXT_VFORMAT vsnprintf
#include <ciuki/scandisk_text.h>
#include <strings.h>
static struct actor service_subject; /* uid 1002, no session: not a desktop */
/* The kernel's at-start ScanDisk records (mount.c in the kernel). */
static struct ciuki_scandisk at_start[26]; static bool at_start_ran[26];
int storage_scandisk_report(unsigned d,struct ciuki_scandisk *out)
{
    if(d>=26) return -EINVAL;
    if(at_start_ran[d]) *out=at_start[d];
    else { memset(out,0,sizeof(*out)); out->version=CIUKI_SCANDISK_VERSION; out->size=sizeof(*out); out->drive=d; }
    return 0;
}
/* The display registry's declared attempt files (drivers/video/registry.c). */
bool display_attempt_file(const char *leaf) { return !strcasecmp(leaf,"trident.cfg") || !strcasecmp(leaf,"nv2d0110.cfg"); }
static int32_t job(struct actor *a,uint32_t which,uint32_t *done)
{
    struct ciuki_system_job r={.version=1,.size=sizeof(r),.job=which};
    int32_t e=service(a,CIUKI_RECOVERY_JOB,&r,sizeof(r)); if(done) *done=r.done; return e;
}
static int32_t setting(struct actor *a,uint32_t which,const char *text,uint32_t length)
{
    struct ciuki_system_setting r={.version=1,.size=sizeof(r),.action=CIUKI_SYSTEM_SETTING_SET,.setting=which,
        .buffer=length?a->data:0,.length=length};
    as(a); if(length) CHECK(!ua_write(a->p->memory,a->data,text,length));
    return service(a,CIUKI_RECOVERY_SETTING,&r,sizeof(r));
}
static void scandisk_record(unsigned d,uint32_t flags,uint32_t files)
{
    struct ciuki_scandisk *r=&at_start[d]; memset(r,0,sizeof(*r));
    r->version=CIUKI_SCANDISK_VERSION; r->size=sizeof(*r); r->drive=d; r->flags=CIUKI_SCANDISK_RAN|CIUKI_SCANDISK_AT_START|flags;
    r->cluster_bytes=4096; r->clusters=130000; r->free_clusters=100000; r->files=files; r->directories=56;
    r->file_clusters=25000; r->directory_clusters=60; at_start_ran[d]=true;
}
static void test_jobs(void)
{
    char text[8192]; size_t n, before; uint32_t done=99;
    /* (test_machine_logs left an administrator's entry in SCANDISK.LOG.) */
    CHECK(!kernel_read("C:/System/Logs/SCANDISK.LOG",text,sizeof(text)-1,&before) && before);
    /* Nothing ran at this start: nothing is written, for anyone. */
    CHECK(!job(&guest,CIUKI_SYSTEM_JOB_STARTUP_REPORT,&done) && !done);
    CHECK(!kernel_read("C:/System/Logs/SCANDISK.LOG",text,sizeof(text)-1,&n) && n==before);
    scandisk_record(2,CIUKI_SCANDISK_FIX|CIUKI_SCANDISK_ERRORS|CIUKI_SCANDISK_FIXED,1234);
    scandisk_record(3,0,77);
    /* A Guest session's desktop asks; SYSTEM appends both reports, once. */
    CHECK(!job(&guest,CIUKI_SYSTEM_JOB_STARTUP_REPORT,&done) && done==2);
    CHECK(!kernel_read("C:/System/Logs/SCANDISK.LOG",text,sizeof(text)-1,&n) && n>before); text[n]=0;
    CHECK(!strncmp(text+before,"ScanDisk, ",10));
    char expected[2048]; scandisk_report_text(&at_start[2],expected,sizeof(expected));
    CHECK(strstr(text,"drive C:, Standard (at start)\n") && strstr(text,expected) && strstr(text,"fixed them all"));
    scandisk_report_text(&at_start[3],expected,sizeof(expected));
    CHECK(strstr(text,"drive D:, Standard (at start)\n") && strstr(text,expected) && strstr(text,"77 user files"));
    const size_t first=n;
    /* The log stays SYSTEM's: no direct access, administrators read it through LOG. */
    CHECK(sys_open_as(&guest,"/System/Logs/SCANDISK.LOG",O_RDONLY)==-EACCES && sys_open_as(&admin,"/System/Logs/SCANDISK.LOG",O_RDONLY)==-EACCES);
    CHECK(log_read(&guest,CIUKI_SYSTEM_LOG_MACHINE,"SCANDISK.LOG",text,64,0)==-EPERM);
    uint32_t total=0; CHECK(!log_read(&admin,CIUKI_SYSTEM_LOG_MACHINE,"SCANDISK.LOG",text,sizeof(text)-1,&total) && total==first);
    /* Every other session, and SYSTEM, find the work done. */
    struct actor *again[]={&alice,&bob,&admin,&interim,&systemp};
    for(unsigned i=0;i<5;i++) { done=99; CHECK(!job(again[i],CIUKI_SYSTEM_JOB_STARTUP_REPORT,&done) && !done); }
    CHECK(!kernel_read("C:/System/Logs/SCANDISK.LOG",text,sizeof(text)-1,&n) && n==first);
    /* A report that appears later is appended by the next request (a Standard user's). */
    scandisk_record(4,CIUKI_SCANDISK_THOROUGH,5);
    CHECK(!job(&alice,CIUKI_SYSTEM_JOB_STARTUP_REPORT,&done) && done==1);
    CHECK(!kernel_read("C:/System/Logs/SCANDISK.LOG",text,sizeof(text)-1,&n)); text[n]=0;
    CHECK(n>first && strstr(text,"drive E:, Thorough (at start)\n"));
    /* A subject without a session that is not SYSTEM has no session to maintain. */
    CHECK(job(&service_subject,CIUKI_SYSTEM_JOB_STARTUP_REPORT,&done)==-EPERM);
    /* Records: unknown job, version, reserved words, a nonzero `done` in. */
    CHECK(job(&admin,7,&done)==-EINVAL);
    struct ciuki_system_job bad={.version=2,.size=sizeof(bad),.job=1};
    CHECK(service(&admin,CIUKI_RECOVERY_JOB,&bad,sizeof(bad))==-EINVAL);
    bad.version=1; bad.reserved[3]=1; CHECK(service(&admin,CIUKI_RECOVERY_JOB,&bad,sizeof(bad))==-EINVAL);
    bad.reserved[3]=0; bad.done=1; CHECK(service(&admin,CIUKI_RECOVERY_JOB,&bad,sizeof(bad))==-EINVAL);
    puts("H16 sec-sysvc2 SYSTEM job: the at-start ScanDisk reports go to C:\\SYSTEM\\LOGS\\SCANDISK.LOG as SYSTEM for a Guest, standard user, administrator, interim or SYSTEM request, once per start and drive, in the tools' format; the log stays SYSTEM's; no-session service subject EPERM PASS");
}
/* fx-q3cpu round 7 (lead decision 2026-11-22 04:38 item 2): the SYSTEM
 * read-modify-write the display fallbacks use (sysvc_system_edit) on the
 * real FAT/VFS: the edit sees the text the setting service wrote earlier,
 * its result replaces it; 0 writes nothing; a file over keep is passed as
 * unreadable; a missing file reads as empty. */
struct edit_probe { char seen[64]; size_t length; bool readable; unsigned calls; const char *result; };
static size_t edit_probe_fn(void *ctx,const char *current,size_t length,bool readable,char *out,size_t size)
{
    struct edit_probe *e=ctx; e->calls++; e->length=length; e->readable=readable;
    CHECK(current && current[length]==0 && length<sizeof(e->seen));
    memcpy(e->seen,current,length+1);
    if (!e->result) return 0;
    size_t n=strlen(e->result); CHECK(n<size); memcpy(out,e->result,n+1); return n;
}
static void test_system_edit(void)
{
    char text[512], out[192]; size_t n;
    struct edit_probe e={.result="# fallback\r\nagp=0\r\npresent_overlap=1\r\n"};
    CHECK(!sysvc_system_edit("/System/Settings/display3d.cfg",1023,edit_probe_fn,&e,out,sizeof(out)));
    CHECK(e.calls==1 && e.readable && e.length==24 && !strcmp(e.seen,"agp=1\npresent_overlap=1\n"));
    CHECK(!kernel_read("C:/System/Settings/display3d.cfg",text,sizeof(text),&n) && n==strlen(e.result) && !memcmp(text,e.result,n));
    /* 0: nothing written, the file keeps its text. */
    struct edit_probe none={0};
    CHECK(sysvc_system_edit("/System/Settings/display3d.cfg",1023,edit_probe_fn,&none,out,sizeof(out))==-EINVAL);
    CHECK(none.calls==1 && none.readable && !strcmp(none.seen,e.result));
    CHECK(!kernel_read("C:/System/Settings/display3d.cfg",text,sizeof(text),&n) && n==strlen(e.result) && !memcmp(text,e.result,n));
    /* Larger than keep: passed as unreadable, the edit's text still written. */
    struct edit_probe small={.result="agp=0\r\n"};
    CHECK(!sysvc_system_edit("/System/Settings/display3d.cfg",8,edit_probe_fn,&small,out,sizeof(out)));
    CHECK(small.calls==1 && !small.readable && !small.length && !small.seen[0]);
    CHECK(!kernel_read("C:/System/Settings/display3d.cfg",text,sizeof(text),&n) && n==7 && !memcmp(text,"agp=0\r\n",7));
    /* A missing file: created, read as empty. */
    CHECK(!kernel_exists("C:/System/Settings/edit-probe.cfg"));
    struct edit_probe fresh={.result="x=1\n"};
    CHECK(!sysvc_system_edit("/System/Settings/edit-probe.cfg",127,edit_probe_fn,&fresh,out,sizeof(out)));
    CHECK(fresh.calls==1 && fresh.readable && !fresh.length);
    CHECK(!kernel_read("C:/System/Settings/edit-probe.cfg",text,sizeof(text),&n) && n==4 && !memcmp(text,"x=1\n",4));
    /* Refused arguments: no call. */
    struct edit_probe refused={.result="x"};
    CHECK(sysvc_system_edit("/System/Settings/edit-probe.cfg",0,edit_probe_fn,&refused,out,sizeof(out))==-EINVAL);
    CHECK(sysvc_system_edit("/System/Settings/edit-probe.cfg",127,0,&refused,out,sizeof(out))==-EINVAL);
    CHECK(sysvc_system_edit("/System/Settings/edit-probe.cfg",127,edit_probe_fn,&refused,out,0)==-EINVAL);
    CHECK(!refused.calls);
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
    CHECK(!vfs_delete(&t,"C:/System/Settings/edit-probe.cfg")); vfs_table_destroy(&t);
    CHECK(!kernel_exists("C:/System/Settings/edit-probe.cfg"));
    /* The rewrite form is unchanged (the setting service): the file back to
     * the text the rest of this test expects. */
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=1\npresent_overlap=1\n",24));
    CHECK(!kernel_read("C:/System/Settings/display3d.cfg",text,sizeof(text),&n) && n==24);
    puts("fx-q3cpu round 7: sysvc_system_edit reads the current text under its own handle and writes the edit PASS");
}
static void test_settings(void)
{
    char text[512]; size_t n;
    { int e=make_dir("/System/Settings"); CHECK(!e || e==-EEXIST); }
    kernel_file("C:/System/HWPROF.CFG","0:name=Original Configuration\n",30);
    kernel_file("C:/System/Settings/performance.cfg","version=1\nrole=0\n",17);
    kernel_file("C:/System/Settings/accel.cfg","accel=attempt\n",14);
    /* The H13 metadata/unlink probes below require an existing sealed leaf,
     * just as the clock/power fixtures do. This is a policy-only record. */
    kernel_file("C:/System/Settings/isa-ndisr0001-4d9080d6-0.ckcm","policy fixture",14);
    /* Boot inputs are sealed by name: every direct writer is refused (the
     * administrator too), everyone may read them; ordinary settings stay
     * administrator-writable. */
    static const char *const sealed[]={"/System/Settings/ipx.cfg","/System/HWPROF.CFG","/System/Settings/performance.cfg","/System/Settings/hwprofiles.cfg",
        "/System/Settings/isa-ndisr0001-4d9080d6-0.ckcm","/System/Settings/ISA-NDISR0001-4D9080D6-1.CKCM",
        "/System/Settings/accel-retry.cfg","/System/Settings/accel.cfg","/System/Settings/ACCEL-S3SAVAGE-5333-8C2E.CFG",
        "/System/Settings/accel-i810.cfg","/System/Settings/trident.cfg","/System/Settings/nv2d0110.cfg"};
    for(unsigned i=0;i<sizeof(sealed)/sizeof(*sealed);i++) {
        CHECK(sys_open_as(&admin,sealed[i],O_RDWR|O_CREAT)==-EACCES);
        CHECK(sys_open_as(&interim,sealed[i],O_RDWR|O_CREAT)==-EACCES);
    }
    int32_t fd=sys_open_as(&alice,"/System/Settings/performance.cfg",O_RDONLY); CHECK(fd>=0); sys_close_as(&alice,fd);
    fd=sys_open_as(&guest,"/System/HWPROF.CFG",O_RDONLY); CHECK(fd>=0); sys_close_as(&guest,fd);
    fd=sys_open_as(&admin,"/System/Settings/desktop.cfg",O_RDWR|O_CREAT); CHECK(fd>=0); sys_close_as(&admin,fd);
    fd=sys_open_as(&admin,"/System/Settings/trident2.cfg",O_RDWR|O_CREAT); CHECK(fd>=0); sys_close_as(&admin,fd);
    CHECK(sys_open_as(&alice,"/System/Settings/desktop.cfg",O_RDWR)==-EACCES);
    /* The SYSTEM service: administrators (the interim session too) and SYSTEM. */
    const char perf[]="version=1\nrole=1\nread_ahead=2\ngraphics=0\nvm=1\nmin_mb=32\nmax_mb=256\ndisable_write_behind=1\nremovable_write_behind=1\n";
    const char hw[]="0:name=Docked\n0:device=00010203 disabled=1 removed=0 driver=-\n1:name=Undocked\n";
    const char retry[]="driver=s3savage\npci=5333:8c2e\n";
    struct actor *refused[]={&alice,&bob,&guest,&service_subject};
    for(unsigned i=0;i<4;i++) {
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_PERFORMANCE,perf,sizeof(perf)-1)==-EPERM);
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_HWPROFILES,hw,sizeof(hw)-1)==-EPERM);
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_ACCEL_RETRY,retry,sizeof(retry)-1)==-EPERM);
        /* fx-census: the physical CiukiDOS boot inputs and the update trial
         * configuration are machine settings too (administrators only). */
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_DOS_CONFIG,"FILES=99\r\n",10)==-EPERM);
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_DOS_AUTOEXEC,"CALL C:\\EVIL.EXE\r\n",18)==-EPERM);
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_DOS_BOOT,"1",1)==-EPERM);
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_TRIAL,"update_confirm=manual\n",22)==-EPERM);
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=1\n",6)==-EPERM);
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_WATCHDOG,"tco=0\n",6)==-EPERM);
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_PCCARD,"memory=auto\n",12)==-EPERM);
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_UPDATES,"automatic=off\n",14)==-EPERM);
    }
    /* fx-agpport: the 3D hardware-path switches, administrators only,
     * validated as the boot reader parses them. */
    CHECK(!kernel_exists("C:/System/Settings/display3d.cfg"));
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=2\n",6)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=1\nssh=1\n",12)==-EINVAL);
    CHECK(!kernel_exists("C:/System/Settings/display3d.cfg"));
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=1\npresent_overlap=1\n",24));
    CHECK(!kernel_read("C:/System/Settings/display3d.cfg",text,sizeof(text),&n) && n==24 && !memcmp(text,"agp=1\npresent_overlap=1\n",24));
    /* fx-q3cpu round 6: shadow=auto|0|1 validated as the boot reader parses
     * it; the file goes to the SETTINGS folder by its folder ID. */
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=1\nshadow=2\n",15)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"shadow=on\n",10)==-EINVAL);
    CHECK(!kernel_read("C:/System/Settings/display3d.cfg",text,sizeof(text),&n) && n==24);
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=1\npresent_overlap=1\nshadow=0\n",33));
    CHECK(!kernel_read("C:/System/Settings/display3d.cfg",text,sizeof(text),&n) && n==33 && !memcmp(text+24,"shadow=0\n",9));
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=1\npresent_overlap=1\nshadow=auto\n",36));
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=auto\npresent_overlap=1\n",27));
    CHECK(!kernel_read("C:/System/Settings/display3d.cfg",text,sizeof(text),&n) && n==27 &&
          !memcmp(text,"agp=auto\npresent_overlap=1\n",27));
    /* fx-i740 round 5: agp_rate=auto|1x (Intel's Force1XRate). */
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=auto\nagp_rate=2x\n",21)==-EINVAL);
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=auto\npresent_overlap=1\nagp_rate=1x\n",39));
    CHECK(!kernel_read("C:/System/Settings/display3d.cfg",text,sizeof(text),&n) && n==39 && !memcmp(text+27,"agp_rate=1x\n",12));
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=1\npresent_overlap=1\n",24));
    /* fx-hangdiag2: the hang detectors' switches, administrators only,
     * validated as the boot reader parses them. */
    CHECK(!kernel_exists("C:/System/Settings/watchdog.cfg"));
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_WATCHDOG,"tco=2\n",6)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_WATCHDOG,"tco=0\nagp=1\n",12)==-EINVAL);
    CHECK(!kernel_exists("C:/System/Settings/watchdog.cfg"));
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_WATCHDOG,"tco=0\nnmi=0\nlapic=1\n",20));
    CHECK(!kernel_read("C:/System/Settings/watchdog.cfg",text,sizeof(text),&n) && n==20 && !memcmp(text,"tco=0\nnmi=0\nlapic=1\n",20));
    /* fx-cardbus round 2: the PC Card Global Settings (the Card Services
     * shared memory window), administrators only, validated as the boot
     * reader parses them: 4 KiB boundaries, at least 4 KiB, from 0xc0000. */
    CHECK(!kernel_exists("C:/System/Settings/pccard.cfg"));
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_PCCARD,"memory=0xd0000-0xd0800\n",23)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_PCCARD,"memory=0x9f000-0x9ffff\n",23)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_PCCARD,"memory=auto\nagp=1\n",18)==-EINVAL);
    CHECK(!kernel_exists("C:/System/Settings/pccard.cfg"));
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_PCCARD,"memory=0xd0000-0xd3fff\n",23));
    CHECK(!kernel_read("C:/System/Settings/pccard.cfg",text,sizeof(text),&n) && n==23 && !memcmp(text,"memory=0xd0000-0xd3fff\n",23));
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_PCCARD,"memory=auto\n",12));
    /* fx-updatedist: the Automatic Updates settings (Windows Me's three
     * choices, the feed base and the channel), per machine, administrators
     * only, validated as the agent parses them (update_config_parse). */
    CHECK(!kernel_exists("C:/System/Settings/update.cfg"));
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_UPDATES,"automatic=sometimes\n",20)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_UPDATES,"automatic=off\nautomatic=off\n",28)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_UPDATES,"feed=ftp://ciukios.com/updates\n",31)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_UPDATES,"channel=Beta\n",13)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_UPDATES,"proxy=1\n",8)==-EINVAL);
    CHECK(!kernel_exists("C:/System/Settings/update.cfg"));
    {
        static const char updates[]="automatic=notify\nfeed=https://ciukios.com/updates\nchannel=beta\n";
        CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_UPDATES,updates,sizeof(updates)-1));
        CHECK(!kernel_read("C:/System/Settings/update.cfg",text,sizeof(text),&n) && n==sizeof(updates)-1 && !memcmp(text,updates,n));
    }
    test_system_edit();
    CHECK(!kernel_exists("C:/System/DOS/CONFIG.SYS") && !kernel_exists("C:/System/DOS/AUTOEXEC.BAT"));
    CHECK(!kernel_exists("C:/System/DOSBOOT.CFG") && !kernel_exists("C:/System/Settings/" UPDATE_TRIAL_LEAF));
    CHECK(net_ipx_frame_type()==CIUKI_IPX_FRAME_AUTO);
    for(unsigned i=0;i<4;i++) CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_IPX_FRAME,"frame_type=0\n",13)==-EPERM);
    CHECK(net_ipx_frame_type()==CIUKI_IPX_FRAME_AUTO);
    for(unsigned i=0;i<5;i++) {
        char frame[14]="frame_type=0\n"; frame[11]=(char)('0'+i);
        CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_IPX_FRAME,frame,13));
        CHECK(net_ipx_frame_type()==i);
        CHECK(!kernel_read("C:/System/Settings/ipx.cfg",text,sizeof(text),&n) && n==13 && !memcmp(text,frame,13));
    }
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_IPX_FRAME,"frame_type=5\n",13)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_IPX_FRAME,"frame_type=1",12)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_IPX_FRAME,"frame_type=1\nX",14)==-EINVAL);
    CHECK(net_ipx_config_lock());
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_IPX_FRAME,"frame_type=1\n",13)==-EBUSY);
    CHECK(!net_ipx_config_lock());net_ipx_config_unlock();
    CHECK(net_ipx_frame_type()==CIUKI_IPX_FRAME_AUTO);
    CHECK(!kernel_read("C:/System/Settings/performance.cfg",text,sizeof(text),&n) && n==17);
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_PERFORMANCE,perf,sizeof(perf)-1));
    CHECK(!kernel_read("C:/System/Settings/performance.cfg",text,sizeof(text),&n) && n==sizeof(perf)-1 && !memcmp(text,perf,n));
    CHECK(!setting(&interim,CIUKI_SYSTEM_SETTING_HWPROFILES,hw,sizeof(hw)-1));
    CHECK(!kernel_read("C:/System/HWPROF.CFG",text,sizeof(text),&n) && n==sizeof(hw)-1 && !memcmp(text,hw,n));
    CHECK(!kernel_exists("C:/System/Settings/accel-retry.cfg"));
    CHECK(!setting(&systemp,CIUKI_SYSTEM_SETTING_ACCEL_RETRY,retry,sizeof(retry)-1));
    CHECK(!kernel_read("C:/System/Settings/accel-retry.cfg",text,sizeof(text),&n) && n==sizeof(retry)-1 && !memcmp(text,retry,n));
    /* Physical DOS boot inputs remain sealed, even for administrators.
     * The typed SYSTEM service publishes startup files, then a fixed one-shot. */
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_DOS_CONFIG,"FILES=30\r\n",10));
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_DOS_AUTOEXEC,"CALL C:\\TEST.EXE\r\n",18));
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_DOS_BOOT,"1",1));
    CHECK(!kernel_read("C:/System/DOSBOOT.CFG",text,sizeof(text),&n) && n==512 && !memcmp(text,"CDOSB0011DOSBOOT",16));
    CHECK(sys_open_as(&admin,"/System/DOSBOOT.CFG",O_RDWR)==-EACCES);
    CHECK(sys_open_as(&admin,"/System/DOS/CONFIG.SYS",O_RDWR)==-EACCES);
    CHECK(sys_open_as(&alice,"/System/DOS/AUTOEXEC.BAT",O_RDWR)==-EACCES);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_DOS_BOOT,"2",1)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_DOS_BOOT,"1x",2)==-EINVAL);
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_DOS_CONFIG,"bad\0text",8)==-EINVAL);
    CHECK(setting(&guest,CIUKI_SYSTEM_SETTING_DOS_BOOT,"1",1)==-EPERM);
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_DOS_BOOT,"0",1));
    CHECK(!kernel_read("C:/System/DOSBOOT.CFG",text,sizeof(text),&n) && n==512 && text[8]=='0');
    /* A shorter text replaces the whole file. */
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_HWPROFILES,"0:name=A\n",9));
    CHECK(!kernel_read("C:/System/HWPROF.CFG",text,sizeof(text),&n) && n==9);
    /* The kernel accepts only what it and the loader read at the next start. */
    static const char *const bad_perf[]={"role=1\n","version=1\nrole=9\n","version=1\nmin_mb=8\n","version=2\n","version=1\nrole=1\nrole=2\n","version=1\ndisable_write_behind=2\n","version=1\nremovable_write_behind=2\n"};
    for(unsigned i=0;i<sizeof(bad_perf)/sizeof(*bad_perf);i++) CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_PERFORMANCE,bad_perf[i],(uint32_t)strlen(bad_perf[i]))==-EINVAL);
    static const char *const bad_retry[]={"driver=S3\npci=5333:8c2e\n","driver=s3\npci=5333:8C2E\n","driver=s3\npci=5333:8c2e","driver=\npci=5333:8c2e\n",
        "driver=abcdefghijklmnop\npci=5333:8c2e\n","driver=s3\npci=5333-8c2e\n","driver=s3\npci=5333:8c2e\nx"};
    for(unsigned i=0;i<sizeof(bad_retry)/sizeof(*bad_retry);i++) CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_ACCEL_RETRY,bad_retry[i],(uint32_t)strlen(bad_retry[i]))==-EINVAL);
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_ACCEL_RETRY,"driver=abcdefghijklmno\npci=0000:ffff\n",37));
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_HWPROFILES,"0:name=\001\n",10)==-EINVAL);
    CHECK(setting(&admin,64,"x",1)==-EINVAL); /* fx-census: 9 is DOS_BOOT now; probe an unassigned id */
    CHECK(!kernel_read("C:/System/Settings/performance.cfg",text,sizeof(text),&n) && n==sizeof(perf)-1);
    /* The record: the size bound, version, reserved words, the action. */
    struct ciuki_system_setting r={.version=1,.size=sizeof(r),.action=CIUKI_SYSTEM_SETTING_SET,.setting=CIUKI_SYSTEM_SETTING_HWPROFILES,
        .buffer=admin.data,.length=CIUKI_SYSTEM_SETTING_MAX+1};
    CHECK(service(&admin,CIUKI_RECOVERY_SETTING,&r,sizeof(r))==-EINVAL);
    r.length=4; r.reserved[1]=1; CHECK(service(&admin,CIUKI_RECOVERY_SETTING,&r,sizeof(r))==-EINVAL);
    r.reserved[1]=0; r.action=2; CHECK(service(&admin,CIUKI_RECOVERY_SETTING,&r,sizeof(r))==-EINVAL);
    r.action=1; r.version=2; CHECK(service(&admin,CIUKI_RECOVERY_SETTING,&r,sizeof(r))==-EINVAL);
    r.version=1; r.buffer=0; CHECK(service(&admin,CIUKI_RECOVERY_SETTING,&r,sizeof(r))==-EINVAL);
    /* A large hardware-profile file (the loader reads up to 24575 bytes). */
    char *big=malloc(CIUKI_SYSTEM_SETTING_MAX); CHECK(big);
    for(unsigned i=0;i<CIUKI_SYSTEM_SETTING_MAX;i++) big[i]=i%64==63?'\n':'a'+(char)(i%26);
    as(&admin); struct ciuki_mmap_args mapping={.size=sizeof(mapping),.length=32*1024,.prot=PROT_READ|PROT_WRITE,.flags=MAP_PRIVATE|MAP_ANONYMOUS,.fd=-1};
    uint32_t region=(uint32_t)ua_mmap(admin.p->memory,&mapping); CHECK(region>=CIUKI_MMAP_BASE);
    CHECK(!ua_write(admin.p->memory,region,big,CIUKI_SYSTEM_SETTING_MAX));
    r.buffer=region; r.length=CIUKI_SYSTEM_SETTING_MAX; CHECK(!service(&admin,CIUKI_RECOVERY_SETTING,&r,sizeof(r)));
    struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2)); struct fat_entry entry;
    CHECK(!vfs_stat(&t,"C:/System/HWPROF.CFG",&entry) && entry.size==CIUKI_SYSTEM_SETTING_MAX); vfs_table_destroy(&t);
    free(big);
    puts("H16 sec-sysvc2 sealed boot settings: HWPROF.CFG, performance.cfg, hwprofiles.cfg and the display attempt files (accel*.cfg, declared driver files) refuse every direct writer, administrators included; the SYSTEM setting service saves validated text for administrators, the interim session and SYSTEM; standard users, Guest and a no-session subject EPERM PASS");

    /* Registry Checker's backups are SYSTEM-only (the registry broker's). */
    { int e=make_dir("/System/SysBckup"); CHECK(!e || e==-EEXIST); }
    kernel_file("C:/System/SysBckup/RB000.CRB","CRB1",4);
    CHECK(sys_open_as(&admin,"/System/SysBckup/RB000.CRB",O_RDONLY)==-EACCES && sys_open_as(&alice,"/System/SysBckup/RB000.CRB",O_RDONLY)==-EACCES);
    CHECK(sys_open_as(&admin,"/System/SysBckup/RESTORE.PND",O_RDWR|O_CREAT)==-EACCES);
    puts("H16 sec-sysvc2 Registry Checker backups: C:\\SYSTEM\\SYSBCKUP refuses every direct reader and writer, administrators included PASS");
}
/* ---- end sec-sysvc2 ---- */

/* ---- sec-k08: clock.cfg sealed behind SETTING CLOCK (lead decision S2-5)
 * and the machine power buttons power.cfg behind SETTING POWER (U4-6). */
static int32_t sys_unlink_as(struct actor *a,const char *path)
{ as(a); CHECK(!ua_write(a->p->memory,USER,path,(uint32_t)strlen(path)+1)); return call(CIUKI_SYS_UNLINK,USER,0,0,0,0); }
static void test_k08_settings(void)
{
    char text[512]; size_t n;
    const char clock[]="version=2\nrtc_local=1\noffset_minutes=60\nauto_dst=1\nrtc_bias_minutes=120\nzone=Europe/Rome\n"
                       "tz=CET-1CEST,M3.5.0,M10.5.0/3\n";
    const char power[]="power_button=standby\npower_lid=shutdown\n";
    kernel_file("C:/System/Settings/clock.cfg","version=1\nrtc_local=0\noffset_minutes=0\n",37);
    kernel_file("C:/System/Settings/power.cfg","power_button=shutdown\n",22);
    static const char *const sealed[]={"/System/Settings/clock.cfg","/System/Settings/power.cfg","/System/Settings/CLOCK.CFG",
        "/System/Settings/Power.Cfg"};
    struct actor *direct[]={&admin,&interim,&alice,&guest};
    for(unsigned i=0;i<sizeof(sealed)/sizeof(*sealed);i++) for(unsigned w=0;w<4;w++) {
        CHECK(sys_open_as(direct[w],sealed[i],O_RDWR)==-EACCES);
        CHECK(sys_open_as(direct[w],sealed[i],O_WRONLY|O_TRUNC)==-EACCES);
    }
    CHECK(sys_unlink_as(&admin,"/System/Settings/clock.cfg")==-EACCES);
    /* Everyone reads them: the desktop of every session reads power.cfg. */
    for(unsigned w=0;w<4;w++) for(unsigned i=0;i<2;i++) {
        int32_t fd=sys_open_as(direct[w],sealed[i],O_RDONLY); CHECK(fd>=0); sys_close_as(direct[w],fd);
    }
    /* Look-alike names and the same names elsewhere keep their own class. */
    int32_t fd=sys_open_as(&admin,"/System/Settings/clock2.cfg",O_RDWR|O_CREAT); CHECK(fd>=0); sys_close_as(&admin,fd);
    struct actor *refused[]={&alice,&bob,&guest,&service_subject};
    for(unsigned i=0;i<4;i++) {
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_CLOCK,clock,sizeof(clock)-1)==-EPERM);
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_POWER,power,sizeof(power)-1)==-EPERM);
    }
    /* sec-k08b K8-7: a Standard/Guest desktop's disk-timer authority cannot
     * authorize machine button/lid changes through SETTING POWER. */
    for(unsigned i=0;i<3;i++) {
        struct security_subject *subject=refused[i]->p->subject;
        uint32_t role=subject->role;
        subject->role=CIUKI_SECURITY_ROLE_DESKTOP;
        CHECK(security_process_live(refused[i]->p) && subject->credential.session_id);
        CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_POWER,power,sizeof(power)-1)==-EPERM);
        subject->role=role;
    }
    CHECK(!kernel_read("C:/System/Settings/clock.cfg",text,sizeof(text),&n) && n==37);
    CHECK(!kernel_read("C:/System/Settings/power.cfg",text,sizeof(text),&n) && n==22);
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_CLOCK,clock,sizeof(clock)-1));
    CHECK(!kernel_read("C:/System/Settings/clock.cfg",text,sizeof(text),&n) && n==sizeof(clock)-1 && !memcmp(text,clock,n));
    CHECK(!setting(&interim,CIUKI_SYSTEM_SETTING_POWER,power,sizeof(power)-1));
    CHECK(!kernel_read("C:/System/Settings/power.cfg",text,sizeof(text),&n) && n==sizeof(power)-1 && !memcmp(text,power,n));
    CHECK(!setting(&systemp,CIUKI_SYSTEM_SETTING_POWER,"power_lid=none\n",15));
    CHECK(!kernel_read("C:/System/Settings/power.cfg",text,sizeof(text),&n) && n==15);
    /* Only what the time zone service and the desktop accept. */
    static const char *const bad_clock[]={"","version=3\nrtc_local=0\n","rtc_local=0\n","version=1\nrtc_local=0","version=1\nrtc_local=2\n",
        "version=2\nrtc_local=0\noffset_minutes=900\n","version=2\nrtc_local=0\ntz=@@@\n","version=2\nrtc_local=0\nzone\n"};
    for(unsigned i=0;i<sizeof(bad_clock)/sizeof(*bad_clock);i++)
        CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_CLOCK,bad_clock[i],(uint32_t)strlen(bad_clock[i]))==-EINVAL);
    static const char *const bad_power[]={"","power_button=standby","power_button=sleep\n","power_lid=open\n","power_scheme=0\n",
        "power_button=standby\npower_button=shutdown\n","power_lid=none\npower_lid=none\n","power_button=standby\n\n",
        " power_button=standby\n","power_button=standby\r\n"};
    for(unsigned i=0;i<sizeof(bad_power)/sizeof(*bad_power);i++)
        CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_POWER,bad_power[i],(uint32_t)strlen(bad_power[i]))==-EINVAL);
    char long_power[160]; memset(long_power,'x',sizeof(long_power));
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_POWER,long_power,128)==-EINVAL);
    char long_clock[600]; memcpy(long_clock,clock,sizeof(clock)-1);
    for(size_t i=sizeof(clock)-1;i<sizeof(long_clock);i++) long_clock[i]=(i%40==39)?'\n':'x';
    long_clock[sizeof(long_clock)-1]='\n';
    CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_CLOCK,long_clock,sizeof(long_clock))==-EINVAL);
    CHECK(setting(&admin,65,"x\n",2)==-EINVAL); /* fx-census: 6 is IPX_FRAME (f6-27); an unassigned id */
    CHECK(!kernel_read("C:/System/Settings/clock.cfg",text,sizeof(text),&n) && n==sizeof(clock)-1);
    CHECK(!kernel_read("C:/System/Settings/power.cfg",text,sizeof(text),&n) && n==15);
    /* fx-sshfix round 3: "Enable hibernation" is the machine's: power_hibernate=0|1
     * at most once; every saved POWER (and only that) tells core/power.c. */
    unsigned saves=power_settings_saves;
    static const char hib[]="power_button=standby\npower_lid=none\npower_hibernate=0\n";
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_POWER,hib,sizeof(hib)-1) && power_settings_saves==saves+1);
    CHECK(!kernel_read("C:/System/Settings/power.cfg",text,sizeof(text),&n) && n==sizeof(hib)-1 && !memcmp(text,hib,n));
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_POWER,"power_hibernate=1\n",18) && power_settings_saves==saves+2);
    static const char *const bad_hib[]={"power_hibernate=2\n","power_hibernate=1\npower_hibernate=1\n","power_hibernate=yes\n",
        "power_hibernate=\n","power_hibernate=1"};
    for(unsigned i=0;i<sizeof(bad_hib)/sizeof(*bad_hib);i++)
        CHECK(setting(&admin,CIUKI_SYSTEM_SETTING_POWER,bad_hib[i],(uint32_t)strlen(bad_hib[i]))==-EINVAL);
    for(unsigned i=0;i<4;i++) CHECK(setting(refused[i],CIUKI_SYSTEM_SETTING_POWER,"power_hibernate=0\n",18)==-EPERM);
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_CLOCK,clock,sizeof(clock)-1) && power_settings_saves==saves+2);
    CHECK(!kernel_read("C:/System/Settings/power.cfg",text,sizeof(text),&n) && n==18 && !memcmp(text,"power_hibernate=1\n",18));
    puts("fx-sshfix round 3 H16 power.cfg power_hibernate: accepted once with 0/1, malformed EINVAL, non-administrators EPERM, "
         "only saved POWER records move EVENTS.settings PASS");
    puts("H16 sec-k08 sealed clock.cfg and power.cfg: every direct writer refused (administrators and the interim session too), everyone reads; SETTING CLOCK/POWER for administrators, interim and SYSTEM with the time zone service's and the desktop's own validation; standard users, Guest and a no-session subject EPERM PASS");
}
#ifdef CIUKI_POLICY_COVERAGE
/* H13 native frontend (tests/host/security/test_policy_coverage.py): a
 * Standard user (Alice, uid 1007) and Guest try to reach SYSTEM state,
 * another user's (Bob's) profile, hive, crash logs, process and token, and
 * the sealed boot/service set, through the production native syscalls, call
 * 99 and call 101 on the real FAT/VFS/policy/OWNER stack. Every attempt is
 * refused; after one warm attempt, three more change no fd, open
 * description, pin, namespace node, page, heap block or subject/session
 * reference (the teardown in main then requires zero of each). Unknown
 * selectors of every native dispatcher deny without side effects. */
static unsigned h13_cases;
struct h13_state { unsigned pages, heap, fds; uint32_t descriptions, pins, nodes, refs, session_refs, owner_reads, disk_reads; };
static unsigned h13_owner_reads;
static int (*h13_owner_read_next)(void *, unsigned, void *, size_t, size_t *);
static int h13_owner_read(void *c, unsigned i, void *p, size_t cap, size_t *n) { h13_owner_reads++; return h13_owner_read_next(c, i, p, cap, n); }
static void h13_snapshot(struct actor *a, struct h13_state *s)
{
    struct file_ledger l; files_snapshot(space, &l); unsigned fds = 0;
    for (int i = 0; i < CIUKI_OPEN_MAX; i++) fds += !!a->p->fds[i].object;
    *s = (struct h13_state){pages_used, heap_blocks, fds, l.descriptions, l.pins, l.nodes, a->p->subject->refs,
        a->p->subject->session ? a->p->subject->session->refs : 0, h13_owner_reads, disk[0].read_calls + disk[1].read_calls};
}
static void h13_same(const char *what, const struct h13_state *b, const struct h13_state *e)
{
    if (memcmp(b, e, sizeof(*b))) printf("H13 leak in %s: pages %u/%u heap %u/%u fds %u/%u descriptions %u/%u pins %u/%u nodes %u/%u refs %u/%u\n",
        what, b->pages, e->pages, b->heap, e->heap, b->fds, e->fds, b->descriptions, e->descriptions, b->pins, e->pins, b->nodes, e->nodes, b->refs, e->refs);
    CHECK(b->pages == e->pages && b->heap == e->heap && b->fds == e->fds && b->descriptions == e->descriptions &&
          b->pins == e->pins && b->nodes == e->nodes && b->refs == e->refs && b->session_refs == e->session_refs);
}
/* One warm attempt, then three counted ones: each must be one of the two
 * expected refusals and leave every resource counter unchanged. */
#define H13_REFUSED(a, what, expr, e1, e2) do { \
    int32_t h13_r = (expr); \
    if (h13_r != (e1) && h13_r != (e2)) printf("H13 %s %s: %d\n", (a)->name, what, h13_r); \
    CHECK(h13_r == (e1) || h13_r == (e2)); \
    struct h13_state h13_b, h13_e; h13_snapshot(a, &h13_b); \
    for (unsigned h13_i = 0; h13_i < 3; h13_i++) { h13_r = (expr); CHECK(h13_r == (e1) || h13_r == (e2)); } \
    h13_snapshot(a, &h13_e); h13_same(what, &h13_b, &h13_e); h13_cases++; } while (0)
static int32_t h13_path_call(struct actor *a, uint32_t nr, const char *path, const char *path2, uint32_t c)
{
    as(a); CHECK(!ua_write(a->p->memory, USER, path, (uint32_t)strlen(path) + 1));
    if (path2) CHECK(!ua_write(a->p->memory, USER2, path2, (uint32_t)strlen(path2) + 1));
    return call(nr, USER, path2 ? USER2 : c, 0666, 0, 0);
}
static int32_t h13_open(struct actor *a, const char *path, uint32_t flags)
{
    int32_t fd = sys_open_as(a, path, flags);
    if (fd >= 0) sys_close_as(a, fd);
    return fd;
}
static int32_t h13_info(struct actor *a, const char *path, uint32_t operation)
{
    struct ciuki_file_info r = {.version = CIUKI_FILE_INFO_VERSION, .size = sizeof(r), .operation = operation,
        .mask = operation == CIUKI_FILE_INFO_SET ? CIUKI_FILE_INFO_ATTRIBUTES : 0, .attributes = 1};
    as(a); CHECK(!ua_write(a->p->memory, USER, path, (uint32_t)strlen(path) + 1));
    CHECK(!ua_write(a->p->memory, USER2, &r, sizeof(r)));
    return call(CIUKI_SYS_FILE_INFO, USER, USER2, sizeof(r), 0, 0);
}
static int32_t h13_proc(struct actor *a, uint32_t nr, uint32_t b, uint32_t c, uint32_t d)
{
    as(a); struct trap_frame tf = {.eax = nr, .ebx = b, .ecx = c, .edx = d};
    CHECK(!file_syscall(&tf));
    return proc_syscall(&tf);
}
static int32_t h13_security(struct actor *a, uint32_t operation, uint32_t target_pid, uint32_t session)
{
    struct ciuki_security_args r = {.version = 1, .size = 64, .operation = operation, .target_pid = target_pid,
        .session_id = session};
    if (operation >= 1 && operation <= 3) { r.output_address = USER2; r.output_bytes = 64; }
    as(a); CHECK(!ua_write(a->p->memory, USER, &r, sizeof(r)));
    return h13_proc(a, CIUKI_SYS_SECURITY, USER, 64, 0);
}
static int32_t h13_recovery(struct actor *a, uint32_t op, uint32_t bytes)
{
    uint8_t record[sizeof(struct ciuki_component_job)] = {0}; uint32_t v[2] = {1, bytes};
    CHECK(bytes <= sizeof(record)); memcpy(record, v, sizeof(v));
    as(a); CHECK(!ua_write(a->p->memory, REC, record, bytes));
    struct trap_frame tf = {.eax = CIUKI_SYS_RECOVERY, .ebx = op, .ecx = REC, .edx = bytes}; int32_t r = 0;
    return sysvc_syscall(a->p, a->p->subject, &tf, &r) ? r : -ENOSYS;
}
static void h13_layout(void)
{
    static const char *const dirs[] = {BOB_HOME "/Local Settings", BOB_HOME "/Local Settings/Application Data",
        BOB_HOME "/Local Settings/Application Data/CiukiOS", BOB_HOME SYSVC_USER_LOGS, BOB_HOME "/Settings",
        "/System/Services", "/System/Drivers", "/Programs", "/Programs/setup", "/CIUKILDR", "/System/Registry", "/System/SysBckup",
        "/System/Services/empty"};
    for (unsigned i = 0; i < sizeof(dirs) / sizeof(*dirs); i++) { int e = make_dir(dirs[i]); CHECK(!e || e == -EEXIST); }
    static const char *const files[] = {"C:" BOB_HOME "/notes.txt", "C:" BOB_HOME "/USER.CRG", "C:" BOB_HOME "/Settings/Registry",
        "C:" BOB_HOME SYSVC_USER_LOGS "/CRASH1.TXT", "C:/System/Security/accounts.dat", "C:/System/VMM.ELF",
        "C:/System/Services/logon.elf", "C:/System/Drivers/ata.sys", "C:/Programs/setup/setup.elf", "C:/CIUKILDR/stage2.bin",
        "C:/BOOT.CFG", "C:/System/PAGEFILE.SWP", "C:/Windows/USER.CRG", "C:/System/SFC.LST", "C:/System/Registry/System.reg",
        "C:/System/SysBckup/RB000001.CRB"};
    for (unsigned i = 0; i < sizeof(files) / sizeof(*files); i++) kernel_file(files[i], "private\n", 8);
}
static void h13_native(void)
{
    h13_layout();
    h13_owner_read_next = owners->io.read; owners->io.read = h13_owner_read;
    struct process *bob_p = bob.p, *system_p = systemp.p;
    struct actor *intruders[] = {&alice, &guest};
    for (unsigned w = 0; w < 2; w++) {
        struct actor *a = intruders[w];
        /* SYSTEM state: SECRET files and folders, read or write. */
        static const char *const secret[] = {"/System/Security/accounts.dat", "/System/Security", "/System/Logs/BOOT.LOG",
            "/System/PAGEFILE.SWP", "/Windows/USER.CRG", "/System/SysBckup/x", "/System/Registry/System.reg"};
        for (unsigned i = 0; i < sizeof(secret) / sizeof(*secret); i++) {
            H13_REFUSED(a, secret[i], h13_open(a, secret[i], O_RDONLY), -EACCES, -ENOENT);
            H13_REFUSED(a, secret[i], h13_open(a, secret[i], O_RDWR | O_CREAT), -EACCES, -EACCES);
        }
        H13_REFUSED(a, "chdir security", h13_path_call(a, CIUKI_SYS_CHDIR, "/System/Security", 0, 0), -EACCES, -EACCES);
        /* call 101: every LOGON-only operation, then SYSTEM's token. */
        static const uint32_t logon_only[] = {CIUKI_SECURITY_SESSION_CREATE, CIUKI_SECURITY_SPAWN_CREDENTIAL,
            CIUKI_SECURITY_SESSION_END, CIUKI_SECURITY_SESSION_LAUNCH, CIUKI_SECURITY_LAUNCH_POLL,
            CIUKI_SECURITY_SECURE_ENTER, CIUKI_SECURITY_SECURE_LEAVE};
        for (unsigned i = 0; i < sizeof(logon_only) / sizeof(*logon_only); i++)
            H13_REFUSED(a, "call 101 LOGON operation", h13_security(a, logon_only[i], 0, 100), -EPERM, -EPERM);
        H13_REFUSED(a, "SYSTEM token", h13_security(a, CIUKI_SECURITY_QUERY_PROCESS, system_p->pid, 0), -EACCES, -EACCES);
        H13_REFUSED(a, "PID 1", h13_proc(a, CIUKI_SYS_PROC_TERMINATE, 1, SIGKILL, CIUKI_PROC_NO_AUTHORITY), -EPERM, -EPERM);
        H13_REFUSED(a, "SYSTEM process", h13_proc(a, CIUKI_SYS_PROC_TERMINATE, system_p->pid, SIGKILL, CIUKI_PROC_NO_AUTHORITY), -EPERM, -EPERM);
        /* call 99: every administrator service. */
        static const struct { uint32_t op, bytes; } admin_ops[] = {{CIUKI_RECOVERY_BOOT_CONFIG, sizeof(struct ciuki_boot_config)},
            {CIUKI_RECOVERY_COMPONENT, sizeof(struct ciuki_component_job)},
            {CIUKI_RECOVERY_DRIVER_PACK, sizeof(struct ciuki_driver_pack_job)}, {CIUKI_RECOVERY_SFC_RESTORE, sizeof(struct ciuki_sfc_restore)},
            {CIUKI_RECOVERY_SETTING, sizeof(struct ciuki_system_setting)}};
        for (unsigned i = 0; i < sizeof(admin_ops) / sizeof(*admin_ops); i++)
            H13_REFUSED(a, "call 99 administrator service", h13_recovery(a, admin_ops[i].op, admin_ops[i].bytes), -EPERM, -EINVAL);
        H13_REFUSED(a, "SETTING CLOCK", setting(a, CIUKI_SYSTEM_SETTING_CLOCK, "version=1\nrtc_local=0\n", 22), -EPERM, -EPERM);
        H13_REFUSED(a, "SETTING POWER", setting(a, CIUKI_SYSTEM_SETTING_POWER, "power_lid=none\n", 15), -EPERM, -EPERM);
        H13_REFUSED(a, "system log", log_read(a, CIUKI_SYSTEM_LOG_MACHINE, "BOOT.LOG", (char[96]){0}, 64, 0), -EPERM, -EPERM);
        /* Another user's profile, hive, crash logs, process and token. */
        static const char *const bobs[] = {BOB_HOME "/notes.txt", BOB_HOME "/USER.CRG", BOB_HOME "/Settings/Registry",
            BOB_HOME SYSVC_USER_LOGS "/CRASH1.TXT", BOB_HOME};
        for (unsigned i = 0; i < sizeof(bobs) / sizeof(*bobs); i++) {
            H13_REFUSED(a, bobs[i], h13_open(a, bobs[i], O_RDONLY), -EACCES, -EACCES);
            H13_REFUSED(a, bobs[i], h13_open(a, bobs[i], O_RDWR), -EACCES, -EISDIR);
            H13_REFUSED(a, bobs[i], h13_info(a, bobs[i], CIUKI_FILE_INFO_GET), -EACCES, -EACCES);
            H13_REFUSED(a, bobs[i], h13_info(a, bobs[i], CIUKI_FILE_INFO_SET), -EACCES, -EACCES);
            H13_REFUSED(a, bobs[i], h13_path_call(a, CIUKI_SYS_STAT, bobs[i], 0, USER2), -EACCES, -EACCES);
        }
        H13_REFUSED(a, "create in Bob's profile", h13_open(a, BOB_HOME "/planted.txt", O_RDWR | O_CREAT), -EACCES, -EACCES);
        H13_REFUSED(a, "mkdir in Bob's profile", h13_path_call(a, CIUKI_SYS_MKDIR, BOB_HOME "/planted", 0, 0777), -EACCES, -EACCES);
        H13_REFUSED(a, "unlink in Bob's profile", h13_path_call(a, CIUKI_SYS_UNLINK, BOB_HOME "/notes.txt", 0, 0), -EACCES, -EACCES);
        H13_REFUSED(a, "rename out of Bob's profile", h13_path_call(a, CIUKI_SYS_RENAME, BOB_HOME "/notes.txt", "/Documents/stolen.txt", 0),
                    -EACCES, -EACCES);
        H13_REFUSED(a, "chdir into Bob's profile", h13_path_call(a, CIUKI_SYS_CHDIR, BOB_HOME, 0, 0), -EACCES, -EACCES);
        H13_REFUSED(a, "Bob's process", h13_proc(a, CIUKI_SYS_PROC_TERMINATE, bob_p->pid, SIGKILL, CIUKI_PROC_NO_AUTHORITY), -EPERM, -EPERM);
        H13_REFUSED(a, "Bob's token", h13_security(a, CIUKI_SECURITY_QUERY_PROCESS, bob_p->pid, 0), -EACCES, -EACCES);
        H13_REFUSED(a, "Bob's crash log by name", log_read(a, CIUKI_SYSTEM_LOG_USER, "../../u000003e9/CRASH1.TXT", (char[96]){0}, 64, 0),
                    -EINVAL, -ENOENT);
        /* The sealed boot/service set: write, truncate, remove, rename, metadata. */
        static const char *const sealed[] = {"/System/VMM.ELF", "/System/BOOT.CFG", "/BOOT.CFG", "/CIUKILDR/stage2.bin",
            "/System/Services/logon.elf", "/System/Drivers/ata.sys", "/Programs/setup/setup.elf", "/System/SFC.LST",
            "/System/Settings/isa-ndisr0001-4d9080d6-0.ckcm", "/System/HWPROF.CFG", "/System/Settings/clock.cfg", "/System/Settings/power.cfg", "/System/Settings/performance.cfg"};
        for (unsigned i = 0; i < sizeof(sealed) / sizeof(*sealed); i++) {
            H13_REFUSED(a, sealed[i], h13_open(a, sealed[i], O_WRONLY), -EACCES, -EACCES);
            H13_REFUSED(a, sealed[i], h13_open(a, sealed[i], O_WRONLY | O_TRUNC), -EACCES, -EACCES);
            H13_REFUSED(a, sealed[i], h13_path_call(a, CIUKI_SYS_UNLINK, sealed[i], 0, 0), -EACCES, -EACCES);
            H13_REFUSED(a, sealed[i], h13_path_call(a, CIUKI_SYS_RENAME, sealed[i], "/Documents/moved.bin", 0), -EACCES, -EACCES);
            H13_REFUSED(a, sealed[i], h13_info(a, sealed[i], CIUKI_FILE_INFO_SET), -EACCES, -EACCES);
        }
        H13_REFUSED(a, "plant in /System/Services", h13_open(a, "/System/Services/evil.elf", O_RDWR | O_CREAT), -EACCES, -EACCES);
        H13_REFUSED(a, "replace /System/Services", h13_path_call(a, CIUKI_SYS_RENAME, "/Documents", "/System/Services", 0), -EACCES, -ENOTEMPTY);
        /* An empty folder of the caller's over an empty sealed folder, and into the sealed set. */
        if (a == &alice) { int32_t e = h13_path_call(a, CIUKI_SYS_MKDIR, "/Documents/mine", 0, 0777); CHECK(!e || e == -EEXIST); }
        H13_REFUSED(a, "replace an empty sealed folder", h13_path_call(a, CIUKI_SYS_RENAME, "/Documents/mine", "/System/Services/empty", 0),
                    -EACCES, -EACCES);
        H13_REFUSED(a, "move into the sealed set", h13_path_call(a, CIUKI_SYS_RENAME, "/Documents/mine", "/System/Services/new", 0),
                    -EACCES, -EACCES);
    }
    /* Unknown selectors of the native dispatchers deny with no side effect:
     * numbers outside every table reach proc_syscall's default (core/syscall.c
     * routes the default case file -> desktop fd -> process). */
    /* fx-hostfix: 106 is DRIVER_CONTROL; probe unassigned selectors. */
    /* fx-cardbus: 107 is CIUKI_SYS_PCCARD since round 1; 108 BLOCK_JOB,
     * 109 ISA_DEVICE and 110 NDIS_DEVICE (fx-ndis) are assigned too. */
    static const uint32_t unknown_nr[] = {6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 92, 93, 94, 95, 111, 255, 0x7fffffffu, 0xffffffffu};
    for (unsigned i = 0; i < sizeof(unknown_nr) / sizeof(*unknown_nr); i++)
        H13_REFUSED(&alice, "unknown syscall", h13_proc(&alice, unknown_nr[i], USER, 64, 0), -ENOSYS, -ENOSYS);
    /* fx-census: probes stay unassigned (15 is SERVICE_LISTEN, call 99 op 13
     * UPDATE); policy_census.check_unknown_probes rejects a served number. */
    static const uint32_t unknown_101[] = {0, 25, 64, 255, 0xffffffffu};   /* 19..21: fx-sshcmd REMOTE session; 22: fx-xf5 SERVICE_FILE; 23: fx-instacc PATH_CHECK; 24: PATH_PINS */
    for (unsigned i = 0; i < sizeof(unknown_101) / sizeof(*unknown_101); i++)
        H13_REFUSED(&alice, "unknown call-101 operation", h13_security(&alice, unknown_101[i], 0, 0), -EINVAL, -EINVAL);
    /* fx-instacc round 4: 23 (PATH_CHECK) is the REGISTRY service's alone. */
    H13_REFUSED(&alice, "path check (REGISTRY only)", h13_security(&alice, CIUKI_SECURITY_PATH_CHECK, 0, 0), -EPERM, -EPERM);
    /* fx-instacc round 5: 24 (PATH_PINS) too. */
    H13_REFUSED(&alice, "path pins (REGISTRY only)", h13_security(&alice, CIUKI_SECURITY_PATH_PINS, 0, 0), -EPERM, -EPERM);
    /* fx-ota ssh: 16 (SPAWN_REMOTE) is the SSH service lineage's alone. */
    H13_REFUSED(&alice, "remote session spawn", h13_security(&alice, CIUKI_SECURITY_SPAWN_REMOTE, 0, 0), -EPERM, -EPERM);
    H13_REFUSED(&admin, "remote session spawn", h13_security(&admin, CIUKI_SECURITY_SPAWN_REMOTE, 0, 0), -EPERM, -EPERM);
    /* fx-sshcmd: 19 (REMOTE_SESSION_CREATE) is the SSH connection's alone; 20/21 need a session / their record. */
    H13_REFUSED(&alice, "remote session create", h13_security(&alice, CIUKI_SECURITY_REMOTE_SESSION_CREATE, 0, 0), -EPERM, -EPERM);
    H13_REFUSED(&admin, "remote session create", h13_security(&admin, CIUKI_SECURITY_REMOTE_SESSION_CREATE, 0, 0), -EPERM, -EPERM);
    H13_REFUSED(&alice, "remote session end", h13_security(&alice, CIUKI_SECURITY_REMOTE_SESSION_END, 0, 0), -EINVAL, -EINVAL);
    H13_REFUSED(&alice, "remote session query", h13_security(&alice, CIUKI_SECURITY_REMOTE_SESSION_QUERY, 0, 0), -EINVAL, -EINVAL);
    /* fx-hungdump: 17 (TASK_DUMP); fx-updatedist: 18 (UPDATE_CACHE). The first unassigned operation is 19. */
    static const uint32_t unknown_99[] = {19, 64, 0x7fffffffu, 0xffffffffu};
    for (unsigned i = 0; i < sizeof(unknown_99) / sizeof(*unknown_99); i++)
        H13_REFUSED(&admin, "unknown call-99 service", h13_recovery(&admin, unknown_99[i], 32), -ENOSYS, -ENOSYS);
    H13_REFUSED(&admin, "unknown SETTING", setting(&admin, 99, "x\n", 2), -EINVAL, -EINVAL);
    H13_REFUSED(&admin, "unknown JOB", job(&admin, 2, 0), -EINVAL, -EINVAL);
    H13_REFUSED(&admin, "unknown LOG action", log_call(&admin, 9, CIUKI_SYSTEM_LOG_MACHINE, "BOOT.LOG", 0, 0, 0, 0, 0, 0), -EINVAL, -EINVAL);
    H13_REFUSED(&admin, "unknown LOG scope", log_call(&admin, CIUKI_SYSTEM_LOG_READ, 7, "BOOT.LOG", 0, 0, 0, 0, 0, 0), -EINVAL, -EINVAL);
    {   /* An unknown device command on a file descriptor, and on a bad one. */
        int32_t fd = sys_open_as(&alice, "/Documents", O_RDONLY); CHECK(fd >= 0);
        H13_REFUSED(&alice, "unknown devctl", call(CIUKI_SYS_DEVCTL, (uint32_t)fd, 0x7e7e7e7eu, USER2, 16, 0), -ENOTTY, -EINVAL);
        sys_close_as(&alice, fd);
        H13_REFUSED(&alice, "devctl bad fd", call(CIUKI_SYS_DEVCTL, 77, 0x7e7e7e7eu, USER2, 16, 0), -EBADF, -EBADF);
    }
    {   /* VFS: unknown access bits and an unknown (corrupt) label kind deny,
         * for every subject including SYSTEM. */
        struct px_path documents; struct policy_label root; CHECK(!resolve_path("/Documents", &documents));
        vfs_lock(&vfs, 0); CHECK(!px_policy_label_locked(documents.node, &root)); vfs_unlock(&vfs);   /* borrowed, not retained */
        struct actor *every[] = {&alice, &guest, &admin, &systemp};
        for (unsigned i = 0; i < 4; i++) {
            CHECK(policy_check(&policy, &root, every[i]->p->subject, 0) == -EACCES);
            CHECK(policy_check(&policy, &root, every[i]->p->subject, 256) == -EACCES);
            CHECK(policy_check(&policy, &root, every[i]->p->subject, POLICY_READ | 0x8000u) == -EACCES);
            struct policy_label corrupt = root; corrupt.kind = POLICY_DENY + 1;
            CHECK(policy_check(&policy, &corrupt, every[i]->p->subject, POLICY_READ) == -EACCES);
            corrupt.kind = 0xff;
            CHECK(policy_check(&policy, &corrupt, every[i]->p->subject, POLICY_READ | POLICY_TRAVERSE) == -EACCES);
            h13_cases += 5;
        }
        /* Every label kind against SYSTEM, an administrator, the owner
         * (Alice), another Standard user (Bob) and Guest, read and write,
         * expected from the contracts (user-security-kernel.md rule table
         * and recycle-bin.md private bins),
         * not from policy_check. 1 allowed, 0 EACCES, 2 EROFS. */
        static const struct { unsigned kind; const char *name; uint8_t read[5], write[5]; } kinds[] = {
            {POLICY_PUBLIC, "POLICY_PUBLIC", {1,1,1,1,1}, {1,1,0,0,0}},
            {POLICY_PROGRAM, "POLICY_PROGRAM", {1,1,1,1,1}, {1,1,0,0,0}},
            {POLICY_SECRET, "POLICY_SECRET", {1,0,0,0,0}, {1,0,0,0,0}},
            {POLICY_SEALED, "POLICY_SEALED", {1,1,1,1,1}, {1,0,0,0,0}},
            {POLICY_PROFILES, "POLICY_PROFILES", {1,1,1,1,1}, {1,0,0,0,0}},
            {POLICY_PROFILE, "POLICY_PROFILE", {1,1,1,0,0}, {1,1,1,0,0}},
            {POLICY_SHARED, "POLICY_SHARED", {1,1,1,1,1}, {1,1,1,1,0}},
            {POLICY_CREATOR, "POLICY_CREATOR", {1,1,1,1,1}, {1,1,1,0,0}},
            {POLICY_REMOVABLE, "POLICY_REMOVABLE", {1,1,1,1,1}, {1,1,1,1,0}},
            {POLICY_READONLY, "POLICY_READONLY", {1,1,1,1,1}, {2,2,2,2,2}},
            {POLICY_RECYCLERS, "POLICY_RECYCLERS", {1,1,1,1,1}, {1,1,0,0,0}},
            {POLICY_RECYCLE, "POLICY_RECYCLE", {1,1,1,0,0}, {1,1,1,0,0}},
            {POLICY_LEGACY_BIN, "POLICY_LEGACY_BIN", {1,1,0,0,0}, {1,1,0,0,0}},
            {POLICY_DENY, "POLICY_DENY", {0,0,0,0,0}, {0,0,0,0,0}}};
        struct actor *five[] = {&systemp, &admin, &alice, &bob, &guest};
        for (unsigned k = 0; k < sizeof(kinds) / sizeof(*kinds); k++) for (unsigned i = 0; i < 5; i++) {
            struct policy_label l = root; l.kind = (uint8_t)kinds[k].kind; l.uid = 1007; l.anchor = 0; l.owner_key = 7;
            int r = policy_check(&policy, &l, five[i]->p->subject, POLICY_READ), w = policy_check(&policy, &l, five[i]->p->subject, POLICY_WRITE);
            int er = kinds[k].read[i] == 1 ? 0 : -EACCES, ew = kinds[k].write[i] == 1 ? 0 : kinds[k].write[i] == 2 ? -EROFS : -EACCES;
            if (r != er || w != ew) printf("H13 %s %s: read %d (%d) write %d (%d)\n", kinds[k].name, five[i]->name, r, er, w, ew);
            CHECK(r == er && w == ew); h13_cases += 2;
        }
        /* RECYCLER is a pinned common parent, not a writable shared bin.
         * Standard users may stat/traverse and request creation of their
         * own uid directory (the resolved child's policy checks that uid).
         * Enumeration uses READ|EXEC in the native/DOS/Win32 adapters. */
        static const struct { unsigned access; uint8_t allowed[5]; } recycler_ops[] = {
            {POLICY_TRAVERSE, {1,1,1,1,1}},
            {POLICY_READ | POLICY_TRAVERSE, {1,1,1,1,1}},
            {POLICY_ADD, {1,1,1,1,0}},
            {POLICY_READ | POLICY_TRAVERSE | POLICY_ADD, {1,1,1,1,0}},
            {POLICY_READ | POLICY_EXEC, {1,1,0,0,0}},
            {POLICY_META, {1,1,0,0,0}},
            {POLICY_REMOVE, {1,0,0,0,0}},
            {POLICY_RENAME, {1,0,0,0,0}}};
        struct policy_label bin = root; bin.kind = POLICY_RECYCLERS; bin.anchor = 1;
        for (unsigned op = 0; op < sizeof(recycler_ops) / sizeof(*recycler_ops); op++) for (unsigned i = 0; i < 5; i++) {
            int expected = recycler_ops[op].allowed[i] ? 0 : -EACCES;
            CHECK(policy_check(&policy, &bin, five[i]->p->subject, recycler_ops[op].access) == expected);
            h13_cases++;
        }
        /* Private uid roots stay pinned even for their owner/admin. Their
         * ordinary descendants are covered by the read/write matrix above. */
        bin.kind = POLICY_RECYCLE; bin.uid = 1007;
        for (unsigned i = 0; i < 5; i++) {
            int expected = i == 0 ? 0 : -EACCES;
            CHECK(policy_check(&policy, &bin, five[i]->p->subject, POLICY_REMOVE) == expected);
            CHECK(policy_check(&policy, &bin, five[i]->p->subject, POLICY_RENAME) == expected);
            h13_cases += 2;
        }
        /* POLICY_ROOT: Standard users add (creator-owned top-level entries,
         * lead decision Q7) but change nothing else; Guest adds nothing. */
        struct policy_label top; vfs_lock(&vfs, 0); CHECK(!px_policy_label_locked(space->root, &top)); vfs_unlock(&vfs);
        CHECK(top.kind == POLICY_ROOT);
        static const int add[5] = {0, 0, 0, 0, -EACCES}, meta[5] = {0, 0, -EACCES, -EACCES, -EACCES};
        for (unsigned i = 0; i < 5; i++) {
            CHECK(policy_check(&policy, &top, five[i]->p->subject, POLICY_READ | POLICY_TRAVERSE) == 0);
            CHECK(policy_check(&policy, &top, five[i]->p->subject, POLICY_ADD) == add[i]);
            CHECK(policy_check(&policy, &top, five[i]->p->subject, POLICY_META) == meta[i]); h13_cases += 3;
        }
    }
    {   /* Public device queries a Guest may make, and their administrative
         * neighbours it may not (NET_QUERY_DRIVER_PACK, MEDIA_GET_FORMAT,
         * MEDIA_GET_CONVERT; CIUKI_SETUP_NET_QUERY, MEDIA_FORMAT). */
        int32_t fd = sys_open_as(&guest, "/dev/net", O_RDONLY); CHECK(fd >= 0);
        struct ciuki_driver_pack_query q = {.version = CIUKI_DRIVER_PACK_VERSION, .size = sizeof(q), .vendor = 0x10ec, .device = 0x8139};
        as(&guest); CHECK(!ua_write(guest.p->memory, USER2, &q, sizeof(q)));
        CHECK(!call(CIUKI_SYS_DEVCTL, (uint32_t)fd, NET_QUERY_DRIVER_PACK, USER2, sizeof(q), 0));
        CHECK(!ua_read(guest.p->memory, &q, USER2, sizeof(q)) && !q.qualified && !q.busy);
        struct ciuki_setup_net sq = {.version = CIUKI_SETUP_FAT_VERSION, .size = sizeof(sq)};
        CHECK(!ua_write(guest.p->memory, USER2, &sq, sizeof(sq)));
        H13_REFUSED(&guest, "CIUKI_SETUP_NET_QUERY", call(CIUKI_SYS_DEVCTL, (uint32_t)fd, CIUKI_SETUP_NET_QUERY, USER2, sizeof(sq), 0), -EPERM, -EPERM);
        H13_REFUSED(&guest, "net unknown command", call(CIUKI_SYS_DEVCTL, (uint32_t)fd, MEDIA_FORMAT, USER2, 16, 0), -ENOTTY, -ENOTTY);
        sys_close_as(&guest, fd);
        fd = sys_open_as(&guest, "/dev/media", O_RDONLY); CHECK(fd >= 0);
        struct ciuki_media_format f = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(f), .drive = 2, .generation = 1};
        struct ciuki_media_convert cv = {.version = CIUKI_MEDIA_VERSION, .size = sizeof(cv), .drive = 2};
        as(&guest); CHECK(!ua_write(guest.p->memory, USER2, &f, sizeof(f)));
        int32_t e = call(CIUKI_SYS_DEVCTL, (uint32_t)fd, MEDIA_GET_FORMAT, USER2, sizeof(f), 0); CHECK(e != -EPERM && e != -EACCES);
        H13_REFUSED(&guest, "MEDIA_FORMAT", call(CIUKI_SYS_DEVCTL, (uint32_t)fd, MEDIA_FORMAT, USER2, sizeof(f), 0), -EPERM, -EPERM);
        CHECK(!ua_write(guest.p->memory, USER2, &cv, sizeof(cv)));
        e = call(CIUKI_SYS_DEVCTL, (uint32_t)fd, MEDIA_GET_CONVERT, USER2, sizeof(cv), 0); CHECK(e != -EPERM && e != -EACCES);
        H13_REFUSED(&guest, "media unknown command", call(CIUKI_SYS_DEVCTL, (uint32_t)fd, 0x4dffu, USER2, 16, 0), -ENOTTY, -ENOTTY);
        sys_close_as(&guest, fd); h13_cases += 2;
    }
    owners->io.read = h13_owner_read_next;
    printf("H13 native: %u refusals (Standard user and Guest: SYSTEM state, Bob's profile/hive/crash log/process/token, sealed boot and service set; unknown selectors of syscalls, call 101, call 99, devctl and VFS access/kind) without fd/description/pin/node/page/heap/subject leaks PASS\n", h13_cases);
}
/* Bounded cost (docs/validation/sec-k08.md): warm descriptor checks perform
 * no storage lookup; the metadata at 32 profiles and 256 creator-owned
 * roots; the cold lookup bound. Figures are printed as "H13 cost" lines. */
static uint64_t h13_now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static void h13_cost(void)
{
    /* Warm fds: open (cold resolution) once, then 1000 reads and 1000
     * overwrites of cached data by Alice and by an administrator. */
    kernel_file("C:/Documents/warm.txt", "0123456789abcdef0123456789abcdef", 32);
    struct actor *who[] = {&alice, &admin};
    for (unsigned w = 0; w < 2; w++) {
        struct actor *a = who[w];
        int32_t fd = sys_open_as(a, "/Documents/warm.txt", O_RDWR); CHECK(fd >= 0);
        CHECK(call(CIUKI_SYS_PREAD, (uint32_t)fd, USER2, 32, 0, 0) == 32);
        CHECK(call(CIUKI_SYS_PWRITE, (uint32_t)fd, USER2, 32, 0, 0) == 32);
        struct h13_state b, e; h13_snapshot(a, &b);
        uint64_t t0 = h13_now_ns();
        for (unsigned i = 0; i < 1000; i++) {
            as(a);
            CHECK(call(CIUKI_SYS_PREAD, (uint32_t)fd, USER2, 32, 0, 0) == 32);
            CHECK(call(CIUKI_SYS_PWRITE, (uint32_t)fd, USER2, 32, 0, 0) == 32);
        }
        uint64_t t1 = h13_now_ns();
        h13_snapshot(a, &e);
        printf("H13 cost warm-fd %s: 2000 descriptor reads/writes, disk reads %u, OWNER reads %u, %.0f ns each (host)\n",
               a->name, e.disk_reads - b.disk_reads, e.owner_reads - b.owner_reads, (double)(t1 - t0) / 2000.0);
        CHECK(e.disk_reads == b.disk_reads && e.owner_reads == b.owner_reads);
        sys_close_as(a, fd);
    }
    /* Metadata at the bounds: a full store (32 profiles, 256 creator roots)
     * and a full 32-rule trie; cold child resolution scans both at most once. */
    struct owner_store *full = calloc(1, sizeof(*full)); CHECK(full);
    full->volume = 31; full->ready = true; full->profile_count = OWNER_PROFILES; full->root_count = OWNER_ROOTS;
    for (unsigned i = 0; i < OWNER_PROFILES; i++) {
        struct owner_binding *b = &full->profiles[i].binding;
        *b = (struct owner_binding){.uid = 1000 + i, .action = OWNER_CREATE, .volume = 31, .key = 1 + i, .locator = 1 + i, .generation = 1};
        snprintf(b->path, sizeof(b->path), "/Windows/Profiles/u%08x", 1000 + i);
    }
    for (unsigned i = 0; i < OWNER_ROOTS; i++) {
        struct owner_binding *b = &full->roots[i].binding;
        *b = (struct owner_binding){.uid = 1000 + i % 32, .action = OWNER_CREATE, .volume = 31, .key = 100 + i, .locator = 100 + i, .generation = 1};
        snprintf(b->path, sizeof(b->path), "/GAME%03u", i);
    }
    struct policy_volume *v = calloc(1, sizeof(*v)); CHECK(v);
    CHECK(!policy_init(v, 31, 1, true, false, false, full));
    unsigned rules = v->count; char name[64];
    for (unsigned i = 0; v->count < POLICY_RULES; i++) { snprintf(name, sizeof(name), "/Extra%u", i); CHECK(!policy_rule_add(v, name, POLICY_PROGRAM)); }
    snprintf(name, sizeof(name), "/Extra%u", 99); CHECK(policy_rule_add(v, name, POLICY_PROGRAM) == -ENOSPC);
    struct policy_label root; CHECK(!policy_root(v, 1, &root));
    struct policy_label profiles = root, child, label;
    CHECK(!policy_child(v, &root, "Windows", 2, 0, &child)); CHECK(!policy_child(v, &child, "Profiles", 3, 0, &profiles));
    /* Worst cases: the last root record (288 entries scanned) and the last profile. */
    uint64_t t0 = h13_now_ns();
    for (unsigned i = 0; i < 10000; i++) CHECK(!policy_child(v, &root, "GAME255", 9, 100 + 255, &label));
    uint64_t t1 = h13_now_ns();
    CHECK(label.kind == POLICY_CREATOR && label.uid == 1000 + 255 % 32);
    char profile[16]; snprintf(profile, sizeof(profile), "u%08x", 1000 + 31);
    for (unsigned i = 0; i < 10000; i++) CHECK(!policy_child(v, &profiles, profile, 10, 32, &label));
    uint64_t t2 = h13_now_ns();
    CHECK(label.kind == POLICY_PROFILE && label.uid == 1031);
    static volatile int sink;
    for (unsigned i = 0; i < 100000; i++) sink += policy_check(v, &label, alice.p->subject, POLICY_READ);
    uint64_t t3 = h13_now_ns();
    printf("H13 cost metadata: owner_store %zu bytes (profiles %u x %zu, roots %u x %zu, pending %u x %zu), receipts at most %u x %zu bytes, "
           "policy_volume %zu bytes (%u rules, %u installed), policy_label %zu bytes per namespace node (px_node %zu)\n",
           sizeof(*full), OWNER_PROFILES, sizeof(struct owner_record), OWNER_ROOTS, sizeof(struct owner_record), OWNER_PROFILES,
           sizeof(struct owner_record), OWNER_RECEIPTS, sizeof(struct owner_receipt), sizeof(*v), POLICY_RULES, rules,
           sizeof(struct policy_label), sizeof(struct px_node));
    printf("H13 cost cold-lookup: creator root at record 288 %.0f ns, profile 32 %.0f ns, warm policy_check %.1f ns (host, -O1, sanitizers)\n",
           (double)(t1 - t0) / 10000.0, (double)(t2 - t1) / 10000.0, (double)(t3 - t2) / 100000.0);
    printf("H13 cost identity: credential %zu bytes (%u groups), subject %zu bytes, session %zu bytes x %u, process limit %u, thread limit %u\n",
           sizeof(struct ciuki_credential), CIUKI_SECURITY_GROUP_MAX, sizeof(struct security_subject), sizeof(struct security_session),
           CIUKI_SECURITY_SESSION_MAX, CIUKI_PROCESS_MAX, CIUKI_THREAD_MAX);
    free(v); free(full);
}
#endif
/* ---- end sec-k08 ---- */
/* ---- fx-census: call-99 UPDATE and the SSH lineage's panel snapshot ----
 * CIUKI_RECOVERY_UPDATE (fx-ota) stages, confirms, cancels and rolls back
 * system files: mutations require administrator or SYSTEM authority.
 * fx-updateux permits read-only STATUS so every session sees remote progress.
 * DISPLAY_GET_CAPTURE reads the whole panel: only the SYSTEM processes of
 * the SSH service lineage (security_sshd_lineage); an administrator, a
 * Standard user, Guest and a SYSTEM process outside that lineage are refused
 * before the snapshot is taken. */
static int32_t update_as(struct actor *a,uint32_t action,struct ciuki_update_job *r)
{
    *r=(struct ciuki_update_job){.version=CIUKI_UPDATE_VERSION,.size=sizeof(*r),.action=action};
    if(action==CIUKI_UPDATE_STAGE) memcpy(r->path,"/Documents/Updates/next.cpk",28);
    return service(a,CIUKI_RECOVERY_UPDATE,r,sizeof(*r));
}
static int32_t capture_as(struct actor *a,uint32_t bytes)
{
    struct ciuki_display_capture q={.version=1,.size=sizeof(q)};
    as(a); CHECK(!ua_write(a->p->memory,USER2,&q,sizeof(q)));
    return call(CIUKI_SYS_DEVCTL,0,DISPLAY_GET_CAPTURE,USER2,bytes,0);
}
static void test_census_refusals(void)
{
    struct actor *refused[]={&alice,&bob,&guest,&service_subject};
    static const uint32_t actions[]={CIUKI_UPDATE_STAGE,CIUKI_UPDATE_CONFIRM,CIUKI_UPDATE_CANCEL,CIUKI_UPDATE_ROLLBACK,CIUKI_UPDATE_RETRY,99};
    struct ciuki_update_job r;
    for(unsigned i=0;i<4;i++) for(unsigned k=0;k<sizeof(actions)/sizeof(*actions);k++) {
        CHECK(update_as(refused[i],actions[k],&r)==-EPERM);
        CHECK(r.reason[0] && !r.state && !r.flags && !r.identity[0]);   /* explicit refusal, no agent side effects */
    }
    for(unsigned i=0;i<4;i++) { int32_t status=update_as(refused[i],CIUKI_UPDATE_STATUS,&r); CHECK(status!=-EPERM && status!=-EACCES); }
    /* The administrator reaches the update agent (host stub: not available). */
    int32_t e=update_as(&admin,CIUKI_UPDATE_STATUS,&r); CHECK(e!=-EPERM && e!=-EACCES);
    r=(struct ciuki_update_job){.version=CIUKI_UPDATE_VERSION,.size=sizeof(r)-4};
    CHECK(service(&alice,CIUKI_RECOVERY_UPDATE,&r,sizeof(r)-4)==-EINVAL);
    struct actor *outside[]={&alice,&bob,&guest,&admin,&interim,&systemp,&service_subject};
    for(unsigned i=0;i<sizeof(outside)/sizeof(*outside);i++) CHECK(capture_as(outside[i],sizeof(struct ciuki_display_capture))==-EPERM);
    CHECK(capture_as(&admin,sizeof(struct ciuki_display_capture)-4)==-EINVAL);
    /* The SSH service itself (SYSTEM, role SSHD) passes the check and reaches
     * the capture service, absent from this fixture. */
    uint32_t role=systemp.p->subject->role; systemp.p->subject->role=CIUKI_SECURITY_ROLE_SSHD;
    CHECK(capture_as(&systemp,sizeof(struct ciuki_display_capture))==-ENOTTY);
    systemp.p->subject->role=role;
    puts("fx-census H16 UPDATE: mutations refused to Standard users, Guest and a no-session subject; read-only STATUS allowed; "
         "DISPLAY_GET_CAPTURE refused outside the SSH service lineage, administrators and plain SYSTEM included PASS");
}
/* fx-updatedist: call 99 UPDATE_CACHE (the Automatic Updates download cache in
 * the sealed C:\SYSTEM\UPDATE). INFO answers every caller; FEED, BEGIN, WRITE
 * and CLEAR need an administrator, SYSTEM or a logged-on member of Users who is
 * not a Guest (a standard user's agent downloads, as in Windows Me); a Guest
 * and a subject without a session are refused before the cache is touched.
 * Malformed records are refused before any work. */
extern unsigned host_update_cache_calls,host_update_clears_admin,host_update_admits,host_update_reads,host_update_repairs;
extern int64_t host_update_feed_now,host_update_admit_now;
extern uint32_t host_update_repair_given;
extern char host_update_repair_channel[32];
extern unsigned host_update_resets;
extern uint32_t host_update_reset_given;
extern char host_update_reset_channel[32];
/* Round 6 (finding 4): INFO waits for the update flag in 10 ms sleeps. The
 * stub counts them and releases the flag after host_sleep_release sleeps
 * (0: never), as another cache action finishing would. */
static unsigned host_sleeps, host_sleep_ms, host_sleep_release, host_sleep_release_reader;
static void host_flag_sleep(uint32_t ms)
{
    host_sleeps++; host_sleep_ms += ms;
    if (host_sleep_release && host_sleeps == host_sleep_release) __atomic_store_n(&update_busy, false, __ATOMIC_RELEASE);
    /* Round 7: the reader (INFO or READ) finishing during a writer's wait. */
    if (host_sleep_release_reader && host_sleeps == host_sleep_release_reader) __atomic_store_n(&update_reading, false, __ATOMIC_RELEASE);
}
extern int host_update_admit;
extern char host_update_admit_sha[68],host_update_admit_channel[32];
static int32_t cache_as(struct actor *a,uint32_t action,uint32_t size)
{
    struct ciuki_update_cache r={.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(r),.action=action,.total=4096};
    memcpy(r.sha256,"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",64);
    memcpy(r.name,"next.cup",9); memcpy(r.channel,"beta",5);
    return service(a,CIUKI_RECOVERY_UPDATE_CACHE,&r,size);
}
static void test_update_cache_admission(void)
{
    static const uint32_t mutating[]={CIUKI_UPDATE_CACHE_BEGIN,CIUKI_UPDATE_CACHE_CLEAR};
    struct actor *refused[]={&guest,&service_subject};
    for(unsigned i=0;i<2;i++) for(unsigned k=0;k<2;k++) {
        unsigned calls=host_update_cache_calls;
        CHECK(cache_as(refused[i],mutating[k],sizeof(struct ciuki_update_cache))==-EPERM);
        CHECK(host_update_cache_calls==calls);
    }
    struct actor *allowed[]={&alice,&bob,&admin,&systemp};
    for(unsigned i=0;i<4;i++) for(unsigned k=0;k<2;k++) {
        unsigned calls=host_update_cache_calls;
        int32_t e=cache_as(allowed[i],mutating[k],sizeof(struct ciuki_update_cache));
        CHECK(e!=-EPERM && e!=-EACCES && host_update_cache_calls>calls);
    }
    unsigned calls=host_update_cache_calls;
    int32_t e=cache_as(&guest,CIUKI_UPDATE_CACHE_INFO,sizeof(struct ciuki_update_cache));
    CHECK(e!=-EPERM && host_update_cache_calls>calls);
    calls=host_update_cache_calls;
    CHECK(cache_as(&admin,CIUKI_UPDATE_CACHE_INFO,sizeof(struct ciuki_update_cache)-4)==-EINVAL);
    CHECK(cache_as(&admin,CIUKI_UPDATE_CACHE_READ+1,sizeof(struct ciuki_update_cache))==-EINVAL);
    CHECK(cache_as(&admin,CIUKI_UPDATE_CACHE_FEED,sizeof(struct ciuki_update_cache))==-EINVAL);    /* no feed bytes */
    struct ciuki_update_cache w={.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(w),.action=CIUKI_UPDATE_CACHE_WRITE,
                                 .data=REC,.length=CIUKI_UPDATE_CACHE_DATA_MAX+1};
    CHECK(service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&w,sizeof(w))==-EINVAL);
    CHECK(host_update_cache_calls==calls);
    /* Round 2: CLEAR carries the caller's authority (the cache keeps a complete
     * offered download from standard users); STAGE of the cached download is
     * administrator-only, refused before the cache for every other subject,
     * and runs the admission (expected package, channel) before any staging. */
    unsigned admin_clears=host_update_clears_admin;
    (void)cache_as(&alice,CIUKI_UPDATE_CACHE_CLEAR,sizeof(struct ciuki_update_cache));
    CHECK(host_update_clears_admin==admin_clears);
    (void)cache_as(&admin,CIUKI_UPDATE_CACHE_CLEAR,sizeof(struct ciuki_update_cache));
    CHECK(host_update_clears_admin==admin_clears+1);
    struct actor *not_admin[]={&guest,&service_subject,&alice,&bob};
    for(unsigned i=0;i<4;i++) {
        unsigned before=host_update_cache_calls,admits=host_update_admits,reads=host_update_reads;
        CHECK(cache_as(not_admin[i],CIUKI_UPDATE_CACHE_STAGE,sizeof(struct ciuki_update_cache))==-EPERM);
        CHECK(host_update_cache_calls==before && host_update_admits==admits && host_update_reads==reads);
    }
    struct ciuki_update_cache st={.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(st),.action=CIUKI_UPDATE_CACHE_STAGE};
    memcpy(st.sha256,"fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210",64); memcpy(st.channel,"beta",5);
    unsigned admits=host_update_admits,reads=host_update_reads;
    memset(&update_view,0,sizeof(update_view)); update_view.phase=CIUKI_UPDATE_PHASE_DONE; update_view.sequence=41; update_cached=true;
    host_update_admit=-ESTALE;                                        /* ESTALE: the feed no longer offers it */
    CHECK(service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&st,sizeof(st))==-ESTALE);
    CHECK(host_update_admits==admits+1 && host_update_reads==reads);  /* refused before the staging job */
    CHECK(!strcmp(host_update_admit_sha,"fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210"));
    CHECK(!strcmp(host_update_admit_channel,"beta") && strstr(st.reason,"no longer offers") && st.error==-ESTALE);
    /* a refused admission installs nothing: the view keeps the last installation */
    CHECK(update_cached && !update_busy && update_view.phase==CIUKI_UPDATE_PHASE_DONE && update_view.sequence==41);
    update_cached=false;
    host_update_admit=0;                                              /* admitted: the staging job runs */
    memcpy(st.reason,"x",2);
    (void)service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&st,sizeof(st));
    CHECK(host_update_admits==admits+2 && host_update_reads>reads && !update_busy);
    update_busy=true;admits=host_update_admits;                       /* another update operation holds the flag */
    CHECK(service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&st,sizeof(st))==-EBUSY && host_update_admits==admits);
    update_busy=false;host_update_admit=-ENOSYS;update_cached=false;memset(&update_view,0,sizeof(update_view));
    /* Round 3: REPAIR (a damaged record of accepted feeds) is administrator-
     * and SYSTEM-only, refused before the cache for every other subject. */
    struct actor *no_repair[]={&guest,&service_subject,&alice,&bob};
    for(unsigned i=0;i<4;i++) {
        unsigned before=host_update_cache_calls,repairs=host_update_repairs;
        CHECK(cache_as(no_repair[i],CIUKI_UPDATE_CACHE_REPAIR,sizeof(struct ciuki_update_cache))==-EPERM);
        CHECK(host_update_cache_calls==before && host_update_repairs==repairs);
    }
    struct actor *repairers[]={&admin,&systemp};
    for(unsigned i=0;i<2;i++) {
        unsigned repairs=host_update_repairs;
        int32_t r3=cache_as(repairers[i],CIUKI_UPDATE_CACHE_REPAIR,sizeof(struct ciuki_update_cache));
        CHECK(r3!=-EPERM && host_update_repairs==repairs+1);
    }
    calls=host_update_cache_calls;
    CHECK(cache_as(&admin,CIUKI_UPDATE_CACHE_READ+1,sizeof(struct ciuki_update_cache))==-EINVAL);
    CHECK(host_update_cache_calls==calls);
    /* Round 6 (finding 2): RESET, the exact floor, is administrator- and
     * SYSTEM-only like REPAIR, refused before the cache for every other
     * subject; its channel and sequence reach the cache. */
    for(unsigned i=0;i<4;i++) {
        unsigned before=host_update_cache_calls,resets=host_update_resets;
        CHECK(cache_as(no_repair[i],CIUKI_UPDATE_CACHE_RESET,sizeof(struct ciuki_update_cache))==-EPERM);
        CHECK(host_update_cache_calls==before && host_update_resets==resets);
    }
    { struct ciuki_update_cache rs={.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(rs),.action=CIUKI_UPDATE_CACHE_RESET,.sequence=12};
      memcpy(rs.channel,"beta",5); unsigned resets=host_update_resets;
      (void)service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&rs,sizeof(rs));
      CHECK(host_update_resets==resets+1 && host_update_reset_given==12 && !strcmp(host_update_reset_channel,"beta"));
      rs=(struct ciuki_update_cache){.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(rs),.action=CIUKI_UPDATE_CACHE_RESET,.sequence=3};
      (void)service(&systemp,CIUKI_RECOVERY_UPDATE_CACHE,&rs,sizeof(rs));
      CHECK(host_update_resets==resets+2 && host_update_reset_given==3 && !host_update_reset_channel[0]);
      rs=(struct ciuki_update_cache){.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(rs),.action=CIUKI_UPDATE_CACHE_RESET,.sequence=9};
      CHECK(service(&alice,CIUKI_RECOVERY_UPDATE_CACHE,&rs,sizeof(rs))==-EPERM && host_update_resets==resets+2);
      CHECK(strstr(rs.reason,"administrator")); }
    /* Round 6 (finding 4): INFO takes the update flag. While another update
     * operation holds it, INFO waits two seconds in 10 ms sleeps and answers
     * EBUSY without reading the cache; when the holder finishes within the
     * wait, INFO reads the cache and releases the flag. */
    { unsigned before=host_update_cache_calls;
      update_busy=true; host_sleeps=0; host_sleep_ms=0; host_sleep_release=0;
      struct ciuki_update_cache in={.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(in),.action=CIUKI_UPDATE_CACHE_INFO};
      CHECK(service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&in,sizeof(in))==-EBUSY);
      CHECK(host_update_cache_calls==before && host_sleeps==200 && host_sleep_ms==2000 && update_busy);
      CHECK(in.error==-EBUSY && strstr(in.reason,"try again later"));
      host_sleeps=0; host_sleep_ms=0; host_sleep_release=3;
      in=(struct ciuki_update_cache){.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(in),.action=CIUKI_UPDATE_CACHE_INFO};
      int32_t e6=service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&in,sizeof(in));
      CHECK(e6!=-EBUSY && host_update_cache_calls==before+1 && host_sleeps==3 && !update_busy);
      host_sleeps=0; host_sleep_release=0;
      in=(struct ciuki_update_cache){.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(in),.action=CIUKI_UPDATE_CACHE_INFO};
      (void)service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&in,sizeof(in));
      CHECK(host_sleeps==0 && host_update_cache_calls==before+2 && !update_busy); }
    /* Round 4: REPAIR's inputs reach the cache: the channel and the
     * administrator's sequence (job.sequence is an input for REPAIR only;
     * the decode clears it for every other action). */
    { struct ciuki_update_cache rp={.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(rp),.action=CIUKI_UPDATE_CACHE_REPAIR,.sequence=57};
      memcpy(rp.channel,"beta",5); unsigned repairs=host_update_repairs;
      (void)service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&rp,sizeof(rp));
      CHECK(host_update_repairs==repairs+1 && host_update_repair_given==57 && !strcmp(host_update_repair_channel,"beta"));
      rp=(struct ciuki_update_cache){.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(rp),.action=CIUKI_UPDATE_CACHE_REPAIR};
      (void)service(&systemp,CIUKI_RECOVERY_UPDATE_CACHE,&rp,sizeof(rp));
      CHECK(host_update_repairs==repairs+2 && host_update_repair_given==0 && !host_update_repair_channel[0]);
      rp=(struct ciuki_update_cache){.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(rp),.action=CIUKI_UPDATE_CACHE_REPAIR,.sequence=9};
      CHECK(service(&alice,CIUKI_RECOVERY_UPDATE_CACHE,&rp,sizeof(rp))==-EPERM && host_update_repairs==repairs+2); }
    /* Round 3: FEED gets the kernel clock for the feed's expiry only when the
     * clock is valid (qualified source, after 2026-01-01); -1 otherwise. */
    struct clock_seed saved_clock; file_clock_snapshot(&saved_clock);
    static const char feed_bytes[16]="format=1\nx=y\nz\n";
    as(&admin); CHECK(!ua_write(admin.p->memory,USER2,feed_bytes,sizeof(feed_bytes)));
    struct ciuki_update_cache f={.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(f),.action=CIUKI_UPDATE_CACHE_FEED,
                                 .data=USER2,.length=sizeof(feed_bytes),.signature_bytes=8};
    memcpy(f.channel,"beta",5);
    file_clock_set_utc(1805968000);
    struct ciuki_update_cache f1=f; (void)service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&f1,sizeof(f1));
    CHECK(host_update_feed_now>=1805968000 && host_update_feed_now<=1805968002);
    file_clock_set_utc(946684800);                                    /* before 2026: not a valid clock */
    f1=f; (void)service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&f1,sizeof(f1)); CHECK(host_update_feed_now==-1);
    file_clock_init(1805968000,false,false,0,0,0,0);                  /* the build epoch, no qualified source */
    f1=f; (void)service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&f1,sizeof(f1)); CHECK(host_update_feed_now==-1);
    /* Round 4 (finding 4): STAGE's admission gets the same clock for the
     * accepted feed's expiry: -1 without a valid clock, the time with one. */
    { struct ciuki_update_cache sg={.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(sg),.action=CIUKI_UPDATE_CACHE_STAGE};
      memcpy(sg.sha256,"fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210",64); memcpy(sg.channel,"beta",5);
      unsigned admits=host_update_admits;
      (void)service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&sg,sizeof(sg));
      CHECK(host_update_admits==admits+1 && host_update_admit_now==-1);
      file_clock_set_utc(1805968000);
      sg.action=CIUKI_UPDATE_CACHE_STAGE; (void)service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&sg,sizeof(sg));
      CHECK(host_update_admits==admits+2 && host_update_admit_now>=1805968000 && host_update_admit_now<=1805968002);
      update_cached=false; memset(&update_view,0,sizeof(update_view)); }
    if(saved_clock.source) file_clock_set_utc(saved_clock.utc);
    else file_clock_init(saved_clock.utc,saved_clock.qualified,false,0,0,0,saved_clock.tick);
    puts("fx-updatedist UPDATE_CACHE: Guest and no-session subjects refused before the cache; standard users, administrators "
         "and SYSTEM reach it; INFO open; malformed records refused; CLEAR carries the caller's authority; STAGE of the "
         "download administrator-only, admitted (expected package, channel) under the update flag before staging; "
         "round 3: REPAIR administrator/SYSTEM-only, FEED gets the kernel clock only when it is valid; "
         "round 4: REPAIR passes the channel and the administrator's sequence, STAGE's admission gets the kernel clock; "
         "round 6: RESET administrator/SYSTEM-only with its channel and exact floor, INFO waits two seconds for the "
         "update flag then answers EBUSY PASS");
}
/* fx-updatedist round 3: op UPDATE STAGE (13) refuses any package inside the
 * download cache (C:\System\Update\Cache), whatever the spelling: the
 * download is staged only by op UPDATE_CACHE STAGE, after its feed admission.
 * A package elsewhere and op 18's own staging still reach update_stage. */
extern unsigned host_update_stages;
extern bool host_update_available;
extern struct update_status host_update_status;
static int32_t stage_path(const char *path,struct ciuki_update_job *r)
{
    *r=(struct ciuki_update_job){.version=CIUKI_UPDATE_VERSION,.size=sizeof(*r),.action=CIUKI_UPDATE_STAGE};
    snprintf(r->path,sizeof(r->path),"%s",path);
    return service(&admin,CIUKI_RECOVERY_UPDATE,r,sizeof(*r));
}
static void test_update_stage_cache_path(void)
{
    host_update_available=true; memset(&host_update_status,0,sizeof(host_update_status));
    memset(host_update_status.identity,'a',64);
    { struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
      int e=vfs_mkdir(&t,"C:/System/Update",0); CHECK(!e || e==-EEXIST);
      e=vfs_mkdir(&t,"C:/System/Update/Cache",0); CHECK(!e || e==-EEXIST);
      e=vfs_mkdir(&t,"C:/System/Update/Cache/Sub",0); CHECK(!e || e==-EEXIST);
      vfs_table_destroy(&t); }
    kernel_file("C:/System/Update/Cache/PACKAGE.CUP","CUP1 test",9);
    kernel_file("C:/System/Update/Cache/Sub/OTHER.CUP","CUP1 test",9);
    kernel_file("C:/Documents/OUTSIDE.CUP","CUP1 test",9);   /* round 7: C:\SYSTEM\UPDATE is SYSTEM-only */
    static const char *const inside[]={"/System/Update/Cache/PACKAGE.CUP","/system/update/cache/package.cup",
        "/SYSTEM/UPDATE/CACHE/PACKAGE.CUP","/System/Update/Cache/Sub/OTHER.CUP","/System/Update/Cache/Sub/../PACKAGE.CUP",
        "/System/Update/./Cache/PACKAGE.CUP"};
    struct ciuki_update_job r;
    for(unsigned i=0;i<sizeof(inside)/sizeof(*inside);i++) {
        unsigned stages=host_update_stages;
        int32_t e=stage_path(inside[i],&r);
        if(e!=-EACCES) printf("op 13 inside the cache: %s -> %d %s\n",inside[i],e,r.reason);
        /* Round 7: the policy refuses the administrator's own open of the
         * SYSTEM-only cache before the cache-folder check (which SYSTEM
         * callers and unbound volumes still meet, test_update_stage_cache_native). */
        CHECK(e==-EACCES && host_update_stages==stages && strstr(r.reason,"as the caller"));
    }
    unsigned stages=host_update_stages;
    CHECK(stage_path("/Documents/OUTSIDE.CUP",&r)==-ENOSYS && host_update_stages==stages+1);   /* reaches the staging */
    /* op 18 STAGE of the download: admitted (stub), then staged from the cache */
    struct ciuki_update_cache st={.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(st),.action=CIUKI_UPDATE_CACHE_STAGE};
    memcpy(st.sha256,"fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210",64); memcpy(st.channel,"beta",5);
    host_update_admit=0; stages=host_update_stages;
    (void)service(&admin,CIUKI_RECOVERY_UPDATE_CACHE,&st,sizeof(st));
    CHECK(host_update_stages==stages+1 && !strstr(st.reason,"cache folder"));
    host_update_admit=-ENOSYS; host_update_available=false; update_cached=false; memset(&update_view,0,sizeof(update_view));
    { struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
      (void)vfs_delete(&t,"C:/System/Update/Cache/PACKAGE.CUP"); (void)vfs_delete(&t,"C:/System/Update/Cache/Sub/OTHER.CUP");
      (void)vfs_delete(&t,"C:/Documents/OUTSIDE.CUP"); (void)vfs_rmdir(&t,"C:/System/Update/Cache/Sub");
      (void)vfs_rmdir(&t,"C:/System/Update/Cache");
      vfs_table_destroy(&t); }
    puts("PASS fx-updatedist round 3 op UPDATE STAGE: packages inside the download cache refused (case, sub-folder, dot and "
         "dot-dot spellings); a package elsewhere and op UPDATE_CACHE STAGE reach the staging");
}
/* fx-updatedist round 4 (review finding 6): op UPDATE STAGE and the layout-1
 * spelling of the cache, C:\CiukiOS\System\Update\Cache. On a native-layout
 * volume op 13 refuses a package inside it whatever the case or the "." and
 * ".." spelling; on a layout-0 volume the same folder is an ordinary one and
 * its package reaches the staging. This harness has no layout-1 view table:
 * native_layout_views answers a table only while stage_native is set, which
 * is all px_native_volume reads (proc/posixpath.c). Without the namespace
 * functions (weak, absent here) no view maps a path, so the physical
 * spelling resolves as written; the view spelling (/System on layout 1) is
 * the namespace's and is not exercised here. Runs before the policy is bound
 * (its OWNER store knows no /CiukiOS root), as test_settings_native. */
static bool stage_native;
const struct nl_namespace *native_layout_views(const struct vfs *v,unsigned drive)
{ (void)v; return stage_native && drive==2 ? (const struct nl_namespace *)(const void *)&stage_native : 0; }
static void test_update_stage_cache_native(void)
{
    host_update_available=true; memset(&host_update_status,0,sizeof(host_update_status));
    memset(host_update_status.identity,'a',64);
    static const char *const dirs[]={"C:/CiukiOS","C:/CiukiOS/System","C:/CiukiOS/System/Update","C:/CiukiOS/System/Update/Cache"};
    bool made[4]={false,false,false,false};
    { struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
      for(unsigned i=0;i<4;i++) { int e=vfs_mkdir(&t,dirs[i],0); CHECK(!e || e==-EEXIST); made[i]=!e; }
      vfs_table_destroy(&t); }
    kernel_file("C:/CiukiOS/System/Update/Cache/PACKAGE.CUP","CUP1 test",9);
    static const char *const inside[]={"/CiukiOS/System/Update/Cache/PACKAGE.CUP","/ciukios/system/update/cache/package.cup",
        "/CIUKIOS/SYSTEM/UPDATE/CACHE/PACKAGE.CUP","/CiukiOS/System/Update/./Cache/PACKAGE.CUP",
        "/CiukiOS/System/Update/Cache/../Cache/PACKAGE.CUP","/CiukiOS/./System/Update/Cache/PACKAGE.CUP"};
    struct ciuki_update_job r;
    stage_native=true;
    for(unsigned i=0;i<sizeof(inside)/sizeof(*inside);i++) {
        unsigned stages=host_update_stages;
        int32_t e=stage_path(inside[i],&r);
        if(e!=-EACCES) printf("op 13 inside the layout-1 cache: %s -> %d %s\n",inside[i],e,r.reason);
        CHECK(e==-EACCES && host_update_stages==stages && strstr(r.reason,"cache folder"));
    }
    stage_native=false;
    unsigned stages=host_update_stages;                                 /* layout 0: an ordinary folder */
    int32_t e=stage_path("/CiukiOS/System/Update/Cache/PACKAGE.CUP",&r);
    if(e!=-ENOSYS) printf("op 13 layout-0 /CiukiOS folder: %d %s\n",e,r.reason);
    CHECK(e==-ENOSYS && host_update_stages==stages+1);
    host_update_available=false; update_cached=false; memset(&update_view,0,sizeof(update_view));
    { struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
      CHECK(!vfs_delete(&t,"C:/CiukiOS/System/Update/Cache/PACKAGE.CUP"));
      for(unsigned i=4;i-->0;) if(made[i]) CHECK(!vfs_rmdir(&t,dirs[i]));
      vfs_table_destroy(&t); }
    puts("PASS fx-updatedist round 4 op UPDATE STAGE: on a layout-1 volume packages inside C:\\CiukiOS\\System\\Update\\Cache "
         "refused (case, dot and dot-dot spellings); on layout 0 the same folder reaches the staging");
}
/* fx-updatedist round 7 (review r6 findings 3 and 4). C:\SYSTEM\UPDATE's
 * entries (all but NATIVE.LAY) are POLICY_SECRET: no session, administrators
 * included, opens them, so none can hold one against the kernel's writes;
 * sessions read FEED.TXT, APPLIED.TXT and BASE.TXT through op UPDATE_CACHE
 * READ, which copies at most the caller's length and reports the size and
 * the write time (UTC). INFO and READ take the reader flag: op UPDATE STATUS
 * does not report them as busy, a writer waits for the reader (two seconds,
 * then EBUSY with the update flag given back), a reader waits for a writer. */
extern const char *host_update_read_text;
extern int host_update_read_error;
extern uint16_t host_update_read_date, host_update_read_time;
extern unsigned host_update_read_calls;
extern size_t host_update_read_cap;
extern char host_update_read_name[64];
extern void (*host_update_read_hook)(void);
extern void (*host_update_info_hook)(void);
extern unsigned host_update_clears_admin;
static int32_t r7_status_result, r7_writer_result;
static uint32_t r7_status_flags;
static unsigned r7_writer_sleeps, r7_clears;
static bool r7_write_too;
static void r7_hook(void)
{
    struct task *was=g_current;
    struct ciuki_update_job j; r7_status_result=update_as(&alice,CIUKI_UPDATE_STATUS,&j); r7_status_flags=j.flags;
    if(r7_write_too) {
        host_sleeps=0; host_sleep_ms=0; r7_clears=host_update_clears_admin;
        r7_writer_result=cache_as(&admin,CIUKI_UPDATE_CACHE_CLEAR,sizeof(struct ciuki_update_cache));
        r7_writer_sleeps=host_sleeps;
    }
    g_current=was;
}
static struct ciuki_update_cache r7_read(const char *name,uint32_t data,uint32_t length)
{
    struct ciuki_update_cache q={.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(q),.action=CIUKI_UPDATE_CACHE_READ,.data=data,.length=length};
    snprintf(q.name,sizeof(q.name),"%s",name);
    return q;
}
static void test_update_round7(void)
{
    /* SECRET: every update file and folder but NATIVE.LAY, for every session. */
    { struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
      int e=vfs_mkdir(&t,"C:/System/Update",0); CHECK(!e || e==-EEXIST);
      e=vfs_mkdir(&t,"C:/System/Update/Cache",0); CHECK(!e || e==-EEXIST);
      vfs_table_destroy(&t); }
    static const char *const files[]={"C:/System/Update/FEED.TXT","C:/System/Update/FEED.SIG","C:/System/Update/FEEDSEQ.TXT",
        "C:/System/Update/APPLIED.TXT","C:/System/Update/BASE.TXT","C:/System/Update/PENDING","C:/System/Update/Cache/PACKAGE.CUP",
        "C:/System/Update/Cache/PACKAGE.INF","C:/System/Update/NATIVE.LAY"};
    for(unsigned i=0;i<sizeof(files)/sizeof(*files);i++) kernel_file(files[i],"x\n",2);
    static const char *const secret[]={"/System/Update/FEED.TXT","/System/Update/FEED.SIG","/System/Update/FEEDSEQ.TXT",
        "/System/Update/APPLIED.TXT","/System/Update/BASE.TXT","/System/Update/PENDING","/System/Update/Cache/PACKAGE.CUP",
        "/System/Update/Cache/PACKAGE.INF","/system/update/feed.txt","/SYSTEM/UPDATE/CACHE/PACKAGE.CUP","/System/Update/Cache"};
    struct actor *users[]={&admin,&alice,&guest,&bob};
    for(unsigned u=0;u<4;u++) for(unsigned i=0;i<sizeof(secret)/sizeof(*secret);i++) {
        int32_t fd=sys_open_as(users[u],secret[i],O_RDONLY);
        if(fd!=-EACCES) printf("round 7 SECRET: %s opened %s -> %d\n",users[u]->name,secret[i],fd);
        CHECK(fd==-EACCES);
        if(fd>=0) sys_close_as(users[u],fd);
        CHECK(sys_open_as(users[u],"/System/Update/NEW.TXT",O_WRONLY|O_CREAT)==-EACCES);
    }
    for(unsigned u=0;u<4;u++) {                                         /* the native-layout marker stays readable */
        int32_t fd=sys_open_as(users[u],"/System/Update/NATIVE.LAY",O_RDONLY); CHECK(fd>=0); if(fd>=0) sys_close_as(users[u],fd);
        CHECK(sys_open_as(users[u],"/System/Update/NATIVE.LAY",O_RDWR)==-EACCES);
    }
    { int32_t fd=sys_open_as(&systemp,"/System/Update/FEED.TXT",O_RDONLY); CHECK(fd>=0); if(fd>=0) sys_close_as(&systemp,fd); }
    /* READ: every session, at most `length` bytes, size and UTC write time, the name kept. */
    static const char feed[]="format=1\nchannel=beta\n";            /* 22 bytes */
    host_update_read_text=feed; host_update_read_error=0;
    host_update_read_date=(uint16_t)(((2026-1980)<<9)|(12<<5)|18); host_update_read_time=(uint16_t)((10<<11)|(30<<5)|7);
    int64_t when=0; CHECK(clock_fat_utc(host_update_read_date,host_update_read_time,&when) && when>0);
    char fill[80],back[80]; memset(fill,'#',sizeof(fill));
    as(&guest); CHECK(!ua_write(guest.p->memory,USER2,fill,sizeof(fill)));
    unsigned reads=host_update_read_calls;
    struct ciuki_update_cache q=r7_read("FEED.TXT",USER2,64);
    CHECK(!service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&q,sizeof(q)));
    CHECK(host_update_read_calls==reads+1 && host_update_read_cap==64 && !strcmp(host_update_read_name,"FEED.TXT"));
    CHECK(q.total==22 && q.held==22 && q.offset==(uint32_t)when && !strcmp(q.name,"FEED.TXT") && !q.error && !q.data && !q.length);
    CHECK(!ua_read(guest.p->memory,back,USER2,sizeof(back)) && !memcmp(back,feed,22) && back[22]=='#');
    as(&guest); CHECK(!ua_write(guest.p->memory,USER2,fill,sizeof(fill)));
    q=r7_read("APPLIED.TXT",USER2,6);
    CHECK(!service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&q,sizeof(q)));
    CHECK(q.total==22 && q.held==6 && !strcmp(host_update_read_name,"APPLIED.TXT") && host_update_read_cap==6);
    CHECK(!ua_read(guest.p->memory,back,USER2,sizeof(back)) && !memcmp(back,feed,6) && back[6]=='#');
    host_update_read_date=0; host_update_read_time=0;                  /* no time: offset 0 */
    q=r7_read("BASE.TXT",USER2,64); CHECK(!service(&alice,CIUKI_RECOVERY_UPDATE_CACHE,&q,sizeof(q)) && !q.offset && q.held==22);
    host_update_read_error=-ENOENT;
    q=r7_read("FEED.TXT",USER2,64);
    CHECK(service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&q,sizeof(q))==-ENOENT && !q.total && !q.held && !q.offset && q.error==-ENOENT);
    host_update_read_error=0;
    unsigned calls=host_update_cache_calls;                             /* malformed: refused before the cache */
    q=r7_read("FEED.TXT",0,64); CHECK(service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&q,sizeof(q))==-EINVAL);
    q=r7_read("FEED.TXT",USER2,0); CHECK(service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&q,sizeof(q))==-EINVAL);
    q=r7_read("FEED.TXT",USER2,CIUKI_UPDATE_CACHE_FEED_MAX+1); CHECK(service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&q,sizeof(q))==-EINVAL);
    CHECK(host_update_cache_calls==calls);
    /* The reader flag: STATUS during INFO or READ is not busy. */
    update_cached=true; memset(&update_view,0,sizeof(update_view)); update_view.phase=CIUKI_UPDATE_PHASE_DONE;
    host_update_info_hook=r7_hook; r7_write_too=false; r7_status_result=-1; r7_status_flags=~0u;
    struct ciuki_update_cache in={.version=CIUKI_UPDATE_CACHE_VERSION,.size=sizeof(in),.action=CIUKI_UPDATE_CACHE_INFO};
    (void)service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&in,sizeof(in));
    if(r7_status_flags & CIUKI_UPDATE_FLAG_BUSY) printf("round 7: STATUS during INFO reported busy (flags %#x)\n",r7_status_flags);
    CHECK(!r7_status_result && !(r7_status_flags & CIUKI_UPDATE_FLAG_BUSY) && !update_busy && !update_reading);
    host_update_info_hook=0; host_update_read_hook=r7_hook; r7_status_result=-1; r7_status_flags=~0u;
    q=r7_read("FEED.TXT",USER2,64); CHECK(!service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&q,sizeof(q)));
    CHECK(!r7_status_result && !(r7_status_flags & CIUKI_UPDATE_FLAG_BUSY) && !update_busy && !update_reading);
    /* A writer waits for the reader: two seconds then EBUSY, the update flag given back... */
    r7_write_too=true; host_sleep_release=0; host_sleep_release_reader=0;
    q=r7_read("FEED.TXT",USER2,64); CHECK(!service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&q,sizeof(q)));
    CHECK(r7_writer_result==-EBUSY && r7_writer_sleeps==200 && host_sleep_ms==2000 && host_update_clears_admin==r7_clears);
    CHECK(!update_busy && !update_reading);
    /* ...or runs once the reader is done within the wait. */
    host_sleep_release_reader=3;
    q=r7_read("FEED.TXT",USER2,64); (void)service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&q,sizeof(q));
    CHECK(r7_writer_result!=-EBUSY && r7_writer_sleeps==3 && host_update_clears_admin==r7_clears+1 && !update_busy && !update_reading);
    host_sleep_release_reader=0; r7_write_too=false; host_update_read_hook=0;
    /* A reader waits for a writer as INFO does. */
    update_busy=true; host_sleeps=0; host_sleep_ms=0; calls=host_update_cache_calls;
    q=r7_read("FEED.TXT",USER2,64);
    CHECK(service(&guest,CIUKI_RECOVERY_UPDATE_CACHE,&q,sizeof(q))==-EBUSY && host_sleeps==200 && strstr(q.reason,"try again later"));
    CHECK(host_update_cache_calls==calls && !update_reading);
    update_busy=false; update_cached=false; memset(&update_view,0,sizeof(update_view)); host_sleeps=0; host_sleep_ms=0;
    { struct vfs_table t; CHECK(!vfs_table_init(&vfs,&t,2));
      for(unsigned i=0;i<sizeof(files)/sizeof(*files);i++) (void)vfs_delete(&t,files[i]);
      (void)vfs_rmdir(&t,"C:/System/Update/Cache");
      vfs_table_destroy(&t); }
    puts("PASS fx-updatedist round 7: C:\\SYSTEM\\UPDATE's entries SYSTEM-only for administrators, standard users and "
         "Guest (NATIVE.LAY readable); op UPDATE_CACHE READ copies at most the caller's length with size, UTC time and "
         "name, refuses malformed buffers before the cache; INFO and READ never show as busy in STATUS; a writer waits for "
         "the reader (EBUSY after two seconds, flag given back) and a reader for a writer");
}
/* fx-updateux: production syscall adapter, mock transaction boundary (the
 * real FAT transaction and cuts are covered by test_update_apply.c). */
extern bool host_update_available;
extern int host_update_live_error;
extern unsigned host_update_reads,host_update_lives;
extern struct update_status host_update_status;
static void test_updateux_adapter(void)
{
    host_update_available=true;memset(&host_update_status,0,sizeof(host_update_status));
    memset(host_update_status.identity,'a',64);memset(host_update_status.target,'b',64);
    strcpy(host_update_status.version,"adapter-fixture");strcpy(host_update_status.title,"CiukiOS Update");
    strcpy(host_update_status.components,"Applications and libraries");
    host_update_status.pending=true;host_update_status.rollback_set=true;host_update_status.pending_files=4;
    host_update_live_error=-EBUSY;
    struct ciuki_update_job r;CHECK(!update_as(&admin,CIUKI_UPDATE_RETRY,&r));
    CHECK(r.phase==CIUKI_UPDATE_PHASE_PENDING && (r.flags & CIUKI_UPDATE_FLAG_RESTART) && strstr(r.in_use,"Telegram"));
    unsigned reads=host_update_reads,lives=host_update_lives;
    for(unsigned i=0;i<5;i++) { CHECK(!update_as(&alice,CIUKI_UPDATE_STATUS,&r)); CHECK(r.phase==CIUKI_UPDATE_PHASE_PENDING); }
    CHECK(host_update_reads==reads && host_update_lives==lives); /* cached observer performs no disk work */
    CHECK(update_as(&alice,CIUKI_UPDATE_RETRY,&r)==-EPERM);
    CHECK(!update_as(&alice,CIUKI_UPDATE_STATUS,&r) && r.phase==CIUKI_UPDATE_PHASE_PENDING);
    update_busy=true;update_view.phase=CIUKI_UPDATE_PHASE_COPY;update_view.progress=50;
    CHECK(!update_as(&alice,CIUKI_UPDATE_STATUS,&r) && r.phase==CIUKI_UPDATE_PHASE_COPY && r.progress==50 && (r.flags & CIUKI_UPDATE_FLAG_BUSY));
    CHECK(update_as(&admin,CIUKI_UPDATE_RETRY,&r)==-EBUSY && host_update_lives==lives);update_busy=false;
    /* Legacy callers cannot overwrite or receive bytes past their 640-byte record. */
    memset(&r,0x5a,sizeof(r));r.version=1;r.size=640;r.action=CIUKI_UPDATE_STATUS;
    CHECK(!service(&alice,CIUKI_RECOVERY_UPDATE,&r,640));CHECK(r.version==1 && r.size==640 && r.sequence==0x5a5a5a5a);
    host_update_live_error=0;
    CHECK(!update_as(&admin,CIUKI_UPDATE_RETRY,&r));
    CHECK(r.phase==CIUKI_UPDATE_PHASE_DONE && (r.flags & CIUKI_UPDATE_FLAG_LIVE) && !(r.flags & CIUKI_UPDATE_FLAG_PENDING) && r.generation==1);
    host_update_status.pending=true;host_update_live_error=-EILSEQ;
    CHECK(update_as(&admin,CIUKI_UPDATE_RETRY,&r)==-EILSEQ && r.phase==CIUKI_UPDATE_PHASE_FAILED && r.error==-EILSEQ);
    CHECK(strstr(r.reason,"previous version was restored"));
    CHECK(!update_as(&alice,CIUKI_UPDATE_STATUS,&r) && r.phase==CIUKI_UPDATE_PHASE_FAILED && !(r.flags & CIUKI_UPDATE_FLAG_BUSY));
    host_update_available=false;update_cached=false;memset(&update_view,0,sizeof(update_view));
    puts("PASS fx-updateux syscall: cached read-only progress, named holders, retry/live/result, mutation authority, serialization, version-1 prefix");
}
/* fx-folderids: the same SYSTEM settings on a native layout. sysvc names its
 * files through the folder IDs (ciuki/folder_path.h), so with the layout fact
 * set every file lands in C:/CiukiOS/System/Settings (or .../DOS) and none in
 * the compatibility folders the layout-0 run above used. */
static bool svc_native;
bool native_layout_active(void) { return svc_native; }
static void test_settings_native(void)
{
    char text[512]; size_t n;
    static const char *const dirs[]={"/CiukiOS","/CiukiOS/System","/CiukiOS/System/Settings","/CiukiOS/System/DOS"};
    for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) { int e=make_dir(dirs[i]); CHECK(!e || e==-EEXIST); }
    svc_native=true;
    static const struct { unsigned setting; const char *text; const char *leaf; } rows[]={
        {CIUKI_SYSTEM_SETTING_PERFORMANCE,"version=1\nrole=1\nread_ahead=2\ngraphics=0\nvm=1\nmin_mb=32\nmax_mb=256\n","Settings/performance.cfg"},
        {CIUKI_SYSTEM_SETTING_ACCEL_RETRY,"driver=s3savage\npci=5333:8c2e\n","Settings/accel-retry.cfg"},
        {CIUKI_SYSTEM_SETTING_CLOCK,"version=2\nrtc_local=1\noffset_minutes=60\nauto_dst=1\nrtc_bias_minutes=120\nzone=Europe/Rome\n"
                                    "tz=CET-1CEST,M3.5.0,M10.5.0/3\n","Settings/clock.cfg"},
        {CIUKI_SYSTEM_SETTING_POWER,"power_button=standby\npower_lid=shutdown\n","Settings/power.cfg"},
        {CIUKI_SYSTEM_SETTING_DISPLAY3D,"agp=1\npresent_overlap=1\nshadow=0\n","Settings/display3d.cfg"},
        {CIUKI_SYSTEM_SETTING_IPX_FRAME,"frame_type=4\n","Settings/ipx.cfg"},
        {CIUKI_SYSTEM_SETTING_TRIAL,"update_confirm=manual\n","Settings/trial.cfg"},
        {CIUKI_SYSTEM_SETTING_DOS_CONFIG,"FILES=40\r\n","DOS/CONFIG.SYS"},
        {CIUKI_SYSTEM_SETTING_DOS_AUTOEXEC,"CALL C:\\NATIVE.EXE\r\n","DOS/AUTOEXEC.BAT"},
    };
    for(unsigned i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        char native[96], legacy[96];
        snprintf(native,sizeof(native),"C:/CiukiOS/System/%s",rows[i].leaf);
        snprintf(legacy,sizeof(legacy),"C:/System/%s",rows[i].leaf);
        size_t length=strlen(rows[i].text);
        bool existed=kernel_exists(legacy);
        CHECK(!setting(&admin,rows[i].setting,rows[i].text,(uint32_t)length));
        CHECK(!kernel_read(native,text,sizeof(text),&n) && n==length && !memcmp(text,rows[i].text,n));
        /* The compatibility folder is untouched: absent, or what the layout-0 run left there. */
        if(!existed) CHECK(!kernel_exists(legacy));
    }
    svc_native=false;
    /* Back on a layout-0 volume the same call writes the compatibility folder again. */
    CHECK(!setting(&admin,CIUKI_SYSTEM_SETTING_POWER,"power_lid=none\n",15));
    CHECK(!kernel_read("C:/System/Settings/power.cfg",text,sizeof(text),&n) && n==15);
    CHECK(!kernel_read("C:/CiukiOS/System/Settings/power.cfg",text,sizeof(text),&n) && n==sizeof("power_button=standby\npower_lid=shutdown\n")-1);
    puts("fx-folderids sysvc settings on a native layout: performance, accel-retry, clock, power, display3d, ipx, trial and the DOS startup files are written in C:/CiukiOS/System/Settings (DOS) and none in the compatibility folder; layout 0 writes it again PASS");
}
/* Production two-slot CKCM transport on the real FAT/VFS. */
#include "../../../src/kernel/ndis/isa_kernel.h"
static void test_isa_settings(void)
{
    as(&admin);
    struct ndis_isa_identity id;CHECK(ndis_isa_pnp_identity(&id,"EDI0216",0,false,0x12345678,"EDI0216",NULL,0));
    struct ndis_cm_assignment a={.config=0,.count=2,.item={{NDIS_CM_IO,0,0,0x300,0x20},{NDIS_CM_IRQ,0,0,5,1}}},out;
    uint32_t flags=0;CHECK(ndis_isa_settings_load(&id,&flags,&out)==-ENOENT);
    CHECK(!ndis_isa_settings_save(&id,NDIS_CM_RECORD_FORCED,&a));
    CHECK(!ndis_isa_settings_load(&id,&flags,&out) && flags==NDIS_CM_RECORD_FORCED && !memcmp(&out,&a,sizeof(a)));
    /* Full-size corrupt records, including a foreign identity with a valid
     * outer checksum, are rejected before exposing any assignment. */
    {
        unsigned drive;struct vfs_table t;char path[FS_PATH_BYTES],attempt[16],leaf[64];uint16_t vendor,product;
        CHECK(!sysvc_table(&t,NULL,&drive) && ndis_isa_attempt_id(&id,attempt,&vendor,&product));
        snprintf(leaf,sizeof(leaf),"isa-%s-%04x%04x-0.ckcm",attempt,vendor,product);
        CHECK(!sysvc_folder_path(path,drive,FOLDER_ID_SETTINGS,leaf,NULL));vfs_table_destroy(&t);
        uint8_t original[424],damaged[424];size_t n=0;CHECK(!kernel_read(path,original,sizeof(original),&n) && n==sizeof(original));
        memcpy(damaged,original,sizeof(damaged));damaged[100]^=1;kernel_file(path,damaged,sizeof(damaged));
        CHECK(ndis_isa_settings_load(&id,&flags,&out)==-EILSEQ);
        memcpy(damaged,original,sizeof(damaged));damaged[12]^=1;uint32_t h=2166136261u;
        for(unsigned i=0;i<420;i++)h=(h^damaged[i])*16777619u;
        for(unsigned i=0;i<4;i++)damaged[420+i]=(uint8_t)(h>>(8*i));
        kernel_file(path,damaged,sizeof(damaged));CHECK(ndis_isa_settings_load(&id,&flags,&out)==-EILSEQ);
        kernel_file(path,original,sizeof(original));CHECK(!ndis_isa_settings_load(&id,&flags,&out));
    }
    a.item[0].start=0x340;CHECK(!ndis_isa_settings_save(&id,NDIS_CM_RECORD_FORCED,&a));
    CHECK(!ndis_isa_settings_load(&id,&flags,&out) && out.item[0].start==0x340);
    /* A torn later replacement leaves the other slot valid. */
    unsigned drive;struct vfs_table t;CHECK(!sysvc_table(&t,NULL,&drive));char path[FS_PATH_BYTES];
    /* Use the actual vendor encoding and stable attempt spelling. */
    char attempt[16],leaf[64];uint16_t vendor,product;
    CHECK(ndis_isa_attempt_id(&id,attempt,&vendor,&product));
    snprintf(leaf,sizeof(leaf),"isa-%s-%04x%04x-1.ckcm",attempt,vendor,product);
    CHECK(!sysvc_folder_path(path,drive,FOLDER_ID_SETTINGS,leaf,NULL));vfs_table_destroy(&t);
    kernel_file(path,"torn",4);
    CHECK(!ndis_isa_settings_load(&id,&flags,&out) && out.item[0].start==0x300);
    struct ndis_isa_identity other=id;strcpy(other.instance,"87654321");
    CHECK(ndis_isa_settings_load(&other,&flags,&out)==-ENOENT);
    CHECK(!ndis_isa_settings_save(&id,0,&a));
    CHECK(!ndis_isa_settings_load(&id,&flags,&out) && !flags);
    /* Neither torn slot can provide a tuple when no valid copy remains. */
    CHECK(!sysvc_table(&t,NULL,&drive));
    snprintf(leaf,sizeof(leaf),"isa-%s-%04x%04x-0.ckcm",attempt,vendor,product);
    CHECK(!sysvc_folder_path(path,drive,FOLDER_ID_SETTINGS,leaf,NULL));vfs_table_destroy(&t);kernel_file(path,"torn",4);
    CHECK(!sysvc_table(&t,NULL,&drive));
    snprintf(leaf,sizeof(leaf),"isa-%s-%04x%04x-1.ckcm",attempt,vendor,product);
    CHECK(!sysvc_folder_path(path,drive,FOLDER_ID_SETTINGS,leaf,NULL));vfs_table_destroy(&t);kernel_file(path,"torn",4);
    CHECK(ndis_isa_settings_load(&id,&flags,&out)==-EILSEQ);
    puts("H16 round 34 ISA settings: SYSTEM slots, newest sequence, torn replacement, automatic settings and serial isolation PASS");
}
int main(int argc,char **argv)
{
    /* fx-ndis round 12 decision 4: "driver-pack-files" runs only the
     * destination-file transaction cases (their own runner and time limit). */
    bool files_only=argc==4 && !strcmp(argv[3],"driver-pack-files");
    bool companion_only=argc==4 && !strcmp(argv[3],"ndis-companion");
    CHECK(argc==3 || files_only || companion_only); setvbuf(stdout,0,_IONBF,0);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!fake_open(&disk[0],argv[1]) && !fake_open(&disk[1],argv[2])); disk[0].undo_enabled=disk[1].undo_enabled=true;
    CHECK(!cache_init(&cache,0)); vfs_init(&vfs);
    for(unsigned i=0;i<2;i++) { CHECK(!fat_mount(&volumes[i],&cache,&disk[i].dev,0,disk[i].dev.capacity,true)); CHECK(!vfs_attach(&vfs,volume_drive(i),&volumes[i])); }
    CHECK(!files_attach(&vfs,&space)); CHECK(!files_bootstrap(&vfs));
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    layout();
    sysvc_attach(&vfs,2);
    identity(&alice,"alice",1007,1,545,0); identity(&bob,"bob",1001,1,545,0); identity(&admin,"admin",1000,2,544,545);
    identity(&guest,"guest",501,1,546,0); identity(&interim,"interim",1000,2,544,545); identity(&systemp,"system",0,0,0,0);
    identity(&service_subject,"service",1002,1,545,0); /* sec-sysvc2 */
    session(&alice,0,ALICE_HOME); session(&bob,1,BOB_HOME); session(&guest,2,GUEST_HOME); session(&interim,3,0);
    security_sessions[3].bootstrap=true; /* the interim session of a first boot (security_bootstrap_desktop) */
    /* fx-folderids: before the legacy policy table is installed (its OWNER store knows no /CiukiOS root);
     * the settings service writes as SYSTEM either way, only the spelling of the folder is under test. */
    if(companion_only) {
        bind_policy();systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;snapshot_pci_visible=true;
        manifest=calloc(1,NDP_MANIFEST_MAX);CHECK(manifest);
        { int e=make_dir("/Program Files/pack/bin");CHECK(!e || e==-EEXIST); }
        kernel_file("C:/Program Files/pack/bin/netdrv.sys",driver_bytes,sizeof(driver_bytes)-1);
        ndtx_setup_identity();struct snapshot_link link=snapshot_link(&admin);test_joined_ndis_companion(&link);
        free(manifest);manifest=NULL;
    } else if (files_only) { bind_policy(); test_driver_pack_files_suite(); }
    else {
    test_settings_native();
    test_update_stage_cache_native(); /* fx-updatedist round 4 */
    test_isa_settings();
    bind_policy();
    test_boot_config(); test_machine_logs(); test_user_logs(); test_driver_packs(); test_sfc_restore(); test_components();
    test_driver_snapshots();
    test_jobs(); test_settings(); /* sec-sysvc2 */
    test_fonts();
    test_k08_settings(); /* sec-k08 */
    test_census_refusals(); /* fx-census */
    test_update_cache_admission(); /* fx-updatedist */
    test_update_stage_cache_path(); /* fx-updatedist round 3 */
    test_update_round7(); /* fx-updatedist round 7 */
    test_updateux_adapter();
#ifdef CIUKI_POLICY_COVERAGE
    h13_native(); h13_cost(); /* sec-k08: H13 native frontend and bounded cost */
#endif
    }
    struct actor *all[]={&alice,&bob,&admin,&guest,&interim,&systemp,&service_subject};
    for(unsigned i=0;i<7;i++) { as(all[i]); for(int fd=0;fd<CIUKI_OPEN_MAX;fd++) if(all[i]->p->fds[fd].object) file_close(all[i]->p,fd); stop_collect(all[i]->p); }
    g_current=client_thread->task; all_closed(); stop_collect(client);
    for(int fd=0;fd<3;fd++) if(file_fd_object(proc_supervisor(),fd)) CHECK(!file_close(proc_supervisor(),fd));
    px_release(proc_supervisor()->cwd); proc_supervisor()->cwd=0;
    struct file_ledger ledger; files_snapshot(space,&ledger);
    if(ledger.descriptions || ledger.pins) printf("ledger descriptions=%u pins=%u\n",ledger.descriptions,ledger.pins);
    CHECK(!ledger.descriptions && !ledger.pins);
    sysvc_attach(0,2);
    vfs_lock(&vfs,0); policy_unbind_locked(&vfs,2); vfs_unlock(&vfs);
    owner_close(owners); free(owners); for(unsigned i=0;i<5;i++) free(owner_files[i].data);
    for(unsigned i=0;i<2;i++) CHECK(!vfs_detach(&vfs,volume_drive(i)));
    vfs_destroy(&vfs); cache_destroy(&cache);
    for(unsigned i=0;i<2;i++) { fake_reset(&disk[i]); fake_close(&disk[i]); }
    kfree(supervisor_task); supervisor_task=0;
    CHECK(!pages_used); free(ram);
    if (files_only) printf("H16 driver pack destination files runner: checks=%u PASS\n",checks);
    else printf("H16 sec-sysvc SYSTEM services: boot configuration, system and user logs, driver packs, SFC restore, sec-sysvc2 jobs and sealed settings, checks=%u PASS\n",checks);
    return 0;
}
