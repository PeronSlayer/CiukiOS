/* SPDX-License-Identifier: MIT
 * fx-leasecompose: the desktop composes over a paused lease whose mode is
 * not the desktop's (trial upd13f and upd13g: desktop 1024x768x32, leases
 * 640x480x16; "present_lease=compose ... desktop=1", then "[desktop]
 * turn-cost ... frames=0" for the whole composition, six of six).
 *
 * The production service-turn functions (display_poll, desk_scene_reconcile,
 * desktop_turn_frame, desktop_pause_ns) run in virtual time against a kernel
 * model that answers as the kernel does for the desktop's display grant
 * (src/kernel/proc/grants.c, core/display.c, core/display_present.c):
 *   - the grant is suspended while a lease presents (DISPLAY_INFO, PRESENT:
 *     EBUSY) and resumed while the desktop composes;
 *   - DISPLAY_INFO and DISPLAY_QUERY report the mode of the framebuffer, the
 *     leased mode during the lease;
 *   - read() answers the display change counter;
 *   - a surface is created, mapped, unmapped and closed by number.
 * The desktop model before this lane (presenter_desktop_info in
 * tests/host/display_present_test.c) answered the desktop's own size for the
 * whole lease, so the step that follows the leased mode was never run. */
#include <sys/mman.h>
#define LC_FDS 16
#define LC_FD0 900
static uint64_t lc_clock(void) { return monotonic(); }
static struct { uint32_t w,h,bpp,generation,mode; } lc_fb;
static uint32_t lc_counter;
static int lc_suspended, lc_composing, lc_pipe[2]={-1,-1};
static struct { uint32_t *pixels; uint32_t w,h; size_t bytes; int live, mapped; } lc_surface[LC_FDS];
static unsigned lc_presents, lc_full, lc_refused, lc_creates, lc_closes, lc_pauses, lc_resumes;
static unsigned lc_wrong_size;   /* presents from a surface that is not the framebuffer's size */
static int lc_create_fail, lc_present_busy;   /* a kernel that refuses: no memory for the surface, a busy display */
static unsigned lc_create_refused;
static int lc_create(uint32_t w, uint32_t h, uint32_t format)
{
    assert(format==CIUKI_SURFACE_XRGB8888 && w && h);
    if (lc_create_fail) { lc_create_refused++; errno=ENOMEM; return -ENOMEM; }
    for (int i=0;i<LC_FDS;i++) if (!lc_surface[i].live && !lc_surface[i].mapped) {
        size_t bytes=((size_t)w*h*4+CIUKI_PAGE_SIZE-1)&~(size_t)(CIUKI_PAGE_SIZE-1);
        void *p=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        assert(p!=MAP_FAILED);
        lc_surface[i].pixels=p; lc_surface[i].w=w; lc_surface[i].h=h; lc_surface[i].bytes=bytes;
        lc_surface[i].live=1; lc_creates++;
        return LC_FD0+i;
    }
    errno=EMFILE; return -1;
}
static void *lc_map(int fd, int prot)
{
    (void)prot;
    assert(fd>=LC_FD0 && fd<LC_FD0+LC_FDS && lc_surface[fd-LC_FD0].live);
    lc_surface[fd-LC_FD0].mapped=1;
    return lc_surface[fd-LC_FD0].pixels;
}
static int lc_close(int fd)
{
    if (fd<LC_FD0 || fd>=LC_FD0+LC_FDS) return -2;   /* not this model's number */
    assert(lc_surface[fd-LC_FD0].live);
    lc_surface[fd-LC_FD0].live=0; lc_closes++;
    return 0;
}
static int lc_info(int fd, struct ciuki_surface_info *s)
{
    if (fd<LC_FD0 || fd>=LC_FD0+LC_FDS || !lc_surface[fd-LC_FD0].live) return fake_ops.info(fd,s);
    *s=(struct ciuki_surface_info){sizeof(*s),lc_surface[fd-LC_FD0].w,lc_surface[fd-LC_FD0].h,lc_surface[fd-LC_FD0].w*4u,
        CIUKI_SURFACE_XRGB8888,(uint32_t)lc_surface[fd-LC_FD0].bytes};
    return 0;
}
static int lc_display_info(int fd, struct ciuki_framebuffer_info *fb)
{
    (void)fd;
    if (lc_suspended) { errno=EBUSY; return -1; }   /* grants.c grant_check: display_suspended */
    *fb=(struct ciuki_framebuffer_info){.size=sizeof(*fb),.width=lc_fb.w,.height=lc_fb.h,.pitch=lc_fb.w*(lc_fb.bpp/8),
        .bpp=(uint8_t)lc_fb.bpp,.generation=lc_fb.generation};
    return 0;
}
/* grants.c grant_present: the grant, then the surface clipped to the
 * framebuffer (desktop_clip). */
static int lc_present(int display, int surface, const struct ciuki_rect *r)
{
    (void)display;
    if (lc_suspended || lc_present_busy) { lc_refused++; errno=EBUSY; return -1; }
    if (surface<LC_FD0 || surface>=LC_FD0+LC_FDS || !lc_surface[surface-LC_FD0].live) { lc_refused++; errno=EBADF; return -1; }
    lc_presents++;
    if (lc_surface[surface-LC_FD0].w!=lc_fb.w || lc_surface[surface-LC_FD0].h!=lc_fb.h) lc_wrong_size++;
    else if (!r->dst_x && !r->dst_y && !r->src_x && !r->src_y && r->width==lc_fb.w && r->height==lc_fb.h) lc_full++;
    return 0;
}
/* display_present.c compose(): the presentation authority changes hands,
 * the mode and the tuple stay. */
static int lc_pause(struct desktop *d, int pause)
{
    (void)d;
    assert(lc_composing!=!!pause);
    lc_composing=!!pause; lc_suspended=!pause;
    if (pause) lc_pauses++; else lc_resumes++;
    return 0;
}
static void lc_mode(uint32_t w, uint32_t h, uint32_t bpp, uint32_t mode)
{
    lc_fb.w=w; lc_fb.h=h; lc_fb.bpp=bpp; lc_fb.mode=mode; lc_fb.generation+=7; lc_counter++;
    startup_display_info=(struct ciuki_display_info){.version=CIUKI_DISPLAY_VERSION,.size=sizeof(startup_display_info),
        .width=w,.height=h,.bpp=(uint8_t)bpp,.pitch=w*(bpp/8),.mode_count=2};
    startup_display_info.modes[0]=(struct ciuki_display_mode){.id=280,.width=1024,.height=768,.bpp=32,.pitch=4096,.current=mode==280};
    startup_display_info.modes[1]=(struct ciuki_display_mode){.id=273,.width=640,.height=480,.bpp=16,.pitch=1280,.current=mode==273};
}
/* One service turn in the production order (desktop.c main loop): the
 * display poll, the scene, the frame decision and the frame, the pause. */
static unsigned lc_turns, lc_frames_due, lc_stall_records;
static char lc_stall_last[400];
static void lc_run(struct desktop *d, uint64_t ms)
{
    uint64_t end=monotonic()+ms*1000000ull;
    while (monotonic()<end) {
        uint64_t now=monotonic();
        desktop_turn_begin(now); desk_turn_due_begin(&turn_due,now); turn_due.ipc_only=0;
        d->now_ns=now;
        if (d->shell && !d->power.state) desk_shell_tick(d);
        desktop_turn_heartbeat(d,now,0);
        /* The counter is read from the grant descriptor. */
        assert(write(lc_pipe[1],&lc_counter,sizeof(lc_counter))==(ssize_t)sizeof(lc_counter));
        display_poll(d);
        { uint32_t unread; while (read(lc_pipe[0],&unread,sizeof(unread))==(ssize_t)sizeof(unread)) {} }
        desk_scene_reconcile(d);
        int ready=0;
        (void)desktop_turn_frame(d,0,&ready);
        lc_turns++; lc_frames_due+=ready!=0;
        { char line[400]; int n=desktop_compose_stall(d,line,sizeof(line));   /* the loop's own call */
          if (n>0) { lc_stall_records++; snprintf(lc_stall_last,sizeof(lc_stall_last),"%s",line); fputs(line,stdout); } }
        now=monotonic();
        uint64_t wait=desktop_pause_ns(d,now,0,UINT64_MAX);
        if (wait>100000000ull) wait=100000000ull;   /* the loop's own wakes */
        if (wait<1000000ull) wait=1000000ull;       /* a turn takes time */
        desk_turn_due_sleep(&turn_due,now,wait);
        model_us+=(wait+999)/1000;
    }
}
/* A program's window that opens (the dialog over the lease): HELLO, CREATE. */
static void lc_window(struct desktop *d, int slot, unsigned w, unsigned h)
{
    int channel=FAKE_SLOT_CHANNEL(slot), surface=FAKE_SLOT_SURFACE(slot);
    fake_channel(channel); assert(desk_add_client(d,channel)==slot);
    struct ciuki_message m;
    desk_message(&m,DESK_HELLO,4); v2(d,slot,200+(uint32_t)slot,&m);
    fake_surface(surface,w,h,0x00c0ffee);
    const char *title="Quit";
    unsigned length=(unsigned)strlen(title);
    desk_message(&m,DESK_CREATE_WINDOW,16+length); m.fd_count=1; m.fds[0]=surface;
    desk_put32(m.data+4,w); desk_put32(m.data+8,h); desk_put32(m.data+12,length); memcpy(m.data+16,title,length);
    v2(d,slot,200+(uint32_t)slot,&m); assert(d->clients[slot].window);
}
/* client.c desk_v3_present_update, the transition itself (the windows that
 * decide it are the subject of tests/host/desktop/v3_test.c). */
static void lc_compose(struct desktop *d, int pause)
{
    assert(!d->v3_present_pause(d,pause));
    d->v3_lease_composed=(unsigned)pause;
    desk_lease_compose_record(d,pause);
    d->frame_valid=d->scanout_valid=d->cursor_valid=0;
    d->hw_cursor=d->hw_cursor_shown=0; d->cursor_dirty=1;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
}
/* The composed desktop against a kernel that refuses: it waits at the
 * refused-frame pace (compositor.c refused_frame_time), names the step in
 * one record while the composition is still open, and presents as soon as
 * the refusal ends. Before fx-leasecompose: a composition surface that could
 * not follow the leased mode was retried every millisecond without a record
 * (redraw_frame returned with the frame deadline unchanged), and display_poll
 * ended the refused-frame wait on every composed turn. */
static struct desktop lc_d;
static void lc_begin(struct desk_ops *ops)
{
    struct desktop *d=&lc_d;
    fake_reset(); memset(lc_surface,0,sizeof(lc_surface));
    lc_presents=lc_full=lc_refused=lc_creates=lc_closes=lc_pauses=lc_resumes=lc_wrong_size=lc_create_refused=0;
    lc_turns=lc_frames_due=0; lc_suspended=lc_composing=lc_create_fail=lc_present_busy=0; lc_fb.generation=5; lc_counter=40;
    *ops=fake_ops; ops->info=lc_info; ops->present=lc_present;
    display_info_hook=lc_display_info; surface_create_hook=lc_create; surface_map_hook=lc_map; close_hook=lc_close;
    startup_display_enabled=1;
    lc_mode(1024,768,32,280);
    desk_init(d,ops,1024,768); desk_shell_enable(d); d->sh.gate=0;
    d->time_ns=lc_clock; d->display_info=lc_display_info; d->saver_poll=UINT64_MAX;
    d->display=lc_pipe[0];
    d->output=lc_create(1024,768,CIUKI_SURFACE_XRGB8888); d->pixels=lc_map(d->output,PROT_READ|PROT_WRITE);
    d->display_counter=lc_counter; d->display_mode=280; d->accel_generation=lc_fb.generation;
    d->v3_present_pause=lc_pause;
    timing_model=1; model_us=50000000; d->now_ns=monotonic();
    memset(&turn_due,0,sizeof(turn_due));
    lc_run(d,200);
    assert(lc_presents && lc_full && !lc_wrong_size && d->width==1024 && d->height==768);
}
static void lc_lease(uint32_t w, uint32_t h, uint32_t bpp)
{
    struct desktop *d=&lc_d;
    lc_mode(w,h,bpp,273); lc_suspended=1;
    d->v3_lease_state=1; d->v3_lease_pid=28; d->v3_lease_w=w; d->v3_lease_h=h; d->v3_lease_bpp=bpp;
    d->v3_lease_tuple.token=19442; d->v3_lease_tuple.generation=lc_fb.generation;
}
static void lc_end(void)
{
    struct desktop *d=&lc_d;
    for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(d,i);
    desk_render_release(d);
    free(d->sh.wall); d->sh.wall=NULL;
    /* The desktop unmapped every output it replaced (display_poll); the last one is still mapped. */
    for (int i=0;i<LC_FDS;i++) if (lc_surface[i].pixels && lc_surface[i].pixels==d->pixels) munmap(lc_surface[i].pixels,lc_surface[i].bytes);
    memset(lc_surface,0,sizeof(lc_surface));
    d->pixels=NULL;
    display_info_hook=NULL; surface_create_hook=NULL; surface_map_hook=NULL; close_hook=NULL;
    startup_display_enabled=0;
}
static void test_leasecompose_refusals(void)
{
    struct desktop *d=&lc_d; struct desk_ops ops;
    /* 1. No surface of the leased mode's size (the kernel has no pages). */
    lc_begin(&ops); lc_lease(640,480,16); lc_run(d,300);
    lc_create_fail=1; lc_compose(d,1);
    unsigned turns=lc_turns, presents=lc_presents;
    lc_run(d,2000);
    printf("fx-leasecompose: no surface turns=%u creates_refused=%u presents=%u wrong_size=%u stall_records=%u size=%ux%u\n",
           lc_turns-turns,lc_create_refused,lc_presents-presents,lc_wrong_size,lc_stall_records,d->width,d->height);
    assert(lc_presents==presents && !lc_wrong_size && d->width==1024);   /* never the desktop's larger frame on the leased screen */
    assert(lc_turns-turns<=120);                                          /* refused-frame pace, not every millisecond */
    assert(lc_stall_records==1 && strstr(lc_stall_last,"size_wait=") && strstr(lc_stall_last," poll=surface-create") &&
           strstr(lc_stall_last,"size=1024x768") && strstr(lc_stall_last,"fb=640x480"));
    lc_run(d,3000);                                                       /* still nothing: recorded again every 2 s */
    assert(lc_stall_records==3 && lc_presents==presents && lc_turns-turns<=120);
    lc_create_fail=0;                                                     /* memory returns */
    presents=lc_presents; unsigned full=lc_full;
    lc_run(d,300);   /* within three refused-frame retries */
    assert(d->width==640 && d->height==480 && lc_presents>presents && lc_full>full && !lc_wrong_size);
    lc_run(d,5000);
    assert(lc_stall_records==3);                                          /* it presents: no further record */
    lc_end();

    /* 2. The display refuses the composed frames (EBUSY). */
    lc_begin(&ops); lc_lease(640,480,16); lc_run(d,300);
    lc_present_busy=1; lc_compose(d,1);
    turns=lc_turns; presents=lc_presents; unsigned refused=lc_refused; lc_stall_records=0;
    lc_run(d,2000);
    printf("fx-leasecompose: busy display turns=%u refused=%u refused_frames=%u stall_records=%u\n",lc_turns-turns,lc_refused-refused,d->refused_frames,lc_stall_records);
    assert(lc_presents==presents && d->width==640 && desk_display_refused(d));
    assert(lc_refused-refused<=40);                                       /* 8 at the frame rate, then every 100 ms */
    assert(lc_stall_records==1 && strstr(lc_stall_last," error=16"));
    lc_present_busy=0; presents=lc_presents; full=lc_full;
    struct ciuki_input_event resync={.type=CIUKI_INPUT_RESYNC};
    d->now_ns=monotonic(); desk_input(d,&resync);                         /* the console's return ends the wait at once */
    lc_run(d,100);
    assert(lc_presents>presents && lc_full>full);
    lc_end();

    /* 3. The pointer query refuses (a hidden console). */
    lc_begin(&ops); lc_lease(640,480,16); lc_run(d,300);
    d->pointer_position=lockspin_position; lockspin_hidden=1; d->pointer_resync=1;
    lc_compose(d,1);
    turns=lc_turns; presents=lc_presents; lc_stall_records=0;
    lc_run(d,2000);
    printf("fx-leasecompose: pointer refused turns=%u refused_frames=%u stall_records=%u\n",lc_turns-turns,d->refused_frames,lc_stall_records);
    assert(lc_presents==presents && lc_turns-turns<=60 && desk_display_refused(d));
    assert(lc_stall_records==1 && strstr(lc_stall_last,"pointer_refused="));
    lockspin_hidden=0; presents=lc_presents;
    d->now_ns=monotonic(); desk_input(d,&resync);
    lc_run(d,100);
    assert(lc_presents>presents);
    d->pointer_position=NULL;
    lc_end();
    puts("PASS fx-leasecompose refusals: no surface, busy display, refused pointer: refused-frame pace, a stall record with its step (again every 2 s), presents when the refusal ends");
}
/* fx-hlquit: trial upd13m (boot 137), Half-Life's quit confirmation over its
 * launcher's 640x480x16 mode on a 1024x768x32 desktop. The kernel answered
 * the display descriptor's read() with EBADF (the file syscall dispatcher
 * never reached the desktop descriptor layer, src/kernel/proc/
 * syscalls_file.c), so display_poll stopped at its first step and the
 * composition surface never followed the leased mode:
 *   "[desktop] lease-compose-stall ms=6597 turns=71 frames=0 ... size_wait=71
 *    ... size=1024x768 fb=640x480 ... poll=read poll_error=9".
 * This model's descriptor is a pipe and always answered, so the defect was
 * invisible here. The cases:
 *   1. the trial's descriptor (read: EBADF): the stall names the step; when
 *      read answers (the fixed kernel) the dialog is presented at 640x480;
 *   2. a lease larger than the desktop (1280x1024x16 over 1024x768x32);
 *   3. a mode change while the dialog is composed (640x480 -> 800x600 ->
 *      640x480): each mode is followed and presented whole, nothing in the
 *      old size reaches the new mode. */
static void test_hlquit_compose(void)
{
    struct desktop *d=&lc_d; struct desk_ops ops;
    /* 1. */
    lc_begin(&ops); lc_lease(640,480,16); lc_run(d,300);
    lc_compose(d,1); d->now_ns=monotonic(); lc_window(d,0,318,198);
    int display=d->display; d->display=-1;   /* read(): EBADF, as the dispatcher answered */
    unsigned presents=lc_presents, turns=lc_turns; lc_stall_records=0;
    lc_run(d,2000);
    printf("fx-hlquit: unread counter turns=%u presents=%u stall_records=%u size=%ux%u last=%s",lc_turns-turns,
           lc_presents-presents,lc_stall_records,d->width,d->height,lc_stall_last);
    assert(lc_presents==presents && !lc_wrong_size && d->width==1024 && d->height==768);
    assert(lc_stall_records==1 && strstr(lc_stall_last," poll=read poll_error=9") &&
           strstr(lc_stall_last,"size=1024x768 fb=640x480") && strstr(lc_stall_last,"size_wait="));
    d->display=display;                      /* the fixed kernel: read() is the change counter */
    unsigned full=lc_full; presents=lc_presents;
    lc_run(d,300);
    assert(d->width==640 && d->height==480 && lc_presents>presents && lc_full>full && !lc_wrong_size);
    lc_compose(d,0); lc_end();
    puts("PASS fx-hlquit unread display counter: the trial's stall (poll=read poll_error=9, size=1024x768 fb=640x480) is reproduced; with the counter readable the dialog is composed and presented whole at 640x480");
    /* 2. */
    lc_begin(&ops); lc_lease(1280,1024,16); lc_run(d,300);
    lc_compose(d,1); d->now_ns=monotonic(); lc_window(d,0,318,198);
    presents=lc_presents; full=lc_full; lc_stall_records=0;
    lc_run(d,1000);
    assert(d->width==1280 && d->height==1024 && lc_presents>presents && lc_full>full && !lc_wrong_size && !lc_refused);
    assert(!lc_stall_records);
    lc_compose(d,0);
    lc_mode(1024,768,32,280); lc_suspended=0; d->v3_lease_state=0; d->v3_lease_pid=0;
    d->frame_valid=d->scanout_valid=0;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    presents=lc_presents; full=lc_full;
    lc_run(d,500);
    assert(d->width==1024 && d->height==768 && lc_presents>presents && lc_full>full && !lc_wrong_size);
    lc_end();
    puts("PASS fx-hlquit larger lease: 1280x1024x16 over a 1024x768x32 desktop, the dialog composed and presented whole at 1280x1024; the desktop's size returns with its mode");
    /* 3. */
    lc_begin(&ops); lc_lease(640,480,16); lc_run(d,300);
    lc_compose(d,1); d->now_ns=monotonic(); lc_window(d,0,318,198);
    lc_run(d,500);
    assert(d->width==640 && d->height==480 && !lc_wrong_size);
    static const uint32_t sizes[][2]={{800,600},{640,480}};
    for (unsigned k=0;k<2;k++) {
        lc_mode(sizes[k][0],sizes[k][1],16,273);   /* the holder's new mode; the grant stays resumed while composed */
        d->v3_lease_w=sizes[k][0]; d->v3_lease_h=sizes[k][1]; d->v3_lease_tuple.generation=lc_fb.generation;
        presents=lc_presents; full=lc_full; lc_stall_records=0; unsigned wrong=lc_wrong_size;
        lc_run(d,500);
        printf("fx-hlquit: mode change with the dialog open %ux%u presents=%u full=%u wrong_size=%u\n",sizes[k][0],sizes[k][1],
               lc_presents-presents,lc_full-full,lc_wrong_size-wrong);
        assert(d->width==sizes[k][0] && d->height==sizes[k][1] && lc_presents>presents && lc_full>full);
        assert(lc_wrong_size==wrong && !lc_stall_records && !lc_refused);
    }
    lc_compose(d,0); lc_end();
    puts("PASS fx-hlquit mode change with a dialog open: 640x480 -> 800x600 -> 640x480 while composed, each mode followed and presented whole, never a frame of the old size");
}
static void test_leasecompose(void)
{
    static struct desktop d; struct desk_ops ops;
    static const struct { uint32_t w,h,bpp; const char *what; } leases[]={
        {640,480,16,"GDI/DirectDraw 640x480x16"}, {640,480,32,"CDS/OpenGL 640x480x32"},
        {640,480,8,"8-bit 640x480x8"}, {800,600,16,"800x600x16"}, {1024,768,16,"desktop size, other depth"},
    };
    assert(!pipe(lc_pipe));
    assert(!fcntl(lc_pipe[0],F_SETFL,O_NONBLOCK));
    for (unsigned k=0;k<sizeof(leases)/sizeof(leases[0]);k++) {
        fake_reset(); memset(lc_surface,0,sizeof(lc_surface));
        lc_presents=lc_full=lc_refused=lc_creates=lc_closes=lc_pauses=lc_resumes=lc_wrong_size=0;
        lc_turns=lc_frames_due=0; lc_suspended=lc_composing=0; lc_fb.generation=5; lc_counter=40;
        ops=fake_ops; ops.info=lc_info; ops.present=lc_present;
        display_info_hook=lc_display_info; surface_create_hook=lc_create; surface_map_hook=lc_map; close_hook=lc_close;
        startup_display_enabled=1;
        lc_mode(1024,768,32,280);
        desk_init(&d,&ops,1024,768); desk_shell_enable(&d); d.sh.gate=0;
        d.time_ns=lc_clock; d.display_info=lc_display_info; d.saver_poll=UINT64_MAX;
        d.display=lc_pipe[0];
        d.output=lc_create(1024,768,CIUKI_SURFACE_XRGB8888); d.pixels=lc_map(d.output,PROT_READ|PROT_WRITE);
        d.display_counter=lc_counter; d.display_mode=280; d.accel_generation=lc_fb.generation;
        d.v3_present_pause=lc_pause;
        timing_model=1; model_us=50000000; d.now_ns=monotonic();
        memset(&turn_due,0,sizeof(turn_due));
        lc_run(&d,200);
        assert(lc_presents && lc_full && !lc_wrong_size && d.width==1024 && d.height==768);

        /* The lease: the kernel sets the leased mode and suspends the grant
         * (display_present.c grant; win32_presenter.c). */
        lc_mode(leases[k].w,leases[k].h,leases[k].bpp,273); lc_suspended=1;
        d.v3_lease_state=1; d.v3_lease_pid=28; d.v3_lease_w=leases[k].w; d.v3_lease_h=leases[k].h; d.v3_lease_bpp=leases[k].bpp;
        d.v3_lease_tuple.token=19442; d.v3_lease_tuple.generation=lc_fb.generation;
        unsigned presents=lc_presents;
        lc_run(&d,1000);
        assert(lc_presents==presents && !lc_refused && d.width==1024);   /* nothing drawn under the holder */

        /* A window the desktop must show over the lease: it composes. */
        lc_compose(&d,1);
        d.now_ns=monotonic(); lc_window(&d,0,318,198);   /* the dialog, in the turn that began the composition */
        unsigned turns=lc_turns, due=lc_frames_due; uint64_t began=monotonic();
        presents=lc_presents; unsigned full=lc_full;
        lc_run(&d,2000);
        printf("fx-leasecompose: animation active=%d hold=%d preparing=%d window=%d visible=%d\n",d.animation.active,
               d.animation.hold.active,d.animation.hold.preparing,d.clients[0].window!=0,desk_scene_visible(&d,&d.clients[0]));
        printf("fx-leasecompose: %s composed ms=%llu turns=%u frames_due=%u presents=%u full=%u wrong_size=%u refused=%u "
               "size=%ux%u surfaces=%u/%u\n",leases[k].what,(unsigned long long)((monotonic()-began)/1000000ull),lc_turns-turns,
               lc_frames_due-due,lc_presents-presents,lc_full-full,lc_wrong_size,lc_refused,d.width,d.height,lc_creates,lc_closes);
        /* The composition surface is the leased mode's and the whole screen
         * was presented from it, within the first frames. */
        assert(d.width==leases[k].w && d.height==leases[k].h);
        assert(lc_presents>presents && lc_full>full && !lc_wrong_size && !lc_refused);
        /* An idle composed desktop does not turn every millisecond. */
        assert(lc_turns-turns<=200 && !lc_stall_records);

        /* The window goes away: the holder presents again, the desktop
         * draws nothing and keeps its damage. */
        lc_compose(&d,0);
        presents=lc_presents;
        lc_run(&d,500);
        assert(lc_presents==presents && !lc_refused);

        /* The lease ends: the desktop's mode returns and so does its frame. */
        lc_mode(1024,768,32,280); lc_suspended=0;
        d.v3_lease_state=0; d.v3_lease_pid=0; d.v3_lease_w=d.v3_lease_h=d.v3_lease_bpp=0;
        d.frame_valid=d.scanout_valid=0;
        desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height);
        presents=lc_presents; full=lc_full;
        lc_run(&d,500);
        assert(d.width==1024 && d.height==768 && lc_presents>presents && lc_full>full && !lc_wrong_size);

        for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
        desk_render_release(&d);
        free(d.sh.wall); d.sh.wall=NULL;
        for (int i=0;i<LC_FDS;i++) if (lc_surface[i].pixels && (lc_surface[i].live || lc_surface[i].mapped)) {
            if (lc_surface[i].pixels!=d.pixels) continue;
            munmap(lc_surface[i].pixels,lc_surface[i].bytes);
        }
        d.pixels=NULL;
        display_info_hook=NULL; surface_create_hook=NULL; surface_map_hook=NULL; close_hook=NULL;
        startup_display_enabled=0;
    }
    test_leasecompose_refusals();
    test_hlquit_compose();   /* fx-hlquit */
    native_close(lc_pipe[0]); native_close(lc_pipe[1]); lc_pipe[0]=lc_pipe[1]=-1;
    timing_model=0;
    puts("PASS fx-leasecompose: the composed desktop follows the leased mode and presents the whole screen (16/32/8 bit, other sizes), no 1 ms turns");
}
