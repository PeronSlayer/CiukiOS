/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-gpuhist round 20): the X-less DRI loader of the original Mesa 6.5.3 s3v client and the context API
 * the cm_* module (s3v_module.c) uses. No Mesa types cross this boundary: the module is compiled outside the
 * archive's namespace. Everything here lives in the same archive as the original driver (build.py s3v sources)
 * and runs on the client library of s3v_session.h.
 *
 * The loader plays the part of libGL and the X server for the DRI1 interface (include/GL/internal/dri_interface.h,
 * __DRIinterfaceMethods): the screen record is the one the original DDX (xc/programs/Xserver/hw/xfree86/drivers/
 * s3virge/s3v_dri.c S3VDRIScreenInit) hands the driver, built from the kernel's OPEN answer; the SAREA is
 * private RAM (the kernel verifier is the authority, never the SAREA); the drawable record is the window's (or
 * the leased screen's) one rectangle at the origin, because the original driver draws into its own back plane
 * and never uses the cliprects (s3v_state.c s3vUpdateClipping), and the desktop's boxes reach the kernel through
 * the display owner (s3v_3d_drm.c drm_window_clip). One screen, one hardware context: the two DMA staging
 * buffers of the kernel file belong to it. */
#ifndef GPUHIST_S3V_GL_H
#define GPUHIST_S3V_GL_H
#include <stddef.h>
#include <stdint.h>

struct gpuhist_s3v_ctx;
struct gpuhist_s3v_cost {
    uint64_t submissions, command_bytes, draws, upload_bytes, software_spans;
};
/* Builds the screen over the live session (s3v_session.h); `width`,`height` are the drawable's. 0 or -errno. */
int gpuhist_s3v_gl_begin(unsigned width, unsigned height);
void gpuhist_s3v_gl_end(void);
/* A context (RGB 5:5:5 colour, 16 bit depth or none, no alpha, no stencil); NULL when refused. */
struct gpuhist_s3v_ctx *gpuhist_s3v_gl_create(int double_buffer, unsigned depth_bits, unsigned alpha_bits,
                                              unsigned stencil_bits, struct gpuhist_s3v_ctx *share);
void gpuhist_s3v_gl_destroy(struct gpuhist_s3v_ctx *);
/* NULL unbinds. 1 on success, 0 on failure. */
int gpuhist_s3v_gl_make_current(struct gpuhist_s3v_ctx *);
int gpuhist_s3v_gl_finish(struct gpuhist_s3v_ctx *);
/* The frame is over: pending vertices and the DMA stream are sent; a leased full screen then swaps through the
 * kernel (CONTROL SWAP), a window leaves its present to PRESENT_WINDOW (cm_device_present_window). Mesa 6.5.3's
 * own s3vSwapBuffers is a 2D BitBLT without cliprects (an upstream FIXME) and is not used (decision 6). */
int gpuhist_s3v_gl_swap(struct gpuhist_s3v_ctx *);
void *gpuhist_s3v_gl_proc(const char *name);
void gpuhist_s3v_gl_error(unsigned error);
void gpuhist_s3v_gl_cost(struct gpuhist_s3v_ctx *, struct gpuhist_s3v_cost *);
/* The session moved to a new lease: the next stream reloads the whole hardware state (s3vGetLock's
 * "ctxOwner changed" case). */
void gpuhist_s3v_gl_rebound(void);
/* The transport error of the context (the original client latches the first); 0 when none. */
int gpuhist_s3v_gl_failed(struct gpuhist_s3v_ctx *);
#endif
