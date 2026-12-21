/* Private native DRI1 frontend transport; not an installed SDK or syscall
 * ABI. Only fixed-width values cross the process boundary. MIT. */
#ifndef CM_I810_GLX_WIRE_H
#define CM_I810_GLX_WIRE_H
#include <stdint.h>
#define CM_I810_GLX_COMMAND 0x81010000u
#define CM_I810_GLX_VERSION 1u
enum cm_i810_glx_op {
    CM_GLX_HELLO = 1, CM_GLX_CONTEXT, CM_GLX_CONTEXT_COMMIT, CM_GLX_CONTEXT_DESTROY,
    CM_GLX_DRAWABLE, CM_GLX_DRAWABLE_COMMIT, CM_GLX_DRAWABLE_DESTROY,
    CM_GLX_BIND, CM_GLX_UNBIND, CM_GLX_SWAP, CM_GLX_EXIT, CM_GLX_CONFIG
};
struct cm_i810_glx_wire {
    uint32_t version;
    uint32_t op;
    uint32_t context;
    uint32_t draw;
    uint32_t read;
    uint32_t share;
    uint32_t width;
    uint32_t height;
    uint32_t epoch; /* HELLO output only; frontend checks before each lifecycle request */
    uint32_t connection; /* HELLO output only; identity is the kernel module file */
    uint32_t hardware; /* HELLO: 1 means CONFIG needed; PREPARE: hardware object ID */
    uint32_t config_count;
    uint32_t format; /* bit 0 double buffer, bits 8..15 stencil bits */
};
struct cm_i810_glx_config {
    uint32_t red, green, blue, alpha, depth, stencil, double_buffer;
    uint32_t accum_red, accum_green, accum_blue, accum_alpha;
    uint32_t rating, transparent;
};
#endif
