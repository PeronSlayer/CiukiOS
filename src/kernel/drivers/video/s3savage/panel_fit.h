/* fx-hlshell: flat-panel expansion of a full-screen mode smaller than the
 * panel on the mobile Savage family (Savage/MX, Savage/IX, SuperSavage).
 * SPDX-License-Identifier: MIT
 *
 * Sources (docs/validation/fx-hlshell.md):
 *  - S3 RE046-B (Savage4 registers, 1999-04), "Flat Panel Registers",
 *    printed pp. 55-58: SR54 Flat Panel Horizontal Compensation 1 (bits 3-2
 *    GRAPH EXP, 11b = "expansion enabled up to the horizontal panel size";
 *    bit 4 HCE, horizontal centering), SR55 Horizontal Compensation 2 (per
 *    mode class: bit 2 640C "320/640-column graphics", bit 3 800C, bit 4
 *    1024C; "Horizontal expansion for all other modes not controlled by these
 *    bits is controlled by SR54_3-0"), SR56 Vertical Compensation 1 (bits 3-2
 *    GRAPH EXP up to the vertical panel size, bit 4 VCE "effective only if
 *    vertical expansion is enabled"), SR57 Vertical Compensation 2 (bit 2
 *    350G, bit 3 200G "200/400-line", bit 4 480G, bit 5 600G, bit 6 768G).
 *    SR58-SR5A and SR5B bits 7-1 are read-only results of these choices.
 *  - xf86-video-savage 2.3.9 savage_regs.h: HZEXP_COMP_1 0x54, VTEXP_COMP_1
 *    0x56, HZEXP_FACTOR_IGA1 0x59, VTEXP_FACTOR_IGA1 0x5b, EC1_CENTER_ON
 *    0x10, EC1_EXPAND_ON 0x0c (the bits InitStreamsForExpansion reads back
 *    to place the overlay on an expanded panel); SavageSave/SavageWriteMode
 *    save and restore SR54-SR5B on the mobile series.
 *  - The T23's own S3 video BIOS: for VGA mode 0Dh it leaves SR54=1Fh
 *    SR55=1Fh SR56=1Fh SR57=7Fh (physical logs, [dosvm] fullscreen_s3_mode),
 *    i.e. exactly these graphics-expansion, centering and class bits.
 *  - Windows: the S3 SuperSavage driver's Center/Expand preference
 *    (PanelCenterExpandMode, IBM SSAV1014.INF; "&Center"/"&Expand" in
 *    S3DUOVUE.DLL) and the ThinkPad Fn+F8 expansion toggle.
 * Upstream X leaves the choice to the video BIOS (it reads the state, it never
 * writes it); this helper only computes the register values the panel logic
 * documents, the platform glue writes them after the mode set and gives the
 * previous values back when the lease ends. The hardware expands by its own
 * factor table (savage_streams.c Xfactors/Yfactors: 3/2 is the largest that
 * fits 640x480 on 1024x768, a 960x720 picture, centred by HCE/VCE). */
#ifndef CIUKI_SAVAGE_PANEL_FIT_H
#define CIUKI_SAVAGE_PANEL_FIT_H
#include <stdbool.h>
#include <stdint.h>
#define SAVAGE_FP_HCOMP1 0x54u  /* HZEXP_COMP_1 */
#define SAVAGE_FP_HCOMP2 0x55u
#define SAVAGE_FP_VCOMP1 0x56u  /* VTEXP_COMP_1 */
#define SAVAGE_FP_VCOMP2 0x57u
#define SAVAGE_FP_GRAPH_EXPAND 0x0cu  /* EC1_EXPAND_ON: GRAPH EXP = 11b */
#define SAVAGE_FP_CENTER 0x10u        /* EC1_CENTER_ON: HCE / VCE */
struct savage_panel_regs { uint8_t sr54, sr55, sr56, sr57; };
/* SR55's class bit for a mode width, 0 when SR54 alone controls it. */
static inline uint8_t savage_panel_hclass(unsigned width)
{ return width == 320 || width == 640 ? 0x04u : width == 800 ? 0x08u : width == 1024 ? 0x10u : 0u; }
/* SR57's class bit for a mode height, 0 when SR56 alone controls it. */
static inline uint8_t savage_panel_vclass(unsigned height)
{
    return height == 350 ? 0x04u : height == 200 || height == 400 ? 0x08u : height == 480 ? 0x10u :
           height == 600 ? 0x20u : height == 768 ? 0x40u : 0u;
}
/* The registers for `width`x`height` on a `panel_w`x`panel_h` panel. center:
 * the firmware's own choice stays (nothing written). Returns true when *out
 * differs from *in (the caller writes it and keeps *in for the return). */
static inline bool savage_panel_fit(unsigned panel_w, unsigned panel_h, unsigned width, unsigned height, bool center,
                                    const struct savage_panel_regs *in, struct savage_panel_regs *out)
{
    *out = *in;
    if (center || !panel_w || !panel_h || !width || !height || width > panel_w || height > panel_h ||
        (width == panel_w && height == panel_h)) return false;
    if (width < panel_w) {
        out->sr54 = (uint8_t)(out->sr54 | SAVAGE_FP_GRAPH_EXPAND | SAVAGE_FP_CENTER);
        out->sr55 = (uint8_t)(out->sr55 | savage_panel_hclass(width));
    }
    if (height < panel_h) {
        out->sr56 = (uint8_t)(out->sr56 | SAVAGE_FP_GRAPH_EXPAND | SAVAGE_FP_CENTER);
        out->sr57 = (uint8_t)(out->sr57 | savage_panel_vclass(height));
    }
    return out->sr54 != in->sr54 || out->sr55 != in->sr55 || out->sr56 != in->sr56 || out->sr57 != in->sr57;
}
#endif
