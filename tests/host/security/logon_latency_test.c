/* SPDX-License-Identifier: MIT
 * fx-logon-latency: trusted-screen latency regressions on the production
 * LOGON_UI view, frame and desktop compositor at the T23 mode (1024x768x32).
 *
 *  1. settle: after a RESYNC/ATTENTION a HIDDEN answer is asked again within
 *     LUI_SETTLE_QUERY_MS (was LUI_HIDDEN_QUERY_MS = 2000 ms: the T23 logoff
 *     measured trusted_ms=2150..2179); progress screens re-ask at 50 ms.
 *  2. hover: a motion that keeps the hover set repaints nothing.
 *  3. damage-only: a keystroke or a hover change damages only the pixels whose
 *     design source changed, and the scanout still equals a full repaint.
 *  4. cache: the static layer is reused, rebuilt on a theme/appearance change
 *     or lui_static_invalidate, and always byte-identical to a direct paint;
 *     a mode change (new screen size) rebuilds the sampling tables and
 *     damages the whole screen once.
 *  5. cost: the first trusted frame and an input frame stay inside the T23
 *     budget of the counted-work model (constants below, see the report).
 */
#include "../desktop/present_stub.h"
#include "../../../apps/logon/frame.h"
#include "../../../apps/desktop/appearance.h"
#include "../../../apps/libdeskui/keymap.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---- T23 counted-work model ---------------------------------------------
 * Pentium III-M 1.13 GHz, PC133 SDRAM, Savage IX on AGP, 1024x768x32.
 * compose: one table lookup, one load, one store per pixel, store bound
 *   (about 150 Mpixel/s): 8 cycles per composed pixel.
 * static copy and design diff: 1.2 MB streams at 300 MB/s (copy) and
 *   400 MB/s (two-buffer compare).
 * upload: the kernel copies the damaged rectangle into the write-combined
 *   framebuffer; 100 MB/s is a conservative rate for that path.
 * The pre-change compose evaluated design_col per pixel: three divisions by
 *   run-time values (logical() twice, sample() once; 39-cycle unpipelined DIV
 *   on the P6 core; divisions by constants become multiplications) plus about
 *   40 cycles of other work, so 160 cycles per pixel. It is printed for
 *   comparison only; it agrees with the T23 logs, where the whole first frame
 *   after the 2000 ms wait took at most 179 ms. */
#define T23_MHZ 1130u
#define COMPOSE_CYCLES 8u
#define OLD_COMPOSE_CYCLES 160u
#define COPY_MB_S 300u
#define DIFF_MB_S 400u
#define UPLOAD_MB_S 100u

static struct desktop d;
static struct lui ui;
static struct lui_frame frame;
static uint32_t *scanout, *bare;
static uint64_t clock_ms=1000, uploaded_px;
static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)

/* ---- scripted LOGON ------------------------------------------------------ */
static struct { uint32_t mode, generation, console, flags; unsigned queries; } logon;
static uint64_t host_now(void *ctx) { (void)ctx; return clock_ms; }
static uint64_t host_us(void *ctx)
{ (void)ctx; struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (uint64_t)t.tv_sec*1000000u+(uint64_t)t.tv_nsec/1000u; }
static int host_call(void *ctx, unsigned service, uint32_t op, const void *body, size_t n, void *reply, size_t cap,
                     size_t *used, int *status)
{
    (void)ctx; (void)body; (void)n;
    *status=0;
    if (service==LGN_SERVICE_AUTH) {   /* AUTH LIST: one account */
        CHECK(op==LGN_AUTH_LIST && cap>=16+144);
        memset(reply,0,16+144);
        uint8_t *r=reply; r[0]=1; r[4]=1;
        r[16]=0xe8; r[17]=0x03;   /* uid 1000 */
        strcpy((char *)r+32,"CiukiUser");
        *used=16+144; return 0;
    }
    CHECK(op==LGN_OP_UI_STATE && cap==LGN_UI_STATE_BYTES);
    logon.queries++;
    struct lgn_state st={.mode=logon.mode,.console=logon.console,.generation=logon.generation,.flags=logon.flags};
    CHECK(!lgn_state_encode(&st,reply,cap)); *used=LGN_UI_STATE_BYTES;
    return 0;
}
static const struct lui_host host={NULL,host_now,host_call,NULL,host_us,NULL,NULL};

/* ---- display services ---------------------------------------------------- */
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
static void screen_setup(unsigned w, unsigned h)
{
    du_screen_init(&d,w,h);
    d.pixels=calloc((size_t)w*h,4); scanout=calloc((size_t)w*h,4); bare=calloc((size_t)w*h,4);
    assert(d.pixels && scanout && bare);
    d.ops.present=upload; d.accel=accel; d.accel_generation=9; d.pointer_position=position;
    d.pointer_resync=0;
    d.mouse_x=4; d.mouse_y=4;   /* the software pointer stays in the top-left band */
}
static void screen_cleanup(void)
{ desk_render_release(&d); desk_pointer_release(&d); free(d.pixels); free(scanout); free(bare); }
static void settle(void)
{
    for (unsigned i=0;i<8;i++) {
        d.now_ns+=1000000000ull;
        CHECK(desk_redraw(&d)>=0);
        if (!d.damage.count && !d.present_damage.count && !d.cursor_dirty) return;
    }
    CHECK(!"frame never settled");
}
static uint64_t damage_area(void)
{ uint64_t a=0; for (unsigned i=0;i<d.damage.count;i++) a+=(uint64_t)d.damage.boxes[i].w*d.damage.boxes[i].h; return a; }
/* The scanout equals a full repaint of the scene outside the pointer box. */
static void oracle(void)
{
    uint32_t *saved=d.pixels; d.pixels=bare;
    d.system_paint(&d,(struct desk_box){0,0,(int)d.width,(int)d.height});
    d.pixels=saved;
    struct desk_box c=d.cursor_box;
    for (unsigned y=0;y<d.height;y++) for (unsigned x=0;x<d.width;x++) {
        if ((int)x>=c.x-2 && (int)x<c.x+c.w+2 && (int)y>=c.y-2 && (int)y<c.y+c.h+2) continue;
        if (scanout[(size_t)y*d.width+x]!=bare[(size_t)y*d.width+x]) {
            fprintf(stderr,"scanout differs at %u,%u\n",x,y); CHECK(0);
        }
    }
}
static void ui_setup(uint32_t mode, int view)
{
    memset(&ui,0,sizeof(ui));
    lui_init(&ui,&host,NULL,DU_LAYOUT_US);
    logon.mode=mode; logon.console=1; logon.generation++;
    lui_wake(&ui); lui_tick(&ui);
    CHECK(ui.state_valid && ui.state.mode==mode);
    ui.view=view;
}
static const struct lui_item *find(int action)
{
    for (unsigned i=0;i<ui.item_count;i++) if (ui.items[i].action==action) return &ui.items[i];
    return NULL;
}
static void ready(void)
{
    lui_frame_bind(&d,&frame,&ui); settle(); lui_presented(&ui,0);
    CHECK(ui.input_ready);
}
/* fx-logonui: the static copy and the design compare cover only the
 * repainted rectangle (painted_px, diffed_px), no longer the whole design. */
static double model_us(const struct lui_frame_stats *s, uint64_t uploaded, int diff)
{
    double us=(double)s->composed_px*COMPOSE_CYCLES/T23_MHZ;
    us+=(double)s->painted_px*4/COPY_MB_S;                /* static layer copy */
    if (diff) us+=(double)s->diffed_px*4*2/DIFF_MB_S;     /* design compare */
    us+=(double)uploaded*4/UPLOAD_MB_S;
    return us;
}

int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);

    /* 1. settle: logoff. The kernel concealed the session (RESYNC queued);
     * LOGON has not seen it yet and still answers HIDDEN. */
    memset(&ui,0,sizeof(ui)); lui_init(&ui,&host,NULL,DU_LAYOUT_US);
    logon.mode=LGN_MODE_HIDDEN; logon.console=1; logon.generation=1;
    lui_wake(&ui); lui_tick(&ui);
    CHECK(!ui.visible && ui.next_query==clock_ms+LUI_HIDDEN_QUERY_MS);
    clock_ms+=500;
    struct ciuki_input_event resync={.type=CIUKI_INPUT_RESYNC};
    lui_input(&ui,&resync); lui_tick(&ui);
    CHECK(!ui.visible);
    uint64_t conceal=clock_ms;
    logon.mode=LGN_MODE_ENDING; logon.generation++;   /* LOGON's next turn */
    while (!ui.visible && clock_ms<conceal+LUI_HIDDEN_QUERY_MS+100) { clock_ms+=1; lui_tick(&ui); }
    printf("settle: logoff screen visible %llu ms after the HIDDEN answer (was %u ms)\n",
           (unsigned long long)(clock_ms-conceal),LUI_HIDDEN_QUERY_MS);
    CHECK(ui.visible && ui.state.mode==LGN_MODE_ENDING && clock_ms-conceal<=LUI_SETTLE_QUERY_MS);
    /* A progress screen re-asks at LUI_PROGRESS_QUERY_MS: Welcome follows. */
    CHECK(ui.next_query==clock_ms+LUI_PROGRESS_QUERY_MS);
    uint64_t ending=clock_ms;
    logon.mode=LGN_MODE_WELCOME; logon.generation++;
    while (ui.state.mode!=LGN_MODE_WELCOME && clock_ms<ending+LUI_QUERY_MS+10) { clock_ms+=1; lui_tick(&ui); }
    CHECK(ui.state.mode==LGN_MODE_WELCOME && clock_ms-ending<=LUI_PROGRESS_QUERY_MS && ui.list_valid && ui.count==1);
    CHECK(ui.next_query==clock_ms+LUI_QUERY_MS);   /* idle Welcome keeps the slow cadence */
    /* The settle window ends: an unrelated HIDDEN state is polled slowly again. */
    logon.mode=LGN_MODE_HIDDEN; logon.generation++;
    lui_input(&ui,&resync); lui_tick(&ui);
    CHECK(!ui.visible && ui.next_query==clock_ms+LUI_SETTLE_QUERY_MS);
    clock_ms+=LUI_SETTLE_MS; lui_tick(&ui);
    CHECK(!ui.visible && ui.next_query==clock_ms+LUI_HIDDEN_QUERY_MS);
    /* ATTENTION (Ctrl+Alt+Del) opens the same window. */
    struct ciuki_input_event att={.type=CIUKI_INPUT_ATTENTION,.code=CIUKI_SECURITY_SECURE_ATTENTION};
    lui_input(&ui,&att);
    CHECK(!ui.visible && ui.next_query==clock_ms+LUI_SETTLE_QUERY_MS);
    /* The shutdown screen is a progress screen; "safe to turn off" is not. */
    logon.mode=LGN_MODE_POWER; logon.generation++; clock_ms+=LUI_SETTLE_QUERY_MS; lui_tick(&ui);
    CHECK(ui.visible && ui.next_query==clock_ms+LUI_PROGRESS_QUERY_MS);
    logon.flags=LGN_STATE_POWER_STOPPED; logon.generation++; clock_ms+=LUI_PROGRESS_QUERY_MS; lui_tick(&ui);
    CHECK(ui.next_query==clock_ms+LUI_QUERY_MS);
    logon.flags=0;
    puts("settle: HIDDEN after a domain switch re-asked in 10 ms, progress screens in 50 ms, idle screens unchanged PASS");

    /* 2.+3. hover and damage-only on the T23 mode. */
    screen_setup(1024,768);
    ui_setup(LGN_MODE_WELCOME,LUI_VIEW_TYPED);
    ready();
    const struct lui_item *field=find(LUI_FIELD_NAME);
    CHECK(field);
    CHECK(ui.focus==0 && ui.items[0].action==LUI_FIELD_NAME);
    /* Motion inside empty background: no repaint. */
    struct ciuki_input_event m={.type=CIUKI_INPUT_MOTION,.value=600,.value2=300};
    lui_input(&ui,&m); CHECK(!ui.dirty);
    m.value=610; m.value2=310; lui_input(&ui,&m); CHECK(!ui.dirty);
    /* fx-logonui: onto the Log On button, which lightens under the pointer:
     * a partial repaint of that button only, then nothing while it stays. */
    const struct lui_item *ok=find(LUI_OK);
    CHECK(ok);
    m.value=ok->box.x+2; m.value2=ok->box.y+2; lui_input(&ui,&m);
    { struct du_rect a=lui_repaint_area(&ui);
      CHECK(ui.dirty==2 && a.x>=ok->box.x-3 && a.y>=ok->box.y-3 && a.x+a.w<=ok->box.x+ok->box.w+3 && a.y+a.h<=ok->box.y+ok->box.h+3); }
    lui_frame_bind(&d,&frame,&ui); settle(); oracle();
    m.value=ok->box.x+4; lui_input(&ui,&m); CHECK(!ui.dirty);
    /* Typing: only the field's pixels. */
    struct ciuki_input_event k={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=1};
    lui_input(&ui,&k); CHECK(ui.dirty);
    struct lui_frame_stats st; lui_frame_stats_take(&frame,&st);
    uploaded_px=0;
    lui_frame_bind(&d,&frame,&ui);
    uint64_t typed=damage_area();
    lui_frame_stats_take(&frame,&st);
    settle();
    struct lui_frame_stats compose; lui_frame_stats_take(&frame,&compose);
    oracle();
    st.composed_px=compose.composed_px;
    double key_us=model_us(&st,uploaded_px,1);
    printf("keystroke: damage %llu px of %u (%u box), uploaded %llu px, T23 model %.1f ms (pre-change full frame %.1f ms)\n",
           (unsigned long long)typed,1024u*768u,st.damage_boxes,(unsigned long long)uploaded_px,key_us/1000.0,
           ((double)1024*768*OLD_COMPOSE_CYCLES/T23_MHZ+(double)1024*768*4/UPLOAD_MB_S)/1000.0);
    CHECK(!st.full && typed>0 && typed<=(uint64_t)(field->box.w+16)*(field->box.h+16)*2);
    CHECK(key_us<=16700.0);   /* one 60 Hz frame */
    /* The user list: a view change on the same screen is damage-only too. */
    ui.view=LUI_VIEW_LIST; ui.focus=0; ui.dirty=1;
    lui_frame_bind(&d,&frame,&ui); lui_frame_stats_take(&frame,&st);
    CHECK(!st.full && damage_area()<1024u*768u/2u); settle(); oracle(); lui_presented(&ui,0);
    const struct lui_item *tile=find(LUI_TILE), *link=find(LUI_TYPED);
    CHECK(tile && link && ui.input_ready);
    for (int target=0;target<2;target++) {
        const struct lui_item *it=target ? link : tile;
        /* A focused item is drawn hot already: focus the other one. */
        ui.focus=target ? (int)(tile-ui.items) : (int)(link-ui.items); ui.dirty=1;
        lui_frame_bind(&d,&frame,&ui); settle(); lui_frame_stats_take(&frame,&st);
        uploaded_px=0;
        m.value=it->box.x+2; m.value2=it->box.y+8; lui_input(&ui,&m);
        CHECK(ui.dirty);
        lui_frame_bind(&d,&frame,&ui);
        uint64_t hovered=damage_area();
        lui_frame_stats_take(&frame,&st);
        settle(); oracle();
        printf("hover %s: damage %llu px, uploaded %llu px\n",target ? "link" : "tile",(unsigned long long)hovered,
               (unsigned long long)uploaded_px);
        CHECK(!st.full && hovered>0 && hovered<=(uint64_t)(it->box.w+16)*(it->box.h+16)*2);
        /* Back to the empty background: the hover ends, again damage-only. */
        m.value=600; m.value2=300; lui_input(&ui,&m); CHECK(ui.dirty);
        lui_frame_bind(&d,&frame,&ui); CHECK(damage_area()<=hovered); settle(); oracle();
    }
    /* A status change on the same view: only the status text and field. */
    lui_frame_stats_take(&frame,&st);
    snprintf(ui.status,sizeof(ui.status),"%s","Please wait a moment, then try again."); ui.dirty=1;
    lui_frame_bind(&d,&frame,&ui); lui_frame_stats_take(&frame,&st);
    CHECK(!st.full && damage_area()<1024u*768u/8u); settle(); oracle();
    puts("damage-only: background motion repaints nothing; keystroke, link hover and status damage only their pixels; scanout equals a full repaint PASS");

    /* 4. cache. Reuse, theme and appearance rebuild, explicit invalidation;
     * cached output equals a direct paint for every view. */
    static uint32_t a[LUI_W*LUI_H], b[LUI_W*LUI_H];
    struct du_canvas ca={a,LUI_W,LUI_H,{0,0,LUI_W,LUI_H}}, cb={b,LUI_W,LUI_H,{0,0,LUI_W,LUI_H}};
    struct lui_cost cost;
    static const struct { uint32_t mode; int view; uint32_t flags; } views[]={
        {LGN_MODE_STARTING,LUI_VIEW_LIST,0},{LGN_MODE_WELCOME,LUI_VIEW_LIST,0},{LGN_MODE_WELCOME,LUI_VIEW_TYPED,0},
        {LGN_MODE_WELCOME,LUI_VIEW_CONFIRM_POWER,0},{LGN_MODE_LOCKED,LUI_VIEW_PASSWORD,0},{LGN_MODE_SECURITY,LUI_VIEW_MENU,0},
        {LGN_MODE_SECURITY,LUI_VIEW_CONFIRM_LOGOFF,0},{LGN_MODE_ENDING,LUI_VIEW_LIST,0},{LGN_MODE_POWER,LUI_VIEW_LIST,0},
        {LGN_MODE_POWER,LUI_VIEW_LIST,LGN_STATE_POWER_STOPPED},{LGN_MODE_UNAVAILABLE,LUI_VIEW_LIST,0},
    };
    for (int theme=0;theme<3;theme++) {
        if (theme==0) lui_static_invalidate();
        if (theme==1) CHECK(!desk_theme_use("Platinum"));
        if (theme==2) { struct appearance ap; ap_default(&ap,5); ap.dpi=120; desk_appearance_apply(&ap); }
        lui_cost_take(&ui,&cost);
        for (unsigned i=0;i<sizeof(views)/sizeof(views[0]);i++) {
            ui.state.mode=views[i].mode; ui.view=views[i].view; ui.state.flags=views[i].flags;
            lui_paint(&ui,&ca);
            lui_static_invalidate(); lui_paint(&ui,&cb);
            CHECK(!memcmp(a,b,sizeof(a)));
        }
        lui_cost_take(&ui,&cost);
        /* The first paint of a new theme rebuilds; every invalidation too. */
        CHECK(cost.static_builds==sizeof(views)/sizeof(views[0])+1);
        lui_paint(&ui,&ca); lui_paint(&ui,&cb); lui_cost_take(&ui,&cost);
        CHECK(!cost.static_builds && !memcmp(a,b,sizeof(a)));
    }
    /* Theme back to default: rebuilt, not stale Platinum pixels. */
    CHECK(!desk_theme_use(DESK_THEME_DEFAULT));
    lui_paint(&ui,&ca); lui_cost_take(&ui,&cost); CHECK(cost.static_builds==1);
    lui_static_invalidate(); lui_paint(&ui,&cb); CHECK(!memcmp(a,b,sizeof(a)));
    /* Mode change: the same frame on another screen size damages everything
     * once and samples with new tables. */
    lui_frame_stats_take(&frame,&st);
    screen_cleanup(); screen_setup(800,600);
    ui_setup(LGN_MODE_WELCOME,LUI_VIEW_LIST);
    lui_frame_bind(&d,&frame,&ui); lui_frame_stats_take(&frame,&st);
    CHECK(st.full==1 && damage_area()==800u*600u); settle(); oracle();
    ui.dirty=1; lui_frame_bind(&d,&frame,&ui); lui_frame_stats_take(&frame,&st);
    CHECK(!st.full && !damage_area());   /* nothing changed: nothing damaged */
    lui_frame_invalidate(&frame); ui.dirty=1; lui_frame_bind(&d,&frame,&ui); lui_frame_stats_take(&frame,&st);
    CHECK(st.full==1); settle(); oracle();
    screen_cleanup();
    puts("cache: static layer reused, rebuilt on theme/appearance change and invalidation, identical to direct paint for every view; mode change re-samples PASS");

    /* 5. first trusted frame at 1024x768x32: LOGON_UI pre-rendered its static
     * layer at start; the logoff screen is composed and presented in full. */
    screen_setup(1024,768);
    lui_frame_invalidate(&frame);
    ui_setup(LGN_MODE_ENDING,LUI_VIEW_LIST);
    { struct du_canvas c={frame.design,LUI_W,LUI_H,{0,0,LUI_W,LUI_H}}; lui_paint(&ui,&c); }   /* start-up pre-render */
    lui_cost_take(&ui,&cost); lui_frame_stats_take(&frame,&st);
    uploaded_px=0;
    uint64_t t0=host_us(NULL);
    lui_frame_bind(&d,&frame,&ui); settle();
    uint64_t host=host_us(NULL)-t0;
    lui_frame_stats_take(&frame,&st); lui_cost_take(&ui,&cost);
    oracle();   /* after the counters: the oracle's own full paint is not part of the frame */
    double first_us=model_us(&st,uploaded_px,0);
    printf("first frame 1024x768: composed %llu px, uploaded %llu px, static builds %u, T23 model %.1f ms "
           "(pre-change %.1f ms), host %llu us\n",(unsigned long long)st.composed_px,(unsigned long long)uploaded_px,
           cost.static_builds,first_us/1000.0,
           ((double)1024*768*OLD_COMPOSE_CYCLES/T23_MHZ+(double)1024*768*4/UPLOAD_MB_S)/1000.0,(unsigned long long)host);
    CHECK(!cost.static_builds && st.full==1);
    CHECK(st.composed_px<=1024u*768u+64u*64u);   /* each pixel composed once (plus the pointer footprint) */
    /* Budget: 200 ms from the request; LOGON's turn and the query get the
     * other half (the transition itself is now answered at the first query). */
    CHECK(first_us<=100000.0);
    screen_cleanup();
    printf("logon latency: PASS checks=%u\n",checks);
    return 0;
}
