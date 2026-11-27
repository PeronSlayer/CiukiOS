/* fx-vbefull: the firmware's VBE answers, captured once at boot.
 *
 * The loader asks the video BIOS for the ModeInfoBlock of every listed mode
 * (VBE Function 01h) while it builds boot_info's display table. It keeps the
 * complete 256-byte block of every table entry, and the product revision
 * string of the VbeInfoBlock, in loader scratch after its last segment
 * (src/boot/ciukldr.asm VBE_CAPTURE_SEG). boot_info is unchanged: the kernel
 * finds the capture by the reported loader extent, copies it before the
 * extent is reclaimed and accepts a block only when it agrees with the table
 * entry of the same index. A loader without the capture has a shorter
 * extent; the DOS VM then answers as it did before.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VBE_FIRMWARE_H
#define CIUKI_VBE_FIRMWARE_H
#include <stdbool.h>
#include <stdint.h>
#include <ciuki/boot_info.h>
#include <ciuki/dos_video_modes.h> /* dos_video_firmware_info, dos_video_firmware_revision */

#define VBE_CAPTURE_OFFSET   0x1E000u /* from boot_info.loader_start */
#define VBE_CAPTURE_BLOCK    256u
#define VBE_CAPTURE_REVISION 64u
#define VBE_CAPTURE_BYTES    (CBI_DISPLAY_MAX * VBE_CAPTURE_BLOCK + VBE_CAPTURE_REVISION)

/* The loader's own admission of a table entry (video.inc display_mode_copy),
 * applied to the block it was taken from: supported colour graphics, one
 * plane, the entry's size and depth, packed or direct colour, the pitch of
 * the model the entry names, a linear buffer exactly when the entry has one
 * and, for direct colour, the green mask size the entry recorded from the
 * same field (LinGreenMaskSize, offset 56, for a linear mode of VBE 3.0;
 * GreenMaskSize, offset 33, otherwise). A block of another mode, of another
 * boot or of no capture at all does not pass. */
static inline bool vbe_capture_block_matches(const struct ciuki_boot_display_mode *m, uint32_t vbe_version,
                                             const uint8_t block[VBE_CAPTURE_BLOCK])
{
    unsigned attributes = block[0] | (unsigned)block[1] << 8;
    bool linear = (attributes & 0x80u) != 0, vbe3_linear = linear && vbe_version >= 0x300;
    unsigned at = vbe3_linear ? 50u : 16u;
    unsigned pitch = block[at] | (unsigned)block[at + 1] << 8;
    unsigned width = block[18] | (unsigned)block[19] << 8, height = block[20] | (unsigned)block[21] << 8;
    uint32_t base = block[40] | (uint32_t)block[41] << 8 | (uint32_t)block[42] << 16 | (uint32_t)block[43] << 24;
    bool direct = m->bpp != 8;
    return (attributes & 0x19u) == 0x19u && block[24] == 1 && block[25] == m->bpp &&
           block[27] == (direct ? 6 : 4) && width == m->width && height == m->height &&
           pitch == m->pitch && linear == (m->linear != 0) && (!linear || base) &&
           (!direct || block[vbe3_linear ? 56 : 33] == m->green_size);
}

/* Early boot, before the loader extent can be reused. Returns the number of
 * accepted blocks. */
unsigned vbe_firmware_capture(const struct ciuki_boot_info *boot, const uint8_t *capture, uint32_t bytes);
#endif
