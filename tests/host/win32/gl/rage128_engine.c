/* Source-gated family behind the real copied-wire service. No simulated
 * positive transport or silicon qualification. SPDX-License-Identifier: MIT */
#include "../../../../src/kernel/drivers/video/rage128/rage3d.h"
#include "../../../../src/kernel/drivers/video/render3d_transport.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static struct render3d_service service;
static struct r1283d_device device;
static unsigned mode_width=640,mode_height=480,allocations;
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
static uint64_t clock_us(void *ctx)
{
    (void)ctx;
    struct timespec now;
    assert(!clock_gettime(CLOCK_MONOTONIC,&now));
    return (uint64_t)now.tv_sec*1000000+now.tv_nsec/1000;
}
void gl_kernel_mode(unsigned w,unsigned h) { mode_width=w; mode_height=h; }
void gl_rage128_setup(int promoted)
{
    assert(!allocations);
    const struct render3d_host host={0,allocate,release,clock_us,0};
    device=(struct r1283d_device){.heap={0x800000,16*1024*1024},
        .texture_bytes=R1283D_TEXTURE_MIN,.width=mode_width,.height=mode_height};
    const struct render3d_family family={.status=promoted ? R3D_UNQUALIFIED : R3D_NOT_IMPLEMENTED,
        .backend=r1283d_backend};
    render3d_init_family(&service,&host,42,&family,&device,device.heap);
    struct ciuki_r3d_caps caps;
    render3d_wire_caps(&service,&caps);
    assert(!caps.features && !caps.max_size && !caps.texture_bytes);
}
void gl_kernel_setup(int qualified) { gl_rage128_setup(qualified!=0); }
void gl_kernel_teardown(void)
{
    assert(!render3d_close(&service));
    assert(!allocations && !service.ram_bytes);
}
unsigned gl_kernel_draws(void) { return 0; }
uint64_t gl_kernel_fragments(void) { return 0; }
unsigned gl_kernel_writes(void) { return 0; }
unsigned gl_kernel_copies(void) { return 0; }
unsigned gl_kernel_presents(void) { return 0; }
void gl_savage_class(unsigned which) { (void)which; }
/* These entry points belong to the Savage-only transport workload. */
void gl_kernel_revoke(void) { assert(false); }
void gl_kernel_process_exit(void) { assert(false); }
const uint32_t *gl_kernel_pixels(void) { assert(false); return 0; }
void gl_kernel_work_reset(void) { assert(false); }
void gl_kernel_work_check(unsigned w,unsigned h) { (void)w; (void)h; assert(false); }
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
