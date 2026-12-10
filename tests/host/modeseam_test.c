/* Boot 162 mode requests on the production lease + display + fbdev path.
 * Hardware callbacks are counted independently of lease publication.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_MODE_TEST_MAIN modeseam_existing_main
#ifndef MODESEAM_FIXTURE
#define MODESEAM_FIXTURE "display_present_modes_test.c"
#endif
#include MODESEAM_FIXTURE
#include <dlfcn.h>
#include "fullscreen_model.h"

static unsigned app_sets, desktop_sets, desktop_composes;
static uint16_t target;
static struct fslife_model *family_model;
static bool supported(const struct fb_device *fb,uint16_t id)
{ return fb && listed(id); }
static int prepare(const struct fb_device *fb,uint16_t id)
{ return supported(fb,id) ? 0 : -EINVAL; }
static int begin_mode(uint16_t id)
{
    assert(suspended && switching && !fbdev_get()->present);
    const struct ciuki_boot_display_mode *m=listed(id);assert(m);
    /* Check before the hardware setter can unblank, including expansion
     * beyond the old framebuffer. Post-publication clearing is too late. */
    for(unsigned y=0;y<m->height;y++)for(unsigned x=0;x<m->width*(m->bpp/8);x++)
        assert(!((uint8_t *)window)[y*m->pitch+x]);
    target=id;app_sets++;
    return family_model ? family_model->mode(1) : 0;
}
static int end_mode(void)
{
    assert(suspended && switching);desktop_sets++;
    return family_model ? family_model->mode(0) : 0;
}
static void complete_mode(bool ok) { assert(ok); }
static int publish_mode(struct fb_device *out)
{
    const struct ciuki_boot_display_mode *m=listed(target);assert(m);
    *out=(struct fb_device){.mode_id=target,.phys=0xe0000000,.size=m->pitch*m->height,
        .width=m->width,.height=m->height,.pitch=m->pitch,.bpp=m->bpp,
        .red_size=m->bpp==16?5:8,.red_pos=m->bpp==16?11:16,
        .green_size=m->bpp==16?6:8,.green_pos=m->bpp==16?5:8,.blue_size=m->bpp==16?5:8};
    return 0;
}
static const struct display_mode_provider seam_modes={.supported=supported,.prepare=prepare,
    .begin=begin_mode,.set_mode=begin_mode,.end=end_mode,.complete=complete_mode,.publish=publish_mode};
static void initialize(void)
{
    fixture();desktop.state=other.state=PROC_LIVE;other.personality=PROC_WIN32;
    app_sets=desktop_sets=desktop_composes=0;
    g_boot.display.modes[g_boot.display.mode_count++]=(struct ciuki_boot_display_mode){0x114,800,600,16,1600,1,0};
    g_boot.display.modes[g_boot.display.mode_count++]=(struct ciuki_boot_display_mode){0x117,1024,768,16,2048,1,0};
    provider_override=&seam_modes;
}
static struct ciuki_w32_display_args tuple;
static void request(uint16_t id)
{
    const struct ciuki_boot_display_mode *m=listed(id);assert(m);
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=id,
        .surface={m->width,m->height,m->width*2,m->width*m->height*2,CIUKI_PRESENT_RGB565}};
#ifndef MODESEAM_PARENT_REPLAY
    a.token=tuple.token;a.generation=tuple.generation;
#endif
    struct proc_thread t={.process=&desktop};
    assert(ciuki_w32_display_record_valid(&a));
    uint32_t old=tuple.token;
    assert(!w32_display_call(&t,&a));
    if(a.error)fprintf(stderr,"mode=%x error=%u path=%s cost=%s suspended=%u\n",id,a.error,mode_paths,transition_costs,suspended);
    assert(a.result && !a.error);
    assert(a.token && a.token!=old && frame_black() && suspended);
    if(old){
        struct proc_thread client={.process=&other};
        struct ciuki_w32_display_args stale={.action=W32_DISPLAY_FRAME,.token=old,.generation=tuple.generation};
        assert(!w32_display_call(&client,&stale) && stale.error==EACCES);
    }
    tuple=a;
}
static void control(unsigned op,unsigned first)
{
    struct ciuki_w32_display_args a={.action=op,.pid=other.pid,.token=tuple.token,
        .generation=tuple.generation,.first=first};
    struct proc_thread t={.process=&desktop};
    assert(ciuki_w32_display_record_valid(&a));
    assert(!w32_display_call(&t,&a) && a.result && !a.error);
    if(op==W32_DISPLAY_COMPOSE && first==1)desktop_composes++;
}
static void release_for_mode(void)
{
#ifdef MODESEAM_PARENT_REPLAY
    control(W32_DISPLAY_REVOKE,0);tuple=(struct ciuki_w32_display_args){0};
    display_frame_complete(device.generation,true);
#else
    control(W32_DISPLAY_COMPOSE,W32_DISPLAY_BLACK);
    assert(suspended && display_present_active() && frame_black());
#endif
}
static void finish_case(const char *name,unsigned sets,unsigned composes)
{
    assert(app_sets+desktop_sets==sets && desktop_composes==composes);
    printf("PASS fx-modeseam %s variant=%s app_sets=%u desktop_sets=%u desktop_composes=%u\n",
        name,
#ifdef MODESEAM_PARENT_REPLAY
        "parent",
#else
        "fix",
#endif
        app_sets,desktop_sets,desktop_composes);
    if(display_present_active())control(W32_DISPLAY_REVOKE,0);
    tuple=(struct ciuki_w32_display_args){0};
}
int main(int argc,char **argv)
{
    assert(argc>=2);
    if(argc==4){
        void *lib=dlopen(argv[3],RTLD_NOW|RTLD_LOCAL|RTLD_NODELETE);assert(lib);
        fslife_open_fn open=(fslife_open_fn)dlsym(lib,"fslife_backend_open");assert(open);
        family_model=open(argv[2]);assert(family_model);
    }
    initialize();tuple=(struct ciuki_w32_display_args){0};
    if(!strcmp(argv[1],"launch")){
        request(0x117);release_for_mode();request(0x114);release_for_mode();request(0x111);
        finish_case("launch",3+
#ifdef MODESEAM_PARENT_REPLAY
            2,
#else
            0,
#endif
            0);
    }else if(!strcmp(argv[1],"menu-game")){
        request(0x111);app_sets=0;release_for_mode();request(0x117);
        finish_case("menu-game",1+
#ifdef MODESEAM_PARENT_REPLAY
            1,
#else
            0,
#endif
            0);
    }else if(!strcmp(argv[1],"game-menu")){
        request(0x117);app_sets=0;
#ifdef MODESEAM_PARENT_REPLAY
        control(W32_DISPLAY_COMPOSE,1);
#else
        control(W32_DISPLAY_COMPOSE,W32_DISPLAY_BLACK);
#endif
        release_for_mode();g_ticks+=1147;request(0x114);release_for_mode();request(0x111);
        finish_case("game-menu",2+
#ifdef MODESEAM_PARENT_REPLAY
            2,1);
#else
            0,0);
#endif
    }else if(!strcmp(argv[1],"exit")){
        request(0x111);app_sets=0;
        release_for_mode();
#ifndef MODESEAM_PARENT_REPLAY
        assert(!desktop_sets && suspended);
#endif
        display_present_process_exit(&other);
        assert(!display_present_active() && !suspended && device.mode_id==0x118 && frame_black());
        finish_case("exit",1,0);
    }else if(!strcmp(argv[1],"grace")){
        request(0x111);app_sets=0;release_for_mode();
        g_ticks+=W32_DISPLAY_GRACE_MS-1;display_present_poll();
        assert(display_present_active() && suspended && !desktop_sets);
        g_ticks++;display_present_poll();
        assert(!display_present_active() && !suspended && device.mode_id==0x118 && frame_black());
        finish_case("grace",1,0);
    }else if(!strcmp(argv[1],"grow")){
        device.width=640;device.height=480;device.pitch=1280;device.bpp=16;device.size=1280*480;device.mode_id=0x111;
        device.red_size=5;device.red_pos=11;device.green_size=6;device.green_pos=5;device.blue_size=5;device.blue_pos=0;
        device.rsvd_size=device.rsvd_pos=0;
        resources[device.handle].end=device.phys+device.size;
        /* The change window models the same VRAM after its old alias is
         * revoked. Poison it before the production pre-clear runs. */
        struct fb_device small=device;
        assert(!fbdev_change_begin());
        memset(window,0x55,2048*768);
        assert(!fbdev_change_commit(&small));fbdev_change_end();
        request(0x117);
        finish_case("grow",1,0);
    }else if(!strcmp(argv[1],"direct")){
        request(0x117);app_sets=0;request(0x111);
        finish_case("direct",1,0);
    }else abort();
    free(aperture);free(window);free(firmware_window);
    if(family_model)family_model->close();
    return 0;
}
