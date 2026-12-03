/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-tridentxp round 3): the X-less DRI loader of the Mesa 6.5.3 trident client (the recovered
 * trident-0-0-2 driver with the CiukiOS renderer of PATCHES.md) and the context API the cm_* module
 * (trident_module.c) uses. No Mesa types cross this boundary. Everything here lives in the same archive as the
 * driver (build.py trident sources) and runs on the client library of trident_client.h.
 *
 * The loader plays libGL and the X server for the DRI1 interface (include/GL/internal/dri_interface.h): the
 * screen record is the TRIDENTDRIRec the trident DDX's TRIDENTDRIScreenInit hands the driver, built from the
 * kernel's OPEN answer (regs handle 1: drmMap of it is the copied command sink, never a register aperture); the
 * drawable is one rectangle at the origin of the planes (a window draws into its back plane and the kernel copies
 * it into the desktop's boxes). The driver's records reach the kernel through the sink: Blade-engine register
 * pairs or XP command-DMA words, flushed into the client library's staging buffers. Its CPU access (spans,
 * texels) runs between gpuhist_trident_wire_cpu_begin/end. The swap is the kernel's (decision of round 3: the
 * module's CPU copy of gpuhist_trident_swap would read and write the whole front plane through the copied
 * transport every frame). */
#ifndef GPUHIST_TRIDENT_GL_H
#define GPUHIST_TRIDENT_GL_H
#include <stddef.h>
#include <stdint.h>

struct gpuhist_trident_ctx;
struct gpuhist_trident_cost {
    uint64_t submissions, command_bytes, draws, upload_bytes, software_spans;
};
int gpuhist_trident_gl_begin(unsigned width, unsigned height);
void gpuhist_trident_gl_end(void);
/* A context of the screen's format (RGB565 + 16-bit depth at 16 bpp, XRGB8888 + 24-bit depth at 32 bpp, or no
 * depth); NULL when refused (a window's context must be double-buffered: the front plane is the desktop's). */
struct gpuhist_trident_ctx *gpuhist_trident_gl_create(int double_buffer, unsigned depth_bits, unsigned alpha_bits,
                                                      unsigned stencil_bits, struct gpuhist_trident_ctx *share);
void gpuhist_trident_gl_destroy(struct gpuhist_trident_ctx *);
int gpuhist_trident_gl_make_current(struct gpuhist_trident_ctx *);
int gpuhist_trident_gl_finish(struct gpuhist_trident_ctx *);
int gpuhist_trident_gl_swap(struct gpuhist_trident_ctx *);
void *gpuhist_trident_gl_proc(const char *name);
void gpuhist_trident_gl_error(unsigned error);
void gpuhist_trident_gl_cost(struct gpuhist_trident_ctx *, struct gpuhist_trident_cost *);
int gpuhist_trident_gl_failed(struct gpuhist_trident_ctx *);
#endif
