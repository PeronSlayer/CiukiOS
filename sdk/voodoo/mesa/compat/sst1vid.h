/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: the chip's own sst1vid.h (Glide3x sst1/init or
 * cvg/incsrc, sezero/glide 2f226f0f) plus the eight resolution names Mesa
 * 7.7.1 drivers/glide/fxapi.c:206-231 lists in its fxBestResolution table
 * (an array indexed by the GrScreenResolution_t value). Those names are
 * defined only by the h5 tree's sst1vid.h of the same Glide commit
 * (glide3x/h5/incsrc/sst1vid.h:124-131), with these values; the sst1/cvg
 * headers stop at GR_RESOLUTION_1600x1200 (0x0E) / GR_RESOLUTION_400x300
 * (0x0F). The Voodoo Graphics/Voodoo2 grQueryResolutions never reports them,
 * so the table rows are only placeholders for the larger indices; every
 * value the chip's Glide reports is unchanged. Used only for the fxMesa and
 * frontend units (sdk/voodoo/mesa/build.py), never for Glide itself. */
#ifndef CIUKI_VOODOO_SST1VID_COMPAT_H
#define CIUKI_VOODOO_SST1VID_COMPAT_H
#include_next <sst1vid.h>
#ifndef GR_RESOLUTION_1152x864
#define GR_RESOLUTION_1152x864  0x10
#define GR_RESOLUTION_1280x960  0x11
#define GR_RESOLUTION_1600x1024 0x12
#define GR_RESOLUTION_1792x1344 0x13
#define GR_RESOLUTION_1856x1392 0x14
#define GR_RESOLUTION_1920x1440 0x15
#define GR_RESOLUTION_2048x1536 0x16
#define GR_RESOLUTION_2048x2048 0x17
#endif
#endif
