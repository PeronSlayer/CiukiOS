/* Authored ISO -> real FAT backing -> optical VFS -> native/Win32/devctl.
 * No guest execution. SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS 1
#define ISO_PRODUCTION_LIFECYCLE 1
#include "../win32/kernel32_files.c"
#include "../../../src/kernel/drivers/isomount.h"
#include "../../../src/kernel/fs/owner.h"
/* No OWNER locators are installed on this removable-policy fixture. */
int owner_label(const struct owner_store *s,uint64_t locator,struct owner_record *out)
{ (void)s;(void)locator;(void)out;return -EIO; }

#include <ciuki/ata.h>
#include "../../../src/kernel/fs/network_provider.h"
/* mount.c is linked for its real shutdown/reservation engines; /dev/media
 * still gets this fixture's storage through its hardware boundary. */
struct storage *__wrap_storage_get(void) { return &media_observation; }
void klog(const char *fmt,...) { (void)fmt; }
static bool fail_poller;
static struct task *poller;
static void (*poller_fn)(void *);
static void *poller_arg;
struct task *__real_task_create_kernel(const char *,void (*)(void *),void *,enum task_prio);
struct task *__wrap_task_create_kernel(const char *name,void (*fn)(void *),void *arg,enum task_prio prio)
{
    CHECK(!strcmp(name,"optical-media") && prio==P_DEVICE);
    if (fail_poller) return 0;
    poller_fn=fn; poller_arg=arg;
    poller=__real_task_create_kernel(name,fn,arg,prio); return poller;
}
uint64_t deadline_after_ms(uint32_t ms) { return fs_now_ms()+ms; }
static unsigned physical_checks,physical_ejects;
int atapi_poll_ready(struct ata_device *d) { CHECK(d); physical_checks++; return 0; }
int atapi_ready(struct ata_device *d) { CHECK(d); physical_checks++; return 0; }
int atapi_eject(struct ata_device *d) { CHECK(d); physical_ejects++; return 0; }
static unsigned request_copies;
static bool mutate_request;
static int blockers_fd;
static bool interleave_blockers;
int image_copy_from_user(void *out,uint32_t address,uint32_t bytes)
{
    int e=copy_from_user(out,address,bytes); request_copies++;
    if (!e && interleave_blockers && bytes==sizeof(struct ciuki_media_blockers)) {
        /* Preempt the first call immediately after its input copy. The
         * nested call has a different drive AND generation. */
        interleave_blockers=false;
        struct ciuki_media_blockers second={.version=CIUKI_MEDIA_VERSION,
            .size=sizeof(second),.drive=24,.generation=456};
        CHECK(!ua_write(client->memory,USER+4096,&second,sizeof(second)));
        CHECK(!media_devctl(client,blockers_fd,MEDIA_GET_BLOCKERS,USER+4096,sizeof(second)));
        CHECK(!ua_read(client->memory,&second,USER+4096,sizeof(second)));
        CHECK(second.drive==24 && second.generation==456);
    }
    if (!e && mutate_request) {
        struct ciuki_media_remove physical={CIUKI_MEDIA_VERSION,sizeof(physical),4,123};
        CHECK(!ua_write(client->memory,address,&physical,sizeof(physical)));
        mutate_request=false;
    }
    return e;
}
static int sweep_devctl(int fd,uint32_t op,void *out,uint32_t bytes)
{
    CHECK(!ua_write(client->memory,USER,out,bytes));
    int e=media_devctl(client,fd,op,USER,bytes);
    if (!e) CHECK(!ua_read(client->memory,out,USER,bytes));
    return e;
}
#define ciuki_devctl sweep_devctl
#include "desktop_volume_sweep.h"
#undef ciuki_devctl
static int net_accepts(const char *p) { return p[0]=='\\' && p[1]=='\\'; }
static int net_connect(void *ctx,const struct np_mapping *m,const char *password,void **out)
{ (void)m; (void)password; *out=ctx; return 0; }
static void net_disconnect(void *ctx) { (void)ctx; }
static int net_stat(void *ctx,const char *path,struct np_info *out)
{ (void)ctx; *out=(struct np_info){.attributes=path[1] ? 0 : 16,.size=19}; return 0; }
static int net_list(void *ctx,const char *p,np_emit emit,void *arg)
{ (void)ctx; (void)p; (void)emit; (void)arg; return 0; }
static int net_open(void *ctx,const char *p,unsigned flags,uint32_t *id,struct np_info *out)
{ (void)flags; *id=1; return net_stat(ctx,p,out); }
static int net_close(void *ctx,uint32_t id) { (void)ctx; CHECK(id==1); return 0; }
static int net_io(void *ctx,uint32_t id,uint64_t pos,void *out,unsigned n,bool write)
{ (void)ctx; (void)pos; CHECK(id==1 && !write); memset(out,'x',n); return (int)n; }
static int net_truncate(void *ctx,uint32_t id,uint64_t n) { (void)ctx; (void)id; (void)n; return -EOPNOTSUPP; }
static int net_mutate(void *ctx,unsigned op,const char *a,const char *b,const struct np_info *out)
{ (void)ctx; (void)op; (void)a; (void)b; (void)out; return -EOPNOTSUPP; }
static int net_lock(void *ctx,uint32_t id,uint64_t pos,uint64_t n,bool exclusive,bool unlock)
{ (void)ctx; (void)id; (void)pos; (void)n; (void)exclusive; (void)unlock; return 0; }
static const struct np_ops net_ops={.name="fixture",.accepts=net_accepts,.connect=net_connect,
    .disconnect=net_disconnect,.stat=net_stat,.list=net_list,.open=net_open,.close=net_close,.io=net_io,
    .flush=net_close,.truncate=net_truncate,.mutate=net_mutate,.lock=net_lock};
static uint32_t net_occupied(void *ctx)
{
    struct vfs *v=ctx; uint32_t mask=0; vfs_lock(v,0);
    for (unsigned d=0;d<26;d++) if (vfs_letter_taken(v,d)) mask|=1u<<d;
    vfs_unlock(v); return mask;
}
static bool map_race,map_after_slot;
static unsigned revalidation_reads;
static const struct np_identity net_who={1001,99};
static const struct np_mapping net_mapping={.letter='D',.target="\\\\server\\share"};
uint32_t __real_np_mapped_drive_mask(struct np_router *);
uint32_t __wrap_np_mapped_drive_mask(struct np_router *r)
{
    uint32_t mask=__real_np_mapped_drive_mask(r);
    if (map_race) { map_race=false; CHECK(!np_map(r,net_who,&net_mapping,"")); }
    return mask;
}
int __real_np_with_mapped_drive_mask(struct np_router *,int (*)(void *,uint32_t),void *);
static int (*publish_slot)(void *,uint32_t);
static void *publish_arg;
static int checked_publish_slot(void *arg,uint32_t mask)
{
    struct np_router *r=arg;
    CHECK(!fs_lock_try_take(&r->lock)); /* FS_HOST mutexes expose no owner token. */
    int e=publish_slot(publish_arg,mask);
    /* Router is still locked: check the mapping's occupied-device view
     * exactly where publication and final validation are serialized. */
    CHECK(!(net_occupied(&media_observation.vfs)&(1u<<3)));
    return e;
}
int __wrap_np_with_mapped_drive_mask(struct np_router *r,int (*publish)(void *,uint32_t),void *arg)
{
    /* D was mapped after the stale first snapshot. Read it DURING final
     * revalidation, before the allocator can repair a conflicting slot. */
    struct np_info info;
    CHECK(!np_stat(r,net_who,"D:/file",&info) && info.size==19);
    int handle=np_open(r,net_who,"D:/file",0,&info); CHECK(handle>=0);
    char bytes[4]={0};
    CHECK(np_io(r,net_who,handle,0,bytes,3,false)==3 && !strcmp(bytes,"xxx"));
    CHECK(!np_close(r,net_who,handle)); revalidation_reads++;
    publish_slot=publish; publish_arg=arg;
    int e=__real_np_with_mapped_drive_mask(r,checked_publish_slot,r);
    if (!e && map_after_slot) {
        struct np_mapping later=net_mapping; later.letter='E';
        CHECK(np_map(r,net_who,&later,"")==-EEXIST); map_after_slot=false;
    }
    return e;
}
static int image_call(int fd,uint32_t op,struct ciuki_media_image *r)
{
    CHECK(!ua_write(client->memory,USER,r,sizeof(*r)));
    int e=media_devctl(client,fd,op,USER,sizeof(*r));
    if (!e) CHECK(!ua_read(client->memory,r,USER,sizeof(*r)));
    return e;
}
static struct ciuki_media_image request(const char *path)
{
    struct ciuki_media_image r={.version=1,.size=sizeof(r)};
    if (path) snprintf(r.path,sizeof(r.path),"%s",path);
    return r;
}
static void source_writable(void)
{
    client->subject->credential.group_count=2;
    client->subject->credential.groups[1]=CIUKI_GID_ADMINISTRATORS;
    struct ciuki_w32_file_args a=open_request("C:\\disc.iso",0x40000000u,7,3);
    CHECK(!a.error); close_handle(a.result);
    client->subject->credential.group_count=1;
}
static void put_source(struct vfs_table *t,const char *path,const char *source,unsigned cut)
{
    FILE *f=fopen(source,"rb"); CHECK(f);
    int h=vfs_open(t,path,VFS_READ|VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0); CHECK(h>=0);
    uint8_t bytes[4096]; size_t n,done; unsigned written=0;
    while ((n=fread(bytes,1,sizeof(bytes),f))) {
        if (cut && written+n>cut) n=cut-written;
        CHECK(!vfs_write(t,h,bytes,n,&done) && done==n); written+=(unsigned)n;
        if (cut && written==cut) break;
    }
    CHECK(!ferror(f)); fclose(f); CHECK(!vfs_close(t,h));
}
static void media_snapshot(int fd,struct ciuki_media_state *state)
{
    *state=(struct ciuki_media_state){.version=CIUKI_MEDIA_VERSION,.size=sizeof(*state)};
    CHECK(!ua_write(client->memory,USER,state,sizeof(*state)));
    CHECK(!media_devctl(client,fd,MEDIA_GET_STATE,USER,sizeof(*state)));
    CHECK(!ua_read(client->memory,state,USER,sizeof(*state)));
}
static int eject_call(int fd,unsigned drive,uint32_t generation)
{
    struct ciuki_media_remove r={CIUKI_MEDIA_VERSION,sizeof(r),drive,generation};
    CHECK(!ua_write(client->memory,USER,&r,sizeof(r)));
    return media_devctl(client,fd,MEDIA_SAFE_REMOVE,USER,sizeof(r));
}
static int physical_read(struct blkdev *dev,uint64_t lba,uint32_t count,void *out)
{
    FILE *f=dev->ctx; CHECK(!blkdev_range(dev,lba,count));
    return fseeko(f,(off_t)(lba*2048u),SEEK_SET) || fread(out,2048,count,f)!=count ? -FS_EIO : 0;
}
static struct ata_device physical;
static struct ata_channel physical_channel;
static void physical_coexist(struct storage *s,const char *iso,int fd)
{
    FILE *f=fopen(iso,"rb"); CHECK(f && !fseeko(f,0,SEEK_END));
    physical=(struct ata_device){.channel=&physical_channel,.identified=true,.atapi=true,.packet_type=5,.packet_bytes=12,
        .media=ATAPI_READY,.block={.read=physical_read,.ctx=f,.capacity=(uint64_t)ftello(f)/2048u,.sector_size=2048,.media_generation=7}};
    CHECK(!optical_bind(s,0,&physical)); s->next_drive=25; optical_service(s,fs_now_ms());
    CHECK(s->optical_bindings[0].drive==25 && s->vfs.ro_volumes[25]==&s->optical[0]);
    struct blkdev second={.media_generation=456};
    s->optical[1].dev=&second; s->vfs.ro_volumes[24]=&s->optical[1];
    struct ciuki_media_blockers blockers={.version=CIUKI_MEDIA_VERSION,
        .size=sizeof(blockers),.drive=25,.generation=physical.block.media_generation};
    blockers_fd=fd; interleave_blockers=true; request_copies=0;
    CHECK(!sweep_devctl(fd,MEDIA_GET_BLOCKERS,&blockers,sizeof(blockers)));
    CHECK(!interleave_blockers && request_copies==2 && blockers.drive==25 &&
        blockers.generation==physical.block.media_generation);
    s->vfs.ro_volumes[24]=0; s->optical[1].dev=0;
    puts("PASS isomount: interleaved blockers calls retain independent complete request snapshots");
    struct ciuki_media_image r=request("C:/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r) && r.drive==3);
    struct ciuki_media_volume snapshots[2][26]={0};
    CHECK(desktop_volume_sweep(fd,snapshots[0]));
    struct ciuki_credential owner=client->subject->credential;
    client->subject->credential=security_sessions[1].credential; client->subject->session=&security_sessions[1];
    CHECK(desktop_volume_sweep(fd,snapshots[1]));
    CHECK(!memcmp(snapshots[0],snapshots[1],sizeof(snapshots[0])) && snapshots[0][3].flags==CIUKI_MEDIA_OPTICAL && snapshots[0][25].flags==CIUKI_MEDIA_OPTICAL);
    const char *path=getenv("CIUKI_TEST_MEDIA_SNAPSHOT");
    if (path) { FILE *out=fopen(path,"wb"); CHECK(out && fwrite(snapshots,sizeof(snapshots),1,out)==1 && !fclose(out)); }
    client->subject->credential=owner; client->subject->session=&security_sessions[0];
    CHECK(!eject_call(fd,3,r.generation) && s->vfs.ro_volumes[25]);
    puts("PASS isomount: production physical binding/service coexists with virtual D, two-session desktop sweep includes both and absent letters");
}
static struct {
    struct vfs *v;
    struct fs_ro_volume *source;
    uintptr_t owner[2],token[2];
    uint8_t mode[2];
    uint64_t sequence[2];
    struct vfs_hold_info hold[2];
    unsigned checks,reads,expires;
} guard_probe;
static void guard_preserved(void)
{
    struct vfs *v=guard_probe.v;
    CHECK(v && !v->active && (v->mutating&0x18u)==0x18u && !(v->reserved&0x18u));
    for (unsigned i=0;i<2;i++) {
        unsigned d=i+3;
        CHECK(v->io_owner[d]==guard_probe.owner[i] && v->io_mode[d]==guard_probe.mode[i] &&
            v->io_sequence[d]==guard_probe.sequence[i] && v->hold_token[d]==guard_probe.token[i]);
        CHECK(!memcmp(&v->holds[d],&guard_probe.hold[i],sizeof(v->holds[d])));
    }
}
int __real_fs_ro_check(struct fs_ro_volume *);
int __wrap_fs_ro_check(struct fs_ro_volume *ro)
{
    bool probe=guard_probe.v && ro==guard_probe.source;
    if (probe) { guard_preserved(); guard_probe.checks++; }
    int e=__real_fs_ro_check(ro);
    if (probe) guard_preserved();
    return e;
}
int __real_fs_ro_read(struct fs_ro_volume *,uint64_t,uint64_t,void *,size_t,size_t *);
int __wrap_fs_ro_read(struct fs_ro_volume *ro,uint64_t id,uint64_t offset,void *out,size_t bytes,size_t *done)
{
    bool probe=guard_probe.v && ro==guard_probe.source;
    if (probe) { guard_preserved(); guard_probe.reads++; }
    int e=__real_fs_ro_read(ro,id,offset,out,bytes,done);
    if (probe) guard_preserved();
    return e;
}
void __real_fs_ro_unmount(struct fs_ro_volume *);
void __wrap_fs_ro_unmount(struct fs_ro_volume *ro)
{
    bool probe=guard_probe.v && ro==guard_probe.source;
    if (probe) { guard_preserved(); guard_probe.expires++; }
    __real_fs_ro_unmount(ro);
    if (probe) guard_preserved();
}
static struct vfs_io_state guard_window_begin(struct vfs *v,struct fs_ro_volume *source)
{
    struct vfs_io_state state=vfs_io_begin_mode_locked(v,VFS_WINDOW_FREE);
    guard_probe.v=v; guard_probe.source=source;
    guard_probe.checks=guard_probe.reads=guard_probe.expires=0;
    for (unsigned i=0;i<2;i++) {
        unsigned d=i+3;
        /* Distinct sequence sentinels detect temporary clearing, even on
         * RO volumes whose ordinary mutation sequence is zero. */
        v->io_sequence[d]=0x12340000u+d;
        guard_probe.owner[i]=v->io_owner[d]; guard_probe.mode[i]=v->io_mode[d];
        guard_probe.sequence[i]=v->io_sequence[d]; guard_probe.token[i]=v->hold_token[d];
        guard_probe.hold[i]=v->holds[d];
        CHECK(guard_probe.owner[i]==fs_task_token() && guard_probe.mode[i]==VFS_WINDOW_FREE &&
            guard_probe.token[i]==fs_task_token());
    }
    guard_preserved(); return state;
}
static void guard_window_end(struct vfs *v,struct vfs_io_state state)
{
    guard_preserved(); guard_probe.v=0;
    vfs_io_end_locked(v,state);
    CHECK(v->active==0x18u && !v->io_owner[3] && !v->io_owner[4]);
    for (unsigned i=0;i<2;i++) {
        unsigned d=i+3;
        CHECK(v->hold_token[d]==guard_probe.token[i] && v->io_sequence[d]==guard_probe.sequence[i]);
        CHECK(!memcmp(&v->holds[d],&guard_probe.hold[i],sizeof(v->holds[d])));
    }
}
static void cross_volume_source(struct storage *s,int fd,struct vfs_table *table,
                                const char *path,const char *iso,bool exfat)
{
    struct fake backing; CHECK(!fake_open(&backing,path));
    struct fs_ro_volume ro;
    if (!exfat) { backing.dev.write=0; backing.dev.flush=0; }
    CHECK(!fs_ro_mount(&ro,exfat ? &exfat_ops : &ntfs_ops,&s->cache,&backing.dev,0,backing.dev.capacity));
    if (exfat) {
        struct fs_ro_node root,file; CHECK(!ro.ops->root(&ro,&root));
        CHECK(!fs_ro_create(&ro,root.id,"disc.iso",0x20,false,&file));
        FILE *input=fopen(iso,"rb"); CHECK(input);
        uint8_t bytes[4096]; size_t n,done; uint64_t position=0;
        while ((n=fread(bytes,1,sizeof(bytes),input))) {
            CHECK(!fs_ro_write(&ro,file.id,position,bytes,n,&done) && done==n); position+=done;
        }
        CHECK(!ferror(input)); fclose(input); CHECK(!fs_ro_sync(&ro)); fs_ro_unmount(&ro);
        backing.dev.write=0; backing.dev.flush=0;
        CHECK(!fs_ro_mount(&ro,&exfat_ops,&s->cache,&backing.dev,0,backing.dev.capacity));
    }
    CHECK(!ro.writable); CHECK(!vfs_attach_ro(&s->vfs,4,&ro));
    struct policy_volume policy;
    CHECK(!policy_init(&policy,4,1,false,true,true,0) && !policy_rule_add(&policy,"/disc.iso",POLICY_DENY));
    vfs_lock(&s->vfs,0); CHECK(!policy_bind_locked(&s->vfs,4,&policy)); vfs_unlock(&s->vfs);
    struct ciuki_media_image denied=request("/mnt/e/disc.iso"); CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&denied)==-EACCES);
    denied=request("E:/disc.iso"); CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&denied)==-EACCES);
    vfs_lock(&s->vfs,0); policy_unbind_locked(&s->vfs,4); vfs_unlock(&s->vfs);
    struct ciuki_media_image r=request("/mnt/e/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r) && r.drive==3);
    struct ciuki_media_image alias=request("E:/DISC.ISO"); CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&alias)==-EBUSY);
    struct fat_entry file;
    int handle=vfs_open(table,"D:/HELLO.TXT",VFS_READ,VFS_DENY_NONE,0); CHECK(handle>=0);
    CHECK(!vfs_handle_stat(table,handle,&file,0)); CHECK(!vfs_close(table,handle));
    uint32_t mask=(1u<<3)|(1u<<4);
    vfs_lock(&s->vfs,mask);
    struct vfs_io_state state=guard_window_begin(&s->vfs,&ro);
    vfs_lock(&s->vfs,0);
    CHECK(!vfs_ro_check_locked(&s->vfs,3));
    vfs_unlock(&s->vfs); CHECK(guard_probe.checks); guard_window_end(&s->vfs,state);
    char hello[32]={0}; size_t done=0;
    state=guard_window_begin(&s->vfs,&ro);
    CHECK(!fs_ro_read(s->vfs.ro_volumes[3],file.identity,0,hello,18,&done) && done==18);
    CHECK(!strcmp(hello,"hello mounted ISO\n"));
    CHECK(guard_probe.checks && guard_probe.reads); guard_window_end(&s->vfs,state);
    vfs_unlock(&s->vfs);
    CHECK(!eject_call(fd,3,r.generation));
    r=request("E:/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r));
    CHECK(!vfs_stat(table,"D:/HELLO.TXT",&file));
    /* Invalidate the source during a cross-volume check: nested expiry
     * must retain the caller's guards as well as avoiding the read panic. */
    backing.dev.media_generation++;
    vfs_lock(&s->vfs,mask); state=guard_window_begin(&s->vfs,&ro);
    vfs_lock(&s->vfs,0); CHECK(vfs_ro_check_locked(&s->vfs,3)==-FS_EIO); vfs_unlock(&s->vfs);
    CHECK(guard_probe.checks && guard_probe.expires); guard_window_end(&s->vfs,state); vfs_unlock(&s->vfs);
    optical_service(s,fs_now_ms()); CHECK(!vfs_letter_taken(&s->vfs,3));
    CHECK(!vfs_drive_present(&s->vfs,4)); fake_close(&backing);
    printf("PASS isomount %s source: /mnt/e and E aliases, borrowed readiness/read/expiry, outer guards preserved\n",exfat ? "exFAT" : "NTFS");
}
int main(int argc,char **argv)
{
    CHECK(argc==5);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram);
    controller.state=T_RUNNING; g_current=&controller; proc_init();
    struct storage *s=__wrap_storage_get();
    CHECK(!fake_open(&disk[0],argv[1])); disk[0].undo_enabled=true;
    CHECK(!cache_init(&s->cache,128*1024)); vfs_init(&s->vfs); s->ready=true;
    CHECK(!fat_mount(&volumes[0],&s->cache,&disk[0].dev,0,disk[0].dev.capacity,true));
    CHECK(!vfs_attach(&s->vfs,2,&volumes[0]));
    CHECK(!files_attach(&s->vfs,&space));
    client_thread=make_process(proc_supervisor(),&client);
    g_current=client_thread->task; g_current->state=T_RUNNING;
    static struct w32_process w32_state; client->w32=&w32_state;
    client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
    /* A real session record is needed for a session-owned backing subject.
     * The fixture supplies the already authenticated console credential. */
    security_sessions[0]=(struct security_session){.state=CIUKI_SECURITY_SESSION_ACTIVE,.refs=1,
        .credential={.version=1,.size=64,.uid=1000,.primary_gid=545,.group_count=1,.groups={545},
            .session_id=1,.flags=CIUKI_CRED_INTERACTIVE}};
    session_high_water=1;
    client->subject->credential=security_sessions[0].credential;
    client->subject->session=&security_sessions[0];
    struct vfs_table source; CHECK(!vfs_table_init(&s->vfs,&source,2));
    put_source(&source,"C:/disc.iso",argv[2],0);
    put_source(&source,"C:/truncated.iso",argv[2],17*2048);
    int bad=vfs_open(&source,"C:/bad.iso",VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(bad>=0);
    uint8_t zero[2048]={0}; size_t done;
    for (unsigned i=0;i<32;i++) CHECK(!vfs_write(&source,bad,zero,sizeof(zero),&done) && done==sizeof(zero));
    CHECK(!vfs_close(&source,bad));
    int fd=file_open(client,"/dev/media",O_RDONLY,0); CHECK(fd>=0);
    struct ciuki_media_image startup_request=request("C:/disc.iso");
    fail_poller=true; optical_start_service(s); CHECK(!s->optical_service_running);
    CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&startup_request)==-EAGAIN);
    fail_poller=false; optical_start_service(s);
    CHECK(s->optical_service_running && poller && poller->state==T_READY && poller_fn && poller_arg==s);
    optical_start_service(s); /* idempotent, one worker even without ATAPI */
    static struct policy_volume source_policy;
    CHECK(!policy_init(&source_policy,1,1,false,true,false,0));
    CHECK(!policy_rule_add(&source_policy,"/disc.iso",POLICY_DENY));
    vfs_lock(&s->vfs,0); CHECK(!policy_bind_locked(&s->vfs,2,&source_policy)); vfs_unlock(&s->vfs);
    struct ciuki_media_image denied=request("C:/disc.iso");
    CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&denied)==-EACCES && !vfs_letter_taken(&s->vfs,3));
    vfs_lock(&s->vfs,0); policy_unbind_locked(&s->vfs,2); vfs_unlock(&s->vfs);
    struct ciuki_media_state state; media_snapshot(fd,&state);
    CHECK(!media_poll_events(file_fd(client,fd)));
    struct ciuki_media_image r=request("C:/disc.iso");
    CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r) && r.drive==3 && r.generation && r.sectors);
    CHECK(!strcmp(r.label,"CIUKI_FIXTURE"));
    uint32_t first_generation=r.generation;
    CHECK(media_poll_events(file_fd(client,fd))==POLLIN);
    media_snapshot(fd,&state);
    CHECK(state.type[3]==CIUKI_MEDIA_OPTICAL && (state.removable_mask&(1u<<3)) && state.generation[3]==r.generation);
    struct ciuki_w32_disk_info info; CHECK(!disk_request("D:\\",&info));
    CHECK(info.type==5 && !strcmp(info.label,r.label) && !strcmp(info.filesystem,"CDFS"));
    CHECK(info.serial==fs_ro_volume_serial(s->vfs.ro_volumes[3]));
    CHECK(info.cluster_bytes==2048 && !info.free_low && info.total_low==r.sectors*2048u);
    struct ciuki_w32_file_args open=open_request("D:\\HELLO.TXT",0x80000000u,7,3); CHECK(!open.error);
    struct ciuki_w32_file_args read={.action=W32_F_READ,.handle=open.result,.buffer=USER2,.bytes=32};
    CHECK(!w32_file_call(client_thread,&read) && !read.error && read.result==18);
    char hello[32]={0}; CHECK(!ua_read(client->memory,hello,USER2,18) && !strcmp(hello,"hello mounted ISO\n"));
    CHECK(eject_call(fd,3,r.generation)==-EBUSY);
    close_handle(open.result);
    open=open_request("D:\\AUTORUN.INF",0x80000000u,7,3); CHECK(!open.error); close_handle(open.result);
    CHECK(open_request("C:\\disc.iso",0x40000000u,7,3).error==32);
    CHECK(move_request("C:\\bad.iso","D:\\new.iso")!=0);
    CHECK(path_request("C:\\disc.iso",W32_F_DELETE)==32);
    struct ciuki_media_image duplicate=request("C:/DISC.ISO");
    CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&duplicate)==-EBUSY);
    duplicate=request("/disc.iso"); CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&duplicate)==-EBUSY);
    CHECK(vfs_open(&source,"C:/disc.iso",VFS_WRITE,VFS_DENY_NONE,0)<0);
    struct ciuki_media_image listed=request(0); CHECK(!image_call(fd,MEDIA_IMAGE_LIST,&listed) && listed.drive==3);
    /* A second active session sees the same CD, but cannot eject it. */
    struct ciuki_credential mounting=client->subject->credential;
    security_sessions[1]=(struct security_session){.state=CIUKI_SECURITY_SESSION_ACTIVE,.refs=1,.credential=mounting};
    security_sessions[1].credential.uid=1001; security_sessions[1].credential.session_id=3;
    session_high_water=2; client->subject->credential=security_sessions[1].credential;
    client->subject->session=&security_sessions[1];
    CHECK(!disk_request("D:\\",&info) && info.type==5 && (info.drives&(1u<<3)));
    listed=request(0); CHECK(!image_call(fd,MEDIA_IMAGE_LIST,&listed) && listed.drive==3);
    media_snapshot(fd,&state); CHECK(state.type[3] && (state.removable_mask&(1u<<3)));
    CHECK(eject_call(fd,3,r.generation)==-EACCES);
    int other=file_open(client,"/mnt/d/HELLO.TXT",O_RDONLY,0); CHECK(other>=0); CHECK(!file_close(client,other));
    struct ciuki_media_volume volume={.version=CIUKI_MEDIA_VERSION,.size=sizeof(volume),.drive=3};
    request_copies=0; mutate_request=true;
    CHECK(!sweep_devctl(fd,MEDIA_GET_VOLUME,&volume,sizeof(volume)) && request_copies==1 && volume.drive==3 && volume.flags==CIUKI_MEDIA_OPTICAL);
    struct ciuki_media_volume sweep[26]={0}; CHECK(desktop_volume_sweep(fd,sweep));
    CHECK(sweep[3].flags==CIUKI_MEDIA_OPTICAL && !strcmp(sweep[3].label,r.label) && !sweep[25].flags);
    client->subject->credential=mounting; client->subject->session=&security_sessions[0];
    /* SSH may eject its own image, but never a physical drive. Mutate the
     * user buffer immediately after the first copy: only the snapshot runs. */
    client->subject->credential.flags=0;
    request_copies=0; mutate_request=true;
    CHECK(!eject_call(fd,3,r.generation) && request_copies==1 && !media_removals);
    CHECK(eject_call(fd,4,123)==-EPERM && !media_removals && !physical_ejects);
    client->subject->credential=mounting;
    r=request("C:/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r));
    /* The backing subject survives the mounting process's revocation. */
    client->subject->live=false; optical_service(s,fs_now_ms()); CHECK(s->vfs.ro_volumes[3]); client->subject->live=true;
    CHECK(!eject_call(fd,3,r.generation));
    CHECK(!vfs_letter_taken(&s->vfs,3));
    CHECK(!disk_request("C:\\",&info) && !(info.drives&(1u<<3)));
    source_writable();
    puts("PASS isomount: publication/AutoPlay wake, CD type/label/serial, Win32 reads, sharing violation 32, duplicate aliases, global two-session visibility, single request snapshot, process-independent lifetime, eject");
    struct np_router router; np_init(&router,(struct np_host){.ctx=&s->vfs,.occupied=net_occupied});
    CHECK(!np_register(&router,&net_ops,s)); s->vfs.network=&router;
    map_race=map_after_slot=true; r=request("C:/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r) && r.drive==4);
    CHECK(!map_after_slot && revalidation_reads==2 && np_mapped_drive_mask(&router)==(1u<<3));
    struct np_info net_info; CHECK(!np_stat(&router,net_who,"D:/file",&net_info) && net_info.size==19);
    int network_handle=np_open(&router,net_who,"D:/file",0,&net_info); CHECK(network_handle>=0);
    char network_bytes[4]={0}; CHECK(np_io(&router,net_who,network_handle,0,network_bytes,3,false)==3 && !strcmp(network_bytes,"xxx"));
    CHECK(!np_close(&router,net_who,network_handle));
    client->subject->credential.uid=1001; client->subject->credential.group_count=2;
    client->subject->credential.groups[1]=CIUKI_GID_ADMINISTRATORS;
    CHECK(!eject_call(fd,r.drive,r.generation)); client->subject->credential=mounting;
    CHECK(!np_disconnect(&router,net_who,'D',0)); s->vfs.network=0; np_destroy(&router);
    puts("PASS isomount: mapped D wins race, reads during both revalidations succeed, atomic router/namespace publication, E selected, admin eject");
    cross_volume_source(s,fd,&source,argv[3],argv[2],false);
    cross_volume_source(s,fd,&source,argv[4],argv[2],true);
    r=request("C:/truncated.iso"); CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&r)==-EINVAL && !vfs_letter_taken(&s->vfs,3));
    r=request("C:/bad.iso"); CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&r)==-EINVAL && !vfs_letter_taken(&s->vfs,3));
    CHECK(!vfs_delete(&source,"C:/truncated.iso"));
    for (unsigned d=3;d<26;d++) s->vfs.slot_type[d]=VFS_SLOT_OPTICAL;
    r=request("C:/disc.iso"); CHECK(image_call(fd,MEDIA_IMAGE_MOUNT,&r)==-ENOSPC);
    for (unsigned d=3;d<26;d++) s->vfs.slot_type[d]=0;
    source_writable();
    physical_coexist(s,argv[2],fd);
    r=request("C:/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r) && r.generation!=first_generation);
    CHECK(eject_call(fd,3,first_generation)==-EIO);
    open=open_request("D:\\HELLO.TXT",0x80000000u,7,3); CHECK(!open.error);
    security_sessions[0].state=CIUKI_SECURITY_SESSION_CLOSING;
    optical_service(s,fs_now_ms()); CHECK(!vfs_letter_taken(&s->vfs,3));
    security_sessions[0].state=CIUKI_SECURITY_SESSION_ACTIVE;
    read=(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=open.result,.buffer=USER2,.bytes=1};
    CHECK(!w32_file_call(client_thread,&read) && read.error);
    /* A remote mount is visible to the same user's console, survives its
     * command process, and closes when the SSH session goes away. */
    remote_sessions[0].state=CIUKI_SECURITY_SESSION_ACTIVE;
    remote_sessions[0].credential=security_sessions[0].credential;
    remote_sessions[0].credential.session_id=2; remote_sessions[0].credential.flags=0;
    struct security_subject remote={.credential=remote_sessions[0].credential,.refs=1,.live=true};
    struct ciuki_media_image ssh=request("C:/disc.iso");
    CHECK(!optical_image_mount(s,&remote,&ssh));
    CHECK(!w32_file_call(client_thread,&read) && read.error); /* old handle after slot/letter reuse */
    close_handle(open.result);
    remote.live=false; optical_service(s,fs_now_ms()); CHECK(s->vfs.ro_volumes[3]);
    CHECK(!disk_request("D:\\",&info) && info.type==5);
    remote_sessions[0].state=CIUKI_SECURITY_SESSION_CLOSING;
    optical_service(s,fs_now_ms()); CHECK(!vfs_letter_taken(&s->vfs,3));
    memset(&remote_sessions[0],0,sizeof(remote_sessions[0]));
    r=request("C:/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r));
    int blocker=vfs_open(&source,"C:/bad.iso",VFS_READ,VFS_DENY_NONE,0); CHECK(blocker>=0);
    CHECK(storage_shutdown(s)==-FS_EBUSY && !s->stopped && !s->images_stopping && !vfs_letter_taken(&s->vfs,3));
    CHECK(!vfs_close(&source,blocker));
    r=request("C:/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r));
    s->vfs.generation[2]++; /* backing mount was replaced, even with cached ISO names */
    struct fat_entry expired; CHECK(vfs_stat(&source,"D:/HELLO.TXT",&expired)==-FS_EIO);
    optical_service(s,fs_now_ms()); CHECK(!vfs_letter_taken(&s->vfs,3));
    CHECK(!vfs_delete(&source,"C:/disc.iso"));
    put_source(&source,"C:/disc.iso",argv[2],0);
    r=request("C:/disc.iso"); CHECK(!image_call(fd,MEDIA_IMAGE_MOUNT,&r));
    CHECK(!file_close(client,fd));
    vfs_table_destroy(&source);
    for (unsigned d=0;d<26;d++) if (w32_state.drive_cwd[d]) px_release(w32_state.drive_cwd[d]);
    client->w32=0; all_closed(); stop_collect(client);
    CHECK(physical_checks);
    CHECK(!storage_shutdown(s) && s->stopped && !vfs_drive_present(&s->vfs,2) && !vfs_letter_taken(&s->vfs,3));
    CHECK(!optical_images_destroy(s));
    vfs_destroy(&s->vfs); cache_destroy(&s->cache);
    task_kill(poller,0); task_reap(poller);
    CHECK(!fclose(physical.block.ctx));
    fake_reset(&disk[0]); fake_close(&disk[0]); CHECK(!pages_used); free(ram);
    puts("PASS isomount: truncated/non-ISO/letter exhaustion rollback, stale generation and handle, logoff, shutdown, no retained source handles");
    return 0;
}
