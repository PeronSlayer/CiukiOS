/* SPDX-License-Identifier: MIT
 * Private copied control record. Original SAREA contains fixed-width values,
 * no pointers; Linux ioctl pointer-bearing records never cross this wire. */
#ifndef CM_R128_WIRE_H
#define CM_R128_WIRE_H
#include <stdint.h>
#include "../../../../third_party/linux-dri1-drm/r128/r128_drm.h"
#define CM_R128_DRIVER_ID 2u
#define CM_R128_WIRE_VERSION 1u
#define CM_R128_BUFFER_BYTES 16384u
struct cm_r128_wire {
    uint32_t version;
    uint32_t argument[8];
    uint32_t vertex_bytes;
    drm_r128_sarea_t state;
    /* vertex_bytes bytes follow the fixed header. */
};
_Static_assert(sizeof(unsigned int)==4, "DRI1 state words");
_Static_assert(sizeof(drm_r128_sarea_t)==1384, "pointer-free DRI1 state layout");
#endif
