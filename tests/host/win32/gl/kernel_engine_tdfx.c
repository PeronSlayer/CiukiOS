/* Same authored H1 GL workload/provider/wire, independent 3dfx registers.
 * The fixture owns only fake silicon and OS seams, never production pixels.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main tdfx_frozen_main
#include "../../tdfx3d_experiment_test.c"
#undef main
#include "../../../../src/kernel/drivers/video/render3d_transport.h"
static struct render3d_service service;
static unsigned width=640,height=480;
static unsigned pid=7,scope,active_replay,queued_gpu,direct_cpu,switches,previous_path;
static unsigned world,entities,current_class,world_gpu,entities_gpu;
static unsigned selected_chip;
void gl_kernel_mode(unsigned w,unsigned h) { width=w; height=h; }
void gl_kernel_setup(int qualified)
{
    const char *which=getenv("CIUKI_TDFX_CHIP"); selected_chip=which && !strcmp(which,"5") ? 0 : 1;
    setup(selected_chip);
    device.texture_first=FIRST+12*1024*1024; device.texture_bytes=2*1024*1024;
    device.mode_width=width; device.mode_height=height;
    const struct render3d_host host={0,allocate,free_memory,software_clock,0};
    if (qualified) {
        int e=tdfx3d_qualify(&device,&host);
        if (e) fprintf(stderr,"H1 qualification error=%d phase=%u expected=%08x actual=%08x\n",e,device.qualification_phase,device.expected,device.actual);
        assert(!e);
        device.marker_fresh=false; device.phase_pass[3]=true; device.qualified=true;
    }
    render3d_init(&service,&host,42,tdfx3d_backend(),&device,device.heap);
    extern void gl_tdfx_nearest_smoke(unsigned);
    if (qualified) gl_tdfx_nearest_smoke(selected_chip);
}
void gl_kernel_teardown(void) { assert(!render3d_close(&service)); }
unsigned gl_kernel_draws(void) { return m.draws; }
uint64_t gl_kernel_fragments(void) { return m.fragments; }
/* The shared transport workload is Savage-only. Refuse accidental use. */
void gl_kernel_revoke(void) { assert(false); }
void gl_kernel_process_exit(void) { assert(false); }
unsigned gl_kernel_copies(void) { assert(false); return 0; }
unsigned gl_kernel_writes(void) { assert(false); return 0; }
unsigned gl_kernel_presents(void) { assert(false); return 0; }
const uint32_t *gl_kernel_pixels(void) { assert(false); return 0; }
void gl_kernel_work_reset(void) { assert(false); }
void gl_kernel_work_check(unsigned w,unsigned h) { (void)w; (void)h; assert(false); }
int w32_render3d_host_exchange(struct ciuki_w32_render3d_args *a,void *payload)
{
    struct ciuki_w32_render3d_args copied=*a;
    void *data=copied.bytes ? calloc(1,copied.bytes) : 0;
    bool output=a->action==CIUKI_R3D_QUERY || a->action==CIUKI_R3D_READ;
    if (copied.bytes && !data) return -ENOMEM;
    if (copied.bytes && !output && a->action!=CIUKI_R3D_PRESENT) { assert(payload); memcpy(data,payload,copied.bytes); }
    struct render3d_transport transport={.service=&service};
    int e=render3d_transport_dispatch(&transport,pid,&copied,data,copied.bytes);
    if (!e && output) memcpy(payload,data,copied.bytes);
    if (!e) *a=copied;
    free(data); return e;
}
void gl_savage_scope(unsigned s) { scope=s; }
void gl_savage_class(unsigned c) { current_class=c; if (active_replay) { world+=c==1; entities+=c==2; } }
void gl_savage_begin(void)
{ active_replay=1; queued_gpu=direct_cpu=switches=previous_path=world=entities=current_class=world_gpu=entities_gpu=0; }
struct sw_state;
struct sw_vertex;
void gl_host_draw(const struct sw_state *s,const struct sw_vertex *v,int hardware)
{
    (void)s;(void)v; if (!active_replay) return;
    if (hardware) { queued_gpu++; world_gpu+=current_class==1; entities_gpu+=current_class==2; } else direct_cpu++;
    unsigned path=hardware ? 1 : 2;
    if (previous_path && path!=previous_path) switches++;
    previous_path=path;
}
void gl_savage_end(unsigned w,unsigned h,unsigned frame,unsigned gpu_draws,uint64_t gpu_fragments,
                   uint64_t cpu_draws,uint64_t cpu_fragments)
{
    active_replay=0;
    printf("GL_TDFX_H1 chip=%s scope=%s width=%u height=%u frame=%u gpu_draws=%u gpu_fragments=%llu cpu_draws=%llu cpu_fragments=%llu queued_gpu=%u direct_cpu=%u switches=%u world=%u entities=%u\n",
        selected_chip ? "VSA100" : "Voodoo3",scope ? "complete-multipass" : "complete",w,h,frame,gpu_draws,
        (unsigned long long)gpu_fragments,(unsigned long long)cpu_draws,(unsigned long long)cpu_fragments,
        queued_gpu,direct_cpu,switches,world,entities);
    /* The H1 world uses varying bilinear mipmapped textures. This backend's
     * published nearest-only envelope must close the complete GL context. */
    assert(cpu_draws && direct_cpu && switches<=1 && !world_gpu && !entities_gpu);
    assert(gpu_draws+cpu_draws==(scope ? 4600u : 3000u));
    if (!selected_chip) assert(!gpu_draws && !gpu_fragments);
}

const struct display_driver *display_driver_bound(void)
{
    static const struct render3d_family family={.status=R3D_UNQUALIFIED,.backend=tdfx3d_backend};
    static const struct display_driver driver={.render3d=&family}; return &driver;
}
const struct fb_device *fbdev_get(void)
{
    static struct fb_device fb; fb=(struct fb_device){.generation=42,.width=width,.height=height}; return &fb;
}
