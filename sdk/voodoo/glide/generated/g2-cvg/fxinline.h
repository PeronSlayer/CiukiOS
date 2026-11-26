/* SPDX-License-Identifier: MIT
 * Static form of the header glide2x/cvg/glide/src/Makefile.linux generates
 * with "fxgasm -inline" (fxgasm.c main, -inline branch:69-90;
 * GLIDE_DISPATCH_SETUP is unset without USE_X86, so only the fog table
 * size). The value is the same sizeof expression fxgasm.c prints, evaluated
 * by the target compiler (the convention of the Glide3x headers in
 * generated/). Included after fxglide.h. fx-voodoo12 round 3. */
#ifndef __FX_INLINE_H__
#define __FX_INLINE_H__
/* The # of 2-byte entries in the hw fog table */
#define kInternalFogTableEntryCount ((unsigned int)(sizeof(((SstRegs *)0)->fogTable) >> 1))
#endif /* __FX_INLINE_H__ */
