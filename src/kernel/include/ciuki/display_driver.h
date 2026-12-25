/* Universal synchronous display adapters. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DISPLAY_DRIVER_H
#define CIUKI_DISPLAY_DRIVER_H
#include <stddef.h>   /* fx-glacc: display_attempt_panic_parse */
#include <ciuki/accel.h>
#include <ciuki/abi.h>
#include <ciuki/display_kms.h>
#include <ciuki/registry.h>
#include <ciuki/ckm_export.h>   /* fx-kmod KM4: CKM_SCHEMA / CKM_COUNTED_BY (no-ops outside the export scan) */

struct biosvm_regs;
struct display_match { uint16_t vendor, device; uint8_t class_code, class_mask; };
/* fx-m64true: one natively set desktop mode (display_mode_provider
 * desktop_modes). fallback: the firmware (VBE) mode ID display.c sets when
 * the native set fails (16 bpp at the same size when the BIOS has one). */
#define DISPLAY_NATIVE_DESKTOP_MAX 16u
struct display_native_desktop {
    uint16_t id, width, height, bpp, pitch, fallback;
};
/* Kernel-only export, valid until provider end; no user ABI or RAM ownership.
 * A firmware banked lease reports geometry/VRAM bytes with physical=0 and
 * mapped=NULL. Copy through display_fullscreen_write; never borrow PTEs.
 * cache_flags contains PTE_PCD/PTE_PWT only, matching the retained alias. */
struct display_lfb {
    uint32_t physical, bytes, pitch;
    uint16_t width, height;
    uint8_t bpp;
    uint32_t cache_flags;
    volatile uint8_t *mapped;
};
/* display.c owns the transaction, without holding the presenter mutex.
 * supported/prepare are software preflight before grants/2D state change.
 * begin/write/end run with the mode lease pinned and the 2D engine stopped;
 * complete follows desktop commit/mediated recovery, before lease release.
 * begin may return -EOPNOTSUPP for an unqualified head before scanout
 * mutation. After successful end, the service may select firmware; other
 * entry failures retain the normal rollback policy. */
struct display_mode_provider {
    bool (*supported)(const struct fb_device *, uint16_t);
    int (*prepare)(const struct fb_device *, uint16_t);
    int (*begin)(uint16_t);
    int (*write)(uint32_t, const void *, uint32_t);
    int (*end)(void);
    void (*complete)(bool);
    int (*lfb)(struct display_lfb *);
    /* Optional Win32 present handoff, after begin: export verified packed
     * scanout, revoke temporary aliases and release all mode claims before
     * fbdev claims the layout. Retain the original desktop snapshot; end
     * reacquires mode resources to restore it, complete confirms recovery.
     * No callback may keep a framebuffer alias across this handoff. */
    int (*publish)(struct fb_device *);
    /* Actual component precision programmed and checked by begin for
     * indexed packed modes (6 or 8); unrelated to framebuffer bpp. */
    uint8_t indexed_dac_bits;
    /* Reprogram an existing lease without replacing its desktop snapshot.
     * For a published Win32 lease fbdev_change_begin has stopped the engine:
     * reacquire only the current stopped framebuffer, then publish again. */
    int (*set_mode)(uint16_t);
    /* Accept firmware-listed DOS packed tuples. The provider selects the
     * actual native/firmware path (DDX SwitchMode or KMS probed timings).
     * Legacy VGA modes still hand back to the firmware. */
    bool bios_modes;
    int (*set_timing)(uint16_t, const uint8_t crtc[59]);
    int (*vbe)(struct biosvm_regs *, void *, unsigned);
    /* fx-ddraw8b: optional 8-bpp Win32 present lease. lease_prepare replaces
     * prepare for an 8-bpp delegated lease (-EOPNOTSUPP: the video BIOS sets
     * it); its failures are qualified separately and never count against the
     * provider's 16/32-bpp path. lease_palette loads B,G,R,0 entries into
     * the DAC while the published lease holds the screen (no framebuffer
     * access, no safe point inside). */
    int (*lease_prepare)(const struct fb_device *, uint16_t);
    int (*lease_palette)(unsigned first, unsigned count, const uint8_t *bgr0);
    /* fx-gamesquit round 3, optional: the DAC precision (6 or 8) the
     * lease_palette loads use now, 0 when unknown; NULL: indexed_dac_bits.
     * The screen read-back expands the loaded values as the DAC shows them. */
    unsigned (*lease_dac_bits)(void);
    /* fx-d3dsav round 2, optional: load a 16/32-bpp present lease's device
     * gamma ramp (256 B,G,R,0 entries, 8-bit components) into the provider's
     * colormap while the published lease holds the screen, as the X server
     * does through LoadPalette for CMAP_PALETTED_TRUECOLOR screens.
     * -EOPNOTSUPP when the current lease's pixel path has no colormap. */
    int (*lease_gamma)(const uint8_t *bgr0);
    /* fx-wormsflick, optional: wait, with the driver's own retrace wait
     * (xf86-video-savage 2.3.9 savage_regs.h VerticalRetraceWait: CR17 bit
     * 7 shows the CRTC running, then input status 1 bit 3 out of and back
     * into retrace), until the CRTC that scans out the published 8-bpp
     * lease begins its next vertical retrace. Registers only, no framebuffer
     * access, bounded by the driver's loop counts. The display service then
     * loads the DAC (lease_palette) and copies the frame those entries
     * belong to, so both reach the screen in the same refresh. */
    int (*lease_vblank)(void);
    /* Retained native-console sleep, inside an admitted framebuffer change.
     * suspend drains/revokes all CPU/GL aliases and retains the device.
     * resume also handles an aborted preflight: returns a fresh publication
     * for fbdev_change_commit, never revives an old framebuffer grant. */
    int (*suspend)(void);
    int (*resume)(struct fb_device *);
    /* fx-modeset round 2, optional: display.c calls return_open(true) just
     * before the framebuffer stop of a native return (the transaction whose
     * next provider call is end) and return_open(false) once that end ran or
     * the transaction failed before it. Only while it is open may the
     * provider let its own accelerator's stop leave the register restore to
     * end. Never opened for a recovery ladder, a power stop, an accelerator
     * fault recovery or a diagnostic. */
    void (*return_open)(bool open);
    /* fx-m64true, optional (all three or none): desktop modes the driver
     * sets itself through its DDX's mode set (xf86-video-mach64 ATIModeSet,
     * panel expansion by ATIMach64Calculate) because the video BIOS lists
     * none at that depth, as the Windows 98 ATI driver offers True Color on
     * a Rage Mobility whose VBE BIOS has no 32 bpp mode. display.c lists
     * them beside the firmware inventory and routes their IDs here instead
     * of INT 10h 4F02h.
     * desktop_modes: read-only, no hardware access. Fills at most cap
     *   entries (IDs outside the VBE and KMS ranges, stable for the boot),
     *   omits a mode whose functional check failed this boot, and names in
     *   *preferred the default desktop mode for a user with no choice (a
     *   native or a firmware ID; 0: none).
     * desktop_set: inside an admitted change whose begin stopped the engine.
     *   0: the mode is programmed, its scanout read back and *out is the
     *   frame to commit (the engine's next start attaches to it). Error:
     *   LeaveVT gave the firmware's mode back (or none was set); the mode
     *   is struck for the boot when its check failed, and the caller takes
     *   the firmware path (fallback).
     * desktop_leave: inside an admitted change, before any video BIOS call
     *   (fx-q3vbe rule: a native set leaves the BIOS's view of the mode
     *   stale): LeaveVT restores the firmware mode the native set replaced.
     *   0 also when no native desktop is in force. */
    unsigned (*desktop_modes)(struct display_native_desktop *, unsigned cap, uint16_t *preferred);
    int (*desktop_set)(uint16_t id, struct fb_device *out);
    int (*desktop_leave)(void);
    /* fx-modeseam round 2, optional: may set_mode move the begun, published
     * Win32 lease to id in place? The same qualification supported() and
     * prepare()/lease_prepare() give id against desktop (the frame the
     * session began from), for a provider whose supported() refuses its own
     * begun session. Read-only, no hardware access, no state change. NULL:
     * display.c asks supported(desktop, id), which must then not depend on
     * the session. false: the service ends the session and the video BIOS
     * sets id (display.c switch_leave). */
    bool (*switch_supported)(const struct fb_device *desktop, uint16_t id);
};
struct display_selftest_result {
    unsigned tried, passed, skipped, timeouts, completed;
    int first, error;
    bool restored;
};
#define DISPLAY_ATTEMPT_FILES 3
/* The declaration grammar of attempt_files (fx-folderids): a leaf name with
 * at most one "%04x" (the PCI device id), no separator and no drive.
 * attempt.c places the leaf in the SETTINGS folder by its folder ID
 * (fx-q3cpu round 6; ciuki/folder_path.h); the registry matches leaves
 * (display_attempt_file). A driver that reads its own marker file names it
 * the same way (system_settings_path with its leaf), never by a literal. */
struct render3d_family;
/* fx-selftest2: see display_driver.evidence. cursor 1/0 or a negative errno;
 * stop_resets: bounded engine resets of a failed stop (error of the last);
 * recoveries: quarantine recoveries this boot. */
struct display_driver_evidence {
    int cursor;
    uint32_t stop_resets, recoveries;
    int stop_reset_error;
};
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.7 rule 1, KM10.7.1
 * "Convert"): a driver's background 3D qualification as the self-test reads
 * it. Every string is a bounded copy made by the provider inside the call
 * (display_report_text: the last kept character of a longer string is `~`),
 * so the reader never keeps a pointer into a module. present: the bound
 * adapter has a hardware 3D backend that can be qualified. */
#define DISPLAY_3D_REPORT_PHASES 16u
struct display_3d_report {
    bool present, scheduled, active, finished, qualified, fullsize, perspective, depth24, color565, lost;
    int error;
    char result[16], reason[32], marker[16];
    uint64_t elapsed_us, packets, triangles, copies;
    uint32_t heap_bytes, texture_bytes, required, free_vram, largest_vram, failed_phase;
    uint32_t expected, actual;  /* the failed phase's register/value or pixel */
    unsigned phase_count;
    struct { char name[24]; uint32_t us; int error; } phases[DISPLAY_3D_REPORT_PHASES];
};
/* The bounded copy of rule 1: dst[cap] always ends in NUL; NULL reads "". */
static inline void display_report_text(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    if (!cap) return;
    for (; src && src[i] && i + 1 < cap; i++) dst[i] = src[i];
    if (src && src[i] && i) dst[i - 1] = '~';
    dst[i] = 0;
}
/* fx-kmod KM3/KM4: the display class schema of a loadable module. The
 * provider's `ops` is a `struct display_driver` in the module's read-only run
 * (tables of code pointers stay const; KM9 step 11 walks every pointer
 * member of this record against the module's runs). */
struct CKM_SCHEMA(CKM_DISPLAY) display_driver {
    const char *id, *name;
    const struct display_match *matches CKM_COUNTED_BY(match_count);
    unsigned match_count, framebuffer_bar;
    /* Read-only, outside presenter: no resource claims, commands or file I/O.
     * probe nominates; eligible retains all driver qualification restrictions. */
    bool (*probe)(const struct pci_func *);
    bool (*eligible)(const struct fb_device *);
    /* Outside presenter. All activation pixel probes MUST use fbdev_accel_probe.
     * NULL means failure; fallback MUST retain an unsafe rejecting guard.
     * No other adapter is attempted after start. */
    const struct accel_ops *(*start)(const struct fb_device *, struct vfs *);
    /* Under presenter + drawing claim during a failed pixel probe, or outside
     * presenter immediately after failed start. Bounded idle proof only;
     * no VFS/ATA. The returned guard's cpu_ready is cached and nonwaiting. */
    const struct accel_ops *(*fallback)(void);
    /* Worker context outside presenter: VFS/ATA and deferred logging allowed.
     * Before DM8, attempt_retire clears only an owned runtime marker whose
     * healthy stop closed its consumer and released its claims. Never a lost or
     * cold retained attempt; return any persistence error to block restart.
     * fx-q3cpu round 8: a runtime marker that is not a declared attempt file
     * and has its own fallback (Savage's shadow=1 status area) may return 0
     * on a failed clear: its next BEGIN reads the leftover as that fallback. */
    int (*attempt_retire)(struct vfs *);
    /* fx-q3cpu round 8, optional: the power settle (core/power.c), VFS I/O
     * in the power task, no presenter. shutdown: before the first flush,
     * once the attempts in progress ended, end the runtime attempts the
     * driver keeps while its engine runs (no quarantine since their BEGIN:
     * the programs have ended; a quarantine keeps them). !shutdown: a
     * refused shutdown reopened BEGIN; begin again what the settle ended
     * while the feature still runs. 0, or -EBUSY to be called again. */
    int (*attempt_settle)(struct vfs *, bool shutdown);
    int (*attempt_begin)(struct vfs *);
    int (*attempt_end)(struct vfs *);
    int (*attempt_failed)(struct vfs *);
    void (*record)(void);
    /* Notification only, outside presenter, after a completed desktop frame. */
    void (*desktop_presented)(uint32_t generation);
    /* Presenter held: no VFS/ATA, summary/snapshot are cached, nonwaiting.
     * quarantine disables submissions and offscreen spans; never proves idle.
     * ops->stop is the sole stop authority; retain ops if it fails. */
    void (*quarantine)(const char *);
    /* Cached, nonwaiting summary also admits the UP inventory reader. */
    bool (*summary)(bool *, bool *, const char **);
    void (*snapshot)(struct ciuki_accel_info *);
    /* Provider binding is independent of 2D policy/activation. Immutable
     * provider pointers are pinned by display.c for the whole transaction. */
    const struct display_mode_provider *modes;
    bool (*mode_adapter)(const struct pci_func *);
    /* Diagnostic worker, outside presenter. Own marker and disjoint target;
     * bounded deadline, driver preserves same-boot quarantine/retained marker. */
    int (*check_begin)(struct vfs *, bool *);
    int (*selftest)(uint64_t, void (*)(void *, const char *), void *, struct display_selftest_result *);
    /* Fresh H-page activation only, presenter + exclusive drawing held.
     * Evidence comes from driver register checks, not LFB comparisons.
     * Leaves the cursor hidden, including failure/cancellation cleanup. */
    int (*cursor_test)(const struct accel_ops *, uint64_t, bool (*)(void *), void *);
    /* Optional read-only per-device BAR selection. The registry still proves
     * the full active framebuffer lease and extent; this hook grants nothing. */
    unsigned (*framebuffer_bar_for)(const struct pci_func *);
    /* Declarative (DM8): every durable attempt file the driver itself reads
     * at attempt_begin, besides the registry keyed marker, declared as a leaf
     * of the SETTINGS folder (see above); one "%04x" expands to the PCI device id.
     * The driver keeps its own I/O. The registry only stats these for its
     * retained-attempt status and truncates them for an explicit retry. */
    const char *attempt_files[DISPLAY_ATTEMPT_FILES];
    /* Bits in attempt_files that guard only 3D. They remain durable, but
     * do not block 2D after fbdev's successful same-boot owner recovery.
     * The keyed 2D marker can never be exempted. */
    uint32_t attempt_3d_mask;
    /* Immutable kernel-only 3D nomination. NULL means software-only.
     * Potential features never authorize hardware without boot qualification. */
    const struct render3d_family *render3d;
    /* fx-accellost, optional, presenter held, cached state only. recoverable:
     * may the quarantined accelerator be stopped and started again (trigger
     * is a static label)? *why names a refusal, NULL when there is nothing to
     * recover. recover runs after its successful stop: it clears the driver's
     * quarantine latch for one new production activation (marker, start,
     * self-test); 0 or a refusal with *why. */
    bool (*recoverable)(const char *trigger, const char **why);
    int (*recover)(const char **why);
    /* fx-selftest2, optional, presenter held, bounded: the driver's own
     * evidence for the self-test. With read_cursor it reads back the
     * hardware cursor enable through its existing register accessor (the
     * bit its cursor_show writes and verifies); otherwise, or when it cannot
     * read now, cursor is a negative errno. No new register programming. */
    void (*evidence)(struct display_driver_evidence *, bool read_cursor);
    /* Resource-owner names this driver's claims use when they differ from
     * id (older aliases), for fbdev's leaked-claim report after a failed
     * start (fx-regrelease); NULL means id. Chip names stay in the driver. */
    const char *claim_prefix, *claim_alias;
    /* Qualified display recovery only, presenter held with submissions and
     * native owners excluded. reset_access names the stopped CPU VGA lease
     * successor. reset must reset/verify every writer, release its leases,
     * and leave firmware mode programming safe; never grants CPU safety on
     * failure. No VFS, firmware calls or presenter acquisition inside reset. */
    const char *reset_access;
    int (*display_reset)(const struct fb_device *);
    /* Stopped/revoked framebuffer transaction, outside presenter. */
    int (*dpms)(const struct fb_device *, unsigned mode);
    int (*power)(const struct fb_device *, bool resume);
    /* Optional, self-test worker context only: the driver's own hardware 3D
     * qualification probe for the device it owns. Returns -ENOSYS when the
     * driver has no probe for this device (the generic render3d report is
     * used instead), otherwise 0 or a negative errno of the probe. */
    int (*qualify_3d)(const struct pci_func *, const struct fb_device *);
    /* fx-tdfxall, optional, read-only like probe: is f (a non-zero function
     * of master's bus/device) a subordinate die of the adapter whose
     * function 0 is master (a Voodoo5's slave VSA-100), so that selection
     * counts one display, not two? Grants nothing: probe still decides. */
    bool (*companion)(const struct pci_func *master, const struct pci_func *f);
    /* fx-kmod K2 (KM10.7.1 "Convert"; the schema root's layout version
     * covers provider operations), optional, outside presenter, cached state
     * only, no wait and no file I/O: the driver's background 3D
     * qualification, written as copies into *out (zeroed by the caller).
     * An unlocked reader (the self-test) calls it between
     * display_driver_enter and display_driver_leave; NULL means the adapter
     * has no qualified-3D owner to report. */
    void (*qualification_report)(struct display_3d_report *out);
    /* K2: after the class drains entries, stops the engines and detaches
     * render3d/X clients, before it clears provider slots. Worker context,
     * outside presenter: bounded deferred session persistence is allowed,
     * never new hardware work. A nonzero answer retains the binding in quarantine:
     * private backing or a durable boot refusal must survive module exit. */
    int (*unbind_ready)(void);
};
#define DISPLAY_CHECK_CURSOR (1u << 4)
/* Selection is read-only, before any activation. Ambiguous PCI ownership
 * chooses software. Tables may be supplied by integrated host fixtures. */
CKM_EXPORT const struct display_driver *display_driver_select(const struct fb_device *,
    const struct display_driver *const *, unsigned, const struct pci_func **);
const struct display_driver *display_driver_bind(const struct fb_device *);
CKM_EXPORT const struct display_driver *display_driver_bound(void);
CKM_EXPORT const struct pci_func *display_driver_owner(void);
const struct display_mode_provider *display_driver_modes(const struct fb_device *);
/* The driver that sets this adapter's modes: a family driver's id when its
 * native mode provider is admitted, DISPLAY_DRIVER_GENERIC_ID for every
 * other adapter (the ported X.Org VESA driver), NULL when a native-managed
 * adapter's ownership is unproved (fails closed, as display_driver_mode_bind). */
#define DISPLAY_DRIVER_GENERIC_ID "vesa"
#define DISPLAY_DRIVER_GENERIC_NAME "VESA BIOS Extensions"
const char *display_driver_mode_owner(const struct fb_device *);
/* No provider: success with NULL. A native-managed adapter with unproved
 * ownership fails closed, rather than selecting firmware implicitly. */
int display_driver_mode_bind(const struct fb_device *, const struct display_mode_provider **);
CKM_EXPORT bool display_accel_disabled(const char **reason);
/* fx-gpunv review r1 finding 1 (one rule for every family's integrated
 * frame buffer, drivers/video/linuxdrm/stolen_kernel.c): 0 when the system
 * RAM range [base, base + bytes) is the device's stolen memory (the boot
 * E820 top-of-memory rule of linuxdrm/stolen_rule.h, every managed page
 * reserved in the PMM, no cached kernel alias, no assigned PCI memory BAR)
 * and is claimed in the resource registry for the boot ("stolen-memory";
 * a reload of the same range reuses the claim). *reason names the class
 * (e820_reserved, top_of_memory, reserved_to_top) or the first failed rule;
 * -EACCES or -EBUSY refuse. Never called with interrupts off. */
CKM_EXPORT int display_stolen_memory(uint64_t base, uint64_t bytes, const char **reason);
void display_driver_software(const char *reason);
void display_driver_record(void);
void display_driver_desktop_presented(uint32_t generation);
/* Refresh only under presenter, after deferred initialization completes.
 * info reads this cache and never calls a driver snapshot without its lock. */
bool display_driver_refresh(void);
void display_driver_info(struct ciuki_display_engine_info *);
void display_driver_count(unsigned operation, bool native);
void display_driver_command_count(unsigned opcode, bool native);
void display_driver_command_counters(struct ciuki_command_info *);
bool display_driver_summary(bool *, bool *, const char **);
/* Durable keyed storage, worker context only (no presenter/device-work lock).
 * id is 1..15 lowercase ASCII letters/digits/underscore/hyphen; PCI identity
 * is copied by the adapter at BEGIN and pinned through END/failure. BEGIN
 * sets previous for any nonempty record, including a migrated legacy one.
 * legacy_leaf is private adapter data (a leaf of the SETTINGS folder), NULL
 * for new drivers. Migration copies
 * and commits the old bytes before truncating the legacy file. Errors never
 * authorize hardware. clear/diagnostic require a successful fresh BEGIN;
 * adapters must never clear or annotate a retained diagnostic attempt. */
CKM_EXPORT int display_attempt_marker(struct vfs *, const char *id, uint16_t vendor,
    uint16_t device, const char *legacy_leaf, bool clear, bool *previous,
    const char *diagnostic);
/* fx-kmod K2 (KM8, KM11): the display marker worker holds the keyed marker
 * of a stub open across the module's load. on: the next BEGIN of exactly
 * this key, while the marker is still the one this boot began, is the
 * loaded driver's own fresh BEGIN (previous=false, nothing written); one
 * BEGIN only. off: the worker's attempt ended, the offer with it. Worker
 * context, like display_attempt_marker. */
void display_attempt_adopt(const char *id, uint16_t vendor, uint16_t device, bool on);
/* Registry status before every activation attempt (DM8), worker context only.
 * The attempt files of a bound driver are its keyed marker plus its declared
 * attempt_files. A user retry request (DISPLAY_RETRY_LEAF, exactly
 * "driver=<id>\npci=<vvvv>:<dddd>\n", lowercase hex) keyed to this driver
 * and PCI function first truncates every nonempty attempt file, then is
 * consumed; a request for another key is consumed without clearing anything.
 * *retained then reports any nonempty attempt file. recovered_2d is granted
 * only by successful bounded owner recovery this boot: declared 3D files
 * are then preserved without blocking 2D. Errors fail closed. */
#define DISPLAY_ATTEMPT_RETAINED "attempt_retained"
/* fx-q3cpu round 6: the retry request's leaf in the SETTINGS folder
 * (attempt.c resolves the folder by its ID; SYSVC_ACCEL_RETRY writes it). */
#define DISPLAY_RETRY_LEAF "accel-retry.cfg"
int display_attempt_prepare(struct vfs *, const struct display_driver *,
    const struct pci_func *, bool recovered_2d, bool *retained);
/* ---- fx-kmod K1 (docs/design/kernel-modules.md KM8, KM10.3, KM10.6) ----
 * The video registry's table holds built-in drivers and stubs. A stub is a
 * declarative display_driver built from the kernel's manifest (id, name, PCI
 * ids, framebuffer BAR, attempt files); it has no callbacks, so it is
 * matched, admitted and nominated from built-in data alone. Module code runs
 * only after the display marker worker began the keyed attempt. */
bool display_driver_is_stub(const struct display_driver *);
/* The stub's manifest provider index (kmod_bind's argument), or -1. */
int display_driver_stub_provider(const struct display_driver *);
/* A bound module's provider replaces its stub in `bound` and in the table;
 * `binding` is the handle kmod_bind returned (it stays the registry's until
 * display_driver_unbind). 0, or -EINVAL when `stub` is not a stub. */
struct display_binding_ref { uint32_t index, generation; };
int display_driver_commit(const struct display_driver *stub, const struct display_driver *real,
    struct display_binding_ref binding);
/* `provider` refused its load or its probe: selection runs again without it
 * until display_driver_rebind_policy() (a later Enable or driver override). */
void display_driver_stub_exclude(const struct display_driver *stub);
void display_driver_exclusions_clear(void);
/* The binding of the bound module provider, false for a built-in driver. */
bool display_driver_binding(struct display_binding_ref *out);
/* KM10.3: an unlocked caller of provider code (no presenter) enters the
 * binding first and leaves it afterwards. A built-in driver, or none: true
 * with *token zeroed and nothing counted. A module binding that is stopping
 * refuses; the caller then gives its built-in answer. Never waits. */
CKM_EXPORT bool display_driver_enter(struct display_binding_ref *token);
CKM_EXPORT void display_driver_leave(const struct display_binding_ref *token);
/* KM10.6 step 9 (registry part): the bound module is gone. `bound`, `owner`,
 * the table slot, the record cache (rule 3) and the cached snapshot are
 * cleared and the software reason becomes `module_unloaded`. */
void display_driver_unbind(void);
/* KM10.7 rule 2: registry slots (bound, table, cache) that point into
 * [lo, hi). */
unsigned display_driver_slot_references(uint32_t lo, uint32_t hi);
/* KM9 step 15.1: the module's companion() on every display function of the
 * device's slot against the manifest's records of `provider` (the display
 * class's `verify`). 0, or -1: refuse the load with meta field=companion. */
struct kmod_device;
int display_driver_verify_companion(uint32_t provider, const void *ops, const struct kmod_device *dev);
/* KM9 step 15.1 (fx-xddxinteg round 4): the module's framebuffer BAR for the
 * bound function (framebuffer_bar_for, else framebuffer_bar) against the
 * manifest record of `provider` the stub owned it through (a display PCI
 * record's own CKM_FB_BAR, else the provider's). 0, or -1: refuse the load
 * with meta field=framebuffer_bar. */
int display_driver_verify_bar(uint32_t provider, const void *ops, const struct kmod_device *dev);
/* The built-in copies of the bound driver's strings (KM10.7 rule 1). */
const char *display_driver_bound_id(void);
/* fx-kmod KM10.6 (core/display.c): the display hand-back of a module
 * binding, one transaction in three calls the display class makes in order.
 * query: NULL, or the static refusal label (busy_fullscreen, busy_3d is
 * fbdev's, busy_change, busy_selftest). admit: the recovery admission up to
 * and including the accelerator's stop; 0 (admitted, `changing` held), 1
 * (past a settled non-transient failure: run's reset ladder continues) or
 * -errno for a transient refusal that left nothing changed and recorded no
 * recovery state. run: the ladder from the point of no return, result of
 * the four outcomes; the display stays admitted (switching and change held)
 * until end. end: change end, `changed()`. */
struct display_handback {
    int result;                 /* 0, or the final -errno when state is BLOCKED */
    unsigned state;             /* CIUKI_DISPLAY_RECOVERY_NORMAL/SAFE/TEXT/BLOCKED */
    unsigned mode;              /* the mode shown afterwards (3 in text) */
};
const char *display_handback_query(void);
int display_handback_admit(void);
void display_handback_run(struct display_handback *out);
void display_handback_end(void);
/* KM10.7 rule 2 for display.c's slots (fullscreen/present providers). */
unsigned display_slot_references(uint32_t lo, uint32_t hi);
/* Clears every display.c slot that can name the module (KM10.6 step 9). */
void display_unbind_clear(void);
/* fx-glacc (Windows 98 Automatic Skip Driver for DM8, attempt.c): at the first
 * activation of a boot, a blocking attempt file that a previous boot left
 * nonempty counts as one failed attempt of the key and is re-armed; the
 * second consecutive one keeps the driver off (attempt_retained) until a
 * user retry. Once in a row, a leftover whose previous boot ended in a panic
 * on another task's stack than the attempt worker's is cleared without a
 * count. The key's record is accel-<id>-<vvvv>-<dddd>-asd.cfg in the
 * SETTINGS folder ("failures=NN\nexempt=N\nboot=NNNNNNNNNN\nphase=N\n",
 * phase 0 held, 1 counted, 2 armed, 3 activated: fx-glacc round 2), sealed
 * like every accel*.cfg; a user retry clears it. It is the display class's
 * only ASD count (bootstat.h BOOTSTAT_KEYED_CLASSES). The worker below runs
 * every 2D activation step (drivers/fbdev.c). */
#define DISPLAY_ATTEMPT_WORKER "display-marker"
#define DISPLAY_ATTEMPT_RECORD_SUFFIX "-asd.cfg"
/* The previous boot's last panic, from a black-box replay (core/output.c
 * fx-hlpanic records): found when the replay's last record is the PANIC;
 * context when its group=context record precedes it; worker when that
 * task is `worker` (or the boot stack); interrupt when IF was clear with no
 * irq_save section open (an interrupt handler may run on any task's stack). */
struct display_attempt_panic {
    bool found, context, worker, interrupt;
    char task[24];
};
void display_attempt_panic_parse(const char *replay, size_t n, const char *worker,
    struct display_attempt_panic *);
#endif
