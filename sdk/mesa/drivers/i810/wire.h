/* SPDX-License-Identifier: MIT
 * Private copied wire, fixed-width original SAREA with no client pointers.
 * Kernel and adapter include the original Linux UAPI before this header. */
#ifndef CIUKI_MESA_I810_WIRE_H
#define CIUKI_MESA_I810_WIRE_H
struct cm_i810_wire {
#ifdef CM_I810_USER
    I810SAREARec state;
    drmI810Vertex vertex;
    drmI810Clear clear;
#else
    drm_i810_sarea_t state;
    drm_i810_vertex_t vertex;
    drm_i810_clear_t clear;
#endif
    unsigned int vertex_bytes;
};
#endif
