/* SPDX-License-Identifier: MIT
 * Static form of the header glide3x/sst1/glide3/src/Makefile.linux generates
 * with "fxgasm -inline" (fxgasm.c main, -inline branch): the same sizeof
 * expression fxgasm.c prints, evaluated by the target compiler (the
 * convention of sdk/mesa/drivers/tdfx/generated/fxinline.h). Included after
 * fxglide.h. */
#ifndef __FX_INLINE_H__
#define __FX_INLINE_H__
/* The # of 2-byte entries in the hw fog table */
#define kInternalFogTableEntryCount ((unsigned int)(sizeof(((Sstregs *)0)->fogTable) >> 1))
#endif /* __FX_INLINE_H__ */
