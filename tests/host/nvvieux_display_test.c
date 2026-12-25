/* SPDX-License-Identifier: GPL-2.0-only
 * Actual core/display.c + fbdev.c + native provider + Mesa owner/dispatcher.
 * Registry, MMIO, scheduler and the original-driver seam are models. */
#define main display_regression_main
#define vmm_release_mmio display_fixture_release_mmio
#include "display_test.c"
#undef vmm_release_mmio
#undef main
#include "src/kernel/drivers/video/nv2d/mesa_native.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "sdk/mesa/drivers/nouveau/protocol.h"

void nvvieux_display_setup(const struct fb_device *,struct vfs *);
void nvvieux_display_cleanup(void);
void nvvieux_display_create_error(int);
void nvvieux_display_bios_restore(bool);
void nvvieux_display_boot_oom(bool);
unsigned nvvieux_display_boot_queued(void);
unsigned nvvieux_display_boot_reaped(void);
void nvvieux_display_boot_run(void);
static bool boot_binding=true;
bool display_driver_enter(struct display_binding_ref *ref)
{ *ref=(struct display_binding_ref){0};return boot_binding; }
void display_driver_leave(const struct display_binding_ref *ref) { (void)ref; }
const struct render3d_backend *render3d_nouveau_backend(void);
int nv2d_mesa_probe(uint32_t);
int nv2d_mesa_unload_ready(void);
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
    bool console=argc==2 && !strcmp(argv[1],"--console");
    bool dos_post=argc==2 && !strcmp(argv[1],"--dos-post");
    bool dos=dos_post || (argc==2 && !strcmp(argv[1],"--dos"));
    /* fx-gpunv review r1 finding 3: a native suspend that faults (-EIO) */
    bool sleep_fault=argc==2 && !strcmp(argv[1],"--sleep-fault");
    bool sleep=sleep_fault || (argc==2 && !strcmp(argv[1],"--sleep"));
    bool post=argc==2 && !strcmp(argv[1],"--console-post");
    bool oom=argc==2 && !strcmp(argv[1],"--console-oom");
    bool timeout=argc==2 && !strcmp(argv[1],"--console-timeout");
    bool boot_oom=argc==2 && !strcmp(argv[1],"--boot-oom");
    bool boot=boot_oom || (argc==2 && !strcmp(argv[1],"--boot"));
    console=console || sleep || post || oom || timeout || boot;
    bool same=console || (argc==2 && !strcmp(argv[1],"--same"));
    fixture();
    static const struct pci_func pci={.vendor=0x10de,.device=0x0110,.bar={0xfd000000,0xe0000000},.irq_line=11};
    static unsigned char fs_token;
    struct vfs *fs=(void *)&fs_token;
    owner_override=&pci;provider_override=&nv2d_native_modes;fixture_bound_driver=&native_driver;
    reserve_hook=reserve_cookie;cache_alias_hook=cache_ok;
    g_boot.display.modes[1].pitch=1280;
    if (same && !console) {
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
    if(dos) {
        nvvieux_display_bios_restore(dos_post);
        dos_physical_fixture();
        acceleration=&test_acceleration;accel_ports_owned=true;
        assert(!display_fullscreen_begin(0x111) && fullscreen_native && !fbdev_get()->present && suspended);
        struct display_lfb lfb;
        assert(!display_fullscreen_lfb(&lfb) && lfb.physical==0xe0400000 && lfb.pitch==1280 && lfb.bpp==16);
        uint32_t pixel=0xaabbccdd;
        assert(!display_fullscreen_write(0,&pixel,sizeof(pixel)) && !memcmp((const void *)lfb.mapped,&pixel,sizeof(pixel)));
        assert(display_fullscreen_write(lfb.bytes-1,&pixel,sizeof(pixel))==-EINVAL);
        assert(!display_fullscreen_vbe_prepare(0x114));
        assert(!display_fullscreen_lfb(&lfb) && lfb.width==800 && lfb.height==600 && lfb.pitch==1600);
        if(dos_post) assert(!display_fullscreen_vbe_prepare(0x13) && !fullscreen_native && !fullscreen_provider);
        assert(!display_fullscreen_end() && !fullscreen_native && !suspended && fbdev_get()->present);
        assert(fbdev_get()->generation!=original.generation && fbdev_get()->phys==original.phys);
        assert(!switches && !changing && !switching);
        free(fullscreen_window);fullscreen_window=NULL;
        nvvieux_display_cleanup();free(aperture);free(window);
        puts("nouveau native DOS packed modes: original provider route, bounded writes/LFB, mode switch, console restore PASS");
        return 0;
    }
    const struct render3d_host host={.alloc=test_alloc,.free=test_free,.now_us=test_now};
    struct render3d_service *metadata=NULL;
    if(console && !boot) {
        metadata=calloc(1,sizeof(*metadata));assert(metadata);
        assert(!render3d_nouveau_backend()->attach(metadata,&host,original.generation));
        struct ciuki_w32_render3d_args query={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_QUERY,
            .width=64,.height=64,.format=32,.levels=16,.generation=original.generation};
        struct ciuki_drm_info info;query.bytes=sizeof(info);
        assert(!drm_dispatch(metadata,10,&query,&info,sizeof(info),fbdev_get(),true));
    }
    acceleration=&test_acceleration;accel_ports_owned=true;
    if (boot) {
        /* No GL metadata or OPEN precedes the first desktop notification. */
        nv2d_mesa_desktop_presented(original.generation+1);
        assert(!nvvieux_display_boot_queued());
        nvvieux_display_boot_oom(true);
        nv2d_mesa_desktop_presented(original.generation);
        assert(!nvvieux_display_boot_queued() && fbdev_get()->generation==original.generation);
        nvvieux_display_boot_oom(false);
        nv2d_mesa_desktop_presented(original.generation);
        nv2d_mesa_desktop_presented(original.generation);
        assert(nvvieux_display_boot_queued()==1 && !render_console_provider);
        assert(nv2d_mesa_unload_ready()==-EBUSY);
        boot_binding=false;nvvieux_display_boot_run();boot_binding=true;
        assert(!render_console_provider && nvvieux_display_boot_reaped()==1);
        nv2d_mesa_desktop_presented(original.generation);
        fixture_bound_driver=NULL;nvvieux_display_boot_run();fixture_bound_driver=&native_driver;
        assert(!render_console_provider && nvvieux_display_boot_reaped()==2 && !switches);
        nv2d_mesa_desktop_presented(original.generation);
        device.generation++;nvvieux_display_boot_run();device.generation--;
        assert(!render_console_provider && nvvieux_display_boot_reaped()==3 && !switches);
        nv2d_mesa_desktop_presented(original.generation);
        busy=true;nvvieux_display_boot_run();busy=false;
        assert(!render_console_provider && fbdev_get()->generation==original.generation);
        nv2d_mesa_desktop_presented(original.generation);
        assert(nvvieux_display_boot_queued()==5);
        if (boot_oom) nvvieux_display_create_error(-ENOMEM);
        nvvieux_display_boot_run();
        if (boot_oom) {
            assert(nvvieux_display_boot_reaped()==5 && !render_console_provider && switches==1);
            nv2d_mesa_desktop_presented(fbdev_get()->generation);
            assert(nvvieux_display_boot_queued()==5 && fbdev_get()->present);
            nvvieux_display_cleanup();free(aperture);free(window);
            puts("nouveau boot DDX allocation refusal: fresh firmware generation, no per-frame retry, clean worker teardown PASS");
            return 0;
        }
        assert(nvvieux_display_boot_reaped()==5 && render_console_provider==&nv2d_native_modes);
        nv2d_mesa_desktop_presented(fbdev_get()->generation);
        assert(nvvieux_display_boot_queued()==5);
    } else if (console) {
        assert(display_render3d_adopt(original.generation+1)==-ENODEV);
        busy=true;
        assert(render3d_nouveau_backend()->prepare(original.generation)==-EBUSY);
        assert(fbdev_get()->generation==original.generation && fbdev_get()->present);
        assert(metadata->admission);
        busy=false;
        if(oom) {
            nvvieux_display_create_error(-ENOMEM);
            assert(render3d_nouveau_backend()->prepare(original.generation)==-ENOMEM);
            assert(!metadata->admission && !metadata->drm && !render_console_provider);
            assert(fbdev_get()->present && fbdev_get()->generation!=original.generation && switches==1);
            free(metadata);nvvieux_display_cleanup();free(aperture);free(window);
            puts("nouveau ordinary-render allocation refusal: retired service, mediated firmware restore, fresh generation, no retained backing PASS");
            return 0;
        }
        nvvieux_display_bios_restore(post);
        assert(!render3d_nouveau_backend()->prepare(original.generation));
        assert(!metadata->admission && !metadata->drm);
        free(metadata);metadata=NULL;
        assert(render_console_provider==&nv2d_native_modes && !present_provider && !display_fullscreen_active());
    } else assert(!display_set_impl(&desktop,same?0x118:0x111,true));
    const struct fb_device *fb=fbdev_get();
    assert(fb->present && fb->phys==0xe0400000 && fb->pitch==(same?4096u:1280u) && fb->generation!=original.generation);
    assert((console ? render_console_provider : present_provider)==&nv2d_native_modes &&
        !switches && !changing && !switching && accel_stops==1);
    assert(resources[fb->handle].state==RS_ACTIVE && !strcmp(resources[fb->handle].owner,"fbdev"));
    const struct accel_ops *ops=nv2d_mesa_native_accel(fb);
    assert(ops && ops->cpu_ready(ops->ctx));
    assert(ops->capabilities(ops->ctx)==3 && ops->fill_rect && ops->copy_rect);
    struct fb_rect fill={.x=1,.y=1,.width=4,.height=4};
    assert(!ops->fill_rect(ops->ctx,&fill,0x1234) && !ops->copy_rect(ops->ctx,&fill,12,1));
    extern uint32_t nvvieux_display_pixel(unsigned,unsigned);
    assert(nvvieux_display_pixel(2,2)==0x1234 && nvvieux_display_pixel(13,2)==0x1234);
    struct accel_cursor cursor={.mask={0xc0000000u},.image={0x80000000u},.exact_rgb=true,
        .background_rgb=0x123456,.foreground_rgb=0xabcdef};
    assert(!ops->cursor_set(ops->ctx,&cursor) && !ops->cursor_move(ops->ctx,-1,7));
    cursor.exact_rgb=false;cursor.foreground=UINT32_MAX;cursor.background=0;
    assert(!ops->cursor_set(ops->ctx,&cursor));
    assert(!ops->cursor_show(ops->ctx,true) && !ops->cursor_off(ops->ctx));
    acceleration=ops;adapter=&native_driver;
    if(console) assert(!nv2d_mesa_probe(fb->generation)); /* same retained device, no new POST */
    if(console) {
        assert(awaiting_frame && awaiting_native_frame && workers_started==1);
        assert(display_power_suspend()==-EBUSY && render_console_provider && fbdev_get()->generation==fb->generation);
        if(timeout) {
            g_ticks+=10001;display_watchdog_poll();
            assert(!awaiting_frame && render_console_provider && !switches);
        } else display_frame_complete(fb->generation,true);
        assert(!awaiting_frame);
    }
    struct render3d_service *service=calloc(1,sizeof(*service));assert(service);
    if (console) {
        assert(render3d_nouveau_backend()->attach(service,&host,original.generation)==-ENODEV);
        assert(display_render3d_adopt(original.generation)==-ENODEV);
        assert(!render3d_nouveau_backend()->prepare(fb->generation));
    }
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
    /* fx-gpunv render minor: a render client (a wined3d capability probe) opens on the same native device beside
     * the lease holder; it gets no lease object, its request reaches its file, its present is refused. The power
     * suspend or the fbdev stop below closes it with the service (nv_mesa_suspend/destroy assert none is left). */
    extern unsigned nvvieux_render_files;
    struct ciuki_w32_render3d_args r={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,
        .width=64,.height=64,.format=same?32:16,.levels=16,.token=CIUKI_DRM_RENDER_TOKEN,.generation=fb->generation};
    struct ciuki_drm_info rinfo;r.bytes=sizeof(rinfo);
    assert(!drm_dispatch(service,11,&r,&rinfo,sizeof(rinfo),fb,true));
    assert(r.context && !rinfo.front && !rinfo.back && !rinfo.color_pitch && !rinfo.flags);
    assert(drm_render_count(service)==1 && nvvieux_render_files==1 && service->drm);
    uint32_t rrecord[4]={1,2,3,4};
    r.kind=CIUKI_DRM_CONTROL;r.format=0;r.resource=5;r.bytes=sizeof(rrecord);
    assert(!drm_dispatch(service,11,&r,rrecord,sizeof(rrecord),fb,true));
    r.kind=CIUKI_DRM_PRESENT;r.resource=0;r.bytes=0;
    assert(drm_dispatch(service,11,&r,NULL,0,fb,true)==-EACCES);
    gen_t native_generation=fb->generation;
    if(console) assert(!monitor_power_run(-1) && render_console_provider && service->drm && fb->generation==native_generation);
    if(sleep_fault) {
        /* The v3.3 port's failed suspend (nv_mesa_suspend -EIO): the function is contained before the loss is
         * published, bus mastering off and INTx disabled in one Command write (mesa_pci.h nv2d_pci_contain). */
        extern void nvvieux_display_pm_refuse(int);
        extern uint16_t nvvieux_display_command(void);
        extern void nvvieux_display_master_on(void);
        nvvieux_display_master_on();
        assert((nvvieux_display_command()&4u) && !(nvvieux_display_command()&0x400u));
        nvvieux_display_pm_refuse(-EIO);
        assert(display_power_suspend()==-EIO && !power_display_saved && !power_native_retained);
        extern bool nvvieux_display_contained(void);
        assert(!(nvvieux_display_command()&4u) && (nvvieux_display_command()&0x400u) && nvvieux_display_contained());
        puts("nvvieux display: a faulted native suspend contains the function (bus master off, INTx disabled) "
             "and loses the platform PASS");
        fflush(stdout);
        _Exit(0);   /* C99 <stdlib.h>: no teardown of the lost platform */
    }
    if(sleep) {
        extern void nvvieux_display_pm_refuse(int);
        nvvieux_display_pm_refuse(-ENOMEM);
        assert(display_power_suspend()==-ENOMEM && !power_display_saved && !power_native_retained &&
            render_console_provider && fbdev_get()->present && fbdev_get()->generation!=native_generation);
        display_frame_complete(fbdev_get()->generation,true);
        nvvieux_display_pm_refuse(0);
        assert(!display_power_suspend() && power_display_saved && power_native_retained && render_console_provider);
        assert(!service->drm && !service->admission && !drm_render_count(service) && !nvvieux_render_files);
        /* Retained instance survives; the borrower retires and the framebuffer gets a fresh grant. */
        assert(!display_power_resume() && !power_display_saved && !power_native_retained);
        assert(render_console_provider==&nv2d_native_modes && fbdev_get()->present &&
            fbdev_get()->generation!=native_generation && fbdev_get()->phys==0xe0400000);
        assert(!display_fullscreen_active());
        assert(awaiting_frame);display_frame_complete(fbdev_get()->generation,true);assert(!awaiting_frame);
        native_generation=fbdev_get()->generation;
    }
    /* Actual fbdev stop closes this still-open borrowed client before
     * revocation. The provider then reclaims and restores the desktop. */
    /* fx-modeseam round 3: the return is explicit (PRESENT_RETURN), as
     * display_set_for_present passes it for a kernel return; the console
     * variant is the desktop's own mode set. */
    assert(!display_set_impl(&desktop,original.mode_id,console ? PRESENT_DESKTOP : PRESENT_RETURN));
    fb=fbdev_get();
    assert(fb->present && fb->phys==original.phys && fb->generation!=native_generation && fb->generation!=original.generation);
    assert(fb->width==original.width && fb->height==original.height && fb->pitch==original.pitch);
    assert(!render_console_provider && !present_provider && !service->drm && !service->admission &&
        (post ? switches>0 : !switches) && !changing && !switching);
    assert(!drm_render_count(service) && !nvvieux_render_files);
    assert(resources[fb->handle].state==RS_ACTIVE && !strcmp(resources[fb->handle].owner,"fbdev"));
    free(service);
    nvvieux_display_cleanup();
    free(aperture);aperture=NULL;free(window);window=NULL;
    puts("nouveau native provider + actual display/fbdev: publish, new generation, provisional GL, a render client beside it, "
         "stop/close of both, console return PASS");
    return 0;
}
