/* DDX mode-provider glue. SPDX-License-Identifier: MIT */
#ifndef CIUKI_SAVAGE_PLATFORM_H
#define CIUKI_SAVAGE_PLATFORM_H
#include <ciuki/display_driver.h>
bool savage_display_supported(const struct fb_device *,uint16_t);
bool savage_display_switch_supported(const struct fb_device *,uint16_t); /* fx-modeseam round 2 */
/* Driver start: permanent DDX context and VGA snapshot storage, once. */
int savage_display_reserve(void);
int savage_display_prepare(const struct fb_device *,uint16_t);
/* fx-ddraw8b: 8-bpp Win32 present lease (own qualification, DAC loads). */
int savage_display_lease_prepare(const struct fb_device *,uint16_t);
int savage_display_lease_palette(unsigned first,unsigned count,const uint8_t *bgr0);
unsigned savage_display_lease_dac_bits(void);
/* fx-d3dsav round 2: a 32 bpp lease's device gamma ramp into the CLUT. */
int savage_display_lease_gamma(const uint8_t *bgr0);
/* fx-wormsflick: wait for the 8-bpp lease CRTC's next vertical retrace. */
int savage_display_lease_vblank(void);
int savage_display_begin(uint16_t);
int savage_display_set_mode(uint16_t);
int savage_display_set_timing(uint16_t,const uint8_t crtc[59]);
int savage_display_vbe(struct biosvm_regs *,void *,unsigned);
int savage_display_write(uint32_t,const void *,uint32_t);
int savage_display_end(void);
void savage_display_complete(bool);
int savage_display_lfb(struct display_lfb *);
int savage_display_publish(struct fb_device *);
/* Called only inside display.c's stopped, revoked framebuffer transaction. */
int savage_display_dpms(const struct fb_device *,unsigned);
int savage_display_power(const struct fb_device *,bool resume);
/* fx-modeset: true while a published lease of this provider shows `f` and
 * its end (upstream LeaveVT on the ScreenInit snapshot) will restore the
 * desktop. owner.c then stops its engine DDX on that scanout without a
 * second LeaveVT (savage_ddx_commit), as X does one LeaveVT per switch. */
bool savage_display_lease_restores(const struct fb_device *f);
/* fx-modeset round 2: display_mode_provider.return_open. */
void savage_display_return_open(bool open);
#endif
