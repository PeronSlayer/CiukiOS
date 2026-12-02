/* SPDX-License-Identifier: GPL-2.0-only */
/* Recorder and verifier round trip; fake only the file/settings boundary. */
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
static unsigned edits;
static bool edit_failure;
static FILE *output_file;
static const char *output_path;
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
{ assert(v==marker_vfs && drive==2);*t=(void *)(uintptr_t)1;return 0; }
static void capture_table_close(struct vfs_table **t) { *t=NULL; }
static unsigned directories;
static int capture_mkdir(struct vfs_table *t,const char *path,uint8_t attr)
{
    (void)t;assert(!attr);
    assert(!strcmp(path,directories ? "C:/CiukiOS/Logs" : "C:/CiukiOS"));
    directories++;return directories==1 ? -FS_EEXIST : 0;
}
static int capture_open(struct vfs_table *t,const char *p,unsigned flags,enum vfs_share share,uint8_t attr)
{
    (void)t;(void)flags;(void)share;(void)attr;
    assert(!strcmp(p,"C:/CiukiOS/Logs/SAVAGE.CQ3F"));
    assert(directories==2);output_file=fopen(output_path,"wb");assert(output_file);return 1;
}
static int capture_truncate(struct vfs_table *t,int fd,uint64_t size) { (void)t;assert(fd==1 && !size);return 0; }
static int capture_write(struct vfs_table *t,int fd,const void *p,size_t n,size_t *done)
{ (void)t;assert(fd==1);*done=fwrite(p,1,n,output_file);return 0; }
static int capture_commit(struct vfs_table *t,int fd) { (void)t;assert(fd==1);return fflush(output_file); }
static int capture_close(struct vfs_table *t,int fd) { (void)t;assert(fd==1);int e=fclose(output_file);output_file=NULL;return e; }
#define vfs_table_open capture_table_open
#define vfs_table_close capture_table_close
#define vfs_mkdir capture_mkdir
#define vfs_open capture_open
#define vfs_truncate capture_truncate
#define vfs_write capture_write
#define vfs_commit capture_commit
#define vfs_close capture_close
static unsigned capture_points;
static void capture_checkpoint(void) { capture_points++; }
#define kpreempt_point capture_checkpoint
#include "../../src/kernel/drivers/video/s3savage/capture.h"
#undef kpreempt_point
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
    strcpy(settings,"agp=0\nshadow=0\n");capture_begin(&m);assert(!m.capture_data && !edits);
    strcpy(settings,"agp=0\nshadow=0\ncapture=1\n");
    edit_failure=true;capture_begin(&m);assert(!m.capture_data && system_capture_frames()==1);
    edit_failure=false;capture_begin(&m);assert(m.capture_data && !system_capture_frames());
    assert(strstr(saved_settings,"agp=0\nshadow=0\ncapture=0\n"));
    memset(m.capture_data+76,0xa5,SAVAGE_CAPTURE_BYTES-76);
    /* A rejected control reaches no observer. */
    uint32_t event;
    assert(mesa_drm_wire_control(m.drm,1,1,r.data,r.bytes,&event)==-EINVAL && !m.capture_records);
    assert(!mesa_drm_wire_control(m.drm,1,0,r.data,r.bytes,&event));
    assert(m.capture_records==1 && m.capture_frames==1 && !m.capture_data && !output_file && capture_points>=5);
    unsigned before=edits;capture_begin(&m);assert(!m.capture_data && edits==before);
    /* Even a control sequence that never swaps cannot exceed the RAM cap. */
    m.capture_data=kpages_alloc(SAVAGE_CAPTURE_BYTES);assert(m.capture_data);
    m.capture_used=SAVAGE_CAPTURE_BYTES;m.capture_target=120;
    uint32_t h[4]={0};capture_record(&m,h,NULL,NULL,NULL,false);assert(!m.capture_data);
    mesa_drm_destroy(m.drm);free(r.data);free((void *)registers);registers=NULL;finish();
    puts("Capture: default off, durable consume, failed-disarm refusal, rejected-stream exclusion, complete frame, capacity abort and one-shot PASS");
    return failures ? 1 : 0;
}
