/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: the CiukiOS store seam of Glide3x sst1 and cvg.
 *
 * The listed upstream changes (sdk/voodoo/glide/PATCHES.md) make Glide's
 * board-access macros (sst1/incsrc/sst.h GET/GET16/SET/SET16/SETF,
 * cvg/incsrc/fxhal.h GET8/GET16/GET/SET8/SET16/SET/SETF) call the functions
 * below with the address and the size of the lvalue, and grLfbLock/
 * grLfbUnlock (glfb.c) call the LFB window hooks. The implementation is the
 * glue (glue.c); it forwards board stores to the kernel owner of the board
 * (CM_VOODOO_* requests, src/kernel/drivers/video/voodoo/voodoo_wire.h),
 * which verifies them before anything reaches the device.
 *
 * Every macro keeps the upstream semantics of `d = s` / `s`: the size of the
 * access is sizeof(lvalue) (SET16 of a 32-bit lvalue is a 32-bit store, as
 * upstream's `d = s`), the value is converted as the assignment converts it.
 * A float lvalue through SET/GET is flagged (CIUKI_GLIDE_FLOAT) so the glue
 * can convert it as the assignment would. */
#ifndef CIUKI_GLIDE_SEAM_H
#define CIUKI_GLIDE_SEAM_H

#define CIUKI_GLIDE_FLOAT 0x100u
#define CIUKI_GLIDE_FLOATP(x) _Generic((x), float: CIUKI_GLIDE_FLOAT, double: CIUKI_GLIDE_FLOAT, default: 0u)

unsigned int ciuki_glide_get(const volatile void *address, unsigned int size);
void ciuki_glide_set(volatile void *address, unsigned int value, unsigned int size);
void ciuki_glide_set_float(volatile void *address, float value);

#define CIUKI_GLIDE_GET(s) ciuki_glide_get((const volatile void *)&(s), (unsigned int)sizeof(s) | CIUKI_GLIDE_FLOATP(s))
#define CIUKI_GLIDE_SET(d, s) \
    (CIUKI_GLIDE_FLOATP(d) ? ciuki_glide_set_float((volatile void *)&(d), (float)(s)) \
                           : ciuki_glide_set((volatile void *)&(d), (unsigned int)(s), (unsigned int)sizeof(d)))
#define CIUKI_GLIDE_SETF(d, s) ciuki_glide_set_float((volatile void *)&(d), (float)(s))

/* grLfbLock, before any register is written: nonzero when the lock can be
 * reproduced exactly (read locks; locks of grLfbWriteRegion's command-FIFO
 * path, fifo_path; write locks of the native 16-bit formats, 565 to a
 * colour buffer with ARGB/RGBA lanes or ZA16 to the aux buffer, without the
 * pixel pipeline). A refused lock fails as Glide's own refusals do (the
 * Voodoo Rush build refuses non-565 and pipelined write locks the same way,
 * sst1/glide3/src/glfb.c GLIDE_HW_SST96 branch). */
int ciuki_glide_lfb_allowed(int type, int buffer, int write_mode, int origin, int pixel_pipeline, int fifo_path);
/* grLfbLock's result for every lock the glue allowed: on success the LFB
 * window (info->lfbPtr, Glide's lfb_ptr) holds the locked buffer as the
 * hardware has it, rows in the lock's origin. `info` is the call's
 * GrLfbInfo_t. A write lock of the command-FIFO path (fifo_path: cvg
 * grLfbWriteRegion) stores packets and is ignored; its read lock
 * (grLfbReadRegion) reads the window like any other. */
void ciuki_glide_lfb_locked(int ok, int type, int buffer, unsigned int lfb_mode, void *info, int fifo_path);
/* grLfbUnlock: the stores made through the window since the lock go to the
 * kernel as LFB records (the 16-bit pixels that differ from the locked
 * image), before anything they do not commute with. */
void ciuki_glide_lfb_unlock(int type, int buffer, int fifo_path);
#endif
