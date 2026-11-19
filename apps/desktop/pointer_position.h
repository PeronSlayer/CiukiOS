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
/* fx-t31-ui: the kernel's motion-time hardware pointer follows this state
 * (absent from an SDK sysroot older than that ABI: no tracking). */
#ifdef INPUT_POINTER_TRACK
static inline int desk_native_pointer_track(struct desktop *d, const struct ciuki_pointer_track *t)
{
    if (ciuki_devctl(d->input,INPUT_POINTER_TRACK,(void *)t,sizeof(*t))) return -errno;
    return 0;
}
#define DESK_NATIVE_POINTER_TRACK desk_native_pointer_track
#else
#define DESK_NATIVE_POINTER_TRACK NULL
#endif
/* fx-dinputdirect: the kernel's mouse route to the full-screen lease holder. */
#ifdef INPUT_LEASE_ROUTE
static inline int desk_native_lease_route(struct desktop *d, struct ciuki_input_lease *s)
{
    if (ciuki_devctl(d->input,INPUT_LEASE_ROUTE,s,sizeof(*s))) return -errno;
    return 0;
}
#define DESK_NATIVE_LEASE_ROUTE desk_native_lease_route
#else
#define DESK_NATIVE_LEASE_ROUTE NULL
#endif
/* fx-phantomclick: Windows 98 gives the foreground exclusive DirectInput
 * program the mouse whatever kind of session it runs in, so the route is
 * bound for every interactive desktop on the real display and input grants
 * (the logon session and the interim one alike), never for the crash
 * isolation / VM full-screen test modes or a desktop served over test
 * channels (their input descriptor is not the kernel's grant). */
static inline int desk_lease_route_session(int test, int fullscreen_test, int channel_count)
{
    return !test && !fullscreen_test && !channel_count;
}
#endif
