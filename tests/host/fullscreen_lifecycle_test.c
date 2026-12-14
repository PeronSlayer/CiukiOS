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
/* fx-modeseam round 2 (review "tests"): the provider's callbacks counted
 * apart, and a session check (no end without a begin, no second end). */
static unsigned model_begins,model_set_modes,model_ends;
static bool model_begun;
static void padding_unchanged(void)
{
    unsigned row=model->width*(model->bpp/8);
    for (unsigned y=0;y<model->height && padding_bytes;y++)
        assert(!memcmp(model->pixels+y*model->pitch+row,padding+y*padding_bytes,padding_bytes));
}
static void *model_mapping(void *p,uint32_t cap,uint32_t phys,uint32_t bytes)
{ (void)p;(void)cap;(void)phys;assert(bytes<=model->pitch*model->height);return model->pixels; }
static bool model_supported(const struct fb_device *fb,uint16_t id)
{ (void)fb;return id==0x111 || id==0x114 || id==0x118; }
static int model_prepare(const struct fb_device *fb,uint16_t id)
{ assert(fb && model_supported(fb,id) && !model_begun);return 0; }
static int model_begin(uint16_t id)
{
    assert((id==0x111 || id==0x114) && suspended && switching && !model_begun);
    model_target=id;model_sets++;model_begins++;model_begun=true;return model->mode(1);
}
static int model_set(uint16_t id)
{
    assert(model_supported(NULL,id) && suspended && switching && model_begun);
    model_target=id;model_sets++;model_set_modes++;return model->mode(1);
}
static int model_end(void)
{ assert(suspended && switching && model_begun);model_begun=false;model_sets++;model_ends++;return model->mode(0); }
static void model_complete(bool recovered) { assert(recovered && !model_begun); }
static int model_publish(struct fb_device *fb)
{
    /* The listed geometry of the mode the provider set (each application
     * mode has its own size inside the family's VRAM). */
    const struct ciuki_boot_display_mode *m=listed(model_target);assert(m);
    *fb=device;
    fb->mode_id=model_target;fb->width=m->width;fb->height=m->height;fb->pitch=m->pitch;
    fb->size=m->pitch*m->height;fb->present=true;fb->mapped=model->pixels;
    return 0;
}
static const struct display_mode_provider real_modes={.supported=model_supported,.prepare=model_prepare,
    .begin=model_begin,.set_mode=model_set,.end=model_end,.complete=model_complete,.publish=model_publish};
static int model_kms_set(uint16_t id,uint32_t rate)
{
    assert(!rate && suspended && switching);
    model_sets++;
    int e=model->mode(id!=0x118);
    if(e)return e;
    assert(!fbdev_kms_begin());
    const struct ciuki_boot_display_mode *m=listed(id);assert(m);
    struct fb_device next=device;next.mode_id=id;next.mapped=model->pixels;
    next.width=m->width;next.height=m->height;next.pitch=m->pitch;next.size=m->pitch*m->height;
    e=fbdev_kms_publish(&next);fbdev_kms_end(!e,false);return e;
}
static const struct display_kms_provider real_kms={.query=lifecycle_kms_query,
    .set=model_kms_set,.refresh=lifecycle_kms_refresh};
/* Every pixel of the visible W x H rectangle (the current mode). */
static void region(unsigned w,unsigned h,uint32_t expected)
{
    unsigned bytes=model->bpp/8;
    assert(w<=model->width && h<=model->height);
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
        uint32_t have=0;memcpy(&have,model->pixels+y*model->pitch+x*bytes,bytes);
        assert(have==expected);
    }
    padding_unchanged();
}
static void pixels(uint32_t expected) { region(fbdev_get()->width,fbdev_get()->height,expected); }
static int model_present(void *opaque,uint32_t pid,struct ciuki_w32_render3d_args *r,
                         void *data,uint32_t bytes,const struct fb_device *fb)
{
    (void)data;(void)bytes;
    assert(opaque==model && pid==other.pid);
    assert(suspended && display_present_active() && r->generation==fb->generation);
    assert(fb->width<=model->width && fb->height<=model->height);
    int e=model->fill(0,0,fb->width,fb->height,0x32cf);
    if (!e) region(fb->width,fb->height,0x32cf); /* oracle reads actual model VRAM, not a copied fixture */
    return e;
}
static struct ciuki_w32_display_args mode_request(uint16_t id,const struct ciuki_w32_display_args *old)
{
    const struct ciuki_boot_display_mode *m=listed(id);assert(m);
    unsigned bytes=m->bpp/8;
    return (struct ciuki_w32_display_args){.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=id,
        .token=old ? old->token : 0,.generation=old ? old->generation : 0,.scale=1,
        .surface={m->width,m->height,m->width*bytes,m->width*m->height*bytes,
            m->bpp==16?CIUKI_PRESENT_RGB565:CIUKI_PRESENT_XRGB8888}};
}
static void family_cycle(bool reuse)
{
    fixture();model_sets=model_begins=model_set_modes=model_ends=0;model_begun=false;
    device.width=model->width;device.height=model->height;device.pitch=model->pitch;
    device.bpp=model->bpp;device.size=model->pitch*model->height;device.mapped=model->pixels;
    device.red_size=device.blue_size=model->bpp==16?5:8;device.green_size=model->bpp==16?6:8;
    device.red_pos=model->bpp==16?11:16;device.green_pos=model->bpp==16?5:8;
    device.blue_pos=0;device.rsvd_size=model->bpp==16?0:8;device.rsvd_pos=model->bpp==16?0:24;
    g_boot.display.modes[0]=(struct ciuki_boot_display_mode){0x118,device.width,device.height,device.bpp,device.pitch,1,0};
    if (reuse) {
        /* The same-layout binding error reuses the desktop's own scanout:
         * the application's modes are aliases of the desktop layout. */
        g_boot.display.modes[1]=g_boot.display.modes[0];g_boot.display.modes[1].id=0x111;
        g_boot.display.modes[2]=g_boot.display.modes[1];g_boot.display.modes[2].id=0x114;
    } else {
        /* fx-modeseam round 2 (review "tests"): each application mode has
         * its own geometry inside the family's VRAM (half and three
         * quarters of the desktop, at the desktop's pitch), so every switch
         * changes the visible rectangle, the pre-clear span and the size the
         * return restores. */
        g_boot.display.modes[1]=(struct ciuki_boot_display_mode){0x111,(device.width/2)&~7u,device.height/2,
            device.bpp,device.pitch,1,0};
        g_boot.display.modes[2]=(struct ciuki_boot_display_mode){0x114,(device.width*3/4)&~7u,device.height*3/4,
            device.bpp,device.pitch,1,0};
    }
    g_boot.display.mode_count=3;
    replace_hook=model_mapping;
    provider_override=reuse?NULL:&real_modes;
    if(!reuse && !strcmp(model->family,"intel2d"))kms=&real_kms;
    if (reuse) mode_bind_error=-EBUSY;
    desktop.state=other.state=PROC_LIVE;other.personality=PROC_WIN32;
    struct proc_thread t={.process=&desktop};
    bool callbacks=!reuse && !kms;
    for (unsigned activation=0;activation<2;activation++) {
        /* Seed the old visible picture without touching each model's
         * scanline guards (Savage initializes its padding to 0xa5). */
        for (unsigned y=0;y<model->height;y++)
            memset(model->pixels+y*model->pitch,0x5a,model->width*(model->bpp/8));
        padding_unchanged();
        struct ciuki_w32_display_args a=mode_request(0x111,NULL);
        unsigned sets=model_sets,begins=model_begins,set_modes=model_set_modes,ends=model_ends;
        assert(!w32_display_call(&t,&a) && !a.error && a.result && frame_black());pixels(0);
        assert(suspended && display_present_active() && model_sets==sets+!reuse);
        assert(model_begins==begins+callbacks && model_ends==ends && model_begun==callbacks);
        assert(fbdev_get()->width==listed(0x111)->width && fbdev_get()->height==listed(0x111)->height);
        assert(reuse || fbdev_get()->mode_id==0x111);   /* reuse keeps the desktop's own scanout */
        struct ciuki_w32_render3d_args r={.kind=CIUKI_DRM_PRESENT,.token=a.token,
            .generation=a.generation,.width=fbdev_get()->width,.height=fbdev_get()->height};
        for (unsigned frame=0;frame<32;frame++) {
            g_ticks+=17;
            assert(!display_present_drm_control(model,other.pid,&r,NULL,0,model_present));
            assert(suspended && display_present_active() && model_sets==sets+!reuse);
        }
        /* fx-modeseam: mode-to-mode requests and a release/hide gap on every
         * actual family's callbacks and VRAM: a larger mode, back to the
         * smaller one after the black hold, then the desktop's own mode
         * (review H1: still the program's mode, never the return). */
        static const uint16_t next_modes[]={0x114,0x111,0x118};
        unsigned extra=0;
        for(unsigned change=0;change<3;change++) {
            uint32_t old=a.token;
            if(change==1){
                struct ciuki_w32_display_args hold={.action=W32_DISPLAY_COMPOSE,.first=W32_DISPLAY_BLACK,
                    .pid=other.pid,.token=a.token,.generation=a.generation};
                assert(!w32_display_call(&t,&hold) && !hold.error && hold.result && suspended);
                pixels(0);g_ticks+=1147;
            }
            uint16_t id=next_modes[change];
            a=mode_request(id,&a);
            assert(!w32_display_call(&t,&a) && !a.error && a.result && a.token!=old && suspended);
            extra+=!reuse;assert(model_sets==sets+!reuse+extra);pixels(0);
            assert(model_begins==begins+callbacks && model_ends==ends && model_begun==callbacks);
            assert(model_set_modes==set_modes+(callbacks ? change+1 : 0));
            assert(fbdev_get()->width==listed(id)->width && fbdev_get()->height==listed(id)->height && frame_black());
            assert(reuse || fbdev_get()->mode_id==id);
            assert(display_present_drm_control(model,other.pid,&r,NULL,0,model_present)==-EACCES);
            r.token=a.token;r.generation=a.generation;r.width=fbdev_get()->width;r.height=fbdev_get()->height;
            assert(!display_present_drm_control(model,other.pid,&r,NULL,0,model_present));pixels(0x32cf);
        }
        a.action=W32_DISPLAY_REVOKE;
        assert(!w32_display_call(&t,&a) && !a.error && a.result);
        assert(!display_present_active() && !suspended && device.mode_id==0x118 && frame_black());
        region(model->width,model->height,0);
        assert(model_sets==sets+2*!reuse+extra && !switches);
        assert(model_begins==begins+callbacks && model_ends==ends+callbacks && !model_begun);
        assert(display_present_drm_control(model,other.pid,&r,NULL,0,model_present)==-EACCES);
        display_frame_complete(device.generation,true);
    }
    replace_hook=NULL;
    printf("PASS fx-fslife actual family=%s path=%s: black VRAM, 32 retained driver frames, Alt-Tab/regrant/quit, stale-token refusal\n",
           model->family,reuse?"same-layout-binding-error":"driver-callbacks");
    printf("PASS fx-modeseam actual family=%s path=%s: 3 replacements %ux%u -> %ux%u -> %ux%u -> desktop %ux%u, "
           "%u begins %u in-place sets %u ends, no desktop restore between modes, black VRAM, old tuples refused\n",
           model->family,reuse?"same-layout-binding-error":kms?"kms":"driver-callbacks",
           listed(0x111)->width,listed(0x111)->height,listed(0x114)->width,listed(0x114)->height,
           listed(0x111)->width,listed(0x111)->height,model->width,model->height,
           model_begins,model_set_modes,model_ends);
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
