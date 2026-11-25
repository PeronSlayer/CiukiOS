/* xddx internals: the state the X server services (xserver.c), the server
 * role (server.c) and a driver port's descriptor share. Driver ports include
 * this; platform glue includes xddx_port.h or xddx_services.h.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_H
#define CIUKI_XDDX_H
#include "xf86.h"
#include "xf86_OSproc.h"
#include "xf86Cursor.h"
#include "xf86cmap.h"
#include "xf86xv.h"
#include "xaa.h"
#include "dgaproc.h"
#include "vgaHW.h"
#include "xddx_port.h"

/* Engine waits: the "0.5 secs" X.Org drivers give their MAXLOOP constants. */
#define XDDX_ENGINE_BUDGET_US 500000u
/* Two 50 Hz frames. Upstream bounds each retrace wait by 1,000,000 register
 * reads and then continues; the port bounds the same wait by time. */
#define XDDX_RETRACE_BUDGET_US 40000u

#define XDDX_AGP_ALLOCATIONS 16u
struct xddx_agp_allocation {
    bool live, bound;
    int key;
    uint32_t bytes, offset;
};
struct xddx_screen {
    struct xddx_pixmap_node *pixmaps;
    AgpInfo agp_info;
    struct xddx_agp_allocation agp[XDDX_AGP_ALLOCATIONS];
    bool failed_start; /* failed ScreenInit held until teardown is safe */
    bool used, preinit, open; /* open: between ScreenInit and CloseScreen */
    struct xddx_layout layout;
    ScrnInfoPtr scrn;
    ScreenRec screen;
    VisualRec visual;
    confScreenRec conf;
    MonRec monitor;
    DispRec display;
    GDevRec device;
    int entity;
    DisplayModePtr pool; /* default modes, the monitor's list */
    XAAInfoRecPtr xaa;
    xf86CursorInfoPtr cursor;
    DPMSSetProcPtr dpms;
    xf86LoadPaletteProc *load_palette;
    int palette_bits, palette_colors;
    DGAFunctionPtr dga;
    DGAModePtr dga_modes;
    int dga_count;
    int adaptor_count;
    BoxRec offscreen;
    unsigned char *cursor_bits;
    unsigned long last_use;
};
/* A status register a driver polls in a wait loop, and the value that ends
 * the loop. engine: past the budget the wait latches a fault; otherwise (a
 * retrace wait) it continues, as upstream does after its own spin limit, and
 * `toggle` alternates so that both edges are seen. */
struct xddx_wait { uint32_t offset; uint8_t width; bool engine; uint32_t done, toggle; uint8_t group; };
/* group: nonzero when a driver's wait loop alternates between several status
 * registers (xf86-video-mach64 ATIMach64PollEngineStatus reads FIFO_STAT then
 * GUI_STAT on chips before the 264VT-B). Consecutive reads of entries with
 * the same group are one wait and share one budget. Port-decoded status
 * registers use offset XDDX_WAIT_PORT | port (polled through inb/inl). */
#define XDDX_WAIT_PORT 0x80000000u
struct xddx_driver {
    DriverPtr driver;
    const struct xddx_wait *waits;
    unsigned wait_count;
    /* 0 when the layout and mode are inside the limits the driver's PreInit
     * and ValidMode set. Read-only. */
    int (*mode_valid)(uint16_t device, const struct xddx_layout *, const struct xddx_mode *, unsigned vram_kb);
    /* After CloseScreen, or after a failed ScreenInit: free what the driver
     * left to the server and drop its pointers to records the server freed. */
    void (*generation_end)(ScrnInfoPtr, bool failed_start);
    /* Last framebuffer row the engine may draw to (XAA's screen clip). */
    int (*last_row)(ScrnInfoPtr);
    /* Optional (fx-gap61 mach64ddx2): true while the driver keeps the
     * firmware's scanout (mode, DAC, blanking) as the platform found it. The
     * server then skips its own colormap install and screen-saver unblank
     * after ScreenInit/EnterVT, which only a programmed mode needs. */
    bool (*scanout_kept)(void);
};
/* Link-time hooks of a driver port (fx-gap61 tdfxddx). xserver.c holds weak
 * defaults; a port that needs one defines it in its own port source, inside
 * its own combined object (build.py), so no other port and no positional
 * initialiser of the records above changes.
 *   xddx_wait_answer   the value that ends an expired wait (default: done);
 *                      xf86-video-tdfx's command FIFO read pointer must equal
 *                      the driver's write pointer for TDFXMakeSpace;
 *   xddx_release_ready refusal retains mappings/backing before VT restore,
 *                      CloseScreen or failed-start cleanup (default: true);
 *   xddx_native_ddc    opt-in to the VBE DDC-only broker service (false);
 *   xddx_driver_modules NULL-terminated names of further registration-only
 *                      server modules xf86LoadSubModule reports present
 *                      (xf86-video-tdfx fails PreInit without "ddc"). */
bool xddx_release_ready(ScrnInfoPtr);
uint32_t xddx_wait_answer(const struct xddx_wait *);
const char *const *xddx_driver_modules(void);
/* Optional 3D borrow/return capability and original driver action after
 * the serialized owner stops. Weak defaults: false / EOPNOTSUPP. No
 * platform mapping or reset belongs in the hook. Zero after refresh/flush. */
bool xddx_3d_supported(void);
int xddx_resume_2d(ScrnInfoPtr);
struct xddx {
    const struct xddx_driver *driver;
    const struct xddx_services *sv;
    struct xddx_pci pci;
    struct pci_device dev;
    struct pci_device host_bridge;
    const struct xddx_option *options;
    unsigned option_count;
    struct xddx_screen screens[XDDX_MAX_SCREENS];
    struct xddx_screen *current; /* owns the hardware (active or away) */
    enum xddx_state state;
    struct xddx_mode mode;
    unsigned char *reg_map, *fb_map, *vga_map;
    unsigned long reg_bytes, fb_bytes, vga_bytes;
    /* wait supervision */
    const struct xddx_wait *poll;
    unsigned polls;
    uint64_t poll_start;
    bool poll_expired, toggle;
    const char *fault;
    unsigned engine_timeouts, retrace_timeouts, messages;
    unsigned bios_bytes; /* video BIOS image given to the driver (xddx_video_bios) */
    unsigned config_writes; /* PCI configuration writes refused (fx-gap61 tdfxddx) */
    bool subsystem_valid;   /* xddx_subsystem: dev.subvendor_id/subdevice_id are known */
    unsigned agp_owner; /* screen index + 1; zero: released */
    int private_indexes;
    void *blocks; /* live X allocations */
    unsigned long alloc_owner; /* screen configuration (index + 1) new blocks belong to */
    unsigned long clock; /* layout use counter */
    /* server.c working storage (too large for kernel stack frames) */
    LOCO palette[256], ramp[256];
    int indices[256];
    uint32_t planes[256];
    bool palette_valid, cursor_shown;
};
extern struct xddx *xddx_current;
bool xddx_default_mode(const struct xddx_mode *, int min_clock, int max_clock, int max_htotal, int max_vtotal);
struct xddx_screen *xddx_screen(ScrnInfoPtr);
bool xddx_native_ddc(void); /* link-time opt-in, default false */
bool xddx_ddc_available(void);
void xddx_reset_server(void);
void xddx_free_all(void);
void xddx_free_owner(unsigned long owner);
void xddx_forget_screen(int index);
/* Every server request starts its status waits afresh (fx-gap61 tdfxddx):
 * a driver whose engine commands go to a command FIFO in video memory polls
 * the same status registers in consecutive requests with no register access
 * in between. */
void xddx_wait_begin(void);
/* The PCI subsystem ids of the opened device, before its first enter
 * (fx-gap61 tdfxddx): pciaccess matching of driver tables that name a
 * subdevice (xf86-video-tdfx Voodoo3 2000/3000). Without it only
 * PCI_MATCH_ANY subsystem entries match. */
void xddx_subsystem(struct xddx *, uint16_t subvendor, uint16_t subdevice);
#endif
