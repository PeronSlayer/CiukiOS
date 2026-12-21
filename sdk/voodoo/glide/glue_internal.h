/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: functions glue.c shares with the init replacements
 * (init_sst1.c, init_cvg.c). Not part of the module API (glue.h). */
#ifndef CM_VOODOO_GLIDE_INTERNAL_H
#define CM_VOODOO_GLIDE_INTERNAL_H
#include <stdint.h>
#include "glue.h"
extern int cm_voodoo_glide_opened;
extern uint32_t cm_voodoo_glide_epoch;
/* 0 once the board is identified and its memory known (QUERY: the kernel
 * runs Glide's detection path at the first QUERY, fx-voodoo12 round 3),
 * else -errno. */
int cm_voodoo_glide_board(void);
unsigned char *cm_voodoo_glide_window(void);
/* Glide's GrScreenResolution_t/GrScreenRefresh_t (sst1vid.h), or the
 * caller's timing when not NULL: 0 and the mode, or -EINVAL. */
int cm_voodoo_glide_mode(uint32_t resolution, uint32_t refresh, uint32_t timing_width, uint32_t timing_height,
                         uint32_t timing_refresh, uint32_t *width, uint32_t *height, uint32_t *hz);
int cm_voodoo_glide_open(uint32_t width, uint32_t height, uint32_t refresh, uint32_t ncol, uint32_t naux);
int cm_voodoo_glide_alloc_buffers(uint32_t ncol, uint32_t naux);
int cm_voodoo_glide_video(uint32_t resolution, uint32_t refresh, uint32_t ncol, uint32_t naux,
                          const struct cm_voodoo_timing *);
int cm_voodoo_glide_video_peer(uint32_t resolution, uint32_t refresh, uint32_t ncol, uint32_t naux,
                               const struct cm_voodoo_timing *);
int cm_voodoo_glide_pair_ready(void);
int cm_voodoo_glide_idle(void);
int cm_voodoo_glide_close(void);
int cm_voodoo_glide_sync(void);
uint32_t cm_voodoo_glide_ring_bytes(void);
/* Copied original Gamma/GammaRGB calls, with environment/registry/file
 * strings resolved here and all arithmetic/override policy in the kernel. */
int cm_voodoo_glide_gamma(double gamma);
int cm_voodoo_glide_gamma_rgb(double red, double green, double blue);
/* sst1InitGammaTable: the first n (<= 32) entries change, the others keep
 * the last loaded table. */
int cm_voodoo_glide_gamma_entries(uint32_t n, const uint32_t *red, const uint32_t *green, const uint32_t *blue);
uint32_t cm_voodoo_glide_status(void);
/* fx-voodoo12 round 4 (window.c): sessions opened since the bind (each
 * cm_voodoo_glide_open counts one), and the session's relay wish
 * (cm_voodoo_glide_relay): 1 when the program last asked for the board's
 * output, 0 when it released it. */
extern uint32_t cm_voodoo_glide_sessions;
int cm_voodoo_glide_relay_wanted(void);
/* Original INI fallback after process environment and (CVG) registry.
 * Reset after the last user of a binding retires. */
const char *cm_voodoo_ini_get(const char *name);
void cm_voodoo_ini_reset(void);
const char *cm_voodoo_ini_configuration(uint32_t *bytes);
#endif
