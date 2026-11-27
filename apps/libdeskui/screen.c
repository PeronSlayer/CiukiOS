/* SPDX-License-Identifier: MIT */
#include "screen.h"
#include <string.h>
void du_screen_damage(struct desktop *d)
{ desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height); }
void du_screen_invalidate(struct desktop *d)
{
    d->frame_valid=d->scanout_valid=0;
    d->cursor_dirty=1;
    du_screen_damage(d);
}
void du_screen_resync(struct desktop *d)
{ d->pointer_resync=1; du_screen_invalidate(d); }
void du_screen_init(struct desktop *d, uint32_t width, uint32_t height)
{
    memset(d,0,sizeof(*d));
    d->width=width; d->height=height;
    d->mouse_x=(int)width/2; d->mouse_y=(int)height/2;
    d->display=d->input=d->output=d->focus=d->drag=-1;
    d->cursor_loaded=DESK_CURSOR_COUNT;
    for (unsigned i=0;i<DESK_CLIENTS;i++) d->clients[i].channel=d->clients[i].surface=-1;
    du_screen_resync(d);
}
