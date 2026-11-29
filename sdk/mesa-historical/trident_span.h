/* SPDX-License-Identifier: MIT
 * Private CiukiOS additions, not installed in the public SDK.
 */
#ifndef CIUKI_GPUHIST_TRIDENT_SPAN_H
#define CIUKI_GPUHIST_TRIDENT_SPAN_H
#include "drirenderbuffer.h"

/* The owner must flush copied commands, prove bounded idle, authenticate the
 * framebuffer lease and pin its mapping/clip records until end. Missing hooks
 * deny access. No fallback may treat a CPU mapping as proof of GPU idleness. */
struct gpuhist_trident_cpu_access {
    int (*begin)(void *);
    void (*end)(void *);
    void *owner;
    int error;
};
void gpuhist_trident_span_functions(driRenderbuffer *, const GLvisual *);
void gpuhist_trident_span_init(GLcontext *);
void gpuhist_trident_select_pipeline(GLcontext *);
void gpuhist_trident_swap(__DRIdrawablePrivate *);
#endif
