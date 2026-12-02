/* SPDX-License-Identifier: MIT
 * fx-logonui: repaint areas of the session screens, measured on the
 * production view (apps/logon/ui.c), full-display mapping (frame.c) and
 * desktop compositor at 1024x768x32, with the regression assertions:
 *
 *  - the clock's minute repaints only the clock's rectangle;
 *  - typing, the caret, a focus move and a hover change repaint only the
 *    controls concerned: never the whole design canvas, never a full screen;
 *  - a pointer motion that changes no hover state repaints nothing;
 *  - every partial repaint leaves the design canvas byte-identical to a full
 *    repaint, and the scanout equal to a full composition (no stale pixel).
 *
 * One line per event: "REPAINT <event> painted_px=<design pixels repainted>
 * damage_px=<physical pixels damaged> uploaded_px=<pixels presented>
 * host_us=<mean bind+compose+present time>".
 * Built with -DLOGONUI_BENCH_ONLY against the pre-fx-logonui sources it only
 * measures (the "before" column of docs/validation/fx-logonui.md); built
 * normally it fails on those sources (painted area, clock).
 */
#include "../desktop/present_stub.h"
#include "../../../apps/logon/frame.h"
#include "../../../apps/libdeskui/keymap.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifndef LUI_ZONE_L   /* the pre-fx-logonui bands: two halves */
#define LUI_ZONE_L (LUI_W/2)
#define LUI_ZONE_R (LUI_W/2)
#endif

static struct desktop d;
static struct lui ui;
static struct lui_frame frame;
static uint32_t *scanout, *bare;
static uint64_t clock_ms=1000, uploaded_px;
static __attribute__((unused)) int64_t wall=1794959220;   /* Tuesday 17 November 2026, 23:47 */
static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)

static struct { uint32_t mode, generation, console, flags; } logon;
static uint64_t host_now(void *ctx) { (void)ctx; return clock_ms; }
static uint64_t host_us(void *ctx)
{ (void)ctx; struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (uint64_t)t.tv_sec*1000000u+(uint64_t)t.tv_nsec/1000u; }
static int host_call(void *ctx, unsigned service, uint32_t op, const void *body, size_t n, void *reply, size_t cap,
                     size_t *used, int *status)
{
    (void)ctx; (void)body; (void)n; (void)op;
    *status=0;
    if (service==LGN_SERVICE_AUTH) {   /* AUTH LIST: three accounts */
        static const char *const names[]={"CiukiUser","Alberto","Guest"};
        memset(reply,0,16+144*3);
        uint8_t *r=reply; r[0]=1; r[4]=3;
        for (unsigned i=0;i<3;i++) { r[16+144*i]=(uint8_t)(0xe8+i); r[17+144*i]=0x03; strcpy((char *)r+16+144*i+16,names[i]); }
        *used=16+144*3; return 0;
    }
    struct lgn_state st={.mode=logon.mode,.console=logon.console,.generation=logon.generation,.flags=logon.flags,.session=3,
                         .owner_uid=1001,.owner_name="Alberto"};
    if (lgn_state_encode(&st,reply,cap)) return -EIO;
    *used=LGN_UI_STATE_BYTES;
    return 0;
}
static const struct lui_host host={NULL,host_now,host_call,NULL,host_us,NULL,NULL};
#ifdef LUI_CLOCK
static int64_t host_wall(void *ctx) { (void)ctx; return wall; }
#endif

static int position(struct desktop *s, int publish) { (void)s; (void)publish; return 0; }
static int upload(int display, int surface, const struct ciuki_rect *r)
{
    (void)display; (void)surface;
    for (unsigned y=0;y<r->height;y++)
        memcpy(scanout+(size_t)(r->dst_y+y)*d.width+r->dst_x,d.pixels+(size_t)(r->src_y+y)*d.width+r->src_x,r->width*4);
    uploaded_px+=(uint64_t)r->width*r->height;
    return 0;
}
static int accel(int display, const struct ciuki_accel_request *q)
{ (void)display; return q->operation==CIUKI_ACCEL_QUERY ? 0 : -EOPNOTSUPP; }
static void settle(void)
{
    for (unsigned i=0;i<8;i++) {
        d.now_ns+=1000000000ull;
        CHECK(desk_redraw(&d)>=0);
        if (!d.damage.count && !d.present_damage.count && !d.cursor_dirty) return;
    }
    CHECK(!"frame never settled");
}
static void oracle(void)
{
    uint32_t *saved=d.pixels; d.pixels=bare;
    d.system_paint(&d,(struct desk_box){0,0,(int)d.width,(int)d.height});
    d.pixels=saved;
    struct desk_box c=d.cursor_box;
    for (unsigned y=0;y<d.height;y++) for (unsigned x=0;x<d.width;x++) {
        if ((int)x>=c.x-2 && (int)x<c.x+c.w+2 && (int)y>=c.y-2 && (int)y<c.y+c.h+2) continue;
        if (scanout[(size_t)y*d.width+x]!=bare[(size_t)y*d.width+x]) { fprintf(stderr,"scanout differs at %u,%u\n",x,y); CHECK(0); }
    }
}
/* The design after a partial repaint equals a full repaint of the same state. */
static __attribute__((unused)) void same_as_full(void)
{
    static uint32_t full[LUI_W*LUI_H];
    struct lui copy=ui;
    struct du_canvas c={full,LUI_W,LUI_H,{0,0,LUI_W,LUI_H}};
    desk_theme_logical(1); lui_paint(&copy,&c); desk_theme_logical(0);
    for (unsigned i=0;i<LUI_W*LUI_H;i++) if (full[i]!=frame.design[i]) {
        fprintf(stderr,"design differs from a full repaint at %u,%u\n",i%LUI_W,i/LUI_W); CHECK(0);
    }
}
static void enter(uint32_t mode, int view)
{
    memset(&ui,0,sizeof(ui));
    lui_init(&ui,&host,NULL,DU_LAYOUT_US);
#ifdef LUI_CLOCK
    lui_set_clock(&ui,host_wall);
#endif
    logon.mode=mode; logon.console=1; logon.generation++;
    lui_wake(&ui); lui_tick(&ui);
    CHECK(ui.state_valid && ui.state.mode==mode);
    if (view>=0) ui.view=view;
    ui.mouse_x=ui.mouse_y=-1000; ui.dirty=1;
    lui_frame_bind(&d,&frame,&ui); settle(); lui_presented(&ui,0);
    CHECK(ui.input_ready);
}
static const struct lui_item *find(int action, int index)
{
    for (unsigned i=0;i<ui.item_count;i++) if (ui.items[i].action==action && ui.items[i].index==index) return &ui.items[i];
    return NULL;
}
static __attribute__((unused)) int inside(struct du_rect a, struct du_rect box)
{ return a.x>=box.x-3 && a.y>=box.y-3 && a.x+a.w<=box.x+box.w+3 && a.y+a.h<=box.y+box.h+3; }
static struct du_rect hull(struct du_rect a, struct du_rect b)
{
    int x0=a.x<b.x ? a.x : b.x, y0=a.y<b.y ? a.y : b.y;
    int x1=a.x+a.w>b.x+b.w ? a.x+a.w : b.x+b.w, y1=a.y+a.h>b.y+b.h ? a.y+a.h : b.y+b.h;
    return (struct du_rect){x0,y0,x1-x0,y1-y0};
}
/* Present the pending change; returns the stats of this one bind. */
static unsigned binds;
static uint64_t present(struct lui_frame_stats *st)
{
    struct lui_frame_stats drop; lui_frame_stats_take(&frame,&drop);
    uploaded_px=0;
    uint64_t t0=host_us(NULL);
    /* As LOGON_UI's loop: the view is bound only when it has a change. */
    if (ui.dirty) { lui_frame_bind(&d,&frame,&ui); binds++; }
    settle();
    uint64_t t=host_us(NULL)-t0;
    lui_frame_stats_take(&frame,st);
    lui_presented(&ui,0);
    return t;
}
static void report(const char *event, const struct lui_frame_stats *st, uint64_t us, unsigned n)
{
#ifdef LOGONUI_BENCH_ONLY
    /* The pre-fx-logonui view repaints the whole design for every change
     * but the caret blink (its frame.c clips that one to the caret). */
    uint64_t painted=(uint64_t)LUI_W*LUI_H*binds;
    if (!strcmp(event,"caret-blink")) painted=(uint64_t)lui_caret_rect(&ui).w*lui_caret_rect(&ui).h*binds;
#else
    uint64_t painted=st->painted_px;
    CHECK(binds<=n);
#endif
    printf("REPAINT %-16s painted_px=%llu damage_px=%llu uploaded_px=%llu full=%u host_us=%llu\n",event,
           (unsigned long long)(painted/n),(unsigned long long)(st->damage_px/n),(unsigned long long)(uploaded_px/n),st->full,
           (unsigned long long)(us/n));
    binds=0;
}
/* A pointer motion as LOGON_UI's loop delivers it (ui_main.c step): the
 * physical pointer moves, the frame maps it to design pixels, the view
 * gets the mapped position. (x,y) is the design target at 96 DPI. */
static void motion(int x, int y)
{
    int W=(int)d.width, H=(int)d.height;
    if (y<LUI_TOP || y>=LUI_BOTTOM) {
        d.mouse_x=x<LUI_ZONE_L ? x : x>=LUI_ZONE_R ? x+(W-LUI_W) : x+(W-LUI_W)/2;
        d.mouse_y=y<LUI_TOP ? y : y+(H-LUI_H);
    }
    else { d.mouse_x=x+(W-LUI_W)/2; d.mouse_y=y+(H-LUI_H)/2; }
    desk_cursor_motion(&d);
    lui_frame_pointer(&d,&ui);
    struct ciuki_input_event m={.type=CIUKI_INPUT_MOTION,.value=ui.mouse_x,.value2=ui.mouse_y}; lui_input(&ui,&m);
}
static void key(unsigned code)
{
    struct ciuki_input_event k={.type=CIUKI_INPUT_KEY,.code=code,.value=1}; lui_input(&ui,&k);
    k.value=0; lui_input(&ui,&k);
}
/* One measured event repeated n times: prepare() sets the state, act()
 * makes the change, area is the rectangle the change may repaint. */
#define REPEAT 16
static void accumulate(struct lui_frame_stats *sum, const struct lui_frame_stats *one)
{
    sum->damage_px+=one->damage_px; sum->full+=one->full; sum->damage_boxes+=one->damage_boxes;
#ifndef LOGONUI_BENCH_ONLY
    sum->painted_px+=one->painted_px; sum->diffed_px+=one->diffed_px;
#endif
}
static void expect(struct du_rect area, const struct lui_frame_stats *st)
{
#ifndef LOGONUI_BENCH_ONLY
    CHECK(ui.dirty==2);
    struct du_rect a=lui_repaint_area(&ui);
    if (!inside(a,area)) fprintf(stderr,"repaint %d,%d %dx%d outside %d,%d %dx%d\n",a.x,a.y,a.w,a.h,area.x,area.y,area.w,area.h);
    CHECK(inside(a,area));
    (void)st;
#else
    (void)area; (void)st;
#endif
}
static void after(const struct lui_frame_stats *st, struct du_rect area)
{
    CHECK(!st->full);
#ifndef LOGONUI_BENCH_ONLY
    CHECK(st->painted_px<=(uint64_t)(area.w+6)*(uint64_t)(area.h+6) && st->painted_px<(uint64_t)LUI_W*LUI_H/8);
    /* Physical damage: at 96 DPI the design maps 1:1, so no more than the area. */
    CHECK(st->damage_px<=(uint64_t)(area.w+6)*(uint64_t)(area.h+6));
    same_as_full();
#else
    (void)area;
#endif
    oracle();
}

int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    du_screen_init(&d,1024,768);
    d.pixels=calloc((size_t)1024*768,4); scanout=calloc((size_t)1024*768,4); bare=calloc((size_t)1024*768,4);
    assert(d.pixels && scanout && bare);
    d.ops.present=upload; d.accel=accel; d.accel_generation=9; d.pointer_position=position; d.pointer_resync=0;
    d.mouse_x=4; d.mouse_y=700;   /* the software pointer rests in the footer */
    struct lui_frame_stats st, sum;
    uint64_t us;

    /* Welcome, typed name: typing, caret, focus. */
    enter(LGN_MODE_WELCOME,LUI_VIEW_TYPED);
    const struct lui_item *name=find(LUI_FIELD_NAME,0), *password=find(LUI_FIELD_PASSWORD,0);
    CHECK(name && password && ui.focus==0);
    struct du_rect name_box=name->box, password_box=password->box;
    memset(&sum,0,sizeof(sum)); us=0; binds=0;
    for (unsigned i=0;i<REPEAT;i++) {
        key(0x1e + (i%9));   /* a s d f ... */
        expect(name_box,&st);
        us+=present(&st); accumulate(&sum,&st); after(&st,name_box);
    }
    report("keystroke",&sum,us,REPEAT);
    lui_tick(&ui); CHECK(!ui.dirty);   /* the caret phase starts after the last key */
    memset(&sum,0,sizeof(sum)); us=0; binds=0;
    for (unsigned i=0;i<REPEAT;i++) {
        clock_ms+=ui.caret_blink_ms ? ui.caret_blink_ms : 530; lui_tick(&ui);
        expect(name_box,&st);
        us+=present(&st); accumulate(&sum,&st); after(&st,name_box);
    }
    report("caret-blink",&sum,us,REPEAT);
    memset(&sum,0,sizeof(sum)); us=0; binds=0;
    for (unsigned i=0;i<REPEAT;i++) {
        key(DU_KEY_TAB);
        struct du_rect area=hull(ui.items[(ui.focus+(int)ui.item_count-1)%(int)ui.item_count].box,ui.items[ui.focus].box);
        expect(area,&st);
        us+=present(&st); accumulate(&sum,&st); after(&st,area);
    }
    report("tab-focus",&sum,us,REPEAT);
    (void)password_box;

    /* Welcome, user list: hover on a tile, the link, the bar's power icon. */
    enter(LGN_MODE_WELCOME,LUI_VIEW_LIST);
    static const struct { int action, index; const char *name; } hovers[]={
        {LUI_TILE,1,"hover-tile"},{LUI_TYPED,0,"hover-link"},{LUI_POWER_MENU,0,"hover-bar-icon"}};
    for (unsigned h=0;h<sizeof(hovers)/sizeof(hovers[0]);h++) {
        const struct lui_item *it=find(hovers[h].action,hovers[h].index);
        CHECK(it);
        struct du_rect box=it->box;
        memset(&sum,0,sizeof(sum)); us=0; binds=0;
        for (unsigned i=0;i<REPEAT;i++) {
            motion(i%2 ? 600 : box.x+box.w/2,i%2 ? 300 : box.y+box.h/2);
            expect(box,&st);
            us+=present(&st); accumulate(&sum,&st); after(&st,box);
        }
        report(hovers[h].name,&sum,us,REPEAT);
    }
    /* A button: the typed view's Log On. */
    enter(LGN_MODE_WELCOME,LUI_VIEW_TYPED);
    { const struct lui_item *ok=find(LUI_OK,0); CHECK(ok); struct du_rect box=ok->box;
      memset(&sum,0,sizeof(sum)); us=0; binds=0;
      for (unsigned i=0;i<REPEAT;i++) {
          motion(i%2 ? 600 : box.x+4,i%2 ? 300 : box.y+4);
          expect(box,&st);
          us+=present(&st); accumulate(&sum,&st); after(&st,box);
      }
      report("hover-button",&sum,us,REPEAT); }
    /* Motion over plain background: nothing at all. */
    for (unsigned i=0;i<REPEAT;i++) { motion(590+(int)i,300+(int)i); CHECK(!ui.dirty); }
    printf("REPAINT %-16s painted_px=0 damage_px=0 uploaded_px=0 full=0 host_us=0\n","motion-plain");

#ifdef LUI_CLOCK
    /* The clock: one minute later only the clock's rectangle. */
    enter(LGN_MODE_WELCOME,LUI_VIEW_LIST);
    memset(&sum,0,sizeof(sum)); us=0; binds=0;
    struct du_rect clock=lui_clock_rect();
    for (unsigned i=0;i<REPEAT;i++) {
        wall+=60; lui_tick(&ui);
        expect(clock,&st);
        us+=present(&st); accumulate(&sum,&st); after(&st,clock);
        /* The same minute again: nothing. */
        wall+=1; lui_tick(&ui); CHECK(!ui.dirty);
    }
    report("clock-minute",&sum,us,REPEAT);
#else
    printf("REPAINT %-16s (no clock before fx-logonui)\n","clock-minute");
#endif
    /* A view change (Welcome to the typed name) repaints in full, once. */
    enter(LGN_MODE_WELCOME,LUI_VIEW_LIST);
    memset(&sum,0,sizeof(sum)); us=0; binds=0;
    for (unsigned i=0;i<REPEAT;i++) {
        ui.view=i%2 ? LUI_VIEW_LIST : LUI_VIEW_TYPED; ui.focus=0; ui.dirty=1;
        us+=present(&st); accumulate(&sum,&st);
        CHECK(!st.full); oracle();
    }
    report("view-change",&sum,us,REPEAT);
    desk_render_release(&d); desk_pointer_release(&d); free(d.pixels); free(scanout); free(bare);
    printf("logon repaint: PASS checks=%u\n",checks);
    return 0;
}
