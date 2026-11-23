/* SPDX-License-Identifier: MIT
 * fx-picfreeze: upd12o (T23 boot 63, uptime about 4 h): Files opened the
 * Pictures folder, the desktop logged `desktop: present failed (errno=9)`
 * and then `stall ... display=refused` every 500 ms while every frame
 * composed the whole screen (16 frames per 2 s, 12,582,912 scene pixels)
 * and its CPU present failed at once: the desktop's own output surface
 * descriptor no longer named a surface (the kernel's EBADF of
 * CIUKI_SYS_PRESENT), its display grant still answered. This replays the
 * production frame functions (desk_frame_due, desk_redraw, desktop_pause_ns,
 * desk_display_watchdog) in virtual time against a kernel model whose
 * present answers EBADF for the lost number:
 *   1. without re-creation (output_create NULL, the old desktop) the screen
 *      stays refused: the freeze, reproduced;
 *   2. with it, the first refused present re-creates the output surface from
 *      the RAM frame, the next frame presents the whole screen;
 *   3. a refusal whose cause the check cannot see (the output and the grant
 *      both answer) is recovered by the display watchdog after 3 s, never
 *      while another owner has the display (EBUSY) or the session is
 *      concealed. */
static uint64_t pf_now;
static uint64_t pf_clock(void) { return pf_now; }
#define PF_W 320u
#define PF_H 240u
#define PF_BYTES ((PF_W*PF_H*4u+4095u)&~4095u)
#define PF_FDS 128
static uint32_t *pf_pixels[PF_FDS];
static int pf_live[PF_FDS], pf_lost=-1, pf_stuck, pf_display_error;
static unsigned pf_presents, pf_refused, pf_creates, pf_closed[PF_FDS], pf_unmaps, pf_full;
static int pf_last_surface;
static int pf_present(int display, int surface, const struct ciuki_rect *r)
{
    (void)display;
    if (pf_display_error) { pf_refused++; errno=pf_display_error; return -1; }
    if (surface<0 || surface>=PF_FDS || surface==pf_lost || !pf_live[surface]) { pf_refused++; errno=EBADF; return -1; }
    if (pf_stuck) { pf_refused++; errno=EIO; return -1; }
    pf_presents++; pf_last_surface=surface;
    if (!r->dst_x && !r->dst_y && r->width==PF_W && r->height==PF_H) pf_full++;
    return 0;
}
static int pf_info(int fd, struct ciuki_surface_info *s)
{
    if (fd<0 || fd>=PF_FDS || fd==pf_lost || !pf_live[fd]) { errno=EBADF; return -1; }
    *s=(struct ciuki_surface_info){sizeof(*s),PF_W,PF_H,PF_W*4u,CIUKI_SURFACE_XRGB8888,PF_BYTES};
    return 0;
}
static void *pf_map(int fd, int prot)
{
    (void)prot;
    if (fd<0 || fd>=PF_FDS || !pf_live[fd]) { errno=EBADF; return MAP_FAILED; }
    return pf_pixels[fd];
}
static int pf_unmap(void *p, size_t n)
{
    assert(n==PF_BYTES);
    for (int fd=0;fd<PF_FDS;fd++) if (pf_pixels[fd]==p) { pf_unmaps++; return 0; }
    assert(0); return -1;
}
static int pf_close(int fd)
{
    assert(fd>=0 && fd<PF_FDS);
    pf_closed[fd]++;
    if (!pf_live[fd] || fd==pf_lost) { errno=EBADF; return -1; }
    pf_live[fd]=0; return 0;
}
static int pf_create(uint32_t w, uint32_t h, uint32_t format)
{
    assert(w==PF_W && h==PF_H && format==CIUKI_SURFACE_XRGB8888);
    /* The kernel gives the lowest free number: the lost one is free again. */
    int fd=8; while (fd<PF_FDS && (pf_live[fd] || pf_pixels[fd])) fd++;
    assert(fd<PF_FDS);
    pf_pixels[fd]=calloc(1,PF_BYTES); assert(pf_pixels[fd]);
    pf_live[fd]=1; pf_creates++;
    return fd;
}
static int pf_display_info(int fd, struct ciuki_framebuffer_info *fb)
{
    (void)fd;
    if (pf_display_error) { errno=pf_display_error; return -1; }
    *fb=(struct ciuki_framebuffer_info){.size=sizeof(*fb),.width=PF_W,.height=PF_H,.pitch=PF_W*2u,.bpp=16,.generation=5};
    return 0;
}
/* Simulated service turns for `ms`; the watchdog line is collected like the
 * production loop does (desktop.c after desktop_watchdog_frame). */
static unsigned pf_watchdog_lines;
static char pf_watchdog_last[256];
static void pf_run(struct desktop *d, uint64_t ms)
{
    uint64_t end=pf_now+ms*1000000ull;
    while (pf_now<end) {
        d->now_ns=pf_now;
        desk_scene_reconcile(d);
        if (desk_frame_due(d,pf_now)) (void)desk_redraw(d);
        char line[256];
        if (desk_display_watchdog(d,pf_now,line,sizeof(line))>=0 && line[0]) {
            pf_watchdog_lines++; snprintf(pf_watchdog_last,sizeof(pf_watchdog_last),"%s",line); fputs(line,stdout);
        }
        uint64_t wait=desktop_pause_ns(d,pf_now,0,UINT64_MAX);
        if (wait>100000000ull) wait=100000000ull;   /* the loop's own wakes (input, heartbeat) */
        if (!wait) wait=1000000;
        pf_now+=wait;
    }
}
static void pf_setup(struct desktop *d, struct desk_ops *ops)
{
    for (int fd=0;fd<PF_FDS;fd++) { free(pf_pixels[fd]); pf_pixels[fd]=NULL; pf_live[fd]=0; pf_closed[fd]=0; }
    pf_lost=-1; pf_stuck=0; pf_display_error=0;
    pf_presents=pf_refused=pf_creates=pf_unmaps=pf_full=0; pf_watchdog_lines=0; pf_watchdog_last[0]=0;
    *ops=fake_ops; ops->info=pf_info; ops->map=pf_map; ops->unmap=pf_unmap; ops->close=pf_close; ops->present=pf_present;
    desk_init(d,ops,PF_W,PF_H);
    d->time_ns=pf_clock; d->display_info=pf_display_info;
    d->saver_poll=UINT64_MAX;
    /* The output surface: number 7, its mapping is the RAM frame. */
    pf_pixels[7]=calloc(1,PF_BYTES); assert(pf_pixels[7]); pf_live[7]=1;
    d->output=7; d->display=3; d->pixels=pf_pixels[7];
    pf_now=d->now_ns=5000000000ull;
}
static void pf_teardown(struct desktop *d)
{
    desk_render_release(d);
    for (int fd=0;fd<PF_FDS;fd++) { free(pf_pixels[fd]); pf_pixels[fd]=NULL; pf_live[fd]=0; }
    d->pixels=NULL;
}
static void test_picfreeze(void)
{
    static struct desktop d; struct desk_ops ops;
    fake_reset();
    /* 1. The old desktop: the output descriptor is lost and nothing re-creates it. */
    pf_setup(&d,&ops);
    assert(!desk_redraw(&d) && pf_presents && pf_last_surface==7);   /* the first frame */
    pf_lost=7;   /* someone in the process closed number 7 (the upd12o state) */
    desk_damage_add(&d.damage,(struct desk_box){10,10,40,20},d.width,d.height);
    unsigned presents=pf_presents;
    pf_run(&d,2000);
    printf("fx-picfreeze: without re-creation refused=%u presents=%u refused_frames=%u error=%d\n",
           pf_refused,pf_presents-presents,d.refused_frames,d.frame_error);
    assert(pf_presents==presents && pf_refused>=DESK_REFUSED_FRAMES && desk_display_refused(&d) && d.frame_error==EBADF);
    assert(d.recover_failures>=1 && d.output==7 && !pf_closed[7]);   /* checked, could not re-create, never closed the number */
    pf_teardown(&d);

    /* 2. The fix: the first refused present re-creates the output surface. */
    pf_setup(&d,&ops); d.output_create=pf_create;
    assert(!desk_redraw(&d) && pf_presents>=1 && pf_last_surface==7);
    for (unsigned i=0;i<PF_W*PF_H;i++) d.pixels[i]=0x00123456u+i;   /* the RAM frame's pixels */
    uint32_t marker=d.pixels[PF_W*100+50];
    pf_lost=7;
    desk_damage_add(&d.damage,(struct desk_box){10,10,40,20},d.width,d.height);
    pf_now+=50000000ull; d.now_ns=pf_now;   /* past the next (small-damage) frame slot */
    uint64_t lost_at=pf_now;
    presents=pf_presents;
    assert(desk_frame_due(&d,pf_now));
    assert(desk_redraw(&d)<0 && d.frame_error==EBADF);   /* the refused frame, as on the T23 */
    printf("fx-picfreeze: recovered output=%d recreated=%u creates=%u unmaps=%u next_frame_ns=%llu\n",
           d.output,d.output_recreated,pf_creates,pf_unmaps,(unsigned long long)d.next_frame_ns);
    assert(d.output==8 && d.output_recreated==1 && pf_creates==1 && pf_unmaps==1 && !pf_closed[7]);
    assert(d.pixels==pf_pixels[8] && d.pixels[PF_W*100+50]==marker);   /* the RAM frame's pixels moved over */
    assert(!d.refused_frames && !d.next_frame_ns && !d.frame_valid && !d.scanout_valid);
    pf_run(&d,200);
    uint64_t recovered_ms=(pf_now-lost_at)/1000000ull;
    printf("fx-picfreeze: after re-creation presents=%u full=%u last_surface=%d failing=%llu within_ms=%llu\n",
           pf_presents-presents,pf_full,pf_last_surface,(unsigned long long)d.failing_since_ns,(unsigned long long)recovered_ms);
    assert(pf_presents>presents && pf_last_surface==8 && !d.failing_since_ns && !desk_display_refused(&d));
    assert(!pf_watchdog_lines);   /* the immediate check was enough */
    pf_teardown(&d);

    /* 3. The watchdog: a refusal the check cannot explain (the output and the
     * grant answer, every present fails with EIO). */
    pf_setup(&d,&ops); d.output_create=pf_create;
    assert(!desk_redraw(&d));
    pf_stuck=1;
    desk_damage_add(&d.damage,(struct desk_box){0,0,8,8},d.width,d.height);
    uint64_t stuck_at=pf_now;
    pf_run(&d,2900);
    assert(desk_display_refused(&d) && d.frame_error==EIO && !pf_watchdog_lines && !d.watchdog_runs);   /* not before 3 s */
    pf_run(&d,300);
    printf("fx-picfreeze: watchdog after_ms=%llu lines=%u runs=%u last=%s",(unsigned long long)((pf_now-stuck_at)/1000000ull),
           pf_watchdog_lines,d.watchdog_runs,pf_watchdog_last);
    assert(pf_watchdog_lines==1 && d.watchdog_runs==1 && strstr(pf_watchdog_last,"display-watchdog error=5 display=0 output=0 action=reset"));
    pf_run(&d,2000);   /* still stuck: at most one action per DESK_DISPLAY_WATCHDOG_NS */
    assert(d.watchdog_runs<=2 && pf_watchdog_lines<=2);
    pf_stuck=0; presents=pf_presents;
    pf_run(&d,200);
    assert(pf_presents>presents && !d.failing_since_ns && !desk_display_refused(&d));
    /* Another owner (a full-screen DOS VM, a game's lease): EBUSY is waited for, never "recovered". */
    unsigned runs=d.watchdog_runs, lines=pf_watchdog_lines;
    pf_display_error=EBUSY;
    desk_damage_add(&d.damage,(struct desk_box){0,0,8,8},d.width,d.height);
    pf_run(&d,8000);
    assert(desk_display_refused(&d) && d.frame_error==EBUSY && d.watchdog_runs==runs && pf_watchdog_lines==lines);
    /* A concealed session: the grant answers its query, presents say EBUSY. */
    pf_display_error=0; pf_run(&d,200); assert(!d.failing_since_ns);
    struct desk_ops concealed=ops; concealed.present=lockspin_present; d.ops=concealed; lockspin_hidden=1;
    desk_damage_add(&d.damage,(struct desk_box){0,0,8,8},d.width,d.height);
    pf_run(&d,8000);
    printf("fx-picfreeze: concealed frame_error=%d runs=%u lines=%u refused=%d\n",d.frame_error,d.watchdog_runs,pf_watchdog_lines,desk_display_refused(&d));
    assert(d.frame_error==EBUSY && d.watchdog_runs==runs && pf_watchdog_lines==lines && d.output==7);
    lockspin_hidden=0; d.ops=ops;
    pf_teardown(&d);
    puts("PASS fx-picfreeze: lost output descriptor (EBADF) re-created at the first refused present, display watchdog after 3 s, never for EBUSY owners");
}
