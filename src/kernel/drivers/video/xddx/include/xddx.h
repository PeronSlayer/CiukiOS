/* xddx internals: the state the X server services (xserver.c), the server
 * role (server.c) and a driver port's descriptor share. Driver ports include
 * this; platform glue includes xddx_port.h or xddx_services.h.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_H
#define CIUKI_XDDX_H
#include "xf86.h"
#include "xf86DDC.h"
#include "xf86_OSproc.h"
#include "xf86Cursor.h"
#include "xf86cmap.h"
#include "xf86xv.h"
#include "xaa.h"
#include "exa.h"
#include "dgaproc.h"
#include "vgaHW.h"
#include "xddx_port.h"
#include "GL/glxint.h"
#include "exa.h"

/* Engine waits: the "0.5 secs" X.Org drivers give their MAXLOOP constants. */
#define XDDX_SCRN_PRIVATES 8 /* xf86ConfigPciEntity's unified native allocation */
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
    struct xddx_gc_node *gcs;
    AgpInfo agp_info;
    struct xddx_agp_allocation agp[XDDX_AGP_ALLOCATIONS];
    bool used, preinit, open; /* open: between ScreenInit and CloseScreen */
    /* A failed ScreenInit held until teardown is safe: the checked profile
     * retains the saved state (fx-ddxriva), a port without its owner's stop
     * proof retains everything (fx-ddxintel). */
    bool failed_start;
    unsigned resident_rows; /* owner-admitted linear rows, 0: ordinary screen */
    struct xddx_layout layout;
    ScrnInfoPtr scrn;
    ScreenRec screen;
    VisualRec visual;
    confScreenRec conf;
    MonRec monitor;
    DispRec display;
    GDevRec device;
    int entity;
    DevUnion entity_private[16];
    DisplayModePtr pool; /* default modes, the monitor's list */
    XAAInfoRecPtr xaa;
    ExaDriverPtr exa;
    bool exa_sync_failed; /* retained until proven owner recovery/new generation */
    unsigned exa_offscreen_counter; /* exa_offscreen.c: ExaOffscreenMarkUsed */
    CreatePixmapProcPtr exa_create_pixmap;
    DestroyPixmapProcPtr exa_destroy_pixmap;
    ModifyPixmapHeaderProcPtr exa_modify_pixmap;
    struct exa_storage *exa_pixmaps;
    struct xddx_dri2 *dri2;
    bool dri1_quarantined; /* partial failed close; generic fault clear is insufficient */
    bool dri1_live; /* permits cleanup checks without following arena DIX pointers */
    bool dri1_vt_retained; /* native client suspension must return before close/layout replacement */
    struct xddx_xvmc_screen *xvmc;
    struct _PictureScreen *picture; /* render.c: the Render private (picturestr.h SetPictureScreen) */
    xf86CursorInfoPtr cursor;
    DPMSSetProcPtr dpms;
    xf86LoadPaletteProc *load_palette;
    int palette_bits, palette_colors;
    DGAFunctionPtr dga;
    DGAModePtr dga_modes;
    int dga_count;
    int adaptor_count;
    XF86VideoAdaptorPtr *adaptors;
    int drm_master_fd;
    BoxRec offscreen;
    struct xddx_linear *linears;
    struct xddx_area *areas;
    struct _FBArea *mono_pattern;
    uint8_t mono_original[8];
    bool mono_original_valid;
    int linear_start, linear_end;
    unsigned char *cursor_bits;
    unsigned long last_use;
    /* fx-svga round 2 (appended; the record is zero-filled, never
     * initialised positionally): ShadowFBInit2's damage callbacks, and the
     * cursor record the server role shows the driver's UseHWCursor
     * (xddx_cursor_use; a CursorRec and its CursorBits on the server heap). */
    void (*shadow_pre)(ScrnInfoPtr, int, BoxPtr), (*shadow_post)(ScrnInfoPtr, int, BoxPtr);
    void *cursor_record;
    bool crtc_cursor_loaded, crtc_cursor_argb;
    void *extra_options; /* driver defaults collected before platform options */
    /* f7-family-radeon-r300 21.22 (appended): ramdac/xf86CursorPriv.h's
     * xf86CursorScreenRec state of xorg-server 1.7.7 for the platform's
     * sprite (xddx_cursor_set, xf86ForceHWCursor); NULL until first use,
     * freed at the generation's end. */
    struct xddx_ramdac *ramdac;
};
/* xf86CursorScreenRec (ramdac/xf86CursorPriv.h, xorg-server 1.7.7) members
 * the shared server keeps: CurrentCursor (a retained copy: a mono X bitmap
 * pair with its colours, or an ARGB image), SWCursor, isUp, x/y (the
 * platform's top-left coordinates, as xddx_cursor_move takes them),
 * ForceHWCursorCount and HWCursorForced. HotX/HotY are the current
 * cursor's. */
#define XDDX_RAMDAC_ARGB_MAX 256u
struct xddx_ramdac {
    bool current, sw_cursor, is_up, hw_forced, has_mono, has_argb;
    bool sprite_shown; /* last state given to the services' sprite callback */
    int x, y, force_count;
    unsigned width, height, hot_x, hot_y;
    uint32_t fg, bg;
    uint8_t source[64 * 8], mask[64 * 8];
    uint32_t *argb; /* width * height words; xalloc'd */
};
void xddx_ramdac_free(struct xddx_screen *);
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
    /* Optional (fx-xddxinteg round 5, appended): the port's server hooks
     * (struct xddx_hooks). NULL: every hook has its default. The ports'
     * positional initialisers name it (NULL for none): their strict host
     * builds use -Wmissing-field-initializers. */
    const struct xddx_hooks *hooks;
};
/* The port hooks of one X server shared by every DDX port (fx-xddxinteg
 * round 5). The kernel links ONE xddx server and every native DDX port
 * against it (xddx/build.py link_ports), as one Xorg server process loads
 * several driver modules; a hook is therefore registered per port in its
 * descriptor, never defined as a global function (that would replace the
 * hook of every port: link_ports refuses a port object that defines a
 * server symbol). The server's functions below keep their names and
 * defaults and dispatch to the hook of the port running the server
 * (xddx_current->driver->hooks); a NULL member keeps the default. They are
 * still weak, for the host harnesses (tests/host/xddx_*_test.c) that model
 * a server without a port descriptor and replace one at link time.
 * Members (default in parentheses):
 *   driver_i2c, driver_ddc  opt-in to the shared I2C / DDC modules (false);
 *   driver_offscreen       opt-in to pinned framebuffer areas (false);
 *   driver_vbe_ddc          opt-in to the DDC-only VBE broker (false);
 *   driver_timeout_proof    no engine resync after a timeout (false);
 *   driver_halt_on_fault, wait_preserve_write, mapping_kind,
 *   driver_vram_kb, screen_dispose, wait_answer, driver_modules,
 *   wait_port, wait_keep, display_modes, individual_modes, indexed_wait,
 *   writes_allowed, driver_abort_start, release_ready, supported_3d (xddx_3d_supported),
 *   resume_2d, idle_2d: the functions of the same xddx_ name described below. */
struct xddx_hooks {
    bool (*driver_i2c)(void);
    bool (*driver_ddc)(void);
    bool (*driver_vbe_ddc)(void);
    bool (*driver_timeout_proof)(void);
    bool (*driver_halt_on_fault)(void);
    bool (*wait_preserve_write)(unsigned long, unsigned);
    int (*mapping_kind)(uint64_t base, unsigned flags);
    unsigned (*driver_vram_kb)(void);
    void (*screen_dispose)(ScrnInfoPtr);
    uint32_t (*wait_answer)(const struct xddx_wait *);
    const char *const *(*driver_modules)(void);
    const struct xddx_wait *(*wait_port)(unsigned long port, unsigned width);
    bool (*wait_keep)(unsigned long port, unsigned width, uint32_t value);
    char **(*display_modes)(const struct xddx_layout *, const struct xddx_mode *);
    bool (*individual_modes)(void);
    const struct xddx_wait *(*indexed_wait)(unsigned long port, unsigned width);
    bool (*writes_allowed)(void);
    int (*driver_abort_start)(ScrnInfoPtr);
    bool (*release_ready)(ScrnInfoPtr);
    /* Optional additional complete engine waits for a VT transfer. Kept
     * separate from resource retirement, which may precede bounds checks. */
    bool (*vt_ready)(ScrnInfoPtr);
    bool (*supported_3d)(void);
    int (*resume_2d)(ScrnInfoPtr);
    /* Optional multi-aperture wait decoding (OpenChrome status is in BAR1).
     * Called only after validating a mapped physical access. NULL falls
     * back to the existing BAR0-relative wait table. No register I/O here. */
    const struct xddx_wait *(*physical_wait)(uint64_t address, unsigned width);
    /* EXA handoff: checked whole-engine idle after MarkSync/WaitMarker.
     * Called while ACTIVE; bounded, 0 on proof, negative errno on refusal.
     * Marker completion alone is insufficient. NULL refuses EXA handoff. */
    int (*idle_2d)(ScrnInfoPtr);
    bool (*driver_offscreen)(void); /* qualified pinned framebuffer areas, false */
    /* KMS DDXs whose WaitMarker does not fence commands: synchronous
     * completion on the actual destination BO, after upstream WaitMarker. */
    int (*sync_pixmap)(PixmapPtr);
    int (*dri2_master)(int fd); /* >0 only for the real current primary master */
    int (*dri2_auth)(int fd, unsigned magic); /* real DRM_AUTH_MAGIC, negative errno */
    int (*event_ready)(int fd); /* real nonblocking readiness: 1/0 or negative errno */
    /* fx-r300 continuation 20: opt-in to the Render picture layer
     * (render.c: fbPictureInit creates the screen's PictureScreenRec and
     * exaComposite reaches the EXA Composite hooks), false. */
    bool (*driver_render)(void);
    /* fx-r300 c25 (f7-family-radeon-r300.md 21.45): the port's Display
     * subsection has no Virtual line, so X.Org 1.7.7 xf86InitialConfiguration
     * (hw/xfree86/modes/xf86Crtc.c 2311-2460) sizes the screen from the
     * configured mode (xf86DefaultScreenLimits) and the driver aligns
     * displayWidth itself (xddx_virtual_from_mode), false. */
    bool (*virtual_from_mode)(void);
    /* fx-intelops round 4: the fb GC layer (xddx/build.py FBMI) of a
     * composition that links it (xf86-video-intel's UXA in INTEL.CKM), for
     * fbScreenInit's fbSetupScreen registrations; NULL: no fb GC layer. */
    const struct xddx_fb_layer *fb_layer;
    /* fx-intelops round 4: the port keeps one screen configuration, as
     * Xorg keeps one ScrnInfoRec per device for the server's life: a new
     * layout (another depth or virtual size) first frees the closed
     * configuration (FreeScreen, as a server restart does) before the new
     * PreInit, so a driver that holds its device (xf86-video-intel 2.21.15
     * intel_device.c: one DRM fd per entity) holds one, false. */
    bool (*single_configuration)(void);
    /* Native GLX provider table admission belongs to the family descriptor. */
    bool (*glx_configs_valid)(const void *, unsigned);
    /* Whole pinned output probe/validation policy, qualified per port. */
    bool (*driver_probe_modes)(void);
    /* Whole original device sequences, inside common recovery containment.
     * test must check actual pixels, command completion and every decoder.
     * commit runs only after positive verification; failure retains admission. */
    int (*recover_init)(ScrnInfoPtr);
    int (*recover_test)(ScrnInfoPtr);
    int (*recover_commit)(ScrnInfoPtr);
};
/* fb/fbscreen.c fbSetupScreen 106-134: the screen functions the fb GC layer
 * serves. The kernel links one server and a module's composition keeps its
 * names private (link_ports), so the composition hands them to the server
 * through its port's hooks instead of a link-time (weak) reference. */
struct xddx_fb_layer {
    Bool (*create_gc)(GCPtr);
    void (*get_spans)(DrawablePtr, int, DDXPointPtr, int *, int, char *);
    void (*get_image)(DrawablePtr, int, int, int, int, unsigned int, unsigned long, char *);
    Bool (*change_window_attributes)(WindowPtr, unsigned long);
};
/* The running port's hook `member`, or NULL (no server run, no hooks, or
 * the default). */
#define XDDX_HOOK(member) \
    (xddx_current && xddx_current->driver && xddx_current->driver->hooks ? \
     xddx_current->driver->hooks->member : NULL)
/* Server hooks of a driver port (fx-gap61 tdfxddx; registered per port in
 * struct xddx_hooks since fx-xddxinteg round 5, see above).
 *   xddx_wait_answer   the value that ends an expired wait (default: done);
 *                      xf86-video-tdfx's command FIFO read pointer must equal
 *                      the driver's write pointer for TDFXMakeSpace;
 *   xddx_release_ready refusal retains mappings/backing before VT restore,
 *                      CloseScreen or failed-start cleanup (default: true);
 *   xddx_driver_vbe_ddc    opt-in to the VBE DDC-only broker service (false);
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
/* f7-family-radeon-r300 21.22: the definition behind a statically bound
 * reference that the pinned server's RTLD_LAZY loader leaves unbound
 * (xserver.c); latches "unbound_symbol". */
void xddx_unbound_symbol(const char *name);
bool xddx_driver_halt_on_fault(void);
bool xddx_wait_preserve_write(unsigned long, unsigned);
int xddx_mapping_kind(uint64_t base, unsigned flags);
unsigned xddx_driver_vram_kb(void);
void xddx_screen_dispose(ScrnInfoPtr);
uint32_t xddx_wait_answer(const struct xddx_wait *);
const char *const *xddx_driver_modules(void);
const struct xddx_wait *xddx_wait_port(unsigned long port, unsigned width);
bool xddx_wait_keep(unsigned long port, unsigned width, uint32_t value);
char **xddx_display_modes(const struct xddx_layout *, const struct xddx_mode *);
/* A driver that deletes/replaces server modes needs separately freeable
 * nodes/names. Older ports keep their compact contiguous default pools. */
bool xddx_individual_modes(void);
bool xddx_single_configuration(void);
/* Optional indexed status decoding. Called before the ordinary wait table;
 * no register writes and no recursion into supervised accesses. */
const struct xddx_wait *xddx_indexed_wait(unsigned long port, unsigned width);
bool xddx_writes_allowed(void);
/* Failed checked ScreenInit has no installed CloseScreen wrapper. Restore
 * through the original driver's idle/LeaveVT hooks before disposing it. */
int xddx_driver_abort_start(ScrnInfoPtr);
/* fx-ddxintel: after an engine timeout, release (close/leave/destroy)
 * waits for xddx_release_ready instead of re-synchronizing the engine. */
bool xddx_driver_timeout_proof(void);
bool xddx_release_ready(ScrnInfoPtr);
/* Optional 3D borrow/return capability and original driver action after
 * the serialized owner stops. Weak defaults: false / EOPNOTSUPP. No
 * platform mapping or reset belongs in the hook. Zero after refresh/flush. */
bool xddx_3d_supported(void);
int xddx_resume_2d(ScrnInfoPtr);
int xddx_idle_2d(ScrnInfoPtr);
struct xddx {
    bool dri1_lock_busy;
    bool dri1_return_deferred;
    bool dri1_return_recovery;
    bool recovering, recovery_failed, retiring_failed;
    const char *recovery_fault;
    void *recovery_private; /* borrowed only during the owner's recovery */
    uint64_t recovered_timeouts; /* evidence counter at the last certificate */
    struct xddx_xvmc_server *xvmc;
    struct xddx_resource_db *resource_db;
    struct xddx_legacy *legacy_dix;
    struct xddx_file *files[8]; /* optional read-only native streams */
    int libc_errno; /* serialized native libdrm failures, never host errno */
    struct xddx_drm_file *drm_files;
    struct xddx_drm_map *drm_maps;
    /* fx-intelops round 5: libdrm 2.4.110 xf86drm.c's process state, per
     * server: drmHashTable (the context-tag entries, drmGetEntry) and
     * drm_server_info (drmSetServerInfo, from the DRI module's driSetup). */
    void *drm_hash_table;
    const void *drm_server_info;
    /* fx-intelops round 6: the built-in dri module was loaded for this
     * server (xddx_dri_module_load succeeded): its libdrm entry points
     * resolve (xf86LoaderCheckSymbol "drmAvailable", loader.c LoaderSymbol). */
    bool dri_module_loaded;
    /* fx-intelops round 6: hw/xfree86/os-support/shared/sigio.c's handler
     * table (xf86SigIOFuncs; upstream MAX_FUNCS = MAXDEVICES + 1; this
     * native server has 16 slots), per server: the DRM descriptors
     * a DRI screen asked to be told about (dri.c drmInstallSIGIOHandler),
     * run from the dispatch turn when readable (events.c). */
    struct xddx_sigio { int fd; void (*f)(int, void *); void *closure; unsigned long owner; } sigio[16];
    unsigned dri_requests;   /* xddx_request_begin depth (dri.c) */
    OsTimerPtr timers;
    struct xddx_native_cursor *crtc_cursors;
    struct xddx_randr *randr_screens;
    unsigned long alloc_failures;
    struct _damage *damages;
    struct xddx_shadow *shadows;
    unsigned damage_dispatch;
    /* The server's one block/wakeup handler list (registration order,
     * dixutils.c) and general sockets: events.c. */
    unsigned event_dispatch;
    struct xddx_event_handler *event_handlers;
    struct xddx_event_socket *event_sockets;
    const struct xddx_driver *driver;
    const struct xddx_services *sv;
    struct xddx_pci pci;
    struct pci_device dev;
    struct pci_device host_bridge;
    const struct xddx_option *options;
    unsigned option_count;
    struct xddx_screen screens[XDDX_MAX_SCREENS];
    struct xddx_screen *current; /* owns hardware, including an incomplete start */
    enum xddx_state state;
    struct xddx_mode mode;
    struct xddx_mode requested; /* the xddx_enter request being configured */
    unsigned char *reg_map, *fb_map, *vga_map;
    unsigned long reg_bytes, fb_bytes, vga_bytes;
    struct {
        void *address;
        uint64_t physical;
        uint32_t bytes;
        enum xddx_map_kind kind;
    } maps[32]; /* physical_read/write profile: independent PCI mappings */
    /* wait supervision */
    const struct xddx_wait *poll;
    unsigned polls;
    uint64_t poll_start;
    bool poll_expired, toggle;
    const char *fault;
    unsigned engine_timeouts, retrace_timeouts, messages;
    /* dix/window.c 1.7.7 screen-saver state (SaveScreens, fx-intelops
     * round 3): screenIsSaved + 1 (0: never set, dix/globals.c's initial
     * SCREEN_SAVER_OFF) and savedScreenInfo[i].blanked (windowstr.h values; zero, SCREEN_IS_BLANKED,
     * as upstream's zero-initialised array). */
    int screen_saved;
    unsigned char saver_blanked[XDDX_MAX_SCREENS];
    /* f7-family-radeon-r300 21.22: the per-callback fault record of
     * xddx_leave. While LeaveVT runs, an earlier fault is held here and
     * `fault` starts empty, so a fault LeaveVT itself latches (a failed
     * DropMaster) is seen even after a quiesce fault. The shared hardware
     * exclusion (engine waits, halt-on-fault accesses, mappings) honours
     * both; the reported fault stays the first. NULL outside LeaveVT. */
    const char *fault_hold;
    unsigned bios_bytes; /* video BIOS image given to the driver (xddx_video_bios) */
    unsigned config_writes; /* PCI configuration writes refused (fx-gap61 tdfxddx) */
    uint32_t primary_init_done; /* bounded entity bitmap, owned by this server run */
    bool subsystem_valid;   /* xddx_subsystem: dev.subvendor_id/subdevice_id are known */
    int entity_chipset; /* PciChipsets token, which need not equal the PCI device ID */
    void *pci_devices; /* discovered read-only catalogue records */
    unsigned agp_owner; /* screen index + 1; zero: released */
    void *blocks; /* live X allocations */
    void *atoms; /* server-owned interned names, private to properties.c */
    unsigned atom_count;
    void *properties[XDDX_MAX_SCREENS]; /* pending root properties */
    unsigned long alloc_owner; /* screen configuration (index + 1) new blocks belong to */
    unsigned long clock; /* layout use counter */
    /* server.c working storage (too large for kernel stack frames) */
    LOCO palette[256], ramp[256];
    int indices[256];
    uint32_t planes[256];
    bool palette_valid, cursor_shown;
    bool vt_switch_disabled; /* historical DRI fullscreen owns the VT */
    int cursor_x, cursor_y;
    /* fx-svga round 2 (appended): protocol extensions the driver registered
     * in this server generation (AddExtension), most recent first. */
    void *extensions;
    unsigned extension_count, extension_replies;
    void *extension_dispatch; /* current bounded native request; no reentry */
    bool extensions_closing;
    xddx_glx_screen glx[XDDX_MAX_SCREENS];
    void *glx_remotes; /* native Mesa connections, owned until client EXIT */
    uint32_t glx_remote_serial;
    const void *historical_dri_extension; /* deferred original ExtensionModule */
    const void *historical_dri_loader; /* display-owner provider, borrowed */
    void *historical_dri_backend; /* DRI1 device adapter, owner-pinned */
    int (*historical_dri_drain)(void *); /* retained cleanup authority */
    int (*historical_dri_client_drain)(void *, const void *, uint64_t);
    int (*historical_dri_detach)(void *); /* only after original CloseScreen */
    unsigned long historical_dri_generation;
    bool historical_dri_loaded;
    /* Exclusive native framebuffer lifetime, before DRI attach and after
     * detach too. Kernel identity, never a client/XID or a resource pin. */
    const void *framebuffer_owner;
    /* A retained native scanout pins mode, VT and the driver's original
     * storage, while synchronous 2D/cursor drawing remains available. */
    const void *scanout_owner;
    unsigned allocator_callbacks; /* no framebuffer hold during allocator reentry */
    unsigned mapping_callbacks; /* no hold, map mutation or teardown during provider reentry */
};
extern struct xddx *xddx_current;
void xddx_cursors_detach(ScrnInfoPtr);
void xddx_cursors_release(unsigned long);
void xddx_randr_release(unsigned long);
void xddx_randr_notify(ScrnInfoPtr);
void xddx_damage_release(unsigned long);
void xddx_shadow_release(unsigned long);
void xddx_damage_forget(DrawablePtr);
void xddx_shadow_forget(DrawablePtr);
bool xddx_default_mode(const struct xddx_mode *, int min_clock, int max_clock, int max_htotal, int max_vtotal);
struct xddx_screen *xddx_screen(ScrnInfoPtr);
bool xddx_driver_vbe_ddc(void); /* port hook opt-in (struct xddx_hooks), default false */
bool xddx_vbe_ddc_available(void);
bool xddx_ddc_enabled(void); /* ddc.c: xddx_driver_ddc() || xddx_vbe_ddc_available() */
void xddx_reset_server(void);
/* fx-kmod K2 (xserver.c): the kernel-resident server's retained pointers
 * into a module's port inside [lo, hi) (the unload scan), and the release of
 * the ScrnInfo private slots that port allocated (the module release). */
unsigned xddx_references(uint32_t lo, uint32_t hi);
void xddx_forget(uint32_t lo, uint32_t hi);
/* fx-kmod K2 (xserver.c): the display binding's end destroys a run whose
 * port descriptor lies in [lo, hi); 0 or xddx_destroy's error. */
int xddx_unbind(uint32_t lo, uint32_t hi);
void xddx_free_all(void);
bool xddx_driver_i2c(void);
Bool xddx_exa_pixmap_valid(PixmapPtr);
void xddx_fbman_fini(struct xddx_screen *);
/* Existing display reservation held. Empty XAA manager, no EXA owner;
 * allocation-free, no eviction, I/O or completion proof. The immovable
 * identity/port live until release after the physical transaction closes. */
int xddx_fbman_hold(struct xddx *, const void *identity);
int xddx_fbman_release(struct xddx *, const void *identity);
int xddx_scanout_hold(struct xddx *, const void *identity);
int xddx_scanout_release(struct xddx *, const void *identity);
bool xddx_driver_offscreen(void);
bool xddx_driver_render(void); /* render.c, fx-r300 continuation 20 */
/* fx-r300 c25: true when the running port has no Display Virtual line
 * (struct xddx_hooks virtual_from_mode): xddx_enter leaves
 * DispPtr->virtualX/Y at 0 instead of the layout's pitch, and the screen's
 * virtualX/Y become the configured mode's size (crtc.c
 * xf86InitialConfiguration, as xf86DefaultScreenLimits). The layout's
 * pitch_pixels is then the displayWidth the driver computes from that
 * width, never the visible width. Default false: every earlier port's
 * screen is pitch_pixels wide, as before. */
bool xddx_virtual_from_mode(void);
/* fx-i740 round 3: first framebuffer byte past every pinned linear/area of p's screens (0: none). */
uint32_t xddx_fbman_end(const struct xddx *);
uint32_t xddx_fbman_end_except(const struct xddx *, const struct _FBArea *);   /* fx-gpuedges E1: without one area */
int xddx_fbman_pattern(struct xddx_screen *, const uint8_t[8], int *, int *);
/* After an owner idle proof, restore the native cache's borrowed bytes.
 * Failure retains the snapshot and reservation. No register programming. */
int xddx_fbman_restore_pattern(struct xddx_screen *);
void xddx_free_owner(unsigned long owner);
void xddx_forget_screen(int index);
void xddx_i2c_forget(int index);
bool xddx_allocation_owned_by(const void *p, unsigned long owner);
unsigned long xddx_allocation_bytes(const void *p);
bool xddx_allocation_set_owner(const void *p, unsigned long owner);
void xddx_free_tracked(void *p);
void xddx_properties_forget_screen(int index);
const void *xddx_root_property(int index, Atom property, Atom *type,
                               int *format, unsigned long *length);
Bool ValidAtom(Atom atom);
const char *NameForAtom(Atom atom);
/* Opt in only after qualifying pin resources and newly reachable probes. */
bool xddx_driver_i2c(void);
/* Full native DDC module: opt in after pin and bounded-retrace qualification. */
bool xddx_driver_ddc(void);
/* Internal atomic root-property batch; maximum two entries for EDID1/2. */
struct xddx_property_update {
    Atom property;
    Atom type;
    int format;
    unsigned long length;
    void *value;
};
int xddx_root_properties_set(int index, const struct xddx_property_update *updates, unsigned count);
/* Internal EDID policy transaction; staged lists are independently allocated. */
Bool xddx_edid_monitor_valid(MonPtr monitor);
Bool xddx_edid_monitor_prepare(int index, MonPtr staged, xf86MonPtr ddc);
void xddx_edid_monitor_commit(MonPtr target, MonPtr staged);
void xddx_edid_modes_free(DisplayModePtr modes);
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
/* mi/miinitext.c InitExtensions for the loaded extension modules (xserver.c
 * LoadExtension), once per generation after the screens are initialised. */
void xddx_init_extensions(void);
/* The built-in dri module's load (dri_ext.c): driModuleData.setup, or NULL
 * with *errmaj LDR_NOENT when the server has no DRM provider. */
void *xddx_dri_module_load(int *errmaj, int *errmin);
/* The cursor record of xddx_cursor_use: shown to the driver's UseHWCursor
 * (0, or -1: declined), and released when its screen closes. */
int xddx_cursor_decide(struct xddx_screen *, unsigned hot_x, unsigned hot_y);
/* Shared pixman homogeneous transform of a cursor pixel centre (x + 0.5,
 * y + 0.5), floored: xserver 80d1a548d6ce's rounding, backported (R5).
 * No output mutation on a singular/nonfinite/out-of-integer-range result. */
Bool xddx_transform_position(const struct pict_f_transform *, int x, int y, int *out_x, int *out_y);
/* xf86Rotate.c's pixman bounds behind range checks (transform.c, design
 * 21.32, PATCHES.md X5); FALSE leaves the box unchanged. */
Bool xddx_f_transform_bounds(const struct pict_f_transform *, BoxPtr);
Bool xddx_transform_bounds(const PictTransform *, BoxPtr);
void xddx_cursor_record_free(struct xddx_screen *);
/* An ARGB cursor through UseHWCursorARGB/LoadCursorARGB (fx-svga round 2):
 * 0, -1 declined or no memory, -2 no ARGB cursors in this server or driver.
 * forced: xf86ForceHWCursor's count is held, UseHWCursorARGB is not asked
 * (ramdac/xf86Cursor.c:337, xorg-server 1.7.7). */
int xddx_cursor_load_argb(struct xddx_screen *, unsigned width, unsigned height, unsigned hot_x, unsigned hot_y,
                          const CARD32 *argb, bool forced);
/* f7-family-radeon-r300 21.22, the configuration-dependent halves of the
 * ramdac record (ARGB cursors exist only with RENDER, cursor.h:58-60):
 * decide: xf86CursorSetCursor's test (ramdac/xf86Cursor.c:337-345, 1.7.7)
 * for the current cursor: 1 hardware, 0 software, -1 no memory.
 * argb: 1 when xf86SetCursor loads the current cursor with LoadCursorARGB
 * (xf86HWCurs.c:131-145), else 0; load: hide unless UPDATE_UNHIDDEN and
 * load it. */
int xddx_ramdac_decide(struct xddx_screen *, const struct xddx_ramdac *);
int xddx_ramdac_argb(struct xddx_screen *, const struct xddx_ramdac *, bool load);
#endif
