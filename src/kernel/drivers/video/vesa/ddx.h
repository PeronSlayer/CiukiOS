/* Generic VESA display driver: private kernel boundary of the ported
 * X.Org xf86-video-vesa 2.3.0 DDX (docs/design/vesa-ddx-port.md).
 * Not a userspace or SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_VESA_DDX_H
#define CIUKI_VESA_DDX_H
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../xddx/include/xddx_services.h"
/* The display function found by PCI enumeration; present=false for an
 * adapter without one (the entity is then configured without PCI data). */
struct vesa_ddx_pci {
    bool present;
    uint16_t vendor, device;
    uint32_t class24; /* base << 16 | subclass << 8 | programming interface */
};
/* A mode of the firmware inventory. The tuple selects the X screen
 * configuration (depth, frame-buffer model, refresh policy). */
struct vesa_ddx_request {
    uint16_t mode; /* VBE mode number without flag bits */
    uint16_t width, height;
    uint8_t bpp;   /* 8, 15, 16, 24 or 32 */
    bool linear;   /* false: windowed (banked) frame buffer with ShadowFB */
    /* VBE 3.0 CRTCInfoBlock (59 bytes) of an explicit refresh request, or
     * NULL for the firmware default refresh (Option "DefaultRefresh"). */
    const uint8_t *crtc;
};
struct vesa_ddx_result {
    uint8_t info[256];        /* ModeInfoBlock of the mode now set (4F01) */
    uint16_t current;         /* 4F03 read-back, flag bits included */
    uint32_t refresh_millihz; /* 0: firmware default refresh */
    uint8_t dac_bits;         /* palette precision now programmed: 6 or 8 */
    bool linear;
};
/* Upstream entry points, in the order the port invoked them. */
enum vesa_ddx_entry {
    VESA_DDX_PROBE = 1, VESA_DDX_PREINIT, VESA_DDX_SCREENINIT, VESA_DDX_SWITCHMODE,
    VESA_DDX_ADJUSTFRAME, VESA_DDX_ENTERVT, VESA_DDX_LEAVEVT, VESA_DDX_CLOSESCREEN,
    VESA_DDX_SAVESCREEN, VESA_DDX_DPMS, VESA_DDX_LOADPALETTE, VESA_DDX_SHADOWUPDATE,
    VESA_DDX_ENTRIES
};
enum vesa_ddx_state { VESA_DDX_CLOSED, VESA_DDX_IDLE, VESA_DDX_ACTIVE, VESA_DDX_AWAY };
struct vesa_ddx_status {
    enum vesa_ddx_state state;
    uint16_t mode;              /* current mode of the initialized screen */
    uint16_t vbe_version;       /* BCD, 0 before the first PreInit */
    uint32_t vram_bytes;
    uint16_t panel_width, panel_height; /* VBE/FP PanelID (4F11), 0 if none */
    bool pci_matched;           /* upstream PCI match table accepted the function */
    bool edid;                  /* the driver's own DDC read returned a valid block */
    uint8_t dac_bits;
    uint32_t calls[VESA_DDX_ENTRIES];
    uint32_t int10_calls, screens, preinits;
};
int vesa_ddx_open(const struct xddx_services *, const struct vesa_ddx_pci *);
/* Releases every allocation; no hardware access (use close_screen first). */
void vesa_ddx_shutdown(void);
/* Desktop and application mode changes. First use of a configuration runs
 * VESAPreInit; then ScreenInit (no screen initialized), SwitchMode +
 * AdjustFrame (same screen), EnterVT (same screen, away) or, for another
 * configuration, CloseScreen followed by ScreenInit (server regeneration). */
int vesa_ddx_set_mode(const struct vesa_ddx_request *, struct vesa_ddx_result *);
/* Exclusive lease and suspend: VESALeaveVT restores the state saved by
 * ScreenInit. -ENODEV without an initialized screen. */
int vesa_ddx_leave_vt(void);
/* fx-duke3dperf round 2: the hardware goes to a client that sets its own
 * mode at once (a DOS full screen). The screen leaves the VT as
 * xf86VTSwitch does (vtSema off) without VESALeaveVT's restore of the
 * ScreenInit state, which that client's mode set overwrites in its next
 * call. No hardware access; the next vesa_ddx_set_mode runs EnterVT.
 * -ENODEV without an active screen. */
int vesa_ddx_release(void);
/* VESACloseScreen: restore the saved state and palette, release the screen. */
int vesa_ddx_close_screen(void);
/* The hardware state was changed behind the driver (reset, text console):
 * forget the initialized screen without touching hardware. */
void vesa_ddx_forget(void);
/* VESADisplayPowerManagementSet: 0 on, 1 standby, 2 suspend, 3 off.
 * -ENODEV unless a screen is active; -EOPNOTSUPP when the BIOS lacks 4F10. */
int vesa_ddx_dpms(unsigned level);
int vesa_ddx_blank(bool blank); /* VESASaveScreen */
/* fx-hlplay round 4: VESAAdjustFrame (VBE 4F07h BL=80h, during the vertical
 * retrace) on the active screen: x,y is the first displayed pixel of the
 * video memory (a second page below the visible one). -ENODEV without an
 * active screen; only a failed BIOS transport is an error. */
int vesa_ddx_adjust_frame(int x, int y);
/* VESALoadPalette for an indexed screen: count B,G,R,0 entries of
 * source_bits (6 or 8) precision, converted to the screen's colormap size. */
int vesa_ddx_palette(unsigned first, unsigned count, const uint8_t *bgr0, unsigned source_bits);
/* ShadowFB update of a windowed frame buffer (VESAWindowWindowed and
 * VESABankSwitch): copy bytes into the shadow at offset and present them. */
int vesa_ddx_shadow_write(uint32_t offset, const void *data, uint32_t bytes);
/* Exclusive banked client's VRAM, including offscreen pages. Uses the
 * upstream window procedure; does not expose an aperture to the client.
 * data=NULL clears the span (mode-set initialization). */
int vesa_ddx_window_write(uint32_t offset, const void *data, uint32_t bytes);
/* Park the upstream window at zero in normal thread context. The broker
 * may lend the returned mapping to its emergency console after success. */
int vesa_ddx_window_park(void **mapped, uint32_t *bytes);
/* Present a whole surface of a windowed screen: bytes must be the screen's
 * frame size. Only the parts that differ from what the screen shows are
 * written through the window (force: all of it, after the adapter's memory
 * was changed behind the shadow). *written reports the bytes presented. */
int vesa_ddx_shadow_sync(const void *surface, uint32_t bytes, bool force, uint32_t *written);
/* No hardware access: does the surface differ from what the windowed screen
 * shows? true as well when there is no such screen or the size is wrong. */
bool vesa_ddx_shadow_changed(const void *surface, uint32_t bytes);
void vesa_ddx_status(struct vesa_ddx_status *);
/* The most recent entry points, oldest first; returns how many (<= max). */
unsigned vesa_ddx_trace(uint8_t *entries, unsigned max);
void vesa_ddx_trace_reset(void);
#endif
