/* Shared kernel X server services. No userspace ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_HELPERS_H
#define CIUKI_XDDX_HELPERS_H
#include <stdbool.h>
#include "../../../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include <stddef.h>
#include <stdint.h>
/* X server timing input. The mode catalogue supplies resolved CRTC timings;
 * the DDX owns all chip-specific decisions. Flags use the X mode bit values. */
struct xddx_crtc_mode {
    struct xddx_crtc_mode *prev, *next;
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
#include "xddx_services.h"
#define xddx_int10 xddx_regs

const char *xddx_option_string(const struct xddx_option *, unsigned, const char *);
int xddx_option_clock(const struct xddx_option *, unsigned, const char *, unsigned *khz);
int xddx_option_bool(const struct xddx_option *, unsigned, const char *, bool *);
int xddx_option_int(const struct xddx_option *, unsigned, const char *, unsigned *);
/* Install the existing kernel AGP provider's seven callbacks atomically.
 * The serialized display owner must already have brought up that provider
 * for its own PCI function/range. This neither brings it up nor acquires it.
 * Existing callbacks are never overwritten; ctx remains the owner's. */
CKM_EXPORT int xddx_kernel_agp_services(struct xddx_services *);
/* Checked standard timings; EDID detailed timings take precedence. */
CKM_EXPORT int xddx_resolve_mode(unsigned width, unsigned height, const uint8_t edid[128], struct xddx_crtc_mode *);
CKM_EXPORT void xddx_vga_mode(const struct xddx_crtc_mode *, unsigned bpp, unsigned pitch, struct xddx_vga *);
#endif
