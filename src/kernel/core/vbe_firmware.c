/* fx-vbefull: the loader's capture of the firmware's VBE mode information
 * (ciuki/vbe_firmware.h). Copied values only; no firmware call is made here.
 * Pure functions over the given memory, also compiled for host tests.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stddef.h>
#include <ciuki/vbe_firmware.h>

static uint8_t capture_block[CBI_DISPLAY_MAX][VBE_CAPTURE_BLOCK];
static uint16_t capture_id[CBI_DISPLAY_MAX]; /* zero: no accepted block */
static char capture_revision[VBE_CAPTURE_REVISION];
static bool capture_present;

unsigned vbe_firmware_capture(const struct ciuki_boot_info *boot, const uint8_t *capture, uint32_t bytes)
{
    for (unsigned i = 0; i < CBI_DISPLAY_MAX; i++) capture_id[i] = 0;
    capture_revision[0] = 0;
    capture_present = false;
    if (!boot || !capture || bytes < VBE_CAPTURE_BYTES || !(boot->flags & CBI_F_VBE_CTRL_VALID) ||
        boot->display.tag != CBI_DISPLAY_TAG)
        return 0;
    unsigned accepted = 0;
    for (unsigned i = 0; i < boot->display.mode_count && i < CBI_DISPLAY_MAX; i++) {
        const struct ciuki_boot_display_mode *m = &boot->display.modes[i];
        const uint8_t *block = capture + i * VBE_CAPTURE_BLOCK;
        if (!m->id || !vbe_capture_block_matches(m, boot->display.vbe_version, block)) continue;
        for (unsigned k = 0; k < VBE_CAPTURE_BLOCK; k++) capture_block[i][k] = block[k];
        capture_id[i] = m->id;
        accepted++;
    }
    if (!accepted) return 0;
    /* The loader stores printable ASCII with a terminator (display_string_copy);
     * anything else is not its string. */
    const uint8_t *text = capture + CBI_DISPLAY_MAX * VBE_CAPTURE_BLOCK;
    unsigned n = 0;
    while (n < VBE_CAPTURE_REVISION && text[n] >= 32 && text[n] <= 126) n++;
    if (n < VBE_CAPTURE_REVISION && !text[n])
        for (unsigned k = 0; k <= n; k++) capture_revision[k] = (char)text[k];
    capture_present = true;
    return accepted;
}

const uint8_t *dos_video_firmware_info(uint16_t number)
{
    if (!capture_present || !number) return 0;
    for (unsigned i = 0; i < CBI_DISPLAY_MAX; i++)
        if (capture_id[i] == number) return capture_block[i];
    return 0;
}

const char *dos_video_firmware_revision(void) { return capture_present ? capture_revision : 0; }
