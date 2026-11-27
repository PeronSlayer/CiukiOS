/* SPDX-License-Identifier: MIT
 * Full-display Welcome geometry; the desktop owns cursor composition and
 * display presentation. Layout/hit testing share this exact mapping. */
#include "frame.h"
#include "../desktop/theme.h"
#include <stdlib.h>
#include <string.h>
static int logical(const struct desktop *d,int pixels)
{ int dpi=(int)du_screen_dpi(d,LUI_W,LUI_H); return (pixels*96+dpi/2)/dpi; }
/* Match du_window_present's centre sampling after rounding the logical
 * extent; sampling directly by DPI can produce an extra row at 120 DPI. */
static int sample(const struct desktop *d,int pixel,int extent)
{ return ((2*pixel+1)*logical(d,extent))/(2*extent); }
static int design_row(const struct desktop *d, int y)
{
    y=sample(d,y,(int)d->height);
    int height=logical(d,(int)d->height);
    if (y<LUI_TOP) return y;
    if (y>=height-(LUI_H-LUI_BOTTOM)) return y-(height-LUI_H);
    int dy=y-(height-LUI_H)/2;
    return dy>=LUI_TOP && dy<LUI_BOTTOM ? dy : -1;
}
static int design_col(const struct desktop *d, int y, int x)
{
    x=sample(d,x,(int)d->width);
    int width=logical(d,(int)d->width);
    if (y<LUI_TOP || y>=LUI_BOTTOM) {
        /* fx-logonui: three band zones; the middle one (the clock, the
         * tagline) stays centred on the screen. */
        if (x<LUI_ZONE_L) return x;
        if (x>=width-(LUI_W-LUI_ZONE_R)) return x-(width-LUI_W);
        int c=x-(width-LUI_W)/2;
        return c>=LUI_ZONE_L && c<LUI_ZONE_R ? c : -1;
    }
    x-=(width-LUI_W)/2;
    return x>=0 && x<LUI_W ? x : -1;
}
void lui_frame_pointer(struct desktop *d, struct lui *u)
{
    int y=design_row(d,d->mouse_y);
    int x=y<0 ? -1 : design_col(d,y,d->mouse_x);
    u->mouse_x=x<0 ? -1000 : x; u->mouse_y=x<0 ? -1000 : y;
    unsigned shape=lui_pointer_shape(u);
    if (d->cursor_shape!=shape) { d->cursor_shape=shape; d->cursor_dirty=1; }
}
unsigned lui_pointer_shape(const struct lui *u)
{
    unsigned mode=u->state_valid ? u->state.mode : LGN_MODE_STARTING;
    if (u->se.action && u->se.buttons) return DESK_CURSOR_ARROW;   /* fx-sessionend: the card asks the user */
    if (u->busy || mode==LGN_MODE_STARTING || mode==LGN_MODE_LOADING || mode==LGN_MODE_ENDING ||
        (mode==LGN_MODE_POWER && !(u->state.flags&(LGN_STATE_POWER_STOPPED|LGN_STATE_POWER_UNCERTAIN)))) return DESK_CURSOR_BUSY;
    for (unsigned i=0;i<u->item_count;i++) {
        const struct lui_item *it=&u->items[i];
        int a=it->action;
        if ((a==LUI_FIELD_NAME || a==LUI_FIELD_PASSWORD || a==LUI_FIELD_OLD || a==LUI_FIELD_CONFIRM || a==LUI_FIELD_LABEL) &&
            du_contains(it->box,u->mouse_x,u->mouse_y)) return DESK_CURSOR_TEXT;
    }
    return DESK_CURSOR_ARROW;
}
static uint64_t frame_us(const struct lui_frame *f)
{ return f->ui && f->ui->host && f->ui->host->now_us ? f->ui->host->now_us(f->ui->host->ctx) : 0; }
static int band_row(int dy) { return dy<LUI_TOP || dy>=LUI_BOTTOM; }
/* fx-logonui: pixels outside the design repeat plain design pixels (the
 * view keeps them so): row LUI_TOP above and row LUI_BOTTOM-1 below the
 * centred rows (the background gradient's two ends),
 * column 0 beside them, column LUI_ZONE_L in the bands' gaps. The screen
 * is then a pure function of the design canvas, background included. */
#define FILL_ROW LUI_TOP          /* above the centred rows */
#define FILL_BELOW (LUI_BOTTOM-1) /* below them: the background gradient continues */
#define FILL_MID 0
#define FILL_BAND LUI_ZONE_L
static int tables_fit(const struct desktop *d) { return d->width && d->height && d->width<=2048 && d->height<=2048; }
/* fx-logon-latency: design_row/design_col evaluated once per physical row
 * and column (one column map for band rows, one for centred rows) instead of
 * two DPI lookups and six divisions per pixel (786432 pixels at 1024x768). */
static void tables(struct desktop *d, struct lui_frame *f)
{
    for (unsigned y=0;y<d->height;y++) { int r=design_row(d,(int)y); f->rows[y]=(int16_t)(r>=0 ? r : y<d->height/2 ? FILL_ROW : FILL_BELOW); }
    for (unsigned x=0;x<d->width;x++) {
        int band=design_col(d,0,(int)x), mid=design_col(d,LUI_TOP,(int)x);
        f->band_cols[x]=(int16_t)(band<0 ? FILL_BAND : band);
        f->mid_cols[x]=(int16_t)(mid<0 ? FILL_MID : mid);
    }
}
static int tables_current(const struct desktop *d, const struct lui_frame *f)
{
    return f->bound==d && f->width==d->width && f->height==d->height && tables_fit(d) &&
        f->dpi==du_screen_dpi(d,LUI_W,LUI_H);
}
static void paint(struct desktop *d, struct desk_box clip)
{
    struct lui_frame *f=d->system_context;
    uint64_t begin=frame_us(f);
    int fast=tables_current(d,f);
    for (int y=clip.y;y<clip.y+clip.h;y++) {
        uint32_t *row=d->pixels+(size_t)y*d->width;
        if (fast) {
            int dy=f->rows[y];
            /* fx-animfluid: shown is the image on the screen (the design, or
             * a dissolve frame between two designs). */
            const uint32_t *src=f->shown+(size_t)dy*LUI_W;
            const int16_t *cols=band_row(dy) ? f->band_cols : f->mid_cols;
            for (int x=clip.x;x<clip.x+clip.w;x++) row[x]=src[cols[x]];
            continue;
        }
        int dy=design_row(d,y);
        if (dy<0) dy=(unsigned)y<d->height/2 ? FILL_ROW : FILL_BELOW;
        for (int x=clip.x;x<clip.x+clip.w;x++) {
            int dx=design_col(d,dy,x);
            row[x]=f->design[(size_t)dy*LUI_W+(dx>=0 ? dx : band_row(dy) ? FILL_BAND : FILL_MID)];
        }
    }
    f->stats.compose_us+=frame_us(f)-begin;
    f->stats.composed_px+=(uint64_t)clip.w*(uint64_t)clip.h;
}
/* Physical boxes covering every pixel sampled from the design rectangle
 * [x0,x1)x[y0,y1): one for band rows, one for centred rows. */
static void damage_design(struct desktop *d, struct lui_frame *f, int x0, int y0, int x1, int y1)
{
    int ymin[2]={(int)d->height,(int)d->height}, ymax[2]={-1,-1};
    for (unsigned y=0;y<d->height;y++) {
        int r=f->rows[y];
        if (r<y0 || r>=y1) continue;
        int k=band_row(r);
        if ((int)y<ymin[k]) ymin[k]=(int)y;
        ymax[k]=(int)y;
    }
    for (int k=0;k<2;k++) {
        if (ymax[k]<0) continue;
        const int16_t *cols=k ? f->band_cols : f->mid_cols;
        int xmin=(int)d->width, xmax=-1;
        for (unsigned x=0;x<d->width;x++) if (cols[x]>=x0 && cols[x]<x1) { if ((int)x<xmin) xmin=(int)x; xmax=(int)x; }
        if (xmax<0) continue;
        struct desk_box b={xmin,ymin[k],xmax-xmin+1,ymax[k]-ymin[k]+1};
        desk_damage_add(&d->damage,b,d->width,d->height);
        f->stats.damage_boxes++; f->stats.damage_px+=(uint64_t)b.w*(uint64_t)b.h;
    }
}
/* Changed design rectangles: runs of changed rows with the union of their
 * changed columns; more than LUI_DIFF_RECTS runs collapse to one box.
 * fx-animfluid: the target row comes from source (the design, or a dissolve
 * row built in f->scratch; only columns inside area are read). */
#define LUI_DIFF_RECTS 16
typedef const uint32_t *(*row_source)(struct lui_frame *, int y, struct du_rect area);
static const uint32_t *design_source(struct lui_frame *f, int y, struct du_rect area)
{ (void)area; return f->design+(size_t)y*LUI_W; }
static void damage_rows(struct desktop *d, struct lui_frame *f, struct du_rect area, row_source source)
{
    struct { int x0, y0, x1, y1; } r[LUI_DIFF_RECTS+1];
    unsigned n=0; int open=0;
    if (area.w<=0 || area.h<=0) return;
    /* fx-logonui: only the repainted rectangle can differ. */
    f->stats.diffed_px+=(uint64_t)area.w*(uint64_t)area.h;
    for (int y=area.y;y<area.y+area.h;y++) {
        const uint32_t *a=source(f,y,area)+area.x;
        uint32_t *b=f->shown+(size_t)y*LUI_W+area.x;
        if (!memcmp(a,b,(size_t)area.w*4)) { open=0; continue; }
        a-=area.x; b-=area.x;
        int x0=area.x, x1=area.x+area.w;
        while (a[x0]==b[x0]) x0++;
        while (a[x1-1]==b[x1-1]) x1--;
        memcpy(b+x0,a+x0,(size_t)(x1-x0)*4);   /* shown follows the design row by row */
        if (open) {
            if (x0<r[n-1].x0) r[n-1].x0=x0;
            if (x1>r[n-1].x1) r[n-1].x1=x1;
            r[n-1].y1=y+1;
            continue;
        }
        if (n==LUI_DIFF_RECTS) {   /* collapse into the bounding box */
            for (unsigned i=1;i<n;i++) {
                if (r[i].x0<r[0].x0) r[0].x0=r[i].x0;
                if (r[i].x1>r[0].x1) r[0].x1=r[i].x1;
                r[0].y1=r[i].y1;
            }
            n=1;
            if (x0<r[0].x0) r[0].x0=x0;
            if (x1>r[0].x1) r[0].x1=x1;
            r[0].y1=y+1; open=1;
            continue;
        }
        r[n].x0=x0; r[n].x1=x1; r[n].y0=y; r[n].y1=y+1; n++; open=1;
    }
    for (unsigned i=0;i<n;i++) damage_design(d,f,r[i].x0,r[i].y0,r[i].x1,r[i].y1);
}
static void damage_diff(struct desktop *d, struct lui_frame *f, struct du_rect area) { damage_rows(d,f,area,design_source); }

/* ---- fx-animfluid: the screen-change dissolve (motion.h) ------------------ */
/* The smallest rectangle holding both; an empty one (w or h 0) is ignored. */
static struct du_rect rect_hull(struct du_rect a, struct du_rect b)
{
    if (a.w<=0 || a.h<=0) return b;
    if (b.w<=0 || b.h<=0) return a;
    int x0=a.x<b.x ? a.x : b.x, y0=a.y<b.y ? a.y : b.y;
    int x1=a.x+a.w>b.x+b.w ? a.x+a.w : b.x+b.w, y1=a.y+a.h>b.y+b.h ? a.y+a.h : b.y+b.h;
    return (struct du_rect){x0,y0,x1-x0,y1-y0};
}
static int rows_equal(const uint32_t *a, const uint32_t *b, int x, int w) { return !memcmp(a+x,b+x,(size_t)w*4); }
/* The bounding box of the pixels where a and b differ inside area, or an
 * empty box. */
static struct du_rect diff_box(const uint32_t *a, const uint32_t *b, struct du_rect area)
{
    int x0=LUI_W, x1=0, y0=-1, y1=-1;
    for (int y=area.y;y<area.y+area.h;y++) {
        const uint32_t *p=a+(size_t)y*LUI_W, *q=b+(size_t)y*LUI_W;
        if (rows_equal(p,q,area.x,area.w)) continue;
        int l=area.x, r=area.x+area.w;
        while (p[l]==q[l]) l++;
        while (p[r-1]==q[r-1]) r--;
        if (l<x0) x0=l;
        if (r>x1) x1=r;
        if (y0<0) y0=y;
        y1=y+1;
    }
    return y0<0 ? (struct du_rect){0,0,0,0} : (struct du_rect){x0,y0,x1-x0,y1-y0};
}
/* The design row the drifted content of row y comes from: y-offset when both
 * rows lie between the bands and the static layer (background, card) is the
 * same on every row between them across the box (one plain run, tr.run), so
 * only content moves and the card's edges, corners and shadow stay still. */
static int drift_row(const struct lui_frame *f, int y, int offset)
{
    int src=y-offset;
    if (!offset || y<LUI_TOP || y>=LUI_BOTTOM || src<LUI_TOP || src>=LUI_BOTTOM) return y;
    return f->tr.run[y]==f->tr.run[src] ? src : y;
}
static const uint32_t *dissolve_source(struct lui_frame *f, int y, struct du_rect area)
{
    if (y<f->tr.box.y || y>=f->tr.box.y+f->tr.box.h) return f->design+(size_t)y*LUI_W;
    unsigned e=f->tr.progress;
    int to=drift_row(f,y,lui_motion_in_offset(e,f->tr.direction));
    int from=drift_row(f,y,lui_motion_out_offset(e,f->tr.direction));
    /* from holds the rows of box widened by the drift. */
    int lo=f->tr.box.y-LUI_MOTION_DRIFT, hi=f->tr.box.y+f->tr.box.h+LUI_MOTION_DRIFT;
    if (from<lo || from>=hi) from=y;
    int x0=area.x>f->tr.box.x ? area.x : f->tr.box.x;
    int x1=area.x+area.w<f->tr.box.x+f->tr.box.w ? area.x+area.w : f->tr.box.x+f->tr.box.w;
    const uint32_t *t=f->design+(size_t)to*LUI_W, *o=f->from+(size_t)from*LUI_W;
    /* Columns of area outside the box show the design (they do not differ). */
    for (int x=area.x;x<x0;x++) f->scratch[x]=f->design[(size_t)y*LUI_W+x];
    for (int x=x1>x0 ? x1 : x0;x<area.x+area.w;x++) f->scratch[x]=f->design[(size_t)y*LUI_W+x];
    if (x1>x0) lui_motion_blend(f->scratch+x0,o+x0,t+x0,x1-x0,e);
    return f->scratch;
}
/* The rectangles a dissolve frame recomputes: runs of rows whose drift
 * neighbourhood (rows y-DRIFT..y+DRIFT) holds a difference between the two
 * images, each as wide as the union of those differences. Rows and columns
 * that are the same on both screens (the background between the bar and the
 * card, the card's empty margins) are never blended or compared again. */
static void transition_segments(struct lui_frame *f, const uint32_t *source)
{
    static int16_t l[LUI_H], r[LUI_H];
    struct du_rect box=f->tr.box;
    for (int y=0;y<LUI_H;y++) { l[y]=LUI_W; r[y]=0; }
    for (int y=box.y;y<box.y+box.h;y++) {
        const uint32_t *p=source+(size_t)y*LUI_W, *q=f->design+(size_t)y*LUI_W;
        if (rows_equal(p,q,box.x,box.w)) continue;
        int a=box.x, b=box.x+box.w;
        while (p[a]==q[a]) a++;
        while (p[b-1]==q[b-1]) b--;
        l[y]=(int16_t)a; r[y]=(int16_t)b;
    }
    unsigned n=0; int open=0;
    for (int y=box.y-LUI_MOTION_DRIFT;y<box.y+box.h+LUI_MOTION_DRIFT;y++) {
        if (y<box.y || y>=box.y+box.h) continue;
        int a=LUI_W, b=0;
        for (int k=y-LUI_MOTION_DRIFT;k<=y+LUI_MOTION_DRIFT;k++)
            if (k>=0 && k<LUI_H && r[k]>l[k]) { if (l[k]<a) a=l[k]; if (r[k]>b) b=r[k]; }
        if (b<=a) { open=0; continue; }
        if (open) {
            struct du_rect *s=&f->tr.seg[n-1];
            int x0=s->x<a ? s->x : a, x1=s->x+s->w>b ? s->x+s->w : b;
            s->x=x0; s->w=x1-x0; s->h=y+1-s->y;
            continue;
        }
        if (n==LUI_MOTION_SEGMENTS) {   /* merge into the last one */
            struct du_rect *s=&f->tr.seg[n-1];
            int x0=s->x<a ? s->x : a, x1=s->x+s->w>b ? s->x+s->w : b;
            s->x=x0; s->w=x1-x0; s->h=y+1-s->y; open=1;
            continue;
        }
        f->tr.seg[n++]=(struct du_rect){a,y,b-a,1}; open=1;
    }
    f->tr.segments=n;
}
/* Plain runs of the static layer across the box (drift_row). */
static void transition_runs(struct lui_frame *f, const uint32_t *base)
{
    struct du_rect box=f->tr.box;
    int16_t id=0;
    f->tr.run[0]=0;
    for (int y=1;y<LUI_H;y++) {
        if (!base || !rows_equal(base+(size_t)y*LUI_W,base+(size_t)(y-1)*LUI_W,box.x,box.w)) id++;
        f->tr.run[y]=id;
    }
}
void lui_frame_transition(struct lui_frame *f, int kind, int direction)
{
    if (kind!=LUI_MOTION_SCREEN && kind!=LUI_MOTION_SHOW) return;
    f->tr.pending=kind; f->tr.direction=direction<0 ? -1 : 1;
}
void lui_frame_transition_cancel(struct lui_frame *f) { f->tr.pending=0; f->tr.active=0; }
int lui_frame_animating(const struct lui_frame *f) { return f->tr.pending || f->tr.active; }
/* Starts the requested dissolve towards the freshly painted design. A SCREEN
 * dissolve starts from what the screen shows (same screen only); a SHOW from
 * the bare static layer. Nothing to dissolve (no difference, no memory, no
 * microsecond clock): the change is presented at once. */
static void transition_start(struct lui_frame *f, int same, uint64_t now, const struct du_rect *areas, unsigned count)
{
    int kind=f->tr.pending;
    f->tr.pending=0;
    if (!f->ui || !f->ui->host || !f->ui->host->now_us) { f->tr.active=0; return; }
    if (!f->from) f->from=malloc(sizeof(uint32_t)*LUI_W*LUI_H);
    const uint32_t *source=NULL;
    if (kind==LUI_MOTION_SCREEN && same && f->shown_valid) source=f->shown;
    if (kind==LUI_MOTION_SHOW) { desk_theme_logical(1); source=lui_static_pixels(f->ui); desk_theme_logical(0); }
    if (!f->from || !source) { f->tr.active=0; return; }
    /* Only area (the repainted bounds, and a running dissolve's box) can
     * differ from the shown image; a SHOW compares the content bounds. */
    static const struct du_rect whole={0,0,LUI_W,LUI_H};
    if (kind==LUI_MOTION_SHOW && f->bounds_valid) { areas=f->bounds; count=2; }
    else if (kind==LUI_MOTION_SHOW || !same || !count) { areas=&whole; count=1; }
    struct du_rect box={0,0,0,0};
    for (unsigned i=0;i<count;i++) if (areas[i].w>0 && areas[i].h>0) box=rect_hull(box,diff_box(source,f->design,areas[i]));
    if (f->tr.active) box=rect_hull(box,diff_box(source,f->design,f->tr.box));
    if (box.w<=0 || box.h<=0) { f->tr.active=0; return; }
    int lo=box.y-LUI_MOTION_DRIFT, hi=box.y+box.h+LUI_MOTION_DRIFT;
    if (lo<0) lo=0;
    if (hi>LUI_H) hi=LUI_H;
    for (int y=lo;y<hi;y++)   /* dissolve_source reads only the box's columns */
        memcpy(f->from+(size_t)y*LUI_W+box.x,source+(size_t)y*LUI_W+box.x,(size_t)box.w*4);
    f->tr.box=box;
    transition_segments(f,source);
    desk_theme_logical(1);
    transition_runs(f,lui_static_pixels(f->ui));
    desk_theme_logical(0);
    /* A dissolve already running restarts from shown, the blended image on
     * the screen: the new box covers every pixel still differing. The first
     * frame is already one step in, so the response is visible at once. */
    f->tr.kind=kind; f->tr.active=1; f->tr.progress=0; f->tr_started++;
    f->tr.start_us=now>LUI_MOTION_FRAME_US ? now-LUI_MOTION_FRAME_US : 0;
    f->tr.shown_us=f->tr.built_us=0; f->tr.paced=0;
    /* A SHOW's first frame repaints the whole screen (the console was
     * elsewhere) with the bare card; its dissolve clock starts when that
     * frame is on the screen (lui_frame_presented). */
    f->tr.clock=kind!=LUI_MOTION_SHOW;
}
/* fx-animfluid round 3: the eased progress of the frame being built. A
 * SHOW's clock is stopped until its first frame (the bare card) is on the
 * screen (lui_frame_presented): T23 upd12m boot 52 started it at the bind,
 * the first frame took 755 ms to reach the screen and the dissolve had
 * already ended (frames=2). A late frame advances the dissolve by at most
 * LUI_MOTION_CATCHUP_US (motion.h): it slows down under load instead of
 * jumping to its end. */
static void transition_progress(struct lui_frame *f, uint64_t now)
{
    if (!f->tr.clock) { f->tr.progress=0; return; }
    uint64_t elapsed=now>f->tr.start_us ? now-f->tr.start_us : 0;
    if (f->tr.paced && elapsed>f->tr.shown_us+LUI_MOTION_CATCHUP_US) {
        f->tr.start_us+=elapsed-(f->tr.shown_us+LUI_MOTION_CATCHUP_US);   /* the late part does not count */
        elapsed=f->tr.shown_us+LUI_MOTION_CATCHUP_US;
    }
    f->tr.built_us=elapsed;
    f->tr.progress=lui_motion_ease(elapsed,LUI_MOTION_US);
}
void lui_frame_presented(struct lui_frame *f, uint64_t now)
{
    if (!f->tr.active) return;
    if (!f->tr.clock) { f->tr.clock=1; f->tr.start_us=now; f->tr.shown_us=0; f->tr.paced=1; return; }
    f->tr.shown_us=f->tr.built_us; f->tr.paced=1;
}
/* area minus box: up to four rectangles. */
static unsigned outside(struct du_rect a, struct du_rect b, struct du_rect out[4])
{
    struct du_rect i=du_intersection(a,b);
    if (i.w<=0 || i.h<=0) { out[0]=a; return 1; }
    unsigned n=0;
    if (i.y>a.y) out[n++]=(struct du_rect){a.x,a.y,a.w,i.y-a.y};
    if (i.y+i.h<a.y+a.h) out[n++]=(struct du_rect){a.x,i.y+i.h,a.w,a.y+a.h-(i.y+i.h)};
    if (i.x>a.x) out[n++]=(struct du_rect){a.x,i.y,i.x-a.x,i.h};
    if (i.x+i.w<a.x+a.w) out[n++]=(struct du_rect){i.x+i.w,i.y,a.x+a.w-(i.x+i.w),i.h};
    return n;
}
/* One dissolve frame: the box rows blended at the current progress, the
 * partial repaints outside it as usual. The last frame is the design itself. */
static void transition_frame(struct desktop *d, struct lui_frame *f, const struct du_rect *areas, unsigned count, uint64_t now)
{
    transition_progress(f,now);
    for (unsigned i=0;i<f->tr.segments;i++) damage_rows(d,f,f->tr.seg[i],dissolve_source);
    /* Partial repaints during the dissolve (caret, hover, marquee, clock):
     * inside the box they join the blend, outside it they show at once. */
    for (unsigned i=0;i<count;i++) {
        struct du_rect part[4];
        unsigned n=outside(areas[i],f->tr.box,part);
        for (unsigned k=0;k<n;k++) damage_diff(d,f,part[k]);
        damage_rows(d,f,du_intersection(areas[i],f->tr.box),dissolve_source);
    }
    if (f->tr.progress>=256u) f->tr.active=0;
}
void lui_frame_invalidate(struct lui_frame *f) { f->shown_valid=0; f->bound=NULL; f->bounds_valid=0; }
void lui_frame_stats_take(struct lui_frame *f, struct lui_frame_stats *out) { *out=f->stats; memset(&f->stats,0,sizeof(f->stats)); }
void lui_frame_bind(struct desktop *d, struct lui_frame *f, struct lui *u)
{
    f->ui=u;
    /* fx-logon-latency: damage-only redraw. The scene is a pure function of
     * the design canvas and the sampling tables, so on the same screen,
     * mode and DPI only physical pixels with a changed source can differ. */
    int same=f->shown_valid && tables_current(d,f) && d->system_paint==paint && d->system_context==f;
    /* fx-logonui: a pending partial change (hover, focus, typing, caret,
     * clock) repaints and compares only its rectangle of the design. */
    struct du_rect areas[4]={{0,0,LUI_W,LUI_H}};
    unsigned count=1;
    /* Like du_window_present: toolkit content is logical, the output
     * surface is physical. The hardware cursor remains in physical pixels. */
    uint64_t painting=frame_us(f);
    desk_theme_logical(1);
    int partial=same && u->dirty==2;
    if (partial) count=lui_repaint_areas(u,areas);
    else if (same && !u->dirty && f->tr.active && !f->tr.pending) count=0;   /* fx-animfluid: a dissolve frame paints nothing */
    else if (same && u->dirty==1 && f->bounds_valid && lui_static_current(u)) {
        /* fx-animfluid: a screen change repaints and compares only the old
         * and the new content bounds; the rest of the design is the
         * unchanged static layer (T23 d44cde08: the whole-design repaint
         * and compare took static_us=12744 diff_us=9449 per change). */
        struct du_rect nb[2];
        lui_content_bounds(u,nb);
        count=0;
        for (int k=0;k<2;k++) {
            struct du_rect r=rect_hull(f->bounds[k],nb[k]);
            if (r.w>0 && r.h>0) areas[count++]=r;
        }
        if (count==2 && du_intersection(areas[0],areas[1]).w>0) { areas[0]=rect_hull(areas[0],areas[1]); count=1; }
        if (!count) { areas[0]=lui_clock_rect(); count=1; }
    }
    for (unsigned i=0;i<count;i++) {
        struct du_canvas c={f->design,LUI_W,LUI_H,areas[i]};
        lui_paint(u,&c);   /* the rectangles were copied: each is painted */
        f->stats.painted_px+=(uint64_t)areas[i].w*(uint64_t)areas[i].h;
    }
    if (count) { lui_content_bounds(u,f->bounds); f->bounds_valid=1; }   /* laid out by the paint */
    desk_theme_logical(0);
    f->stats.paint_us+=frame_us(f)-painting;
    uint64_t begin=frame_us(f);
    if (!same) {
        f->bound=d; f->width=d->width; f->height=d->height; f->dpi=du_screen_dpi(d,LUI_W,LUI_H);
        if (tables_fit(d)) tables(d,f);
    }
    d->system_paint=paint; d->system_context=f;
    lui_frame_pointer(d,u);
    int fit=tables_fit(d);
    /* fx-animfluid: a requested dissolve starts from the image on the screen
     * (SCREEN) or the bare card (SHOW); a new screen restarts it. */
    if (f->tr.pending) transition_start(f,same && fit,frame_us(f),areas,partial ? 0 : count);
    if (!fit) f->tr.active=0;
    if (same && f->tr.active) transition_frame(d,f,areas,count,frame_us(f));
    else if (same) for (unsigned i=0;i<count;i++) damage_diff(d,f,areas[i]);
    else {
        du_screen_damage(d);
        f->stats.full++; f->stats.damage_boxes++; f->stats.damage_px+=(uint64_t)d->width*d->height;
        if (fit) {
            memcpy(f->shown,f->design,sizeof(f->shown));
            /* A SHOW on a new screen: its first frame is the bare card under
             * the box (damage_rows writes the blended rows into shown). */
            if (f->tr.active) {
                transition_progress(f,frame_us(f));
                for (unsigned i=0;i<f->tr.segments;i++) {
                    struct du_rect box=f->tr.seg[i];
                    for (int y=box.y;y<box.y+box.h;y++)
                        memcpy(f->shown+(size_t)y*LUI_W+box.x,dissolve_source(f,y,box)+box.x,(size_t)box.w*4);
                }
            }
        }
    }
    f->shown_valid=fit;
    f->stats.binds++;
    f->stats.diff_us+=frame_us(f)-begin;
}
