/* SPDX-License-Identifier: MIT. Private copied protocol, never installed. */
#ifndef CIUKI_SIS_MESA_WIRE_H
#define CIUKI_SIS_MESA_WIRE_H
#include <stdint.h>
#define CM_SIS_DRIVER 3u
#define CM_SIS_SUBMIT 0x40u
#define CM_SIS_MAX_PAIRS 8192u
#define CM_SIS_SHADOW_END (32u*1024u*1024u)
#define CM_SIS_BYTE 0x10000u
struct cm_sis_pair { uint32_t reg, value; };
struct cm_sis_memory { uint32_t context, offset, size, key; };
struct cm_sis_buffer { uint32_t count, reserved; struct cm_sis_pair pairs[]; };
#endif
