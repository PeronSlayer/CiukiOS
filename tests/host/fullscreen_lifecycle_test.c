/* Common production display/presenter policy, on the family gate's actual
 * register model and VRAM. SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_MODE_TEST_MAIN fullscreen_existing_main
#include "display_present_modes_test.c"
#undef DISPLAY_MODE_TEST_MAIN
#include "fullscreen_model.h"
#include <dlfcn.h>
#include "../../src/kernel/drivers/video/render3d.h"
extern int display_present_drm_control(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,
    int (*)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *));
static struct fslife_model *model;
static unsigned model_sets;
static uint16_t model_target;
static uint8_t *padding;
static unsigned padding_bytes;
static void padding_unchanged(void)
{
    unsigned row=model->width*(model->bpp/8);
    for (unsigned y=0;y<model->height && padding_bytes;y++)
        assert(!memcmp(model->pixels+y*model->pitch+row,padding+y*padding_bytes,padding_bytes));
}
static void *model_mapping(void *p,uint32_t cap,uint32_t phys,uint32_t bytes)
{ (void)p;(void)cap;(void)phys;assert(bytes<=model->pitch*model->height);return model->pixels; }
static bool model_supported(const struct fb_device *fb,uint16_t id)
{ (void)fb;return id==0x111 || id==0x114; }
static int model_prepare(const struct fb_device *fb,uint16_t id)
{ assert(fb && model_supported(fb,id));return 0; }
static int model_begin(uint16_t id)
{ assert((id==0x111 || id==0x114) && suspended && switching);model_target=id;model_sets++;return model->mode(1); }
static int model_end(void)
{ assert(suspended && switching);model_sets++;return model->mode(0); }
static void model_complete(bool recovered) { assert(recovered); }
static int model_publish(struct fb_device *fb)
{
    *fb=device;
    fb->mode_id=model_target;fb->present=true;fb->mapped=model->pixels;
    return 0;
}
static const struct display_mode_provider real_modes={.supported=model_supported,.prepare=model_prepare,
    .begin=model_begin,.set_mode=model_begin,.end=model_end,.complete=model_complete,.publish=model_publish};
static int model_kms_set(uint16_t id,uint32_t rate)
{
    assert(!rate && suspended && switching);
    model_sets++;
    int e=model->mode(id==0x111);
    if(e)return e;
    assert(!fbdev_kms_begin());
    struct fb_device next=device;next.mode_id=id;next.mapped=model->pixels;
    e=fbdev_kms_publish(&next);fbdev_kms_end(!e,false);return e;
}
static const struct display_kms_provider real_kms={.query=lifecycle_kms_query,
    .set=model_kms_set,.refresh=lifecycle_kms_refresh};
static void pixels(uint32_t expected)
{
    unsigned bytes=model->bpp/8;
    for (unsigned y=0;y<model->height;y++) for (unsigned x=0;x<model->width;x++) {
        uint32_t have=0;memcpy(&have,model->pixels+y*model->pitch+x*bytes,bytes);
        assert(have==expected);
    }
    padding_unchanged();
}
static int model_present(void *opaque,uint32_t pid,struct ciuki_w32_render3d_args *r,
                         void *data,uint32_t bytes,const struct fb_device *fb)
{
    (void)data;(void)bytes;
    assert(opaque==model && pid==other.pid);
    assert(suspended && display_present_active() && r->generation==fb->generation);
    int e=model->fill(0,0,model->width,model->height,0x32cf);
    if (!e) pixels(0x32cf); /* oracle reads actual model VRAM, not a copied fixture */
    return e;
}
static void family_cycle(bool reuse)
{
    fixture();model_sets=0;
    device.width=model->width;device.height=model->height;device.pitch=model->pitch;
    device.bpp=model->bpp;device.size=model->pitch*model->height;device.mapped=model->pixels;
    device.red_size=device.blue_size=model->bpp==16?5:8;device.green_size=model->bpp==16?6:8;
    device.red_pos=model->bpp==16?11:16;device.green_pos=model->bpp==16?5:8;
    device.blue_pos=0;device.rsvd_size=model->bpp==16?0:8;device.rsvd_pos=model->bpp==16?0:24;
    g_boot.display.modes[0]=(struct ciuki_boot_display_mode){0x118,device.width,device.height,device.bpp,device.pitch,1,0};
    g_boot.display.modes[1]=g_boot.display.modes[0];g_boot.display.modes[1].id=0x111;
    g_boot.display.modes[2]=g_boot.display.modes[1];g_boot.display.modes[2].id=0x114;
    g_boot.display.mode_count=3;
    replace_hook=model_mapping;
    provider_override=reuse?NULL:&real_modes;
    if(!reuse && !strcmp(model->family,"intel2d"))kms=&real_kms;
    if (reuse) mode_bind_error=-EBUSY;
    desktop.state=other.state=PROC_LIVE;other.personality=PROC_WIN32;
    struct proc_thread t={.process=&desktop};
    for (unsigned activation=0;activation<2;activation++) {
        /* Seed the old visible picture without touching each model's
         * scanline guards (Savage initializes its padding to 0xa5). */
        for (unsigned y=0;y<model->height;y++)
            memset(model->pixels+y*model->pitch,0x5a,model->width*(model->bpp/8));
        padding_unchanged();
        struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x111,
            .scale=1,.surface={device.width,device.height,device.pitch,device.size,
                model->bpp==16?CIUKI_PRESENT_RGB565:CIUKI_PRESENT_XRGB8888}};
        unsigned sets=model_sets;
        assert(!w32_display_call(&t,&a) && !a.error && a.result && frame_black());pixels(0);
        assert(suspended && display_present_active() && model_sets==sets+!reuse);
        struct ciuki_w32_render3d_args r={.kind=CIUKI_DRM_PRESENT,.token=a.token,
            .generation=a.generation,.width=device.width,.height=device.height};
        for (unsigned frame=0;frame<32;frame++) {
            g_ticks+=17;
            assert(!display_present_drm_control(model,other.pid,&r,NULL,0,model_present));
            assert(suspended && display_present_active() && model_sets==sets+!reuse);
        }
        /* fx-modeseam: a mode-to-mode request and a release/hide gap on
         * every actual family's callbacks and VRAM. IDs are fixture aliases;
         * exact boot-162 dimensions are covered by modeseam_test.c. */
        unsigned extra=0;
        for(unsigned change=0;change<2;change++) {
            uint32_t old=a.token,old_generation=a.generation;
            if(change){
                struct ciuki_w32_display_args hold={.action=W32_DISPLAY_COMPOSE,.first=W32_DISPLAY_BLACK,
                    .pid=other.pid,.token=a.token,.generation=a.generation};
                assert(!w32_display_call(&t,&hold) && !hold.error && hold.result && suspended);
                pixels(0);g_ticks+=1147;
            }
            a=(struct ciuki_w32_display_args){.action=W32_DISPLAY_GRANT,.pid=other.pid,
                .mode=change?0x111:0x114,.token=old,.generation=old_generation,.scale=1,
                .surface={device.width,device.height,device.width*(device.bpp/8),device.width*device.height*(device.bpp/8),
                    model->bpp==16?CIUKI_PRESENT_RGB565:CIUKI_PRESENT_XRGB8888}};
            assert(!w32_display_call(&t,&a) && !a.error && a.result && a.token!=old && suspended);
            extra+=!reuse;assert(model_sets==sets+!reuse+extra);pixels(0);
            assert(display_present_drm_control(model,other.pid,&r,NULL,0,model_present)==-EACCES);
            r.token=a.token;r.generation=a.generation;
            assert(!display_present_drm_control(model,other.pid,&r,NULL,0,model_present));pixels(0x32cf);
        }
        a.action=W32_DISPLAY_REVOKE;
        assert(!w32_display_call(&t,&a) && !a.error && a.result);
        assert(!display_present_active() && !suspended && device.mode_id==0x118 && frame_black());pixels(0);
        assert(model_sets==sets+2*!reuse+extra && !switches);
        assert(display_present_drm_control(model,other.pid,&r,NULL,0,model_present)==-EACCES);
        display_frame_complete(device.generation,true);
    }
    replace_hook=NULL;
    printf("PASS fx-fslife actual family=%s path=%s: black VRAM, 32 retained driver frames, Alt-Tab/regrant/quit, stale-token refusal\n",
           model->family,reuse?"same-layout-binding-error":"driver-callbacks");
    printf("PASS fx-modeseam actual family=%s path=%s: 2 replacements, %u programming calls, 0 desktop composes, black VRAM, old tuples refused\n",
           model->family,reuse?"same-layout-binding-error":"driver-callbacks",reuse?0u:2u);
}
int main(int argc,char **argv)
{
    assert(argc==3);
    /* RTLD_NODELETE: the family model keeps driver state in its statics across
     * sessions, as the resident kernel driver does; unloading the library at
     * exit would turn that reachable state into LeakSanitizer reports. */
    void *lib=dlopen(argv[2],RTLD_NOW|RTLD_LOCAL|RTLD_NODELETE);
    if(!lib){fprintf(stderr,"%s\n",dlerror());return 1;}
    fslife_open_fn open=(fslife_open_fn)dlsym(lib,"fslife_backend_open");assert(open);
    model=open(argv[1]);assert(model && !strcmp(model->family,argv[1]));
    assert(model->pixels && model->mode && model->fill && model->close);
    unsigned row=model->width*(model->bpp/8);
    assert(row<=model->pitch);
    padding_bytes=model->pitch-row;
    if (padding_bytes) {
        padding=malloc((size_t)padding_bytes*model->height);assert(padding);
        for (unsigned y=0;y<model->height;y++)
            memcpy(padding+y*padding_bytes,model->pixels+y*model->pitch+row,padding_bytes);
    }
    family_cycle(false);family_cycle(true);
    printf("PASS fx-fslife padding family=%s: %u guarded bytes per row\n",model->family,padding_bytes);
    free(padding);padding=NULL;
    model->close();model=NULL;
    fixture();free(aperture);aperture=NULL;free(window);window=NULL;
    assert(!dlclose(lib));return 0;
}
