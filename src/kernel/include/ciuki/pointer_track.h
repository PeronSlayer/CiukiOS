/* fx-t31-ui: motion-time hardware pointer (drivers/pointer_track.c).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_POINTER_TRACK_H
#define CIUKI_POINTER_TRACK_H
#include <stdbool.h>
#include <stdint.h>
struct ciuki_pointer_track;
/* fx-hlmenu4: routed counts the publications that took the lease route's
 * position (pointer_track_publish). */
struct ciuki_pointer_track_stats { uint32_t publications, motions, moves, refused, disarms, routed; };
/* A relative motion (axis 0 x, 1 y) queued for the desktop, with its input
 * sequence; any context, interrupts may be off. fx-usbhid: axis
 * PTRACK_ABSOLUTE carries an absolute position, delta = x | y << 16 on
 * 0..65535 (input.h INPUT_POINTER_ABS). */
#ifndef PTRACK_ABSOLUTE
#define PTRACK_ABSOLUTE 2u
#endif
void pointer_track_motion(unsigned axis, int32_t delta, uint32_t sequence);
/* Thread context, the desktop's input grant checked by the caller. */
int pointer_track_publish(const struct ciuki_pointer_track *);
/* fx-gamecursor: the lease route's position (proc/lease_input.c) moves an
 * armed pointer; any context, interrupts may be off. */
void pointer_track_route(int32_t x, int32_t y);
void pointer_track_disarm(void);
/* The armed top-left of the hardware pointer for `generation`, or false. */
bool pointer_track_position(uint32_t generation, int32_t *x, int32_t *y);
void pointer_track_snapshot(struct ciuki_pointer_track_stats *);
#endif
