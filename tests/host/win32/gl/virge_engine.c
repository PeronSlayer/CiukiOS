/* Unqualified S3d provider through the shared GL/GDI/copied-wire harness.
 * The independent model must observe zero device writes. GPL-2.0-only. */
#include "../../virge3d_model.h"
#include "../../../../src/kernel/drivers/video/render3d_transport.h"
#include "../../../../sdk/libgl/software/renderer.h"
#include <stdio.h>
#include <stdlib.h>

static struct virge_model model;
static struct virge3d_device device;
static struct render3d_service service;
static unsigned allocations,scope;
static uint64_t cpu_triangles;
static void *allocate(void *ctx,size_t bytes)
{
    (void)ctx;
    void *p=calloc(1,bytes);
    if (p) allocations++;
    return p;
}
static void release(void *ctx,void *p)
{
    (void)ctx;
    if (p) { assert(allocations); allocations--; free(p); }
}
void gl_kernel_mode(unsigned w,unsigned h) { (void)w; (void)h; }
void gl_kernel_setup(int qualified)
{
    assert(!qualified && !allocations);
    vm_init(&model,&device);
    const struct render3d_host host={&model,allocate,release,vm_now,0};
    const struct render3d_family family={.status=R3D_UNQUALIFIED,.backend=virge3d_backend};
    render3d_init_family(&service,&host,42,&family,&device,device.heap);
    struct ciuki_r3d_caps caps;
    render3d_wire_caps(&service,&caps);
    assert(!caps.features && !caps.max_size && !caps.texture_bytes);
}
void gl_kernel_teardown(void)
{
    assert(!render3d_close(&service));
    assert(!allocations && !service.ram_bytes);
    assert(!model.writes && !model.memory_writes && !model.draws);
}
unsigned gl_kernel_draws(void) { return model.draws; }
uint64_t gl_kernel_fragments(void) { return model.fragments; }
unsigned gl_kernel_writes(void) { return model.writes; }
void gl_savage_scope(unsigned s) { scope=s; }
void gl_savage_class(unsigned which) { (void)which; }
void gl_savage_begin(void) { cpu_triangles=0; }
void gl_host_draw(const struct sw_state *s,const struct sw_vertex *v,int hardware)
{ (void)s; (void)v; assert(!hardware); cpu_triangles++; }
void gl_savage_end(unsigned w,unsigned h,unsigned frame,unsigned gpu_draws,
                   uint64_t gpu_fragments,uint64_t cpu_draws,uint64_t cpu_fragments)
{
    assert(!gpu_draws && !gpu_fragments && cpu_draws==cpu_triangles);
    assert(cpu_draws==(scope ? 4600u : 3000u) && cpu_fragments);
    assert(!model.writes && !model.memory_writes && !model.draws);
    printf("GL_VIRGE_H1 scope=%s width=%u height=%u frame=%u gpu_draws=%u gpu_fragments=%llu cpu_draws=%llu cpu_fragments=%llu writes=%u qualified=0\n",
        scope ? "complete-multipass" : "complete",w,h,frame,gpu_draws,
        (unsigned long long)gpu_fragments,(unsigned long long)cpu_draws,
        (unsigned long long)cpu_fragments,model.writes);
}
int w32_render3d_host_exchange(struct ciuki_w32_render3d_args *a,void *payload)
{
    struct ciuki_w32_render3d_args copied=*a;
    bool output=a->action==CIUKI_R3D_QUERY || a->action==CIUKI_R3D_READ;
    void *data=copied.bytes ? calloc(1,copied.bytes) : 0;
    if (copied.bytes && !data) return -ENOMEM;
    if (copied.bytes && !output) { assert(payload); memcpy(data,payload,copied.bytes); }
    struct render3d_transport transport={&service,0,0};
    int e=render3d_transport_dispatch(&transport,7,&copied,data,copied.bytes);
    if (!e && output) memcpy(payload,data,copied.bytes);
    if (!e) *a=copied;
    free(data); return e;
}
/* The shared linker also carries the Savage-only transport workload. */
void gl_kernel_revoke(void) { assert(false); }
void gl_kernel_process_exit(void) { assert(false); }
unsigned gl_kernel_copies(void) { assert(false); return 0; }
unsigned gl_kernel_presents(void) { assert(false); return 0; }
const uint32_t *gl_kernel_pixels(void) { assert(false); return 0; }
void gl_kernel_work_reset(void) { assert(false); }
void gl_kernel_work_check(unsigned w,unsigned h) { (void)w; (void)h; assert(false); }
