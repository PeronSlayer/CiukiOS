/* SPDX-License-Identifier: MIT
 * Static form of the header glide3x/cvg/glide3/src/Makefile.linux generates
 * with "fxgasm -inline" (fxgasm.c main, -inline branch, GLIDE_DISPATCH_SETUP
 * set). The values are the same offsetof/sizeof expressions fxgasm.c
 * prints, evaluated by the target compiler instead of a target executable
 * (the convention of sdk/mesa/drivers/tdfx/generated/fxinline.h). Included
 * after fxglide.h. */
#ifndef __FX_INLINE_H__
#define __FX_INLINE_H__
#include <stddef.h>
#define kCurGCOffset ((unsigned long)offsetof(struct _GlideRoot_s, curGC))
#define kTriProcOffset ((unsigned long)offsetof(struct GrGC_s, curArchProcs.triSetupProc))
#define kGCStateInvalid ((unsigned long)offsetof(struct GrGC_s, state.invalid))
/* The # of 2-byte entries in the hw fog table */
#define kInternalFogTableEntryCount ((unsigned int)(sizeof(((SstRegs *)0)->fogTable) >> 1))
#endif /* __FX_INLINE_H__ */
