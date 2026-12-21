/* fx-intelops round 6 (lead decision R5-2): gdi32's pixel formats ranked
 * through the family's DRM QUERY, with the kernel side as this fixture's
 * render3d exchange (a TU of its own: ciuki/abi.h and unistd.h collide).
 * Run as engine_test.c's mode "drm-rank"; inert in every other program
 * these sources build (the exchange answers -ENOSYS until the mode turns it
 * on, as with no host exchange linked).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include <w32/pixelformat.h>
#include <ciuki/abi.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
void drm_rank(void);
void drm_rank_extent(unsigned width, unsigned height) __attribute__((weak));
/* fx-intelops round 6 (lead decision R5-2): a family whose render3d
 * capability query ranks no format is ranked through its DRM QUERY
 * (pixelformat.c accelerated_formats, render3d.c gdi_render3d_drm_rank), as
 * a Windows ICD reports its own formats through DescribePixelFormat. Every
 * format the QUERY admits is accelerated, not only the first one asked, in
 * both buffer modes; Z24 only with S8 and Z16 only without stencil (the
 * pairs every DRM family's GL renders); a render3d answer of timeout or
 * busy ranks nothing and asks no DRM QUERY. This exchange is the kernel
 * side: off by default (-ENOSYS, as with no host exchange linked); when on,
 * render3d's query answers r3d_query_error and the DRM QUERY admits the
 * depths of drm_admit_16/drm_admit_32 (bit 0 Z16, bit 1 Z24). */
static int r3d_drm_on, r3d_query_error, drm_query_error;
static unsigned drm_queries, drm_admit_16, drm_admit_32;
int w32_render3d_host_exchange(struct ciuki_w32_render3d_args *a, void *payload) {
  if (!r3d_drm_on)
    return -ENOSYS;
  if (a->action == CIUKI_R3D_QUERY)
    return r3d_query_error;
  if (a->action != CIUKI_R3D_DRM || a->kind != CIUKI_DRM_QUERY)
    return -ENOSYS;
  drm_queries++;
  assert(payload && a->bytes == sizeof(struct ciuki_drm_info) && a->width == 320 && a->height == 240);
  if (drm_query_error && a->format == 32 && a->levels == 24)
    return drm_query_error;
  unsigned admit = a->format == 16 ? drm_admit_16 : a->format == 32 ? drm_admit_32 : 0;
  if (!(a->levels == 16 ? admit & 1u : a->levels == 24 ? admit & 2u : 0u))
    return -EOPNOTSUPP;
  struct ciuki_drm_info *info = payload;
  memset(info, 0, sizeof(*info));
  info->version = CIUKI_DRM_VERSION;
  info->width = a->width, info->height = a->height;
  info->color_bits = a->format, info->depth_bits = a->levels;
  return 0;
}
static unsigned drm_ranked(HDC dc) {
  unsigned mask = 0;
  for (int n = 1; n <= 16; n++) {
    PIXELFORMATDESCRIPTOR p;
    assert(DescribePixelFormat(dc, n, 40, &p) == 16);
    if (!(p.dwFlags & PFD_GENERIC_FORMAT))
      mask |= 1u << (n - 1);
  }
  return mask;
}
static int drm_choose(HDC dc, int double_buffer, unsigned colour, unsigned depth, unsigned stencil) {
  PIXELFORMATDESCRIPTOR want = {.nSize = 40, .nVersion = 1, .iPixelType = PFD_TYPE_RGBA,
                                .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL |
                                           (double_buffer ? PFD_DOUBLEBUFFER : 0),
                                .cColorBits = (unsigned char)colour, .cDepthBits = (unsigned char)depth,
                                .cStencilBits = (unsigned char)stencil};
  return ChoosePixelFormat(dc, &want);
}
void drm_rank(void) {
  static uint32_t pixels[320 * 240];
  struct w32_dib dib = test_dib(pixels, 320, 240, 32, 0, 1);
  HDC dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
  assert(dc);
  r3d_drm_on = 1;
  r3d_query_error = -EOPNOTSUPP;
  /* A classic family (Mesa 7.11.2 i915 gen2): Z16 and Z24 at both colour
   * depths. Accelerated: Z16/S0 formats 1-4 and Z24/S8 formats 9, 10, 15,
   * 16; each is asked once per enumeration (8 QUERYs), D24S0 and D16S8
   * never (the QUERY carries no stencil). */
  drm_admit_16 = drm_admit_32 = 3;
  drm_queries = 0;
  unsigned mask = drm_ranked(dc);
  assert(mask == 0xc30fu && drm_queries == 16u * 8u);
  drm_queries = 0;
  assert(drm_choose(dc, 0, 32, 24, 0) == 15 && drm_choose(dc, 1, 32, 24, 0) == 9);
  assert(drm_choose(dc, 0, 32, 16, 0) == 3 && drm_choose(dc, 0, 16, 24, 8) == 16);
  assert(drm_queries == 4u * 8u);
  /* A Gallium family with no Z16 (gen3): its single-buffered D24 request
   * takes the accelerated single-buffered D24S8 format, its D16 requests a
   * D24S8 format of the same buffer mode. */
  drm_admit_16 = drm_admit_32 = 2;
  assert(drm_ranked(dc) == 0xc300u);
  assert(drm_choose(dc, 0, 32, 24, 0) == 15 && drm_choose(dc, 0, 32, 16, 0) == 15);
  assert(drm_choose(dc, 1, 32, 16, 0) == 9);
  /* A QUERY that admits nothing ranks nothing: no format generic. */
  drm_admit_16 = drm_admit_32 = 0;
  assert(drm_ranked(dc) == 0xffffu);
  /* A render3d query that timed out or was busy: no DRM QUERY, no format
   * generic (nothing accelerated now, the next call asks again). */
  drm_admit_16 = drm_admit_32 = 3;
  const int transient[] = {-ETIMEDOUT, -EBUSY, -EAGAIN};
  r3d_query_error = -EOPNOTSUPP;
  drm_admit_16 = drm_admit_32 = 2;
  for (unsigned i = 0; i < 3; i++) {
    drm_query_error = transient[i];
    assert(drm_ranked(dc) == 0xffffu);
    assert(drm_choose(dc, 1, 32, 24, 8) == 9);
  }
  drm_query_error = 0;
  assert(drm_ranked(dc) == 0xc300u);
  /* The capability DC can outlive a shrink of the physical mode. Query
   * at that mode's extent, just as opengl32 caps_extent_mode does. */
  static uint32_t larger[640 * 480];
  struct w32_dib big = test_dib(larger, 640, 480, 32, 0, 1);
  HDC bigdc = w32_gdi_surface_dc(&big, (POINT){0}, 0, 0);
  assert(bigdc);
  assert(drm_rank_extent);
  drm_rank_extent(320, 240);
  assert(drm_ranked(bigdc) == 0xc300u);
  assert(drm_choose(bigdc, 1, 32, 24, 8) == 9);
  drm_rank_extent(0, 0);
  assert(DeleteDC(bigdc));
  for (unsigned i = 0; i < 3; i++) {
    r3d_query_error = transient[i];
    drm_queries = 0;
    assert(drm_ranked(dc) == 0xffffu && !drm_queries);
  }
  r3d_drm_on = 0;
  assert(DeleteDC(dc));
  puts("PASS fx-intelops R5-2 GDI: formats ranked through the DRM QUERY when render3d ranks none, every admitted "
       "format in both buffer modes (Z16/S0, Z24/S8), single-buffered D24 requests accelerated, none on a timeout or "
       "busy render3d answer");
}
