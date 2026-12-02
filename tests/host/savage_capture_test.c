/* SPDX-License-Identifier: GPL-2.0-only */
/* Production recorder/verifier and kernel page allocator. Only PMM, address
 * translation and the durable file/settings boundaries are modeled. */
#define Q3FPS_MAIN bench_unused_main
#include "savage_q3fps_bench.c"
#undef Q3FPS_MAIN
#include "../../src/kernel/drivers/video/s3savage/savage3d.h"
#include <ciuki/system_settings.h>
#include "../../src/kernel/fs/sysvc.h"
struct savage_mesa_client {
    struct savage3d_device *device;
    struct mesa_drm_config config;
    struct mesa_drm *drm;
    uint8_t *capture_data;
    uint32_t capture_used,capture_records,capture_frames,capture_target;
};
static struct vfs capture_vfs;
static struct vfs *marker_vfs=&capture_vfs;
static char settings[128],saved_settings[128];
static unsigned edits,allocations,frees,claims,pages_live,capture_points;
static bool edit_failure,allocation_failure;
static uint8_t *normal_pages;
static bool returned[2048];
static FILE *output_file;
static const char *output_path;
enum failure { OK, TABLE, MKDIR, OPEN, TRUNCATE, WRITE, SHORT_WRITE, COMMIT, CLOSE };
static enum failure failure;
static unsigned directories,writes,commits,closes,tables;
uint32_t pmm_alloc_normal_run(uint32_t pages)
{
    assert(pages==2048 && !normal_pages);allocations++;
    if (allocation_failure) return 0;
    normal_pages=malloc(pages*4096u);assert(normal_pages);
    memset(normal_pages,0xa5,pages*4096u); /* catch accidental uninitialized output */
    memset(returned,0,sizeof(returned));pages_live=pages;return 0x2000000;
}
void ledger_move(uint32_t phys,uint32_t pages,enum mm_owner from,enum mm_owner to)
{ assert(phys==0x2000000 && pages==2048 && from==MM_KERNEL && to==MM_KERNEL);claims++; }
void pmm_free_owned(uint32_t phys,enum mm_owner owner)
{
    assert(owner==MM_KERNEL && phys>=0x2000000 && !(phys%4096));
    unsigned page=(phys-0x2000000)/4096;assert(page<2048 && !returned[page] && pages_live);
    returned[page]=true;
    if (!--pages_live) { free(normal_pages);normal_pages=NULL;frees++; }
}
static void *capture_p2v(uint32_t phys) { assert(phys==0x2000000);return normal_pages; }
static uint32_t capture_v2p(void *p) { assert(p==normal_pages);return 0x2000000; }
#undef P2V
#undef V2P
#define P2V(p) capture_p2v(p)
#define V2P(p) capture_v2p(p)
unsigned system_capture_frames(void) { return system_capture_request(settings,strlen(settings)); }
static int savage_settings_path(char *out,size_t cap,bool drive,const char *leaf)
{ (void)drive;snprintf(out,cap,"/System/Settings/%s",leaf);return 0; }
static uint64_t agp_marker_now(void *ctx) { (void)ctx;return 0; }
static void agp_marker_pause(void *ctx) { (void)ctx; }
#define SAVAGE_AGP_MARKER_US 2000000u
int sysvc_system_edit(const char *path,size_t keep,sysvc_edit_fn edit,void *ctx,char *out,size_t cap)
{
    assert(path && keep==1023);edits++;
    size_t n=edit(ctx,settings,strlen(settings),true,out,cap);
    if (!n || edit_failure) return -EIO;
    memcpy(saved_settings,out,n);saved_settings[n]=0;
    memcpy(settings,saved_settings,n+1);return 0;
}
void fs_request_enter(struct fs_request_scope *s,const struct vfs_request *r) { s->request=r; }
void fs_request_leave(struct fs_request_scope *s) { (void)s; }
static int capture_table_open(struct vfs *v,struct vfs_table **t,unsigned drive)
{ assert(v==marker_vfs && drive==2);if (failure==TABLE) return -EIO;*t=(void *)(uintptr_t)1;tables++;return 0; }
static void capture_table_close(struct vfs_table **t) { assert(*t && tables);tables--;*t=NULL; }
static int capture_mkdir(struct vfs_table *t,const char *path,uint8_t attr)
{
    (void)t;assert(!attr);
    assert(!strcmp(path,directories ? "C:/CiukiOS/Logs" : "C:/CiukiOS"));
    directories++;return failure==MKDIR ? -EIO : directories==1 ? -FS_EEXIST : 0;
}
static int capture_open(struct vfs_table *t,const char *p,unsigned flags,enum vfs_share share,uint8_t attr)
{
    (void)t;assert(flags==(VFS_WRITE|VFS_CREATE) && share==VFS_DENY_ALL && !attr);
    assert(!strcmp(p,"C:/CiukiOS/Logs/SAVAGE.CQ3F") && directories==2);
    if (failure==OPEN) return -EIO;
    output_file=fopen(output_path,"wb");assert(output_file);return 1;
}
static int capture_truncate(struct vfs_table *t,int fd,uint64_t size)
{ (void)t;assert(fd==1 && !size);return failure==TRUNCATE ? -EIO : 0; }
static int capture_write(struct vfs_table *t,int fd,const void *p,size_t n,size_t *done)
{
    (void)t;assert(fd==1);writes++;
    if (failure==WRITE) { *done=0;return -EIO; }
    *done=fwrite(p,1,failure==SHORT_WRITE ? n-1 : n,output_file);return 0;
}
static int capture_commit(struct vfs_table *t,int fd)
{ (void)t;assert(fd==1);commits++;return failure==COMMIT ? -EIO : fflush(output_file); }
static int capture_close(struct vfs_table *t,int fd)
{ (void)t;assert(fd==1);closes++;int e=fclose(output_file);output_file=NULL;return failure==CLOSE ? -EIO : e; }
#define vfs_table_open capture_table_open
#define vfs_table_close capture_table_close
#define vfs_mkdir capture_mkdir
#define vfs_open capture_open
#define vfs_truncate capture_truncate
#define vfs_write capture_write
#define vfs_commit capture_commit
#define vfs_close capture_close
static void capture_checkpoint(void) { capture_points++; }
#define kpreempt_point capture_checkpoint
#include "capture_kernel.inc"
#undef kpreempt_point
static void arm(struct savage_mesa_client *m,unsigned frames)
{
    capture_consumed=false; /* independent simulated boot, never production rearming */
    snprintf(settings,sizeof(settings),"agp=0\nshadow=0\ncapture=%u\n",frames);
    m->capture_used=m->capture_frames=m->capture_records=0;
    directories=writes=commits=closes=0;failure=OK;
    capture_begin(m);
}
static void consumed(struct savage_mesa_client *m)
{
    assert(!m->capture_data && !normal_pages && !pages_live && !output_file && !tables);
    assert(!system_capture_frames() && strstr(saved_settings,"agp=0\nshadow=0\ncapture=0\n"));
    unsigned before=edits;capture_begin(m);assert(!m->capture_data && edits==before);
    capture_consumed=false; /* simulate a reboot, durable setting is still off */
    capture_begin(m);assert(!m->capture_data && edits==before);
}
struct mutable_input { uint8_t *wire;uint32_t h[4];unsigned reads; };
static int mutable_read(void *ctx,void *dst,uintptr_t address,uint32_t bytes)
{
    struct mutable_input *u=ctx;
    uint32_t at=address==0x10000 ? 16 : address==0x20000 ? 16+u->h[0] : 16+u->h[0]+u->h[1];
    assert(bytes==(address==0x10000 ? u->h[0] : address==0x20000 ? u->h[1] : u->h[3]*8));
    memcpy(dst,u->wire+at,bytes);memset(u->wire+at,0x5a,bytes);u->reads++;return 0;
}
static void compare_file(const struct savage_mesa_client *m,const struct record *r,unsigned frames)
{
    FILE *f=fopen(output_path,"rb");assert(f);uint8_t header[76];read_exact(f,header,76);
    assert(!memcmp(header,"CQ3F0001",8) && !memcmp(header+8,&m->config,64));
    uint32_t count;memcpy(&count,header+72,4);assert(count==frames);
    uint8_t *data=malloc(r->bytes);assert(data);
    for (unsigned i=0;i<frames;i++) {
        uint32_t record[4],expected[]={1,0,r->bytes,1};read_exact(f,record,16);
        assert(!memcmp(record,expected,16));read_exact(f,data,r->bytes);assert(!memcmp(data,r->data,r->bytes));
    }
    assert(fgetc(f)==EOF);free(data);fclose(f);
}
int main(int argc,char **argv)
{
    assert(argc==3);output_path=argv[2];
    FILE *f=fopen(argv[1],"rb");assert(f);
    char magic[8];read_exact(f,magic,8);
    struct savage_mesa_client m={0};read_exact(f,&m.config,64);
    uint32_t count;read_exact(f,&count,4);assert(count==1);
    struct record r;read_exact(f,&r,16);
    r.data=malloc(r.bytes);assert(r.data);read_exact(f,r.data,r.bytes);fclose(f);
    prepare(32);registers=calloc(1,SAVAGE_MMIO_BYTES);assert(registers);
    test_engine.io.read32=ready_read;test_engine.io.write32=hw_write;test_engine.io.write_bci=bulk_write;
    test_engine.render3d_qualified=true;test_engine.cob_entries=SAVAGE_COB_BYTES/4;
    struct savage3d_device device={.engine=&test_engine};m.device=&device;
    struct mesa_drm_host host={.alloc=bench_alloc,.free=bench_free,.submit=feed_last,.submit_more=feed_more};
    m.drm=mesa_drm_create(&host,&m.config);assert(m.drm && !mesa_drm_start(m.drm));
    strcpy(settings,"agp=0\nshadow=0\n");capture_begin(&m);assert(!m.capture_data && !edits && !allocations);
    strcpy(settings,"agp=0\nshadow=0\ncapture=1\n");
    edit_failure=true;capture_begin(&m);assert(!m.capture_data && system_capture_frames()==1 && !allocations);
    edit_failure=false;allocation_failure=true;arm(&m,1);assert(!m.capture_data);consumed(&m);allocation_failure=false;
    uint32_t event;
    arm(&m,3);assert(m.capture_data);
    assert(mesa_drm_wire_control(m.drm,1,1,r.data,r.bytes,&event)==-EINVAL && !m.capture_records);
    for (unsigned i=0;i<3;i++) {
        struct mutable_input u={.wire=malloc(r.bytes)};assert(u.wire);memcpy(u.wire,r.data,r.bytes);memcpy(u.h,r.data,16);
        struct ciuki_drm_cmdbuf_ref ref={0x10000,u.h[0],0x20000,u.h[1],u.h[2],0x30000,u.h[3]};
        assert(!mesa_drm_wire_control_ref(m.drm,1,0,&ref,mutable_read,&u,&event));
        assert(u.reads==3 && m.capture_records==i+1 && m.capture_frames==i+1);
        assert(i==2 ? !m.capture_data : m.capture_data!=NULL);free(u.wire);
    }
    consumed(&m);assert(writes>=2 && commits==1 && closes==1);compare_file(&m,&r,3);
    arm(&m,2);assert(!mesa_drm_wire_control(m.drm,1,0,r.data,r.bytes,&event));
    assert(m.capture_frames==1 && m.capture_data && !writes);capture_discard(&m);consumed(&m); /* early close */
    for (failure=TABLE;failure<=CLOSE;) {
        enum failure fail=failure;arm(&m,1);failure=fail;
        assert(!mesa_drm_wire_control(m.drm,1,0,r.data,r.bytes,&event));consumed(&m);
        assert(closes==(fail>=TRUNCATE ? 1u : 0u));
        if (fail==WRITE || fail==SHORT_WRITE) assert(!commits);
        failure=fail+1;
    }
    arm(&m,120);assert(m.capture_data);m.capture_used=SAVAGE_CAPTURE_BYTES;
    uint32_t h[4]={0};capture_record(&m,h,NULL,NULL,NULL,false);consumed(&m);
    /* Restore a complete two-frame inline output for the external replay. */
    arm(&m,2);
    for (unsigned i=0;i<2;i++) assert(!mesa_drm_wire_control(m.drm,1,0,r.data,r.bytes,&event));
    consumed(&m);compare_file(&m,&r,2);
    assert(allocations==frees+1 && claims==frees && capture_points>=frees*128u);
    mesa_drm_destroy(m.drm);free(r.data);free((void *)registers);registers=NULL;finish();
    printf("Capture: kernel NORMAL pages allocations=%u claims=%u frees=%u live=0; multi-frame inline/CONTROL_REF exact bytes, mutable callers, early close, capacity, allocation and all VFS failures, durable one-shot PASS\n",allocations,claims,frees);
    return failures ? 1 : 0;
}
