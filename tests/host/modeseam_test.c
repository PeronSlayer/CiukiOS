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
/* fx-modeseam round 2: a provider that counts each callback and checks its
 * contract (no end without a begin, no second end/complete, no 8-bpp or
 * unqualified set_mode), with the per-family behaviours the review names:
 * set_mode -EOPNOTSUPP (Mach64, tdfx, Trident, ViRGE, Matrox, Savage 8-bit,
 * i740), supported() that refuses its own begun session (Savage !ddx, nv2d
 * !native) with switch_supported, a heap claim after the front buffer that
 * begin releases (nv2d partition 2). */
static void control(unsigned op,unsigned first);
static struct ciuki_w32_display_args tuple;
static bool strict; /* behavioural invariants also for the parent's own protocol */
/* The kernel's black-hold watchdog: the desktop's grace plus
 * display_present.c BLACK_WATCHDOG_MARGIN_MS (review L4). */
#define KERNEL_HOLD_MS (W32_DISPLAY_GRACE_MS+500u)
/* The video BIOS palette load (VBE 4F09h) for the 8-bpp leases it sets:
 * BLACK clears the DAC of an indexed scanout (display_present.c). */
static unsigned palette_loads;
int biosvm_video_palette(unsigned first,unsigned count,const uint8_t *bgr0)
{ assert(first+count<=256 && bgr0);palette_loads++;return 0; }
static unsigned begins,sets,ends,completes;
static unsigned recovery_fault;
static bool inspect_return_black;
static bool begun,own_session_refused;
static uint16_t refuse_set,unsupported;
static uint32_t preclear_limit; /* bytes of the next frame the pre-clear owns; 0: all */
static int neighbour=-1;
static bool r2_supported(const struct fb_device *fb,uint16_t id)
{ return fb && listed(id) && id!=unsupported && !(own_session_refused && begun); }
static bool r2_switch_supported(const struct fb_device *fb,uint16_t id)
{ assert(begun);return fb && listed(id) && id!=unsupported; }
static int r2_prepare(const struct fb_device *fb,uint16_t id)
{ assert(!begun);return r2_supported(fb,id) ? 0 : -EINVAL; }
static void preclear_check(uint16_t id)
{
    const struct ciuki_boot_display_mode *m=listed(id);assert(m);
    for(unsigned y=0;y<m->height;y++){
        if(preclear_limit && (y+1)*m->pitch>preclear_limit)break;
        for(unsigned x=0;x<m->width*(m->bpp/8);x++)assert(!((uint8_t *)window)[y*m->pitch+x]);
    }
}
static int r2_begin(uint16_t id)
{
    assert(!begun && suspended && switching && !fbdev_get()->present);
    const struct ciuki_boot_display_mode *m=listed(id);assert(m && (m->bpp==16 || m->bpp==32));
    preclear_check(id);
    if(neighbour>=0){resources[neighbour].state=RS_RELEASED;neighbour=-1;}
    begun=true;target=id;begins++;
    return 0;
}
static int r2_set(uint16_t id)
{
    assert(begun && suspended && switching && !fbdev_get()->present);
    const struct ciuki_boot_display_mode *m=listed(id);
    assert(m && (m->bpp==16 || m->bpp==32) && id!=unsupported);   /* review H3 */
    sets++;
    if(id==refuse_set)return -EOPNOTSUPP;                          /* review H2 */
    preclear_check(id);
    target=id;
    return 0;
}
static int r2_end(void)
{
    assert(begun && suspended && switching);
    if(inspect_return_black)for(unsigned i=0;i<present_previous.size;i++)assert(!((uint8_t *)window)[i]);
    begun=false;ends++;return 0;
}
static int r3_publish(struct fb_device *out)
{
    if(target==0x111 && recovery_fault==2){recovery_fault=0;return -EIO;}
    if(target==0x111 && recovery_fault==3){recovery_fault=0;fail_framebuffer_claim=true;}
    return publish_mode(out);
}
static void r2_complete(bool ok) { assert(!begun && ok);completes++; }
static const struct display_mode_provider r2_modes={.supported=r2_supported,.prepare=r2_prepare,
    .begin=r2_begin,.set_mode=r2_set,.end=r2_end,.complete=r2_complete,.publish=r3_publish};
static const struct display_mode_provider r2_own={.supported=r2_supported,.prepare=r2_prepare,
    .begin=r2_begin,.set_mode=r2_set,.end=r2_end,.complete=r2_complete,.publish=r3_publish,
    .switch_supported=r2_switch_supported};
static void r2_initialize(const struct display_mode_provider *p)
{
    provider_override=p;begins=sets=ends=completes=0;begun=own_session_refused=false;
    refuse_set=unsupported=0;preclear_limit=0;neighbour=-1;
    g_boot.display.modes[g_boot.display.mode_count++]=(struct ciuki_boot_display_mode){0x105,640,480,8,640,1,0};
}
/* Display Properties after the session: the desktop's own mode changes. */
static void desktop_mode_changes(void)
{
    display_frame_complete(device.generation,true);
    int e=display_set(&desktop,0x117);
    if(e)fprintf(stderr,"display_set 0x117 error=%d provider=%p begun=%d\n",e,(const void *)present_provider,(int)begun);
    assert(!e && device.mode_id==0x117);
    display_frame_complete(device.generation,true);
    assert(!display_set(&desktop,0x118) && device.mode_id==0x118);
    display_frame_complete(device.generation,true);
}
static void revoke_to_desktop(void)
{
    control(W32_DISPLAY_REVOKE,0);tuple=(struct ciuki_w32_display_args){0};
    assert(!display_present_active() && !suspended && device.mode_id==0x118 && frame_black());
    assert(!begun && !present_provider && !delegated_saved);
}
static void initialize(void)
{
    fixture();desktop.state=other.state=PROC_LIVE;other.personality=PROC_WIN32;
    app_sets=desktop_sets=desktop_composes=0;
    g_boot.display.modes[g_boot.display.mode_count++]=(struct ciuki_boot_display_mode){0x114,800,600,16,1600,1,0};
    g_boot.display.modes[g_boot.display.mode_count++]=(struct ciuki_boot_display_mode){0x117,1024,768,16,2048,1,0};
    provider_override=&seam_modes;
}
static struct ciuki_w32_display_args request_args(uint16_t id)
{
    const struct ciuki_boot_display_mode *m=listed(id);assert(m);
    unsigned bytes=m->bpp/8;
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=id,
        .surface={m->width,m->height,m->width*bytes,m->width*m->height*bytes,
            m->bpp==8 ? CIUKI_PRESENT_INDEX8 : m->bpp==32 ? CIUKI_PRESENT_XRGB8888 : CIUKI_PRESENT_RGB565}};
#ifndef MODESEAM_PARENT_REPLAY
    a.token=tuple.token;a.generation=tuple.generation;
#endif
    return a;
}
/* A request the kernel refuses: the error, tuple unchanged. */
static unsigned request_error(uint16_t id)
{
    struct ciuki_w32_display_args a=request_args(id);
    struct proc_thread t={.process=&desktop};
    assert(ciuki_w32_display_record_valid(&a));
    assert(!w32_display_call(&t,&a));
    if(!a.error)tuple=a;
    return a.error;
}
static void request(uint16_t id)
{
    struct ciuki_w32_display_args a=request_args(id);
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
#ifndef MODESEAM_TEST_MAIN
#define MODESEAM_TEST_MAIN main
#endif
int MODESEAM_TEST_MAIN(int argc,char **argv)
{
    assert(argc>=2);
    if(argc==4){
        void *lib=dlopen(argv[3],RTLD_NOW|RTLD_LOCAL|RTLD_NODELETE);assert(lib);
        fslife_open_fn open=(fslife_open_fn)dlsym(lib,"fslife_backend_open");assert(open);
        family_model=open(argv[2]);assert(family_model);
    }
    strict=argc==3 && !strcmp(argv[2],"strict");
    initialize();tuple=(struct ciuki_w32_display_args){0};
    if(!strcmp(argv[1],"launch")){
        request(0x117);release_for_mode();request(0x114);release_for_mode();request(0x111);
        assert(!strict || (desktop_sets==0 && desktop_composes==0));
        finish_case("launch",3+
#ifdef MODESEAM_PARENT_REPLAY
            2,
#else
            0,
#endif
            0);
    }else if(!strcmp(argv[1],"menu-game")){
        request(0x111);app_sets=0;release_for_mode();request(0x117);
        assert(!strict || (desktop_sets==0 && desktop_composes==0));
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
        assert(!strict || (desktop_sets==0 && desktop_composes==0));
        finish_case("game-menu",2+
#ifdef MODESEAM_PARENT_REPLAY
            2,1);
#else
            0,0);
#endif
    }else if(!strcmp(argv[1],"exit")){
        request(0x111);app_sets=0;
        release_for_mode();
        assert(!strict || (desktop_sets==0 && desktop_composes==0));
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
        /* Round 2 (review L4): the desktop revokes at its own deadline; the
         * kernel's watchdog only covers a desktop that stopped. */
        g_ticks+=KERNEL_HOLD_MS-W32_DISPLAY_GRACE_MS;display_present_poll();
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
    }else if(!strcmp(argv[1],"grace-gap")){
        /* Review L4: the program's next request reaches the desktop at its
         * own deadline (it has not revoked yet): still a replacement. */
        request(0x111);app_sets=0;release_for_mode();
        g_ticks+=W32_DISPLAY_GRACE_MS;display_present_poll();
        request(0x117);
        assert(!desktop_sets && display_present_active());
        finish_case("grace-gap",1,0);
    }else if(!strcmp(argv[1],"r3-registry")){
        r2_initialize(&r2_modes);request(0x111);
        struct ciuki_display_info query={.version=CIUKI_DISPLAY_VERSION,.size=sizeof(query)};
        struct trap_frame tf={.ebx=CIUKI_DISPLAY_REGISTRY_QUERY,.ecx=16};
        memcpy(user+16,&query,8);assert(!display_syscall(&tf));memcpy(&query,user+16,sizeof(query));
        assert(query.width==1024 && query.height==768 && query.bpp==32);
        revoke_to_desktop();display_frame_complete(device.generation,true);
        assert(!display_set(&desktop,0x117));display_frame_complete(device.generation,true);
        memcpy(user+16,&query,8);assert(!display_syscall(&tf));memcpy(&query,user+16,sizeof(query));
        assert(query.width==1024 && query.height==768 && query.bpp==16);
        puts("PASS fx-modeseam r3-registry: authoritative saved desktop during lease, current desktop after Display Properties");
    }else if(!strcmp(argv[1],"r3-selftest")){
        r2_initialize(&r2_modes);prepare_failure=true;
        struct display_lease_selftest result;
        assert(display_present_selftest(0x105,1,&result));
        assert(result.set && !result.restore && !result.resume && !suspended);
        assert(!begins && !ends && !begun && !present_provider && !delegated_saved);
        assert(!display_fullscreen_active() && !display_present_active());
        prepare_failure=false;display_frame_complete(device.generation,true);
        request(0x117);revoke_to_desktop();desktop_mode_changes();
        puts("PASS fx-modeseam r3-selftest: failed entry restoration never begins a provider, no saved session, later lease works");
    }else if(!strncmp(argv[1],"r3-recover-",11)){
        r2_initialize(&r2_modes);request(0x117);
        uint32_t old=tuple.token,gen=tuple.generation;
        const char *fault=argv[1]+11;
        if(!strcmp(fault,"refuse"))refuse_set=0x111;
        else if(!strcmp(fault,"publish"))recovery_fault=2;
        else if(!strcmp(fault,"commit"))recovery_fault=3;
        else if(!strcmp(fault,"prepare")){refuse_set=0x111;prepare_failure=true;}
        else assert(0);
        fail_selected_mode=0x111;
        struct ciuki_w32_display_args failed=request_args(0x111);
        struct proc_thread thread={.process=&desktop};
        assert(!w32_display_call(&thread,&failed) && failed.error==EIO);
        assert(device.present && device.mode_id==0x117 && device.width==1024 && device.bpp==16);
        assert(display_present_active() && suspended && begun && present_provider && delegated_saved);
        assert(begins==2 && ends==1 && completes==1 && present_previous.mode_id==0x118);
        assert(failed.token==old && failed.generation==device.generation && failed.generation!=gen);
        assert(failed.mode==0x117 && failed.surface.width==1024);
        tuple=failed;tuple.error=0;
        control(W32_DISPLAY_COMPOSE,0); /* desktop resumes with recovered generation */
        fail_selected_mode=refuse_set=0;prepare_failure=false;
        request(0x111);revoke_to_desktop();desktop_mode_changes();
        printf("PASS fx-modeseam %s: failed change keeps application and live tuple after ownership change, resume/regrant/exit work\n",argv[1]);
    }else if(!strcmp(argv[1],"r3-black")){
        r2_initialize(&r2_modes);request(0x111);
        memset(window,0x55,present_previous.size);
        inspect_return_black=true;refuse_set=0x117;
        request(0x117); /* end inspects larger desktop before firmware fallback */
        inspect_return_black=false;
        revoke_to_desktop();
        puts("PASS fx-modeseam r3-black: larger restored desktop is black inside end, before fallback");
    }else if(!strcmp(argv[1],"h1-desktop-mode")){
        /* Review H1: Half-Life at 32 bpp on the 1024x768x32 desktop, or a
         * Quake III vid_restart into it, is the game's next mode. */
        r2_initialize(&r2_modes);
        for(unsigned exit=0;exit<2;exit++){
            request(0x117);
            assert(begins==exit+1 && ends==exit && begun && device.mode_id==0x117);
            request(0x118);
            if(ends!=exit)fprintf(stderr,"H1: the switch into the desktop's mode ended the session (ends=%u)\n",ends);
            assert(ends==exit && begun && sets==exit+1 && present_provider && device.mode_id==0x118);
            assert(display_present_active() && suspended && delegated_saved && delegated_mode==0x118);
            assert(present_previous.mode_id==0x118);
            if(!exit)revoke_to_desktop();
            else {
                display_present_process_exit(&other);tuple=(struct ciuki_w32_display_args){0};
                assert(!display_present_active() && !suspended && device.mode_id==0x118 && frame_black());
                assert(!begun && !present_provider && !delegated_saved);
            }
            assert(ends==exit+1 && completes==exit+1);
            desktop_mode_changes();
        }
        printf("PASS fx-modeseam h1-desktop-mode: switch into 0x118 kept the session (set_mode), revoke and exit end it once, Display Properties and a fresh lease work\n");
    }else if(!strcmp(argv[1],"h2-refuse")){
        /* Review H2: set_mode refuses the next mode (-EOPNOTSUPP). */
        r2_initialize(&r2_modes);refuse_set=0x111;
        request(0x117);
        request(0x111);
        if(ends!=1 || completes!=1 || present_provider)
            fprintf(stderr,"H2: ends=%u completes=%u provider=%p mode=%u\n",ends,completes,(const void *)present_provider,device.mode_id);
        assert(begins==1 && sets==1 && ends==1 && completes==1 && !begun && !present_provider);
        assert(device.mode_id==0x111 && device.width==640 && device.height==480 && device.bpp==16 && device.pitch==1296);
        assert(present_previous.mode_id==0x118 && delegated_saved && delegated_mode==0x118);
        assert(strstr(mode_paths,"path=native-switch-firmware"));
        /* The program's next mode still works (the provider begins again
         * from the desktop, review L5), and so does the return. */
        request(0x117);
        assert(begins==2 && ends==1 && begun && device.mode_id==0x117 && present_previous.mode_id==0x118);
        revoke_to_desktop();
        assert(ends==2 && completes==2);
        desktop_mode_changes();
        request(0x117);revoke_to_desktop();
        assert(begins==3 && ends==3);
        printf("PASS fx-modeseam h2-refuse: one end/complete, BIOS 640x480x16 in the transaction, desktop target 0x118 kept, later leases and Display Properties work\n");
    }else if(!strcmp(argv[1],"h2-untouched")){
        /* Review H2: a switch refused before the scanout changed keeps the
         * program's mode and tuple (black, fenced) for the desktop to resume. */
        r2_initialize(&r2_modes);unsupported=0x111;
        request(0x105);                         /* indexed: the video BIOS */
        assert(!begins && !present_provider && device.mode_id==0x105);
        uint32_t generation=device.generation;
        prepare_error=-ENODEV;                  /* no video BIOS for the next mode */
        unsigned loads=palette_loads;
        unsigned error=request_error(0x111);
        if(palette_loads==loads)fprintf(stderr,"h2-untouched: BLACK loaded no DAC (error=%u)\n",error);
        assert(palette_loads>loads);             /* BLACK cleared the indexed DAC */
        assert(error==EIO && strstr(mode_failure_record,"mode=273 stage=bios-prepare"));
        assert(error && device.mode_id==0x105 && device.generation==generation && display_present_active() && suspended);
        prepare_error=0;
        control(W32_DISPLAY_COMPOSE,0);         /* the desktop resumes the kept tuple */
        assert(display_present_active() && suspended && device.mode_id==0x105);
        revoke_to_desktop();
        printf("PASS fx-modeseam h2-untouched: refused switch keeps mode 0x105 and its tuple (error=%u), resume and return work\n",error);
    }else if(!strcmp(argv[1],"h3-indexed")){
        /* Review H3 (fx-ddraw8): an 8-bpp switch never reaches a provider
         * without lease_prepare/lease_palette; the video BIOS sets it. */
        r2_initialize(&r2_modes);
        request(0x117);request(0x105);
        assert(begins==1 && !sets && ends==1 && completes==1 && !begun && !present_provider);
        assert(device.mode_id==0x105 && device.bpp==8 && strstr(mode_paths,"path=native-switch-firmware"));
        revoke_to_desktop();
        assert(ends==1 && completes==1);
        desktop_mode_changes();
        printf("PASS fx-modeseam h3-indexed: 16 -> 8 bpp leaves the provider once, BIOS sets 0x105\n");
    }else if(!strcmp(argv[1],"h3-unsupported")){
        /* Review H3: supported() refuses the next mode: no set_mode. */
        r2_initialize(&r2_modes);unsupported=0x111;
        request(0x117);request(0x111);
        assert(begins==1 && !sets && ends==1 && !begun && !present_provider && device.mode_id==0x111);
        revoke_to_desktop();
        printf("PASS fx-modeseam h3-unsupported: unqualified mode leaves the provider, BIOS sets 0x111\n");
    }else if(!strcmp(argv[1],"h3-own-session")){
        /* Guard: Savage/nv2d supported() refuses its own begun session; the
         * switch_supported hook keeps their in-place switch. */
        r2_initialize(&r2_own);own_session_refused=true;
        request(0x117);request(0x114);request(0x118);
        assert(begins==1 && sets==2 && !ends && begun && device.mode_id==0x118);
        revoke_to_desktop();
        assert(ends==1 && completes==1);
        printf("PASS fx-modeseam h3-own-session: switch_supported keeps set_mode in place (sets=%u)\n",sets);
    }else if(!strcmp(argv[1],"m4-neighbour")){
        /* Review M4: a heap claim right after the front buffer (nv2d
         * partition 2) is never claimed by the pre-clear; the provider frees
         * it in begin, the clear after the commit blackens the rest. */
        r2_initialize(&r2_modes);
        device.width=640;device.height=480;device.pitch=1280;device.bpp=16;device.size=1280*480;device.mode_id=0x111;
        device.red_size=5;device.red_pos=11;device.green_size=6;device.green_pos=5;device.blue_size=5;device.blue_pos=0;
        device.rsvd_size=device.rsvd_pos=0;
        resources[device.handle].end=device.phys+device.size;
        struct fb_device small=device;
        assert(!fbdev_change_begin());
        memset(window,0x55,2048*768);
        assert(!fbdev_change_commit(&small));fbdev_change_end();
        neighbour=registry_claim(RES_MMIO,device.phys+device.size,device.phys+device.size+0x200000,"nv2d-heap",false);
        assert(neighbour>0);
        preclear_limit=device.size;
        request(0x117);
        assert(begins==1 && begun && neighbour<0 && device.mode_id==0x117 && frame_black());
        control(W32_DISPLAY_REVOKE,0);tuple=(struct ciuki_w32_display_args){0};
        assert(!display_present_active() && !begun && device.mode_id==0x111);
        printf("PASS fx-modeseam m4-neighbour: no claim over the neighbouring heap, black 1024x768x16 after the commit\n");
    }else if(!strcmp(argv[1],"l5-firmware")){
        /* Review L5: a lease the video BIOS set, then a mode a provider
         * takes: the provider begins from the desktop, never from the
         * application's mode, and the return ends it. */
        r2_initialize(&r2_modes);
        request(0x105);
        assert(!begins && !present_provider && device.mode_id==0x105);
        request(0x117);
        assert(begins==1 && begun && present_provider && present_previous.mode_id==0x118 && device.mode_id==0x117);
        assert(strstr(mode_paths,"mode=279 path=native-driver result=0"));
        revoke_to_desktop();
        assert(ends==1 && completes==1);
        desktop_mode_changes();
        printf("PASS fx-modeseam l5-firmware: BIOS lease -> provider lease begins from 0x118, return ends it\n");
    }else abort();
    free(aperture);free(window);free(firmware_window);
    if(family_model)family_model->close();
    return 0;
}
