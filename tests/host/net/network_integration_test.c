/* Real native fd/path and legacy VFS frontends, one shared provider.
 * SPDX-License-Identifier: MIT */
#define CHAINCACHE_PATHS 1
#include "../win32/kernel32_files.c"
#include "../../../src/kernel/fs/vfs_network.h"
#include "../../../src/kernel/vm/dos_file.h"
#include "../../../src/kernel/vm/dos_unified_ifs.h"
static uint8_t dos_guest[0x110000];
/* fx-bc-nw4: the provider's metadata calls (SetFileTime, DOS 57xxh, 7143h). */
static unsigned meta_calls;static bool meta_by_fid;static struct np_info meta_info;static char meta_path[NP_PATH];
/* fx-bc-nw4: the mapped-section coherence hooks (win32/sections.c in the
 * kernel) as fdtable.c calls them for network files. */
static unsigned sync_calls,changed_calls;static uint64_t changed_at;static uint32_t changed_bytes;static const struct px_node *synced;
int w32_file_sync(struct px_node *n) { sync_calls++;synced=n;return 0; }
void w32_file_changed(struct px_node *n,uint64_t off,const void *b,uint32_t bytes)
{ (void)b;CHECK(n==synced);changed_calls++;changed_at=off;changed_bytes=bytes; }
bool w32_file_needs_sync(struct px_node *n) { (void)n;return false; }
static bool dos_check(void *arg,uint32_t at,size_t n,bool write)
{ (void)arg;(void)write;return at<=sizeof(dos_guest) && n<=sizeof(dos_guest)-at; }
static void dos_read(void *arg,uint32_t at,void *p,size_t n) { (void)arg;memcpy(p,dos_guest+at,n); }
static void dos_write(void *arg,uint32_t at,const void *p,size_t n) { (void)arg;memcpy(dos_guest+at,p,n); }
static void dos_release(void *arg) { (void)arg; }
static uint64_t dos_time(void *arg) { (void)arg;return 1000; }
static bool dos_stopped(void *arg) { (void)arg;return false; }
static bool remote_long_names;
static void dos_call(struct dos_file *d,struct dos_file_frame *f)
{ CHECK(dos_file_dispatch(d,f,DOS_FILE_HOST,0x21)==DOS_FILE_DONE); CHECK(!(f->flags&1)); }
static void test_dos_redirector(struct vfs_table *t)
{
    struct dos_file *d=calloc(1,sizeof(*d));CHECK(d);
    struct dos_file_ops ops={.check=dos_check,.read=dos_read,.write=dos_write,.release=dos_release,.wall=dos_time,.monitor=dos_time,.stopped=dos_stopped};
    dos_file_init(d,7,1,&ops);
    struct dos_file_binding binding={{0,0x8000},{0,0x8100},{0,0x8200},{0,0x8300},0x30,128,
        {0x1050,0xf000},{0,0x8400},{0,0x8500},{0,0x8600},{0x10,0x8600}};
    CHECK(!dos_file_bind(d,&binding));d->view[2]=(struct dos_file_view){t,2,vfs.generation[2],false};
    static const char *const names[]={"CON","AUX","PRN"};
    for(unsigned i=0;i<3;i++) {
        fs_wr16(dos_guest+0x87000+0x20*i+4,0x8000);
        CHECK(!dos_file_register_device(d,names[i],(struct dos_file_far){(uint16_t)(0x20*i),0x8700},0x83));
    }
    CHECK(!dos_file_lifecycle(d,DOS_FILE_PSP_CREATE,0x2000,0,(struct dos_file_far){0,0x2100}));
    memcpy(dos_guest+0x10000,"Y:",3);memcpy(dos_guest+0x11000,"\\\\server\\share\0\0",16);
    struct dos_file_frame f={.ax=0x5f03,.bx=4,.cx=0x1234,.ds=0x1000,.es=0x1100};dos_call(d,&f);
    memset(dos_guest+0x10000,0,16);memset(dos_guest+0x11000,0,128);
    f=(struct dos_file_frame){.ax=0x5f02,.bx=1,.ds=0x1000,.es=0x1100};dos_call(d,&f);
    CHECK(!strcmp((char *)dos_guest+0x10000,"Y:") && !strcmp((char *)dos_guest+0x11000,"\\\\server\\share") && f.cx==0x1234 && f.bx==4);
    memcpy(dos_guest+0x12000,"Y:\\file",8);f=(struct dos_file_frame){.ax=0x3d02,.ds=0x1200};dos_call(d,&f);unsigned h=f.ax;
    f=(struct dos_file_frame){.ax=0x3f00,.bx=(uint16_t)h,.cx=2,.ds=0x1300};dos_call(d,&f);CHECK(f.ax==2);
    /* fx-bc-nw4: 5707h/5706h/5705h/5704h on the read/write mapped handle (its FID). */
    uint16_t cd,ct;CHECK(clock_utc_fat(946684800,&cd,&ct));unsigned calls=meta_calls;
    CHECK(dos_file_serves(0x21,0x5707)&&dos_file_serves(0x21,0x5704)&&!dos_file_serves(0x21,0x5702));
    f=(struct dos_file_frame){.ax=0x5707,.bx=(uint16_t)h,.cx=ct,.dx=cd,.si=112};dos_call(d,&f);
    CHECK(meta_calls==calls+1&&meta_by_fid&&meta_info.set==NP_SET_CREATED&&meta_info.created==946684801&&meta_info.created_ms==120);
    f=(struct dos_file_frame){.ax=0x5706,.bx=(uint16_t)h};dos_call(d,&f);CHECK(f.dx==cd&&f.cx==ct&&f.si==112);
    f=(struct dos_file_frame){.ax=0x5705,.bx=(uint16_t)h,.dx=cd};dos_call(d,&f);CHECK(meta_info.set==NP_SET_ACCESSED&&meta_info.accessed==946684800-946684800%86400);
    f=(struct dos_file_frame){.ax=0x5704,.bx=(uint16_t)h};dos_call(d,&f);CHECK(f.dx==cd&&!f.cx);
    f=(struct dos_file_frame){.ax=0x3e00,.bx=(uint16_t)h};dos_call(d,&f);
    memcpy(dos_guest+0x10000,"Y:",3);f=(struct dos_file_frame){.ax=0x5f04,.ds=0x1000};dos_call(d,&f);
    memcpy(dos_guest+0x12000,"\\\\server\\share\\file",20);f=(struct dos_file_frame){.ax=0x3d00,.ds=0x1200};dos_call(d,&f);h=f.ax;
    f=(struct dos_file_frame){.ax=0x3e00,.bx=(uint16_t)h};dos_call(d,&f);
    CHECK(!dos_file_lifecycle(d,DOS_FILE_VM_DESTROY,0,0,(struct dos_file_far){0}));free(d);
    puts("PASS older DOS dispatcher: INT 21h/5F02/03/04, user data, mapped and UNC 3Dh/3Fh/3Eh");
}
static void unified_call(struct dfv2_backend *b,unsigned role,struct dfv2_call *k)
{
    struct dfv2_critical critical={0};uint16_t in_ax=k->ax;CHECK(b->request(b->arg,role,k,&critical)==DOS_FILE_DONE);
    if((k->flags&1)||critical.raise)fprintf(stderr,"unified fail in=%04x ax=%04x\n",in_ax,k->ax);CHECK(!(k->flags&1)&&!critical.raise);
}
static void test_unified_redirector(struct vfs_table *t)
{
    struct dos_unified *u=calloc(1,sizeof(*u));struct dfv2_ifs *s=calloc(1,sizeof(*s));CHECK(u&&s);
    struct dos_file_ops ops={.check=dos_check,.read=dos_read,.write=dos_write,.release=dos_release,.wall=dos_time,.monitor=dos_time,.stopped=dos_stopped};
    dfv2_ifs_init(s,u,&ops,0,7,2);struct dfv2_backend b;dfv2_ifs_backend(s,&b);
    u->bound=true;u->layout=(struct dfv2_layout){.sda={0,0x8000},.cds={0,0x9000},.cds_count=26,.cds_stride=88,.sft_count=1,
        .slot={{0,0x8400}}};u->layout.field[DFV2_DRIVE]=(struct dos_file_far){0x30,0x8000};
    memset(dos_guest+0x80000,0,0x12000);dos_guest[0x80030]=2;
    s->view[3]=(struct dfv2_ifs_view){.table=t,.drive=2,.readonly=true,.generation=vfs.generation[2]};
    s->owned=1u<<3;s->active=true;
    const struct vfs_request *previous_request=t->request;uint64_t previous_owner=t->owner;
    CHECK(b.claim[0x5f>>3]&(1u<<(0x5f&7)));
    memcpy(dos_guest+0x10000,"Y:",3);memcpy(dos_guest+0x11000,"\\\\server\\share\0\0",16);
    struct dfv2_call k={.ax=0x5f03,.bx=4,.cx=0x5678,.ds=0x1000,.es=0x1100};unified_call(&b,DFV2_ROLE_DIRECT,&k);
    CHECK(s->view[24].network&&(s->owned&(1u<<24))&&fs_rd16(dos_guest+0x90000+24*88+0x43)==DFV2_CDS_IFS);
    k=(struct dfv2_call){.ax=0x5f02,.bx=1,.ds=0x1000,.es=0x1100};unified_call(&b,DFV2_ROLE_DIRECT,&k);
    CHECK(!strcmp((char *)dos_guest+0x10000,"Y:")&&k.cx==0x5678&&k.bx==4);
    k=(struct dfv2_call){.ax=0x4409,.bx=25};unified_call(&b,DFV2_ROLE_DIRECT,&k);CHECK(k.dx&0x1000);
    /* fx-bc-nw3: INT 21h AH=36h on the redirected drive asks the server:
     * 4 KiB clusters = 8 sectors, 25600 total, 12800 available. */
    k=(struct dfv2_call){.ax=0x3600,.dx=25};unified_call(&b,DFV2_ROLE_DIRECT,&k);
    CHECK(k.ax==8&&k.cx==512&&k.dx==25600&&k.bx==12800);
    fs_wr16(dos_guest+0x80000,0);k=(struct dfv2_call){.ax=0x110c,.es=0x9000,.di=24*88};unified_call(&b,DFV2_ROLE_LOCAL,&k);
    CHECK((k.ax&255)==8&&k.bx==25600&&k.dx==12800&&k.cx==512); /* redirector 110Ch: 7303h/36h in the kernel */
    memcpy(dos_guest+0x80000+DFV2_SDA_FN1,"Y:\\file",8);
    fs_wr16(dos_guest+0x84000,1);fs_wr16(dos_guest+0x84000+0x31,0x2000);
    k=(struct dfv2_call){.ax=0x1116,.arg=0x40,.es=0x8400};unified_call(&b,DFV2_ROLE_LOCAL,&k);CHECK(s->file[0].used);
    fs_wr16(dos_guest+0x80000+DFV2_SDA_DTA,0);fs_wr16(dos_guest+0x80000+DFV2_SDA_DTA+2,0x1300);
    k=(struct dfv2_call){.ax=0x1108,.cx=2,.es=0x8400};unified_call(&b,DFV2_ROLE_LOCAL,&k);CHECK(k.cx==2&&!memcmp(dos_guest+0x13000,"ab",2));
    k=(struct dfv2_call){.ax=0x1106,.es=0x8400};unified_call(&b,DFV2_ROLE_LOCAL,&k);CHECK(!s->file[0].used);
    memcpy(dos_guest+0x10000,"Y:",3);k=(struct dfv2_call){.ax=0x5f04,.ds=0x1000};unified_call(&b,DFV2_ROLE_DIRECT,&k);
    CHECK(!fs_rd16(dos_guest+0x90000+24*88+0x43));
    /* Removal keeps an owned tombstone; a stale SFT must never chain into
     * the private FAT backend, and a remap can publish the same letter. */
    memcpy(dos_guest+0x11000,"\\\\server\\share\0\0",16);
    k=(struct dfv2_call){.ax=0x5f03,.bx=4,.ds=0x1000,.es=0x1100};unified_call(&b,DFV2_ROLE_DIRECT,&k);
    fs_wr16(dos_guest+0x84000,1);k=(struct dfv2_call){.ax=0x1116,.arg=0x40,.es=0x8400};unified_call(&b,DFV2_ROLE_LOCAL,&k);
    int native_y=file_open(client,"/mnt/y/file",O_RDONLY,0);CHECK(native_y>=0);
    int legacy_y=vfs_open(t,"Y:\\file",VFS_READ,VFS_DENY_NONE,0);CHECK(legacy_y>=0);
    CHECK(!np_disconnect(vfs.network,(struct np_identity){1000,5},'Y',NP_FORCE));
    int64_t dead_pos;uint64_t legacy_pos;
    CHECK(locked_seek(file_fd(client,native_y),0,SEEK_SET,&dead_pos)==-ENOTCONN);
    CHECK(vfs_seek(t,legacy_y,0,VFS_SEEK_SET,&legacy_pos)==-ENOTCONN);
    CHECK(!file_close(client,native_y)&&!vfs_close(t,legacy_y));
    k=(struct dfv2_call){.ax=0x19};struct dfv2_critical critical={0};CHECK(b.request(b.arg,DFV2_ROLE_DIRECT,&k,&critical)==DOS_FILE_CHAIN);
    CHECK(!fs_rd16(dos_guest+0x90000+24*88+0x43));
    k=(struct dfv2_call){.ax=0x1108,.cx=2,.es=0x8400};CHECK(b.request(b.arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE&&(k.flags&1));
    k=(struct dfv2_call){.ax=0x1106,.es=0x8400};CHECK(b.request(b.arg,DFV2_ROLE_LOCAL,&k,&critical)==DOS_FILE_DONE);
    CHECK(!s->file[0].used);
    remote_long_names=true;
    strcpy((char *)dos_guest+0x12000,"\\\\server\\share\\Long File.txt");
    k=(struct dfv2_call){.ax=0x7160,.cx=1,.ds=0x1200,.es=0x1300};unified_call(&b,DFV2_ROLE_DIRECT,&k);
    CHECK(!strcmp((char *)dos_guest+0x13000,"\\\\server\\share\\LONGFI~1.TXT"));
    strcpy((char *)dos_guest+0x12000,"\\\\server\\share\\LONGFI~1.TXT");
    k=(struct dfv2_call){.ax=0x7160,.cx=2,.ds=0x1200,.es=0x1300};unified_call(&b,DFV2_ROLE_DIRECT,&k);
    CHECK(!strcmp((char *)dos_guest+0x13000,"\\\\server\\share\\Long File.txt"));remote_long_names=false;
    /* Canonical K2043 UNC callout: no mapped letter or CDS is borrowed. */
    strcpy((char *)dos_guest+0x80000+DFV2_SDA_FN1,"\\\\server\\share\\file");
    fs_wr16(dos_guest+0x84000,1);
    k=(struct dfv2_call){.ax=0x1116,.arg=0x40,.es=0x8400};unified_call(&b,DFV2_ROLE_LOCAL,&k);
    CHECK(s->file[0].used&&s->file[0].guest==26&&(fs_rd16(dos_guest+0x84005)&0x3f)==26);
    /* A direct UNC SFT has no dependency on a physical C: generation. */
    uint32_t c_generation=vfs.generation[2];vfs.generation[2]++;
    k=(struct dfv2_call){.ax=0x1108,.cx=2,.es=0x8400};unified_call(&b,DFV2_ROLE_LOCAL,&k);CHECK(k.cx==2);
    vfs.generation[2]=c_generation;
    k=(struct dfv2_call){.ax=0x1106,.es=0x8400};unified_call(&b,DFV2_ROLE_LOCAL,&k);
    strcpy((char *)dos_guest+0x12000,"\\\\server\\share\\dir\\..\\file");
    k=(struct dfv2_call){.ax=0x7160,.ds=0x1200,.es=0x1300};unified_call(&b,DFV2_ROLE_DIRECT,&k);
    CHECK(!strcmp((char *)dos_guest+0x13000,"\\\\SERVER\\SHARE\\FILE"));
    strcpy((char *)dos_guest+0x12000,"\\\\server\\share\\file");
    k=(struct dfv2_call){.ax=0x7160,.cx=2,.ds=0x1200,.es=0x1300};unified_call(&b,DFV2_ROLE_DIRECT,&k);
    CHECK(!strcmp((char *)dos_guest+0x13000,"\\\\server\\share\\file"));
    u->layout.field[DFV2_PSP]=(struct dos_file_far){DFV2_SDA_PSP,0x8000};fs_wr16(dos_guest+0x80010,0x2000);
    fs_wr16(dos_guest+0x20032,1);fs_wr16(dos_guest+0x20034,0x40);fs_wr16(dos_guest+0x20036,0x2000);dos_guest[0x20040]=255;
    fs_wr16(dos_guest+0x84000,0);
    k=(struct dfv2_call){.ax=0x716c,.bx=0x40,.dx=1,.ds=0x1200};unified_call(&b,DFV2_ROLE_DIRECT,&k);
    CHECK(k.ax==0&&s->file[0].guest==26&&dos_guest[0x20040]==0);
    /* fx-bc-nw4: INT 21h AX=5704h-5707h on the redirected handle (MS-DOS 7;
     * K2043 answers error 1). Read-only handle: the server gets the change
     * by name, one field per call. */
    {
        fs_wr16(dos_guest+0x20000,0x20cd);CHECK(b.claim[0x57>>3]&(1u<<(0x57&7)));
        uint16_t cd,ct,ad,at;CHECK(clock_utc_fat(946684800,&cd,&ct)&&clock_utc_fat(946771200,&ad,&at));
        unsigned calls=meta_calls;
        k=(struct dfv2_call){.ax=0x5707,.bx=0,.cx=ct,.dx=cd,.si=112};unified_call(&b,DFV2_ROLE_DIRECT,&k);
        CHECK(meta_calls==calls+1&&!meta_by_fid&&meta_info.set==NP_SET_CREATED&&meta_info.created==946684801&&meta_info.created_ms==120);
        CHECK(!strcmp(meta_path,"\\file"));
        k=(struct dfv2_call){.ax=0x5706,.bx=0};unified_call(&b,DFV2_ROLE_DIRECT,&k);CHECK(k.dx==cd&&k.cx==ct&&k.si==112);
        k=(struct dfv2_call){.ax=0x5705,.bx=0,.dx=ad};unified_call(&b,DFV2_ROLE_DIRECT,&k);
        CHECK(meta_calls==calls+2&&meta_info.set==NP_SET_ACCESSED&&meta_info.accessed==946771200);
        k=(struct dfv2_call){.ax=0x5704,.bx=0,.cx=0x1234};unified_call(&b,DFV2_ROLE_DIRECT,&k);CHECK(k.dx==ad&&!k.cx);
        k=(struct dfv2_call){.ax=0x5707,.bx=0,.cx=ct,.dx=cd,.si=200};
        CHECK(b.request(b.arg,DFV2_ROLE_DIRECT,&k,&critical)==DOS_FILE_DONE&&(k.flags&1)&&k.ax==13&&meta_calls==calls+2);
        k=(struct dfv2_call){.ax=0x5700,.bx=0};CHECK(b.request(b.arg,DFV2_ROLE_DIRECT,&k,&critical)==DOS_FILE_CHAIN);
        /* LFN 7143h BL=5: the access date alone, never a rewritten write time. */
        strcpy((char *)dos_guest+0x12000,"\\\\server\\share\\file");
        k=(struct dfv2_call){.ax=0x7143,.bx=5,.di=ad,.ds=0x1200};unified_call(&b,DFV2_ROLE_DIRECT,&k);
        CHECK(meta_calls==calls+3&&meta_info.set==NP_SET_ACCESSED&&meta_info.accessed==946771200);
        k=(struct dfv2_call){.ax=0x7143,.bx=1,.cx=0x21,.ds=0x1200};unified_call(&b,DFV2_ROLE_DIRECT,&k);
        CHECK(meta_calls==calls+4&&meta_info.set==NP_SET_ATTRIBUTES&&meta_info.attributes==0x21);
        puts("PASS fx-bc-nw4 unified IFS: 5704h-5707h by handle and 7143h BL=1/5 send only the named field");
    }
    k=(struct dfv2_call){.ax=0x1108,.cx=2,.es=0x8400};unified_call(&b,DFV2_ROLE_LOCAL,&k);CHECK(k.cx==2);
    k=(struct dfv2_call){.ax=0x1106,.es=0x8400};unified_call(&b,DFV2_ROLE_LOCAL,&k);
    CHECK(!s->file[0].used);
    strcpy((char *)dos_guest+0x12000,"\\\\server\\share\\..\\escape");
    k=(struct dfv2_call){.ax=0x7160,.ds=0x1200,.es=0x1300};
    CHECK(b.request(b.arg,DFV2_ROLE_DIRECT,&k,&critical)==DOS_FILE_DONE&&(k.flags&1));
    b.destroy(b.arg);CHECK(!dfv2_ifs_held(s));
    t->request=previous_request;t->owner=previous_owner;free(s);free(u);
    puts("PASS canonical unified IFS: direct 5F/CDS/IOCTL, mapped and device-less short/LFN UNC SFT read/close, 7160 normalization/resolution, root confinement and force-removal without local fallback");
}
static char remote_bytes[256]="hello";
static unsigned remote_size=5,remote_opened,remote_closed,remote_mutations,shares_seen,remote_locks;
static bool remote_exclusive,remote_unlock;static int remote_lock_error;
static char listed_path[NP_PATH];
/* "admission": another thread holds the namespace while network handles
 * are opened and used under a request with a deadline and cancellation. */
static _Atomic bool admission_hold,admission_held,admission_cancel;
static uint64_t admission_clock; static unsigned admission_pauses;
static uint64_t admission_now(void *a) { (void)a; return admission_clock; }
static void admission_pause(void *a) { (void)a; admission_clock+=1000; admission_pauses++; sched_yield(); }
static bool admission_cancelled(void *a) { (void)a; return admission_cancel; }
static void *admission_holder(void *a)
{ (void)a; CHECK(!pthread_mutex_lock(&vfs.lock)); admission_held=true; while(admission_hold) sched_yield();
  admission_held=false; CHECK(!pthread_mutex_unlock(&vfs.lock)); return 0; }
static void unlocked(void)
{ if(admission_held) return; /* the test thread holds it on purpose */
  CHECK(!pthread_mutex_trylock(&vfs.lock)); CHECK(!pthread_mutex_unlock(&vfs.lock)); }
static int remote_accepts(const char *p) { return p[0]=='\\' && p[1]=='\\'; }
/* fx-netprint: a printer connection's root opened for writing is a spool file. */
#ifndef NP_PRINT /* baseline builds (regression evidence) */
#define NP_PRINT 8u
#endif
static unsigned print_connects,print_opens,print_closes;static uint32_t print_fids;
static int remote_connect(void *ctx,const struct np_mapping *m,const char *password,void **out)
{ unlocked(); CHECK(strstr(m->target,"server") && !strcmp(password,"")); if(m->flags&NP_PRINT) { CHECK(!m->letter && strstr(m->target,"laser"));print_connects++; } *out=ctx; return 0; }
static void remote_disconnect(void *p) { (void)p; unlocked(); }
/* fx-cfgloss round 2: freshfileN.txt does not exist on the share until an
 * open with O_CREAT makes it (bit N of fresh_created). */
static unsigned fresh_created;
static int fresh_index(const char *name)
{ const char *f=strstr(name,"freshfile");return f && f[9]>='0' && f[9]<='9' ? f[9]-'0' : -1; }
static int remote_stat(void *p,const char *name,struct np_info *i)
{ (void)p; unlocked(); if(fresh_index(name)>=0 && !(fresh_created&(1u<<fresh_index(name)))) return -ENOENT; *i=(struct np_info){.size=remote_size,.allocated=512,.modified=1000,.attributes=strstr(name,"file") ? 32 : 16}; return 0; }
static int remote_list(void *p,const char *name,np_emit emit,void *arg)
{ (void)p;snprintf(listed_path,sizeof(listed_path),"%s",name);unlocked();struct np_info i={.size=remote_size,.attributes=32};
  if(remote_long_names)strcpy(i.alias,"LONGFI~1.TXT");return emit(arg,remote_long_names?"Long File.txt":"file",&i); }
static int remote_open(void *p,const char *name,unsigned flags,uint32_t *fid,struct np_info *i)
{
    unlocked(); remote_opened++; *fid=remote_opened;
    if(!strcmp(name,"\\") && (flags&O_ACCMODE)==O_WRONLY) { CHECK(remote_opened<32);print_opens++;print_fids|=1u<<remote_opened;remote_size=0;*i=(struct np_info){0};return 0; }
    if(fresh_index(name)>=0 && (flags&O_CREAT)) fresh_created|=1u<<fresh_index(name);
    shares_seen|=1u<<((flags>>NP_OPEN_SHARE_SHIFT)&7u); return remote_stat(p,name,i);
}
static int remote_close(void *p,uint32_t fid)
{ (void)p;CHECK(fid);unlocked();remote_closed++;if(fid<32 && (print_fids&(1u<<fid)))print_closes++;return 0; }
static int remote_io(void *p,uint32_t fid,uint64_t offset,void *data,unsigned n,bool write)
{
    (void)p;CHECK(fid);unlocked(); if(offset>sizeof(remote_bytes) || n>sizeof(remote_bytes)-offset) return -EFBIG;
    if(write) { memcpy(remote_bytes+offset,data,n); if(offset+n>remote_size) remote_size=(unsigned)offset+n; }
    else { if(offset>=remote_size) return 0; if(n>remote_size-offset) n=remote_size-(unsigned)offset; memcpy(data,remote_bytes+offset,n); }
    return (int)n;
}
static int remote_flush(void *p,uint32_t fid) { (void)p;CHECK(fid);unlocked();return 0; }
static int remote_truncate(void *p,uint32_t fid,uint64_t n)
{ (void)p;CHECK(fid);unlocked();if(n>sizeof(remote_bytes))return -EFBIG;remote_size=(unsigned)n;return 0; }
static int remote_mutate(void *p,unsigned op,const char *a,const char *b,const struct np_info *i)
{ (void)p;(void)a;(void)b;(void)i;CHECK(op<5);unlocked();remote_mutations++;return 0; }
static int remote_metadata(void *p,const uint32_t *fid,const char *path,const struct np_info *i)
{
    (void)p;unlocked();meta_calls++;meta_by_fid=fid!=0;meta_info=*i;snprintf(meta_path,sizeof(meta_path),"%s",path);
    if(fid)CHECK(*fid);return 0;
}
static int remote_lock(void *p,uint32_t fid,uint64_t a,uint64_t n,bool exclusive,bool unlock)
{ (void)p;(void)a;(void)n;CHECK(fid);unlocked();remote_locks++;remote_exclusive=exclusive;remote_unlock=unlock;return remote_lock_error; }
/* fx-bc-nw3: the share's volume (TRANS2_QUERY_FS_INFORMATION in SMB). */
static bool share_volume_supported=true;
static int share_volume(void *p,struct np_volume *v)
{
    (void)p;unlocked();if(!share_volume_supported)return -EOPNOTSUPP;
    *v=(struct np_volume){.total=100u<<20,.free_bytes=60u<<20,.available=50u<<20,.sector_bytes=512,.cluster_bytes=4096,.serial=0xc1u,.max_component=255};
    memcpy(v->label,"Data",5);memcpy(v->filesystem,"NTFS",5);return 0;
}
static const struct np_ops remote_ops={"test",remote_accepts,remote_connect,remote_disconnect,remote_stat,remote_list,
    remote_open,remote_close,remote_io,remote_flush,remote_truncate,remote_mutate,remote_lock,share_volume,remote_metadata};
int main(int argc,char **argv)
{
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);controller.state=T_RUNNING;g_current=&controller;proc_init();vfs_init(&vfs);
    space=kzalloc(sizeof(*space));CHECK(space);space->vfs=&vfs;space->next=spaces;spaces=space;
    space->root=node_new(space,0,PX_DIRECTORY);CHECK(space->root);space->root->parent=space->root;space->root->mountpoint=true;
    client_thread=make_process(proc_supervisor(),&client);g_current=client_thread->task;g_current->state=T_RUNNING;
    security_process_release(client);client->subject=kzalloc(sizeof(*client->subject));CHECK(client->subject);
    client->subject->refs=1;client->subject->live=true;
    client->subject->credential=(struct ciuki_credential){.version=1,.size=64,.uid=1000,.session_id=5};
    client->cwd=space->root;px_retain(client->cwd);client->cwd_retain=px_retain;client->cwd_release=px_release;
    CHECK(!vfs_network_register(&vfs,&remote_ops,(void *)1,(struct np_host){0}));
    struct np_mapping map={.letter='Z',.target="\\\\server\\share"};struct np_identity who={1000,5};
    CHECK(!np_map(vfs.network,who,&map,""));
    fs_host_contig_fail=1;CHECK(file_open(client,"//server/share/file",O_RDONLY,0)==-ENOMEM);fs_host_contig_fail=0;
    static struct w32_process w32_state;client->w32=&w32_state;
    if(argc>1) {
        if(!strcmp(argv[1],"locks")) {
            struct ciuki_w32_file_args w=open_request("Z:\\file",0xc0000000u,7,3);CHECK(!w.error);
            uint32_t one=w.result;
            w=open_request("Z:\\file2",0xc0000000u,7,3);CHECK(!w.error);uint32_t two=w.result;
            CHECK(!lock_request(one,W32_F_LOCK,0,4,3));CHECK(remote_locks==1&&remote_exclusive&&!remote_unlock);
            CHECK(!lock_request(two,W32_F_LOCK,0,4,3));CHECK(remote_locks==2);
            CHECK(!lock_request(one,W32_F_UNLOCK,0,4,0));CHECK(remote_locks==3&&remote_unlock);
            CHECK(!lock_request(one,W32_F_LOCK,0x100000001ull,0x100000002ull,1));CHECK(!remote_exclusive);
            remote_lock_error=-EBUSY;CHECK(lock_request(two,W32_F_LOCK,0,4,3)==33);
            struct vfs_table *table=calloc(1,sizeof(*table));CHECK(table);CHECK(!vfs_table_init_subject(&vfs,table,2,client->subject));
            int legacy=vfs_open(table,"Z:\\file",VFS_READ,VFS_DENY_NONE,0);CHECK(legacy>=0);
            CHECK(vfs_lock_range(table,legacy,0,4,false)==-VFS_ELOCK);
            CHECK(!vfs_close(table,legacy));vfs_table_destroy(table);free(table);remote_lock_error=0;
            CHECK(!np_disconnect(vfs.network,who,'Z',NP_FORCE));
            unsigned calls=remote_locks;CHECK(lock_request(one,W32_F_UNLOCK,0,4,0)==64&&calls==remote_locks);
            close_handle(one);close_handle(two);
        } else if(!strcmp(argv[1],"directories")) {
            int dir=file_open(client,"/mnt/z",O_DIRECTORY,0);CHECK(dir>=0);
            CHECK(np_disconnect(vfs.network,who,'Z',0)==-EBUSY);
            CHECK(!np_disconnect(vfs.network,who,'Z',NP_FORCE));
            strcpy(map.target,"\\\\server\\replacement");CHECK(!np_map(vfs.network,who,&map,""));
            struct ciuki_dirent ent;CHECK(locked_dents(file_fd(client,dir),&ent)==-ENOTCONN);
            CHECK(!file_close(client,dir));
            dir=file_open(client,"//server/share",O_DIRECTORY,0);CHECK(dir>=0);
            CHECK(np_cancel_name(vfs.network,who,"\\\\server\\share",0)==-EBUSY);
            np_logoff(vfs.network,who);
            CHECK(locked_dents(file_fd(client,dir),&ent)==-ENOTCONN);
            int64_t at;CHECK(locked_seek(file_fd(client,dir),0,SEEK_SET,&at)==-ENOTCONN);
            vfs_lock(&vfs,0);CHECK(file_description_authorize_locked(file_fd(client,dir),POLICY_READ)==-ENOTCONN);vfs_unlock(&vfs);
            CHECK(!file_close(client,dir));
        } else if(!strcmp(argv[1],"admission")) {
            /* Network open and handle I/O take the namespace through the
             * request's admission: bounded by its deadline, cancellable, the
             * refused open closes its remote handle. Before the fix both
             * blocked in vfs_lock until the holder let go (never here). */
            struct vfs_table *table=calloc(1,sizeof(*table));CHECK(table);CHECK(!vfs_table_init_subject(&vfs,table,2,client->subject));
            int h=vfs_open(table,"Z:\\file",VFS_READ,VFS_DENY_NONE,0);CHECK(h>=0);
            struct vfs_request request={.deadline=admission_clock+50000,.now=admission_now,.pause=admission_pause,.cancelled=admission_cancelled};
            admission_hold=true;pthread_t holder;CHECK(!pthread_create(&holder,0,admission_holder,0));while(!admission_held)sched_yield();
            table->request=&request;
            unsigned opened=remote_opened,closed=remote_closed;uint8_t byte;size_t done=7;
            CHECK(vfs_open(table,"Z:\\file",VFS_READ,VFS_DENY_NONE,0)==-VFS_ETIMEOUT);
            CHECK(remote_opened==opened+1 && remote_closed==closed+1 && admission_pauses>=50);
            request.deadline=admission_clock+50000;unsigned paused=admission_pauses;
            CHECK(vfs_read(table,h,&byte,1,&done)==-VFS_ETIMEOUT && admission_pauses>=paused+50);
            request.deadline=admission_clock+50000;admission_cancel=true;paused=admission_pauses;
            CHECK(vfs_open(table,"Z:\\file",VFS_READ,VFS_DENY_NONE,0)==-VFS_ECANCELLED && remote_closed==closed+2);
            CHECK(vfs_read(table,h,&byte,1,&done)==-VFS_ECANCELLED && admission_pauses==paused);
            admission_cancel=false;admission_hold=false;CHECK(!pthread_join(holder,0));table->request=0;
            done=0;CHECK(!vfs_read(table,h,&byte,1,&done));
            CHECK(!vfs_close(table,h));vfs_table_destroy(table);free(table);
            puts("PASS network admission: open and handle I/O behind a held namespace end at the request deadline or on cancellation; refused opens close the remote handle");
        } else if(!strcmp(argv[1],"relative-searches")) {
            struct vfs_table *table=calloc(1,sizeof(*table));CHECK(table);
            CHECK(!vfs_table_init_subject(&vfs,table,2,client->subject));
            table->drive=25;
            static const struct { const char *path,*cwd,*relative; } cases[]={
                {"*","/","\\"},{"Z:*","/","\\"},{"\\*","/nested","\\"},
                {"*","/nested","\\nested"},{"Z:*","/nested","\\nested"},
                {"sub/*","/nested","\\nested\\sub"},
                {"Z:sub\\*","/nested","\\nested\\sub"},
                {"..\\*","/nested","\\"},{"Z:\\*","/nested","\\"},
                {"\\\\server\\share\\*","/nested","\\"},
                {"/mnt/z/nested/*","/","\\nested"}
            };
            struct vfs_find find;struct fat_entry entry;
            for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
                strcpy(table->cwd[25],cases[i].cwd);
                CHECK(!vfs_find_first(table,cases[i].path,0,&find,&entry));
                CHECK(!strcmp(entry.name,"file")&&!strcmp(listed_path,cases[i].relative));
                CHECK(vfs_find_next(table,&find,&entry)==-FS_ENOENT);
            }
            table->drive=2;
            CHECK(!vfs_find_first(table,"Z:*",0,&find,&entry));
            CHECK(!np_disconnect(vfs.network,who,'Z',0));
            strcpy(map.target,"\\\\server\\replacement");CHECK(!np_map(vfs.network,who,&map,""));
            CHECK(vfs_find_next(table,&find,&entry)==-ENOTCONN);
            vfs_table_destroy(table);free(table);
        } else if(!strcmp(argv[1],"searches")) {
            struct vfs_table *table=calloc(1,sizeof(*table));CHECK(table);
            CHECK(!vfs_table_init_subject(&vfs,table,2,client->subject));
            struct vfs_find find;struct fat_entry entry;
            CHECK(!vfs_find_first(table,"Z:\\*",0,&find,&entry));
            CHECK(!np_disconnect(vfs.network,who,'Z',0));
            strcpy(map.target,"\\\\server\\replacement");CHECK(!np_map(vfs.network,who,&map,""));
            CHECK(vfs_find_next(table,&find,&entry)==-ENOTCONN);
            vfs_table_destroy(table);free(table);
        } else if(!strcmp(argv[1],"printer")) {
            /* \\server\laser opened for writing prints (Windows 98
             * redirector): native descriptor, Win32 CreateFile and the
             * DOS/Win32 legacy table, without a stat of the printer root. */
            int fd=file_open(client,"\\\\server\\laser",O_WRONLY,0);CHECK(fd>=0);
            struct file_description *pd=file_fd(client,fd);size_t done=0;
            vfs_lock(&vfs,0);CHECK(!file_io_locked(pd,"NAT",3,true,false,0,&done));vfs_unlock(&vfs);CHECK(done==3);
            CHECK(!file_close(client,fd));CHECK(print_connects==1 && print_opens==1 && print_closes==1 && !memcmp(remote_bytes,"NAT",3));
            struct ciuki_w32_file_args w=open_request("\\\\server\\laser",0x40000000u,1,3);CHECK(!w.error && w.result);
            uint32_t printer=w.result;CHECK(!ua_write(client->memory,USER2,"W32",3));
            w=(struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=printer,.buffer=USER2,.bytes=3};
            CHECK(!w32_file_call(client_thread,&w) && !w.error && w.result==3);close_handle(printer);
            CHECK(print_connects==1 && print_opens==2 && print_closes==2 && !memcmp(remote_bytes,"W32",3));
            struct vfs_table *table=calloc(1,sizeof(*table));CHECK(table);CHECK(!vfs_table_init_subject(&vfs,table,2,client->subject));
            int legacy=vfs_open(table,"\\\\server\\laser",VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_WRITE,0);CHECK(legacy>=0);
            CHECK(!vfs_write(table,legacy,"DOS",3,&done) && done==3);CHECK(!vfs_close(table,legacy));
            CHECK(print_connects==1 && print_opens==3 && print_closes==3 && !memcmp(remote_bytes,"DOS",3));
            vfs_table_destroy(table);free(table);
            /* fx-cfgloss round 2 (review r1 #1): a UNC name written with
             * forward slashes is never a DOS device name. //server/laser
             * prints, and CREATE_ALWAYS, CREATE_NEW and OPEN_ALWAYS create
             * new files under //server/share (round 1: error 2). */
            w=open_request("//server/laser",0x40000000u,1,3);CHECK(!w.error && w.result);
            printer=w.result;CHECK(!ua_write(client->memory,USER2,"FWD",3));
            w=(struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=printer,.buffer=USER2,.bytes=3};
            CHECK(!w32_file_call(client_thread,&w) && !w.error && w.result==3);close_handle(printer);
            CHECK(print_opens==4 && print_closes==4 && !memcmp(remote_bytes,"FWD",3));
            static const unsigned dispositions[]={2,1,4};
            for(unsigned i=0;i<3;i++) {
                char name[40];snprintf(name,sizeof(name),"//server/share/freshfile%u.txt",dispositions[i]);
                w=open_request(name,0x40000000u,0,dispositions[i]);
                fprintf(stderr,"cfgloss forward-slash %s disposition=%u result=%u error=%u\n",name,dispositions[i],w.result ? 1u : 0u,w.error);
                CHECK(w.result && !w.error && (fresh_created&(1u<<dispositions[i])));close_handle(w.result);
            }
            CHECK(!np_cancel_name(vfs.network,who,"\\\\server\\laser",0));
        } else if(!strcmp(argv[1],"times")) {
            /* fx-bc-nw4: SetFileTime through the open handle (the server's
             * FID), GetFileTime from the stored fields, SetFileAttributes
             * alone, DOS 5701h on a read-only legacy handle (by name) and
             * masked path times. Before: W32_F_TIMES returned 19, 5701h at
             * close failed, attributes rewrote the write time. */
            uint16_t d,t;struct ciuki_w32_file_info fi={0};
            CHECK(clock_utc_fat(946684800,&d,&t));fi.create_date=d;fi.create_time=t;fi.create_tenths=112;
            CHECK(clock_utc_fat(946771200,&d,&t));fi.access_date=d;
            CHECK(clock_utc_fat(946782246,&d,&t));fi.write_date=d;fi.write_time=t;
            struct ciuki_w32_file_args w=open_request("Z:\\file",0xc0000000u,7,3);CHECK(!w.error);uint32_t h=w.result;
            CHECK(!ua_write(client->memory,USER2,&fi,sizeof(fi)));
            w=(struct ciuki_w32_file_args){.action=W32_F_TIMES,.handle=h,.buffer=USER2,.bytes=sizeof(fi),.flags=7};
            CHECK(!w32_file_call(client_thread,&w)&&!w.error);
            CHECK(meta_calls==1&&meta_by_fid&&meta_info.set==(NP_SET_CREATED|NP_SET_ACCESSED|NP_SET_MODIFIED)&&!strcmp(meta_path,"\\file"));
            CHECK(meta_info.created==946684801&&meta_info.created_ms==120&&meta_info.accessed==946771200&&meta_info.modified==946782246);
            w=(struct ciuki_w32_file_args){.action=W32_F_STAT,.handle=h,.buffer=USER2,.bytes=sizeof(fi)};
            CHECK(!w32_file_call(client_thread,&w)&&!w.error);
            struct ciuki_w32_file_info got;CHECK(!ua_read(client->memory,&got,USER2,sizeof(got)));
            CHECK(got.create_date==fi.create_date&&got.create_time==fi.create_time&&got.create_tenths==112);
            CHECK(got.access_date==fi.access_date&&got.write_date==fi.write_date&&got.write_time==fi.write_time);
            w=(struct ciuki_w32_file_args){.action=W32_F_TIMES,.handle=h,.buffer=USER2,.bytes=sizeof(fi),.flags=2};
            fi.access_date=0;CHECK(!ua_write(client->memory,USER2,&fi,sizeof(fi)));
            CHECK(!w32_file_call(client_thread,&w)&&w.error&&meta_calls==1); /* no valid date: nothing sent */
            close_handle(h);
            put_path(USER,"Z:\\file");w=(struct ciuki_w32_file_args){.action=W32_F_ATTR,.path=USER,.flags=1};
            CHECK(!w32_file_call(client_thread,&w)&&!w.error);
            CHECK(meta_calls==2&&!meta_by_fid&&meta_info.set==NP_SET_ATTRIBUTES&&meta_info.attributes==1);
            struct vfs_table *table=calloc(1,sizeof(*table));CHECK(table);CHECK(!vfs_table_init_subject(&vfs,table,2,client->subject));
            int legacy=vfs_open(table,"Z:\\file",VFS_READ,VFS_DENY_NONE,0);CHECK(legacy>=0);
            CHECK(!vfs_handle_times(table,legacy,fi.write_date,fi.write_time));
            CHECK(meta_calls==3&&!meta_by_fid&&meta_info.set==NP_SET_MODIFIED&&meta_info.modified==946782246&&!strcmp(meta_path,"\\file"));
            struct fat_times ft={.create_date=fi.create_date,.create_time=fi.create_time,.create_tenths=7};
            CHECK(!vfs_handle_set_times(table,legacy,&ft,VFS_TIME_CREATE)&&meta_info.set==NP_SET_CREATED&&meta_info.created==946684800&&meta_info.created_ms==70);
            struct fat_entry fe;CHECK(!vfs_handle_stat(table,legacy,&fe,0)&&fe.times.create_date==fi.create_date&&fe.times.create_tenths==7);
            CHECK(!vfs_close(table,legacy));
            legacy=vfs_open(table,"Z:\\file",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0);CHECK(legacy>=0);
            CHECK(meta_calls==4);CHECK(!vfs_handle_times(table,legacy,fi.write_date,fi.write_time)&&meta_by_fid&&meta_calls==5);
            CHECK(!vfs_close(table,legacy));
            ft=(struct fat_times){.access_date=got.access_date};
            CHECK(!vfs_set_times(table,"Z:\\file",&ft,VFS_TIME_ACCESS)&&meta_calls==6&&meta_info.set==NP_SET_ACCESSED);
            CHECK(!vfs_attrib(table,"Z:\\file",0x20)&&meta_calls==7&&meta_info.set==NP_SET_ATTRIBUTES&&meta_info.attributes==0x20);
            vfs_table_destroy(table);free(table);
            puts("PASS fx-bc-nw4 times: SetFileTime by FID, GetFileTime, SetFileAttributes alone, DOS 5701h/creation by name on a read-only handle, masked path times");
        } else if(!strcmp(argv[1],"mapped")) {
            /* fx-bc-nw4: network reads and writes flush mapped pages first and
             * update resident ones after; Z:\file and its UNC are one file. */
            int fd=file_open(client,"/mnt/z/file",O_RDWR,0);CHECK(fd>=0);struct file_description *fdd=file_fd(client,fd);
            size_t done=0;char b[4]={0};
            vfs_lock(&vfs,0);CHECK(!file_io_locked(fdd,"abc",3,true,true,2,&done)&&done==3);vfs_unlock(&vfs);
            CHECK(sync_calls==1&&synced==fdd->node&&changed_calls==1&&changed_at==2&&changed_bytes==3);
            int64_t pos;CHECK(!locked_seek(fdd,1,SEEK_SET,&pos));
            vfs_lock(&vfs,0);CHECK(!file_io_locked(fdd,"Z",1,true,false,0,&done)&&done==1);vfs_unlock(&vfs);
            CHECK(sync_calls==2&&changed_calls==2&&changed_at==1&&changed_bytes==1);
            vfs_lock(&vfs,0);CHECK(!file_io_locked(fdd,b,3,false,true,0,&done)&&done==3);vfs_unlock(&vfs);
            CHECK(sync_calls==3&&changed_calls==2);
            int unc=file_open(client,"//server/share/file",O_RDONLY,0);CHECK(unc>=0);
            int other=file_open(client,"//server/share/otherfile",O_RDONLY,0);CHECK(other>=0);
            CHECK(file_fd(client,unc)->node!=fdd->node&&px_network_same_file(fdd->node,file_fd(client,unc)->node));
            CHECK(!px_network_same_file(fdd->node,file_fd(client,other)->node));
            CHECK(!file_close(client,fd)&&!file_close(client,unc)&&!file_close(client,other));
            puts("PASS fx-bc-nw4 mapped coherence: network I/O syncs and updates mapped pages; aliases are one remote file");
        } else if(!strcmp(argv[1],"drives")) {
            struct ciuki_w32_disk_info disk;
            /* fx-bc-nw3: GetDiskFreeSpace(Ex)/GetVolumeInformation ask the server. */
            CHECK(!disk_request("Z:\\",&disk));CHECK(disk.type==4&&(disk.drives&(1u<<25)));
            CHECK(disk.total_low==100u<<20&&!disk.total_high&&disk.free_low==50u<<20&&disk.cluster_bytes==4096&&disk.sector_bytes==512);
            CHECK(!strcmp(disk.filesystem,"NTFS")&&!strcmp(disk.label,"Data")&&disk.serial==0xc1u&&disk.max_component==255);
            share_volume_supported=false;CHECK(disk_request("Z:\\",&disk)==50&&disk.type==4);share_volume_supported=true;
            CHECK(!np_drive_mask(vfs.network,(struct np_identity){1001,6}));
            CHECK(!np_drive_mask(vfs.network,(struct np_identity){1000,0}));
            CHECK(!disk_request("\\\\server\\share\\",&disk)&&disk.type==4&&disk.free_low==50u<<20);
            CHECK(!np_disconnect(vfs.network,who,'Z',0));
            CHECK(disk_request("Z:\\",&disk)==15&&!(disk.drives&(1u<<25)));
        } else CHECK(0);
        all_closed();stop_collect(client);vfs_destroy(&vfs);CHECK(!pages_used&&heap_blocks==1);free(ram);
        printf("PASS fix regression %s\n",argv[1]);return 0;
    }
    int fd=file_open(client,"/mnt/z/file",O_RDWR,0);CHECK(fd>=0);
    struct file_description *d=file_fd(client,fd);CHECK(d && d->node->network);
    char b[8]={0};size_t done=0;vfs_lock(&vfs,0);CHECK(!file_io_locked(d,b,5,false,false,0,&done));vfs_unlock(&vfs);
    CHECK(done==5 && !strcmp(b,"hello"));
    int64_t pos;CHECK(!locked_seek(d,0,SEEK_SET,&pos));
    vfs_lock(&vfs,0);CHECK(!file_io_locked(d,"world",5,true,false,0,&done));vfs_unlock(&vfs);CHECK(done==5 && !memcmp(remote_bytes,"world",5));
    CHECK(!locked_truncate(d,3) && !locked_sync(d));
    struct ciuki_stat st;CHECK(!locked_stat(d->node,&st) && st.st_size==3);
    CHECK(np_disconnect(vfs.network,who,'Z',0)==-EBUSY);
    CHECK(!file_close(client,fd));
    fd=file_open(client,"//server/share/file",O_RDONLY,0);CHECK(fd>=0);CHECK(!file_close(client,fd));
    fd=file_open(client,"/mnt/z",O_DIRECTORY,0);CHECK(fd>=0);struct ciuki_dirent ent;
    CHECK(locked_dents(file_fd(client,fd),&ent)==sizeof(ent) && !strcmp(ent.d_name,"file"));
    CHECK(!locked_dents(file_fd(client,fd),&ent));CHECK(!file_close(client,fd));
    vfs_lock(&vfs,0);CHECK(!px_mkdir_as_locked(space,client->cwd,"/mnt/z/dir",0777,client->subject));
    CHECK(!px_rename_as_locked(space,client->cwd,"/mnt/z/file","//server/share/new",client->subject));
    CHECK(!px_remove_as_locked(space,client->cwd,"/mnt/z/file",false,client->subject));vfs_unlock(&vfs);CHECK(remote_mutations==3);
    struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init_subject(&vfs,t,2,client->subject));
    int h=vfs_open(t,"Z:\\file",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0);CHECK(h>=0);
    memset(b,0,sizeof(b));CHECK(!vfs_read(t,h,b,3,&done) && done==3 && !strcmp(b,"wor"));
    CHECK(!vfs_seek(t,h,0,VFS_SEEK_SET,(uint64_t *)&pos));CHECK(!vfs_write(t,h,"abc",3,&done) && done==3);
    CHECK(!vfs_truncate(t,h,2) && !vfs_commit(t,h));struct fat_entry fe;CHECK(!vfs_handle_stat(t,h,&fe,0) && fe.size==2);
    CHECK(!vfs_lock_range(t,h,0,1,false) && !vfs_lock_range(t,h,0,1,true));
    CHECK(!vfs_close(t,h));CHECK(!vfs_stat(t,"\\\\server\\share\\file",&fe));
    struct vfs_find find;CHECK(!vfs_find_first(t,"Z:\\*",0,&find,&fe) && !strcmp(fe.name,"file"));
    CHECK(vfs_find_next(t,&find,&fe)==-FS_ENOENT);
    CHECK(!vfs_mkdir(t,"Z:\\dir",0) && !vfs_rename(t,"Z:\\file","Z:\\new") && !vfs_delete(t,"Z:\\file"));
    test_dos_redirector(t);
    test_unified_redirector(t);
    struct ciuki_w32_file_args w=open_request("\\\\server\\share\\file",0xc0000000u,7,3);CHECK(!w.error);
    uint32_t handle=w.result;
    w=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=handle,.buffer=USER2,.bytes=2};CHECK(!w32_file_call(client_thread,&w) && !w.error && w.result==2);
    w=(struct ciuki_w32_file_args){.action=W32_F_FLUSH,.handle=handle};CHECK(!w32_file_call(client_thread,&w) && !w.error);
    close_handle(handle);put_path(USER,"Z:\\file");
    w=(struct ciuki_w32_file_args){.action=W32_F_STAT,.path=USER,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)};
    CHECK(!w32_file_call(client_thread,&w) && !w.error);
    CHECK(!path_request("\\\\server\\share\\dir",W32_F_MKDIR));
    puts("PASS production Win32 UNC CreateFile, ReadFile, FlushFileBuffers, mapped stat and UNC mkdir over the same provider");
    fd=file_open(client,"/mnt/z/file",O_RDONLY,0);CHECK(fd>=0);d=file_fd(client,fd);
    h=vfs_open(t,"Z:\\file",VFS_READ,VFS_DENY_NONE,0);CHECK(h>=0);
    CHECK(!np_disconnect(vfs.network,who,'Z',NP_FORCE));CHECK(locked_seek(d,0,SEEK_SET,&pos)==-ENOTCONN);
    CHECK(vfs_seek(t,h,0,VFS_SEEK_SET,(uint64_t *)&pos)==-ENOTCONN);CHECK(!vfs_close(t,h));
    vfs_lock(&vfs,0);CHECK(file_description_authorize_locked(d,POLICY_READ)==-ENOTCONN);vfs_unlock(&vfs);
    CHECK(!file_close(client,fd));CHECK(!np_map(vfs.network,who,&map,""));
    vfs_table_destroy(t);free(t);CHECK(!np_disconnect(vfs.network,who,'Z',0));CHECK(remote_opened==remote_closed+5);CHECK((shares_seen&1u) && (shares_seen&(1u<<3)) && (shares_seen&(1u<<7)));
    all_closed();stop_collect(client);vfs_destroy(&vfs);CHECK(!pages_used && heap_blocks==1);free(ram);
    puts("PASS shared network native descriptors, UNC, listing, mutations and legacy VFS calldowns; no namespace lock in provider");return 0;
}
