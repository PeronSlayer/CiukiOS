/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): client-only records of the radeon adapter. */
#ifndef CM_RADEON_CLIENT_WIRE_H
#define CM_RADEON_CLIENT_WIRE_H
#include <stdint.h>
#include <stddef.h>
/* Raw private-extent transfers for software span access. */
#define CM_RADEON_SPAN_READ 0x200u
#define CM_RADEON_SPAN_WRITE 0x201u
struct cm_radeon_span { uint32_t plane, at, bytes; void *data; };
struct ciuki_w32_render3d_args;
int cm_radeon_wire_control(void *, int (*)(void *, struct ciuki_w32_render3d_args *, void *), unsigned, void *, size_t);
#endif
