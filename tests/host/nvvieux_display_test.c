/* SPDX-License-Identifier: GPL-2.0-only
 * Actual core/display.c + fbdev.c + native provider + Mesa owner/dispatcher.
 * Registry, MMIO, scheduler and the original-driver seam are models. */
#define main display_regression_main
#include "display_test.c"
#undef main
#include "src/kernel/drivers/video/nv2d/mesa_native.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "sdk/mesa/drivers/nouveau/protocol.h"

void nvvieux_display_setup(const struct fb_device *,struct vfs *);
void nvvieux_display_cleanup(void);
const struct render3d_backend *render3d_nouveau_backend(void);
static void *test_alloc(void *ctx,size_t n) { (void)ctx;return calloc(1,n); }
static void test_free(void *ctx,void *p) { (void)ctx;free(p); }
static uint64_t test_now(void *ctx) { (void)ctx;static uint64_t time;return ++time; }
static void *reserve_cookie(uint32_t n) { return n==(16u<<20) ? calloc(1,n) : NULL; }
static bool cache_ok(uint32_t p,uint32_t n,uint32_t flags) { (void)p;(void)n;(void)flags;return true; }
int render3d_scalar_slice(const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],
    struct render3d_job *j,const struct render3d_host *h)
{ (void)q;(void)r;(void)j;(void)h;abort(); }
static const struct display_driver native_driver={.id="nv2d",.modes=&nv2d_native_modes};

int main(int argc,char **argv)
{
    bool same=argc==2 && !strcmp(argv[1],"--same");
    fixture();
    static const struct pci_func pci={.vendor=0x10de,.device=0x0110,.bar={0xfd000000,0xe0000000},.irq_line=11};
    static unsigned char fs_token;
    struct vfs *fs=(void *)&fs_token;
    owner_override=&pci;provider_override=&nv2d_native_modes;fixture_bound_driver=&native_driver;
    reserve_hook=reserve_cookie;cache_alias_hook=cache_ok;
    g_boot.display.modes[1].pitch=1280;
    if (same) {
        g_boot.display.modes[0].pitch=4096;g_boot.fb_pitch=4096;
        device.pitch=4096;device.size=4096*768;
        resources[device.handle].end=device.phys+device.size;
    }
    nvvieux_display_setup(fbdev_get(),fs);
    g_boot.display.modes[1].green_size=5;
    assert(!nv2d_native_modes.supported(fbdev_get(),0x111));
    g_boot.display.modes[1].green_size=6;
    assert(nv2d_native_modes.supported(fbdev_get(),0x111));
    struct fb_device original=*fbdev_get();
    acceleration=&test_acceleration;accel_ports_owned=true;
    assert(!display_set_impl(&desktop,same?0x118:0x111,true));
    const struct fb_device *fb=fbdev_get();
    assert(fb->present && fb->phys==0xe0400000 && fb->pitch==(same?4096u:1280u) && fb->generation!=original.generation);
    assert(present_provider==&nv2d_native_modes && !switches && !changing && !switching && accel_stops==1);
    assert(resources[fb->handle].state==RS_ACTIVE && !strcmp(resources[fb->handle].owner,"fbdev"));
    const struct accel_ops *ops=nv2d_mesa_native_accel(fb);
    assert(ops && ops->cpu_ready(ops->ctx));
    acceleration=ops;adapter=&native_driver;
    struct render3d_service *service=calloc(1,sizeof(*service));assert(service);
    const struct render3d_host host={.alloc=test_alloc,.free=test_free,.now_us=test_now};
    assert(!render3d_nouveau_backend()->attach(service,&host,fb->generation));
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,
        .width=64,.height=64,.format=same?32:16,.levels=16,.token=99,.generation=fb->generation};
    struct ciuki_drm_info info;a.bytes=sizeof(info);
    assert(!drm_dispatch(service,10,&a,&info,sizeof(info),fb,true));
    a.kind=CIUKI_DRM_PRESENT;a.bytes=0;a.format=0;
    assert(drm_dispatch(service,10,&a,NULL,0,fb,true)==-EACCES);
    struct { struct cm_nouveau_wire w; int32_t result; } record={
        {CM_NOUVEAU_WIRE_VERSION,CM_NOUVEAU_ADMISSION,sizeof(int32_t),0},0};
    a.kind=CIUKI_DRM_CONTROL;a.resource=CM_NOUVEAU_ADMISSION;a.bytes=sizeof(record);
    assert(!drm_dispatch(service,10,&a,&record,sizeof(record),fb,true));
    a.kind=CIUKI_DRM_PRESENT;a.resource=0;a.bytes=0;
    assert(!drm_dispatch(service,10,&a,NULL,0,fb,true));
    gen_t native_generation=fb->generation;
    /* Actual fbdev stop closes this still-open borrowed client before
     * revocation. The provider then reclaims and restores the desktop. */
    assert(!display_set_impl(&desktop,original.mode_id,true));
    fb=fbdev_get();
    assert(fb->present && fb->phys==original.phys && fb->generation!=native_generation && fb->generation!=original.generation);
    assert(fb->width==original.width && fb->height==original.height && fb->pitch==original.pitch);
    assert(!present_provider && !service->drm && !service->admission && !switches && !changing && !switching);
    assert(resources[fb->handle].state==RS_ACTIVE && !strcmp(resources[fb->handle].owner,"fbdev"));
    free(service);
    nvvieux_display_cleanup();
    free(aperture);aperture=NULL;free(window);window=NULL;
    puts("nouveau native provider + actual display/fbdev: publish, new generation, provisional GL, stop/close, console return PASS");
    return 0;
}
