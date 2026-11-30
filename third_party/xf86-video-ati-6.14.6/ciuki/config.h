/* CiukiOS native-server compilation configuration. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_DDX_CONFIG_H
#define CIUKI_RADEON_DDX_CONFIG_H
#define PACKAGE_VERSION_MAJOR 6
#define PACKAGE_VERSION_MINOR 14
#define PACKAGE_VERSION_PATCHLEVEL 6
#define PACKAGE_VERSION "6.14.6"
#define PACKAGE "xf86-video-ati"
#define VERSION PACKAGE_VERSION
#define STDC_HEADERS 1
/* ATOM CD_Common_Types.h: use the stdint types already included below. */
#define LINUX 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STRING_H 1
#define HAVE_STDLIB_H 1
#define USE_XAA 1
#ifdef CIUKI_DDX_EXA
#define USE_EXA 1
#define RENDER 1
#include <math.h>
#endif
#ifdef CIUKI_DDX_KMS
#define XF86DRM_MODE 1
#define RADEON_DRI2 1
#define HAVE_XF86CRTCCLIPVIDEOHELPER 1
#define DAMAGE 1
#include "xddx_dri.h"
#include "xddx_copy.h"
/* This release uses scratch GCs only for the pixmap CopyArea operation.
 * Keep that slice private rather than publish a partial screen GCOps. */
#define GetScratchGC xddx_copy_gc_get
#define FreeScratchGC xddx_copy_gc_free
#define ValidateGC xddx_copy_gc_validate
#endif
/* radeon_drm.h: BO domain used by the UMS memory allocator. */
#define RADEON_GEM_DOMAIN_VRAM 0x4
#define RADEON_GEM_DOMAIN_GTT 0x2
#define HAVE_XF86MODEBANDWIDTH 1
/* configure.ac 220-223: AC_CHECK_DECL(xf86RotateFreeShadow) against the
 * server's xf86Crtc.h, which 1.7.7 declares (line 774) and the shared
 * server now defines (xddx/rotate.c, fx-r300 continuation 20). */
#define HAVE_FREE_SHADOW 1
#define HAVE_XV_DRAWABLE_HELPER 1
#include "xddx_dix.h"
#include <stdlib.h>
#include <string.h>
/* Upstream's release profile on the freestanding target. Native fixtures
 * retain their real assert checks; the kernel has no process-abort service. */
#if !__STDC_HOSTED__
#define NDEBUG 1
#endif
#include <assert.h>
#ifdef CIUKI_DDX_DRI1
#define XF86DRI 1
#define DAMAGE 1
#include "xddx_dri.h"
/* Upstream declares this under USE_EXA but calls it from DRI1-only code. */
extern Bool R600LoadShaders(ScrnInfoPtr);
#endif
#include "xddx_io.h"
#include "xddx_edid.h"
extern int ciuki_radeon_faulted(void);
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#endif
