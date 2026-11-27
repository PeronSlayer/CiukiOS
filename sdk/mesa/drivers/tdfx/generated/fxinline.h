/* SPDX-License-Identifier: MIT
 * Static form of the header glide3x/h5/glide3/src/Makefile.linux generates
 * with "fxgasm -inline" (fxgasm.c main, -inline branch). The values are the
 * same offsetof/sizeof expressions fxgasm.c prints, evaluated by the target
 * compiler instead of a target executable. Included after fxglide.h. */
#ifndef __FX_INLINE_H__
#define __FX_INLINE_H__
#include <stddef.h>
#define kTriProcOffset ((unsigned long)offsetof(struct GrGC_s, triSetupProc))
/* The # of 2-byte entries in the hw fog table */
#define kInternalFogTableEntryCount ((unsigned int)(sizeof(((SstRegs *)0)->fogTable) >> 1))
#define kTLSOffset ((unsigned long)offsetof(struct _GlideRoot_s, tlsOffset))
#define kLostContextOffset ((unsigned long)offsetof(GrGC, lostContext))
#endif /* __FX_INLINE_H__ */
