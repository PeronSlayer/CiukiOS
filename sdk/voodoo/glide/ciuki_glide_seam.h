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

/* grLfbLock's result for every lock attempt (patches 0003/0004/0007/0008,
 * fx-tdfxfin Part 11). On success the lock's pointer (info->lfbPtr, Glide's
 * lfb_ptr) addresses the board window's LFB range, which the process holds
 * reserved without access: each load and store the application makes there
 * faults and the kernel executes that instruction on the board itself, in
 * program order (ciuki/user_trap.h, CM_VOODOO_LFB_TRAP). The glue first
 * sends everything Glide produced (records and ring), then sends each of
 * Glide's own stores at once while a lock is held, so both streams reach the
 * board in the order the program made them. A lock of Glide's own region
 * paths (fifo_path: cvg fifoLfbP in grLfbWriteRegion/grLfbReadRegion; sst1
 * grLfbWriteRegion through ciuki_glide_lfb_in_region) never hands its
 * pointer to the application and is not counted. `info` is the call's
 * GrLfbInfo_t. */
void ciuki_glide_lfb_locked(int ok, int type, int buffer, unsigned int lfb_mode, void *info, int fifo_path);
/* grLfbUnlock: the lock ends. */
void ciuki_glide_lfb_unlock(int type, int buffer, int fifo_path);
/* fx-tdfxfin Part 13 (review r1 finding 18, patches 0003/0007): sst1
 * grLfbWriteRegion brackets its own lock with begin 1 and 0, as cvg sets
 * fifoLfbP. Inside, Glide's stores stay buffered in program order instead
 * of going out one by one; at the end they go out once while an
 * application lock is held. ciuki_glide_lfb_in_region tells the lock hooks
 * that the lock is the region's. */
void ciuki_glide_lfb_region(int begin);
int ciuki_glide_lfb_in_region(void);
#endif
