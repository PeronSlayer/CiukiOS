/* fx-fslife: execute the common display/presenter contract for each driver
 * interface model selected by the family gate. Hardware callbacks retain
 * VRAM deliberately. Real register/DRM engine qualification stays in the
 * existing family suites; these are ownership and framebuffer assertions.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_MODE_TEST_MAIN fullscreen_existing_main
#include "display_present_modes_test.c"
#undef DISPLAY_MODE_TEST_MAIN
#include "../../src/kernel/drivers/video/render3d.h"
extern int display_present_drm_control(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,
    int (*)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *));

static int model_present(void *opaque,uint32_t pid,struct ciuki_w32_render3d_args *r,
                         void *data,uint32_t bytes,const struct fb_device *fb)
{
    (void)data;(void)bytes;
    const struct display_driver *model=opaque;
    assert(model==fixture_bound_driver && model->id && pid==other.pid);
    assert(suspended && display_present_active() && r->generation==fb->generation);
    uint32_t pixel=0x315a79;
    uint16_t pixel16=0x32cf;
    return fbdev_present_native(fb->generation,0,0,fb->bpp==16 ? (void *)&pixel16 : (void *)&pixel,1);
}
static void family_cycle(const char *family,const char *path)
{
    fixture(); lifecycle_kms_sets=0;
    bool native=!strcmp(path,"native"),kms=!strcmp(path,"kms");
    struct display_driver model={.id=family,.name=family,.modes=native ? &fixture_modes : NULL};
    fixture_bound_driver=&model;
    if (native) {
        is_supersavage=native_supported=true; provider_override=model.modes;
        g_boot.display.modes[1].pitch=1280;
    }
    if (kms) kms_provider=&lifecycle_kms;
    desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
    struct proc_thread t={.process=&desktop};
    for (unsigned activation=0;activation<2;activation++) {
        memset(device.mapped,0x5a,device.size);
        struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x111,
            .scale=1,.surface={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565}};
        unsigned bios=switches,begins=native_begins,ksets=lifecycle_kms_sets;
        assert(!w32_display_call(&t,&a) && !a.error && a.result && frame_black());
        assert(suspended && display_present_active() && device.mode_id==0x111);
        assert(switches==bios+(!native && !kms) && native_begins==begins+native && lifecycle_kms_sets==ksets+kms);
        /* Intro, menus, load and play are frames on the same authority.
         * Exercise the production DRM admission, first-frame and cadence
         * boundary; a family callback is not allowed to reacquire the mode. */
        struct ciuki_w32_render3d_args r={.kind=CIUKI_DRM_PRESENT,.token=a.token,
            .generation=a.generation,.width=640,.height=480};
        for (unsigned frame=0;frame<32;frame++) {
            g_ticks+=17;
            assert(!display_present_drm_control(&model,other.pid,&r,NULL,0,model_present));
            assert(!frame_black() && suspended && display_present_active());
            assert(switches==bios+(!native && !kms) && native_begins==begins+native && lifecycle_kms_sets==ksets+kms);
        }
        /* First pass: Alt-Tab. Second: quit. In both cases the retained
         * token loses authority before the desktop may paint again. */
        a.action=W32_DISPLAY_REVOKE;
        assert(!w32_display_call(&t,&a) && !a.error && a.result);
        assert(!display_present_active() && !suspended && device.mode_id==0x118 && frame_black());
        assert(display_present_drm_control(&model,other.pid,&r,NULL,0,model_present)==-EACCES);
        display_frame_complete(device.generation,true);
    }
    kms_provider=0;
    printf("PASS fx-fslife family=%s path=%s: one entry per activation, black grant/Alt-Tab/quit, 32 retained frames, stale-token refusal\n",family,path);
}
int main(int argc,char **argv)
{
    assert(argc==3);
    reused_handoffs(); /* both successful early-return regressions, for every family */
    family_cycle(argv[1],argv[2]);
    /* Each family also exercises its clean VESA fallback, not just its
     * accelerated provider. VESA itself has only that path. */
    if (strcmp(argv[2],"firmware")) family_cycle(argv[1],"firmware");
    fixture();
    free(aperture); aperture=NULL; free(window); window=NULL;
    return 0;
}
