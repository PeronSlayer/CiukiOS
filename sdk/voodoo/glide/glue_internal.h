/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: functions glue.c shares with the init replacements
 * (init_sst1.c, init_cvg.c). Not part of the module API (glue.h). */
#ifndef CM_VOODOO_GLIDE_INTERNAL_H
#define CM_VOODOO_GLIDE_INTERNAL_H
#include <stdint.h>
#include "glue.h"
extern int cm_voodoo_glide_opened;
extern uint32_t cm_voodoo_glide_epoch;
/* 0 once the board is identified and its memory known (QUERY; a kernel
 * that answers QUERY before its bring-up gets one windowed OPEN/CLOSE at
 * 640x480, counted in probe_opens), else -errno. */
int cm_voodoo_glide_board(void);
unsigned char *cm_voodoo_glide_window(void);
/* Glide's GrScreenResolution_t/GrScreenRefresh_t (sst1vid.h), or the
 * caller's timing when not NULL: 0 and the mode, or -EINVAL. */
int cm_voodoo_glide_mode(uint32_t resolution, uint32_t refresh, uint32_t timing_width, uint32_t timing_height,
                         uint32_t timing_refresh, uint32_t *width, uint32_t *height, uint32_t *hz);
int cm_voodoo_glide_open(uint32_t width, uint32_t height, uint32_t refresh, uint32_t ncol, uint32_t naux);
int cm_voodoo_glide_idle(void);
int cm_voodoo_glide_close(void);
int cm_voodoo_glide_sync(void);
uint32_t cm_voodoo_glide_ring_bytes(void);
/* The init library's gamma tables (cvg/init/gamma.c, sst1/init/initvg/
 * gamma.c sst1InitGammaRGB): entry i of 256 is (FxU32)(pow(i / 255.0F,
 * 1.0F / gamma) * 255.0F + 0.5F); every eighth entry is loaded, 32 per
 * channel. */
int cm_voodoo_glide_gamma_rgb(double red, double green, double blue);
/* sst1InitGammaTable: the first n (<= 32) entries change, the others keep
 * the last loaded table. */
int cm_voodoo_glide_gamma_entries(uint32_t n, const uint32_t *red, const uint32_t *green, const uint32_t *blue);
uint32_t cm_voodoo_glide_status(void);
#endif
