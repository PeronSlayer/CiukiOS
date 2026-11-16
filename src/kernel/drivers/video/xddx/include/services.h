/* Shared kernel X server services. No userspace ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_SERVICES_H
#define CIUKI_XDDX_SERVICES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* X server timing input. The mode catalogue supplies resolved CRTC timings;
 * the DDX owns all chip-specific decisions. Flags use the X mode bit values. */
struct xddx_mode {
    struct xddx_mode *prev, *next;
    char *name;
    int status, type, PrivSize;
    int32_t *Private;
    int HSync, VRefresh;
    int Clock, HDisplay, HSyncStart, HSyncEnd, HTotal, HSkew;
    int VDisplay, VSyncStart, VSyncEnd, VTotal, VScan, Flags, ClockIndex;
    int CrtcHDisplay, CrtcHSyncStart, CrtcHSyncEnd, CrtcHTotal, CrtcHSkew;
    int CrtcHBlankStart, CrtcHBlankEnd, CrtcHAdjusted;
    int CrtcVDisplay, CrtcVSyncStart, CrtcVSyncEnd, CrtcVTotal;
    int CrtcVBlankStart, CrtcVBlankEnd;
};
struct xddx_vga {
    uint8_t CRTC[25], Sequencer[5], Graphics[9], Attribute[21];
    uint8_t DAC[768], MiscOutReg;
};
#include "xddx.h"
#define xddx_int10 xddx_regs

struct xddx_option { const char *name; const char *value; };
const char *xddx_option_string(const struct xddx_option *, unsigned, const char *);
int xddx_option_clock(const struct xddx_option *, unsigned, const char *, unsigned *khz);
int xddx_option_bool(const struct xddx_option *, unsigned, const char *, bool *);
int xddx_option_int(const struct xddx_option *, unsigned, const char *, unsigned *);
/* Checked standard timings; EDID detailed timings take precedence. */
int xddx_mode(unsigned width, unsigned height, const uint8_t edid[128], struct xddx_mode *);
void xddx_vga_mode(const struct xddx_mode *, unsigned bpp, unsigned pitch, struct xddx_vga *);
#endif
