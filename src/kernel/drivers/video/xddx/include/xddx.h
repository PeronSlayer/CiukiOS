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

struct xddx_screen {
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
    /* fx-svga round 2 (appended; the record is zero-filled, never
     * initialised positionally): ShadowFBInit2's damage callbacks, and the
     * cursor record the server role shows the driver's UseHWCursor
     * (xddx_cursor_use; a CursorRec and its CursorBits on the server heap). */
    void (*shadow_pre)(ScrnInfoPtr, int, BoxPtr), (*shadow_post)(ScrnInfoPtr, int, BoxPtr);
    void *cursor_record;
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
 *   xddx_driver_modules NULL-terminated names of further registration-only
 *                      server modules xf86LoadSubModule reports present
 *                      (xf86-video-tdfx fails PreInit without "ddc");
 *   xddx_wait_port     (fx-svga round 2) the wait a read of `port` belongs to
 *                      when the static table has no entry for it: drivers
 *                      whose status register sits behind an index/value port
 *                      pair at a BAR-relative address (xf86-video-vmware
 *                      vmwareWaitForFB: SVGA_REG_BUSY through the value port);
 *   xddx_wait_keep     (fx-svga round 2) true when a port write is the index
 *                      select of the wait in progress and therefore does not
 *                      end it (the same driver's outl(indexReg, SVGA_REG_BUSY)
 *                      before every inl(valueReg));
 *   xddx_display_modes (fx-svga round 2) the Display subsection's Modes line
 *                      of the server run that is about to PreInit `layout`
 *                      for `mode` (NULL-terminated names, NULL: none, the
 *                      default). xf86ValidateModes puts named modes first, as
 *                      hw/xfree86/common/xf86Mode.c:1463-1475 does. */
uint32_t xddx_wait_answer(const struct xddx_wait *);
const char *const *xddx_driver_modules(void);
const struct xddx_wait *xddx_wait_port(unsigned long port, unsigned width);
bool xddx_wait_keep(unsigned long port, unsigned width, uint32_t value);
char **xddx_display_modes(const struct xddx_layout *, const struct xddx_mode *);
/* A driver that deletes/replaces server modes needs separately freeable
 * nodes/names. Older ports keep their compact contiguous default pools. */
bool xddx_individual_modes(void);
struct xddx {
    const struct xddx_driver *driver;
    const struct xddx_services *sv;
    struct xddx_pci pci;
    struct pci_device dev;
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
    int private_indexes;
    void *pci_devices; /* discovered read-only catalogue records */
    void *blocks; /* live X allocations */
    unsigned long alloc_owner; /* screen configuration (index + 1) new blocks belong to */
    unsigned long clock; /* layout use counter */
    /* server.c working storage (too large for kernel stack frames) */
    LOCO palette[256], ramp[256];
    int indices[256];
    uint32_t planes[256];
    bool palette_valid, cursor_shown;
    /* fx-svga round 2 (appended): protocol extensions the driver registered
     * in this server generation (AddExtension), most recent first. */
    void *extensions;
    unsigned extension_count, extension_replies;
};
extern struct xddx *xddx_current;
bool xddx_default_mode(const struct xddx_mode *, int min_clock, int max_clock, int max_htotal, int max_vtotal);
struct xddx_screen *xddx_screen(ScrnInfoPtr);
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
/* dix CloseDownExtensions (dix/main.c:293, before the screens close): every
 * registered extension's CloseDown, most recent first, then its record
 * (fx-svga round 2). */
void xddx_extensions_close(void);
/* The cursor record of xddx_cursor_use: shown to the driver's UseHWCursor
 * (0, or -1: declined), and released when its screen closes. */
int xddx_cursor_decide(struct xddx_screen *, unsigned hot_x, unsigned hot_y);
void xddx_cursor_record_free(struct xddx_screen *);
/* An ARGB cursor through UseHWCursorARGB/LoadCursorARGB (fx-svga round 2):
 * 0, -1 declined or no memory, -2 no ARGB cursors in this server or driver. */
int xddx_cursor_load_argb(struct xddx_screen *, unsigned width, unsigned height, unsigned hot_x, unsigned hot_y,
                          const CARD32 *argb);
#endif
