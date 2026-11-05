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
        if (x<LUI_W/2) return x;
        if (x>=width-LUI_W/2) return x-(width-LUI_W);
        return -1;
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
static void paint(struct desktop *d, struct desk_box clip)
{
    struct lui_frame *f=d->system_context;
    for (int y=clip.y;y<clip.y+clip.h;y++) {
        int dy=design_row(d,y);
        uint32_t *row=d->pixels+(size_t)y*d->width;
        for (int x=clip.x;x<clip.x+clip.w;x++) {
            int dx=dy<0 ? -1 : design_col(d,dy,x);
            row[x]=dy<0 ? LUI_BACKGROUND : f->design[(size_t)dy*LUI_W+(dx<0 ? LUI_W/2 : dx)];
        }
    }
}
void lui_frame_bind(struct desktop *d, struct lui_frame *f, struct lui *u)
{
    f->ui=u;
    struct du_canvas c={f->design,LUI_W,LUI_H,{0,0,LUI_W,LUI_H}};
    /* Like du_window_present: toolkit content is logical, the output
     * surface is physical. The hardware cursor remains in physical pixels. */
    desk_theme_logical(1);
    lui_paint(u,&c);
    desk_theme_logical(0);
    d->system_paint=paint; d->system_context=f;
    lui_frame_pointer(d,u);
    du_screen_damage(d);
}
