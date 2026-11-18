/* SPDX-License-Identifier: MIT
 * Full-display Welcome geometry; the desktop owns cursor composition and
 * display presentation. Layout/hit testing share this exact mapping. */
#include "frame.h"
#include "../desktop/theme.h"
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
            const uint32_t *src=f->design+(size_t)dy*LUI_W;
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
 * changed columns; more than LUI_DIFF_RECTS runs collapse to one box. */
#define LUI_DIFF_RECTS 16
static void damage_diff(struct desktop *d, struct lui_frame *f, struct du_rect area)
{
    struct { int x0, y0, x1, y1; } r[LUI_DIFF_RECTS+1];
    unsigned n=0; int open=0;
    /* fx-logonui: only the repainted rectangle can differ. */
    f->stats.diffed_px+=(uint64_t)area.w*(uint64_t)area.h;
    for (int y=area.y;y<area.y+area.h;y++) {
        const uint32_t *a=f->design+(size_t)y*LUI_W+area.x;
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
void lui_frame_invalidate(struct lui_frame *f) { f->shown_valid=0; f->bound=NULL; }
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
    if (same && u->dirty==2) count=lui_repaint_areas(u,areas);
    /* Like du_window_present: toolkit content is logical, the output
     * surface is physical. The hardware cursor remains in physical pixels. */
    uint64_t painting=frame_us(f);
    desk_theme_logical(1);
    for (unsigned i=0;i<count;i++) {
        struct du_canvas c={f->design,LUI_W,LUI_H,areas[i]};
        lui_paint(u,&c);   /* the rectangles were copied: each is painted */
        f->stats.painted_px+=(uint64_t)areas[i].w*(uint64_t)areas[i].h;
    }
    desk_theme_logical(0);
    f->stats.paint_us+=frame_us(f)-painting;
    uint64_t begin=frame_us(f);
    if (!same) {
        f->bound=d; f->width=d->width; f->height=d->height; f->dpi=du_screen_dpi(d,LUI_W,LUI_H);
        if (tables_fit(d)) tables(d,f);
    }
    d->system_paint=paint; d->system_context=f;
    lui_frame_pointer(d,u);
    if (same) for (unsigned i=0;i<count;i++) damage_diff(d,f,areas[i]);
    else {
        du_screen_damage(d);
        f->stats.full++; f->stats.damage_boxes++; f->stats.damage_px+=(uint64_t)d->width*d->height;
    }
    int fit=tables_fit(d);
    if (fit && !same) memcpy(f->shown,f->design,sizeof(f->shown));   /* damage_diff updated changed rows */
    f->shown_valid=fit;
    f->stats.binds++;
    f->stats.diff_us+=frame_us(f)-begin;
}
