# Compilation adaptations

`upstream/` is the complete unmodified 2.3.9 release. `ciuki/generate.py`
checks its SHA-256 inventory and renders the compilation view. The following
is the full patch list; none is an unrecorded edit to the vendor tree.

1. **Translation unit and server registration.** Compile complete named
   hardware routines from driver, accel, VBE, streams, cursor, XAA, EXA and
   DRI sources with internal linkage and original `#line` locations. Include
   the original register/BCI/streams/VBE definitions and PCI table. Extract
   the original PreInit framebuffer layout and output-detection blocks into
   callable functions. CiukiOS owns screen/visual/window registration; the
   port executes the hardware parts of PreInit/ScreenInit instead of an X
   module loader. No hardware routine is replaced by a successful empty stub.
2. **Common server vocabulary and fixed-width hardware records.** Use the
   canonical shared `xddx/include/xserver.h` and `struct xddx_services` from
   the VESA lane, extended in the shared layer. The private Savage header
   holds its upstream context, callback plumbing and included state only.
   Change BMPDESC Offset/LoPart/HiPart to CARD32 for LP64 host testing; their
   production i686 size is unchanged. X records remain private kernel types.
3. **Integer clocks and monitor services.** Replace SavageCalcClock's floating
   arithmetic with `clock.inc`, preserving search order, VCO bounds, rounding
   and encodings. Keep the original float routine in the test reference.
   Change exact factors 2.0 in SavageGetRefresh to integer 2. Panel CVT,
   EDID and LCDClock bookkeeping uses the shared checked timing/frequency
   services; all hardware probes and saved panel registers remain original.
   The kernel never enables an FPU for this port.
4. **Per-context BIOS catalogue.** Keep the original SavageGetBIOSModes loop
   and selection logic; replace reallocating refresh arrays with bounded
   per-context arrays (64 modes per depth, 16 rates per mode). Reject overflow
   and stop after a service error. Re-enumerate on bpp changes. Replace
   SavageSetVESAMode's function-static output-save counter with per-context
   state, so one adapter/session does not suppress another's snapshot.
5. **Transport and errors.** Every MMIO access retains its original width and
   order. BCI_SEND and EXA aperture copies issue ordered DWORD callbacks;
   cursor framebuffer memcpy uses a bounded framebuffer-write service.
   Map/unmap borrow existing owners. VGA, BIOS, delays and mappings return
   errors through a first-error latch, suppressing later hardware access in
   that operation. Snapshot validity is set only after all save services
   succeed. An outstanding failed unmap remains in a release ledger.
   The latch takes BIOS *transport* errors only (a refused, faulted or
   timed-out firmware call). A VBE status other than 004Fh is returned to the
   caller as `xf86ExecX86int10` does in xorg-server 1.7.7: SavageGetBIOSModes,
   SavageGetDevice and SavageSetVESAMode read or ignore it as upstream does,
   and VBESetVBEMode keeps its own 4F02h status check (upstream returns
   FALSE and SavageSetVESAMode only logs it; the port latches it, so a mode
   the BIOS refused is never published as set) (fx-q3lease: a panel
   BIOS that answers 014Fh for listed modes it does not drive faulted every
   ScreenInit when the status was latched as an error).
   The firmware broker runs a data call (4F01h) on its own real-mode scratch
   and returns DI=0800h; the port's `xf86ExecX86int10` restores the caller's
   ES:DI afterwards, which is what the BIOS (it changes only AX) leaves under
   xorg-server's int10. SavageGetBIOSModes issues its 4F14h/0201h refresh
   query without clearing those registers (fx-q3native). No upstream source
   line changes.
6. **Wait and reset bounds.** Preserve original wait return values/iteration
   limits and stop on a latched service error. Exhaustion latches timeout.
   SavageGEReset's original up-to-nine attempts must report success before
   continuing. No handwritten CR66/CR3F reset or alternate readiness recipe
   is added. Bound each cursor horizontal-sync edge to 65,536 reads while
   retaining its two-edge sequence. Existing owner 3D deadlines remain
   independent transport/security budgets.
7. **Defined integer bitfields.** Cast width, Bpl, ScissB and bci_enable
   shifts by 16, and DRI surface selectors shifted by 30, to CARD32. This
   removes signed-shift UB without changing register bit patterns. Validate
   expansion-factor lookup indexes and nonzero factors before division.
8. **Primitive marshaling.** CiukiOS calls the original XAA full-plane
   solid/invert, keyed copy, pattern and monochrome expansion, and EXA
   copy/upload routines. Align and zero-pad upload/mono rows in context
   storage; never overread the final caller row. ROP helpers reject unsupported
   partial masks. Convert the CiukiOS 32×32 record deterministically to the
   upstream 64×64 AND/XOR cursor format. Palette wrappers use original loaders
   and retain their port sequence; errors terminate palette iteration.
9. **DRI1 and security.** Shared screen/init/finish/resume/close hooks map to
   the existing authenticated Mesa 7.11.2/Linux DRM instance. Its PIO stream,
   per-job state save/restore, heap extents and generation checks remain the
   authority; no X client gets raw mappings or AGP controls. Original
   SAVAGEDRISetupTiledSurfaceRegs and SAVAGEDRIResume are retained, with their
   DRI/SAREA records supplied by the port and raw AGP mode renegotiation
   removed. Production PIO resume invalidates/synchronizes its own context
   and programs validated surfaces per job, instead of exposing X DRI maps.
10. **Server policy and options.** Keep upstream UseBIOS default/catalogue
    policy and SuperSavage tiling default. The linear fbdev owner selects
    DisableTile and the qualified PIO owner selects DisableCOB on modern
    chips; early/2000 mandatory COB layouts are original. Options needed by
    the display API use common bool/int/frequency services, including
    LCDClock's Hz/kHz/MHz syntax and cursor precedence. ShadowFB disables
    acceleration. Explicit X-only rotation/overlay/AGP/shadow-status requests
    fail because those server facilities are not a CiukiOS API. The entire
    sources remain vendored. No new public multi-monitor/XVideo/AGP ABI is
    invented. Linked heads, streams and DuoView hardware paths are compiled
    and tested. The obsolete #if 0 cursor-expansion policy remains disabled.
11. **Diagnostics.** Compile out X server module/verbosity formatting (some
    arguments are floating point). The runtime owner logs phase, error,
    timing, lease and quarantine evidence. Discarding verbose text does not
    suppress service errors. Host tests suppress upstream unused-parameter,
    unused-function and sign warnings locally; production flags stay intact.

12. **EXA registration (fx-deskaccel, 2026-11-18).** The view also compiles
    SavageEXAInit, SavageEXASync, SavagePrepareSolid, SavageSolid,
    SavageDoneSolid and SavageDoneCopy unchanged. `exaDriverAlloc` returns the
    record kept in the port context; `exaDriverInit` applies the acceptance
    checks of xorg-server 1.7.7 `exa/exa.c` (EXA 2.x, non-NULL memory base,
    offscreen base inside memory, the Solid/Copy hooks and WaitMarker) and
    marks it live. `savage_ddx_exa_init` sets `useEXA` and `EXAendfb` (the
    end of the owner's usable framebuffer, the role of SavageInitAccel's EXA
    branch) and runs SavageEXAInit after attach; fill, copy, upload and sync
    then call the registered hooks (PrepareSolid/Solid/DoneSolid,
    PrepareCopy/Copy/DoneCopy, UploadToScreen, WaitMarker). SavagePrepareSolid
    returns FALSE at 32 bpp upstream ("HW seems to ignore alpha"); X then
    fills with fb, the port with the same driver's XAA solid fill (no new
    register sequence). SavageDownloadFromScreen is not compiled: upstream
    leaves it unregistered (`#if 0`) and it dereferences `FBBase`, an
    address token in this port. `savage_ddx_wait_vblank` expands the
    upstream `VerticalRetraceWait()` macro of `savage_regs.h` (CR17 bit 7,
    then input status 1 bit 3 out of and into retrace, 0x10000 reads each)
    for the kernel's `CIUKI_ACCEL_VBLANK` request; no register is added.
    `savage_ddx_wait_retrace` (fx-wormsflick round 2, 2026-11-24) makes the
    same reads in the same order and keeps what the macro discards: 0 only
    when a read with bit 3 clear is followed by one with it set (a retrace
    start observed), `SAVAGE_DDX_RETRACE_OFF` (-19) when CR17 bit 7 is clear
    and upstream skips both loops, `SAVAGE_DDX_RETRACE_TIMEOUT` (-62) when a
    loop runs out of its 0x10000 reads; neither faults the DDX. The kernel's
    8-bpp lease palette path uses it (platform.c `savage_display_lease_vblank`);
    the `CIUKI_ACCEL_VBLANK` contract keeps the unchecked macro.
13. **XAA scanline colour expansion (fx-deskaccel round 5, 2026-11-19).** The
    view also compiles `savage_xaa.c` SavageHelpPatternROP,
    SavageSetupForCPUToScreenColorExpandFill (590),
    SavageSubsequentScanlineCPUToScreenColorExpandFill (624) and
    SavageSubsequentColorExpandScanline (661), unchanged: the routines
    SavageXAAInit registers as ScanlineCPUToScreenColorExpandFill (293-312:
    NO_PLANEMASK, CPU_TRANSFER_PAD_DWORD, SCANLINE_PAD_DWORD,
    BIT_ORDER_IN_BYTE_MSBFIRST, LEFT_EDGE_CLIPPING, ROP_NEEDS_SOURCE;
    ColorExpandBase = BciMem). `savage_ddx_color_expand` drives them as
    xorg-server 1.7.7's `hw/xfree86/xaa/xaaBitmap.c` XAAWriteBitmapScanlineColorExpand
    (380-470: the shifted path 419-433, `x -= skipleft` 439, `dwords` 445, the
    per-scanline loop 455-462; release SHA-256 `54c4d32b…26ff`)
    does: with LEFT_EDGE_CLIPPING a row starts skipleft pixels early and
    CLIP_LR discards them; when skipleft exceeds x (no
    LEFT_EDGE_CLIPPING_NEGATIVE_X) the bits are shifted in software and
    skipleft is 0; each DWORD-padded scanline is written to the BCI window
    through `port_bci_bulk`, then SubsequentColorExpandScanline. The kernel
    owner executes `CIUKI_CMD_MONO` batch records with it (MSB-first bits,
    the same order the flags declare). No register sequence is added.
14. **Status shadow for the 2D waits (fx-q3cpu round 7, 2026-11-22).** The
    view also compiles `SavageInitShadowStatus` (`savage_driver.c` 3192-3219)
    unchanged. `ConfigShadowStatus` comes from the kernel's
    `display3d.cfg shadow=1` switch (X.Org's `Option "ShadowStatus" "on"`,
    1363-1371), not from the option table: an X option request for
    `ShadowStatus` still fails (item 10). The port calls
    `SavageInitShadowStatus` where `SavageScreenInit` does (3256-3257: before
    the mode program, `ShadowCounter` 0), then the DRI page if the owner has
    one (`SAVAGEDRIScreenInit`, `savage_dri.c` 658-686). When the page goes
    away it runs X's sequence (`savage_dri.c` 1317-1319, then
    `savage_driver.c` 3483-3486/3985-3988). `ShadowVirtual` is an address
    token in this port, as `FBBase` is. `generate.py` therefore routes the
    status-word reads of `ShadowWait` and `ShadowWaitQueue` (the only
    `ShadowVirtual[...]` reads, 446 and 470) through `port_shadow_word`, a
    checked service read with a first-error latch (item 5) and the owner's
    wait bound (item 6). Generation fails if a read is left unrouted. The
    hooks `SavageInitShadowStatus` installs stay unused until the owner hands
    the waits over for one drawing entry (`savage_ddx_shadow_waits`). Each
    hand-over sets `NoPCIRetry` as upstream's default (1212) and
    `ShadowCounter` to the owner's last event tag, as `SAVAGEWakeupHandler`
    fetches the counter shared with the DRM (`savage_dri.c` 279-289). Each
    hand-back returns the counter as `SAVAGEBlockHandler` stores it (305-318).
    Between entries the waits are `SavageInitStatus`'s register waits with
    `ShadowVirtual` NULL and the port's `NoPCIRetry` unset. No register
    sequence is added: `MM48C0C`/`MM48C18` are written only by the original
    `SavageInitialize2DEngine`.
    Round 8 (2026-11-22). The attach now runs with `ConfigShadowStatus` off.
    The owner sets it once the 2D attempt has ended, under the area's own
    durable attempt, through X's sequence for a setting changed after
    ScreenInit (`SavageInitShadowStatus`, `SavageInitialize2DEngine`,
    `SavageSetGBD`: `savage_driver.c` 3483-3486, `ddx.c`
    `savage_ddx_shadow_config`). Restarts within that activation program it
    at the attach as before. The waits are also handed over with `auto`
    while the DRI page is on, as `SavageScreenInit` hooks them when DRI
    enabled `ShadowStatus` without the option (3302-3307). The view and
    `ddx.c` are unchanged.

All other adaptations are platform glue: checked registry/VMM aliases,
standard VGA/font lifetime, the borrowed canonical biosvm service, options,
monitor timing input, screen lifecycle and the existing Mesa/DRM ownership
objects. See `docs/design/savage-ddx-port.md` for the entry-point mapping.
