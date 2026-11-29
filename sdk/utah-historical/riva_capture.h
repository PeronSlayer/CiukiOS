/* SPDX-License-Identifier: MIT
 * CiukiOS addition. The Utah-GLX nv driver stores to memory-mapped FIFO
 * sub-channel structures (xc/programs/Xserver/hw/xfree86/drivers/nv/riva_hw.h,
 * XFree86 4.1.0). The port keeps the driver's own register macros but records
 * each store as an ordered (FIFO byte offset, 32-bit value) pair in a private
 * capture; the kernel verifier decodes the copied capture before any hardware
 * write (sdk/utah-historical/PATCHES notes in third_party/utah-glx-historical). */
#ifndef CIUKI_RIVA_CAPTURE_H
#define CIUKI_RIVA_CAPTURE_H
#include <stddef.h>

/* Sub-channel bases inside the NV03 USER (FIFO) area, as riva_hw.c
 * UpdateFifoState/RivaGetConfig place them (chip->FIFO[...]). */
#define CIUKI_RIVA_BASE_ROP  0x0000u
#define CIUKI_RIVA_BASE_CLIP 0x2000u
#define CIUKI_RIVA_BASE_BLT  0x8000u
#define CIUKI_RIVA_BASE_3D   0xE000u
/* SetObject method of a sub-channel (chip->FIFO[0x3800] = handle, riva_hw.c). */
#define CIUKI_RIVA_SET_OBJECT 0x0000u

struct ciuki_riva_pair {
    unsigned int offset;
    unsigned int value;
};

void ciuki_riva_put(unsigned int offset, unsigned int value);
void ciuki_riva_putf(unsigned int offset, float value);
/* The texture heap's CPU base (riva_glue.c): marks the heap as possibly written. */
void *ciuki_riva_texture_base(void);
/* Bounds-checked CPU pixel inside the leased frame-buffer view (riva_glue.c). */
void *ciuki_riva_pixel(unsigned int buffer, unsigned int pitch, int x, int y, unsigned int bytes);
#define CIUKI_RIVA_OFF(base, type, field) ((base) + (unsigned int)offsetof(type, field))
#endif
