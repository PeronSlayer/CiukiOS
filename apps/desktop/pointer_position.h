/* SPDX-License-Identifier: MIT
 * Native binding for the compositor's active-console pointer hand-over. */
#ifndef CIUKI_DESK_POINTER_POSITION_H
#define CIUKI_DESK_POINTER_POSITION_H
#include "desktop.h"
#include <errno.h>
int ciuki_devctl(int, uint32_t, void *, uint32_t);
static inline int desk_native_pointer_position(struct desktop *d, int publish)
{
    struct ciuki_pointer_position p={.size=sizeof(p),.generation=d->accel_generation,.x=d->mouse_x,.y=d->mouse_y};
    if (ciuki_devctl(d->input,publish ? INPUT_POINTER_SET : INPUT_POINTER_GET,&p,sizeof(p))) return -errno;
    if (!publish) { d->mouse_x=p.x; d->mouse_y=p.y; }
    return 0;
}
#endif
