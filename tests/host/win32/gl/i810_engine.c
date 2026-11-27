/* Authored independent packet fixture, selected only by the i810 family row.
 * GPL-2.0-only. No Savage engine, T23 lease or silicon qualification claim. */
#define main frozen_i810_main
#include "../../i8103d_runtime_test.c"
#undef main
#include <ciuki/display_driver.h>
#include <ciuki/fbdev.h>

static struct render3d_service wire_service;
static unsigned mode_width=640,mode_height=480,capability_queries,allocations;
static unsigned lease_token,wire_presented,wire_copies;
static uint32_t frame_pixels[1024*768];
static bool model_active;
static void *wire_allocate(void *ctx,size_t bytes)
{
    void *p=allocate(ctx,bytes);
    if (p) allocations++;
    return p;
}
static void wire_release(void *ctx,void *p)
{
    if (p) { assert(allocations); allocations--; }
    release(ctx,p);
}
/* Discovery seams required by the common native adapter; the wire fixture
 * explicitly binds its own service and never supplies a display owner. */
const struct display_driver *display_driver_bound(void) { return 0; }
const struct fb_device *fbdev_get(void)
{
    static const struct fb_device fb={.present=true,.generation=42};
    return &fb;
}
void gl_kernel_mode(unsigned w,unsigned h) { mode_width=w; mode_height=h; }
void gl_kernel_setup(int qualified)
{
    assert(!allocations && !memory);
    const struct render3d_host host={0,wire_allocate,wire_release,now,0};
    capability_queries=wire_presented=wire_copies=0; lease_token=1234;
    model_active=qualified!=0;
    if (model_active) {
        i810_model_setup(&wire_service,&host,mode_width,mode_height);
        struct ciuki_r3d_caps caps;
        render3d_backend_caps(&wire_service,&caps);
        assert(caps.color_formats==CIUKI_R3D_RGB565 && caps.filters==1 && caps.generation==42);
    } else {
        device=(struct i8103d_device){0};
        const struct render3d_family family={R3D_UNQUALIFIED,2,2048,i8103d_backend};
        render3d_init_family(&wire_service,&host,42,&family,&device,(struct render3d_extent){0});
        assert(wire_service.backend==i8103d_backend());
        struct ciuki_r3d_caps caps,zero={0};
        render3d_backend_caps(&wire_service,&caps);
        assert(!memcmp(&caps,&zero,sizeof(caps)));
    }
}
void gl_kernel_setup_i810(void) { gl_kernel_setup(0); }
void gl_kernel_setup_i810_qualified(void) { gl_kernel_setup(2); }
void gl_kernel_i810_refusal_check(void)
{
    assert(capability_queries && !wire_service.queued && !device.triangles && !model_active);
    for (unsigned i=0;i<R3D_CONTEXTS;i++) assert(!wire_service.contexts[i].live);
}
void gl_kernel_teardown(void)
{
    assert(!render3d_close(&wire_service));
    assert(!allocations && !wire_service.ram_bytes);
    if (model_active) { i810_model_finish(); model_active=false; }
}
void gl_kernel_revoke(void) { lease_token++; }
void gl_kernel_process_exit(void) { render3d_process_exit(&wire_service,7); }
unsigned gl_kernel_draws(void) { return model_active ? i810_model_draws() : 0; }
uint64_t gl_kernel_fragments(void) { return model_active ? i810_model_fragments() : 0; }
unsigned gl_kernel_copies(void) { return wire_copies; }
unsigned gl_kernel_writes(void) { return model_active ? i810_model_writes() : 0; }
unsigned gl_kernel_presents(void) { return wire_presented; }
const uint32_t *gl_kernel_pixels(void) { return frame_pixels; }
static int wire_present(void *ctx,uint32_t pid,const struct ciuki_w32_render3d_args *a,
                        const void *data,uint32_t bytes)
{
    (void)ctx;
    if (pid!=7 || a->token!=lease_token || a->generation!=42) return -EACCES;
    if (!data) return -EOPNOTSUPP;
    assert(bytes<=sizeof(frame_pixels));
    memcpy(frame_pixels,data,bytes); wire_presented++; return 0;
}
int w32_render3d_host_exchange(struct ciuki_w32_render3d_args *a,void *payload)
{
    /* Copy both the record and payload at the syscall staging seam. */
    struct ciuki_w32_render3d_args copied=*a;
    void *data=copied.bytes ? calloc(1,copied.bytes) : 0;
    bool output=a->action==CIUKI_R3D_QUERY || a->action==CIUKI_R3D_READ;
    if (copied.bytes && !data) return -ENOMEM;
    if (copied.bytes && !output && a->action!=CIUKI_R3D_PRESENT) {
        assert(payload); memcpy(data,payload,copied.bytes);
    }
    struct render3d_transport transport={&wire_service,0,wire_present};
    int e=render3d_transport_dispatch(&transport,7,&copied,data,copied.bytes);
    if (a->action==CIUKI_R3D_QUERY) capability_queries++;
    if (!e && a->action==CIUKI_R3D_SUBMIT &&
        (((const struct render3d_request *)data)->flags&R3D_COPY)) wire_copies++;
    if (!e && output) memcpy(payload,data,copied.bytes);
    if (!e) *a=copied;
    free(data); return e;
}
void gl_savage_class(unsigned which) { (void)which; }
/* The common entry-point TU also links Savage-only transport workloads.
 * Refuse accidental selection instead of claiming their evidence for i810. */
void gl_kernel_work_reset(void) { assert(false); }
void gl_kernel_work_check(unsigned w,unsigned h) { (void)w; (void)h; assert(false); }
