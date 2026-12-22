# xorg-server 1.7.7 files vendored for the DDX ports: changes to upstream

## 2026-12-21 — fx-chromerec shared native DRI1 VT lifetime

No pristine upstream file or generated upstream function changes. The common
native server adds optional dri1_vt prepare/commit/abort events around the
original driver LeaveVT/EnterVT callbacks, following the retained 1.7.7 DRI
lock/block/wakeup lifetime. Client admission closes before device callbacks
and reopens only after mode/video/BO restoration and shared postconditions.
The provider owns file/SAREA/BO retention and positive progress-detach proof;
these events grant no VGA or framebuffer authority.

A screen with a retained transition cannot close or change its layout. A
pre-callback refusal can abort; an actual failed hardware callback keeps its
snapshot and exclusion. Return/commit failure remains latched across generic
fault clearing, so a partially restored ACTIVE state never reports a
successful retry. Missing callbacks leave other families' established paths
unchanged. UPSTREAM's dated section pins the original DRI source and records
this platform adaptation. Common lifecycle fixtures and the real VIA/Mesa/
WGL composition test it; this is not complete live-context DOS handback.

Native request resume refuses a retained VT before attempting its hardware
lock. Shared XvMC transition preflight rejects active resource visits and
commits, without rejecting their idle live children. The surrounding native
fbdev owner entry preserves the suspended driver's `EAGAIN` after a sleeping
presenter acquisition and unwinds the drawing pin; it grants no CPU/device
access on refusal. These are native lifetime/error boundaries, with no
change to an original X.Org function or device sequence.

## OpenChrome operational dependency audit

The native server selects the whole `xf86PrepareOutputs`, `xf86PrepareCrtcs`
and `xf86SetDesiredModes` functions from the already pinned 1.7.7
`hw/xfree86/modes/xf86Crtc.c`. C6–C8 describe the checked view adaptations.
The old desired-mode placeholder lost per-CRTC modes and origins on EnterVT.
The native transform bridge deep-copies through the pinned `RRTransformCopy`
and retains the old allocation until the checked mode transaction succeeds.

The whole pinned `hw/xfree86/i2c/xf86i2c.c` remains the protocol provider.
I7 adds platform-fault and 3D-borrow refusal around its original pin/byte
transactions, including custom OpenChrome GPIO callbacks; I8 requires a
default delay provider before registration. No register or wire protocol
algorithm is replaced. `tests/host/openchrome_i2c_test.c` exercises the
release's real DDX callbacks and `xddx_desired_modes_test.c` exercises the
shared restore path. These changes do not admit the OpenChrome owner.

## MGA continuation on the unified server

No pristine server file changes. The one native vocabulary adds
`PictTransformPtr` and filter indices `PictFilterNearest=0`,
`PictFilterBilinear=1` from 1.7.7 `render/picturestr.h` (57, 200-201).
`xddx/xserver.c` registers the already built EXA service through
`xf86LoadSubModule` as well as `LoadSubModule`. `xddx/exa.c` adds resident,
locked-only `exaOffscreenAlloc`/`exaOffscreenFree` over the driver's byte
interval, matching the allocation/alignment, explicit free and teardown-save
contracts of `exa/exa_offscreen.c`; unavailable space or unlocked/migratable
pixmaps return NULL. No eviction/migration/Render implementation is claimed.
The original declarations/records remain in pristine `include/exa.h`.
The MGA and common EXA tests cover non-power-of-two alignment, reuse, bounds,
OOM, callback ordering and cleanup. Server code remains linked once.

Round 6 adds no pristine changes: the native XAA scanline dispatcher sends
device buffers through checked dword MMIO writes in both single- and multi-
aperture profiles; RAM scratch remains ordinary memory. The native
`XAAMoveDWORDS` uses that same service for the original MGA driver's
indirect uploads. FIFO and blit splitting stay in the driver. The board
model verifies bit order, clipping, partial-byte/stride padding, rebinds and
direct/indirect/split transfers; EXA keeps explicit unsupported responses.

## Native multi-aperture and NV03 additions

The pristine inventory additionally imports `hw/xfree86/i2c/xf86i2c.c` and
`hw/xfree86/fbdevhw/fbdevhw.h` from the same pinned archive. The latter is
interface vocabulary only: Linux fbdev entry points return refusal.
fx-ddxriva's `xddx/i2c_generate.py` generated two native views under
`xddx/ciuki/gen/` (described below as the lane wrote them). fx-xddxinteg
folded both into the single shared views: the vgaHW fixes are patches N4/N5
of `third_party/xorg-server-headers/ciuki/gen/vgaHW.c` (with fx-ddxtrident's
N1), the delay is fx-ddxi740's I2 of `xddx/gen/xf86i2c.c.inc`, bus teardown
is `xddx_i2c_forget`, and NV03 enables the shared I2C/DDC modules with
`xddx_driver_i2c`/`xddx_driver_ddc` instead of `XDDX_REAL_I2C`; the script,
its views and `xddx/unsupported.c` (whose fbdev refusals are in `crtc.c`) are
removed.

- `xf86i2c.c`: unused `validate.h`/`resource.h` includes are comments; the
  default time-spinning `I2CUDelay` body calls the bounded platform delay;
  `xddx_i2c_reset` clears the module's bus list at server teardown or a failed
  PreInit. The complete upstream I2C master and administration code remains.
  Only a port selecting `XDDX_REAL_I2C` links it; existing profiles retain
  their absent-I2C behavior and register sequences.
- `vgaHW.c`: `vgaHWGetHWRec` refuses a NULL private allocation; on register
  allocation failure it frees both partial register sets and clears the
  private pointer. `vgaHWCopyReg` clears the destination after a failed
  allocation instead of retaining aliases of the source arrays. These are
  recoverable failures where upstream assumes non-failing X allocations.
  All native ports share this view; successful register sequences are
  unchanged. The remaining VGA module is byte-for-byte upstream.

The shared native server adds optional physical-address MMIO callbacks and
a bounded ledger for multiple overlapping PCI maps, retaining every map's
physical origin. Width, overflow and PCI extent checks precede access. A
fault suppresses further writes; checked mappings survive a failed hardware
start until the platform completes an idle proof/restoration. Waits have
an iteration cap as well as their existing elapsed-time budgets. Cursor
callbacks in the checked profile return latched access failures; legacy
profiles retain independent cursor hiding after engine faults.
For the checked native profile, a failed drain stops mode/VT/close before
disposal, and a failed restoration retains the active screen and mappings
for retry. The private `xddx_destroy` returns negative errno and retains a
checked port when close fails; the driver's
CloseScreen view must return before disposal on an access fault. Legacy
reset-on-leave behavior is unchanged.
Incomplete checked ScreenInit now remains the current owner in state CLOSED
with a private failed-start marker. Enter/close/destroy use the optional
`xddx_driver_abort_start` hook before freeing its records/maps; the weak
default refuses recovery. NV03 supplies original idle/LeaveVT operations.
The common code never calls an uninstalled CloseScreen wrapper and never
overwrites the retained snapshot during a new ScreenInit.
32x32 interleave-32 conversion is
added alongside the existing formats. Private GC vocabulary and explicit
unavailable fallbacks do not add a native X window consumer.

`xddx/ddc.c` implements DDC2/E-DDC through that original I2C master, validates
checksums, retains up to eight raw blocks (complete flag only when all were
read), and installs base/CTA detailed timings as monitor modes. Missing,
stuck or invalid EDID leaves the default catalogue. Unknown extension data
is retained without a false claim that it was decoded into panel policy.

**No upstream file is modified.** The imported files are taken byte for byte from
`xorg-server-1.7.7.tar.bz2` (SHA-256
`54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff`);
`UPSTREAM.json` gives each file's path in the release, `SHA256SUMS` its digest
and `src/kernel/drivers/video/xddx/generate.py --check` verifies them.

- `include/`: the xf86 DDX interface headers the drivers are written against.
- `src/vgaHW.c`: the X server's generic VGA module (register save, restore,
  mode initialisation, palette, font planes, blanking), compiled unmodified
  into every DDX port that uses it. `src/xaaROP.c`: XAA's raster-operation
  helper tables.
- `data/vesamodes`, `data/extramodes`: the server's default mode list;
  `xddx/generate.py` renders `xddx/defmodes.inc` from them as the server's
  `modeline2c.awk` renders `xf86DefModeSet.c`.

Version choice: 1.7.7 is the last series with the driver interface these
drivers use unconditionally (`xalloc`/`xfree`, XAA, index-based `EnterVT`).
Most device-independent rendering/protocol services, libpciaccess and the
C library subset are not vendored: the shared service
layer `src/kernel/drivers/video/xddx/include/xddx_dix.h` declares the few
types and functions the files above need from them, with upstream's names,
layouts and values. A port that needs another server file adds it here with
its original path in `UPSTREAM.json`, and regenerates `SHA256SUMS` with
`xddx/generate.py --sums third_party/xorg-server-headers`.

## VBE compilation views

The VBE module is imported here too (`src/vbe.c`, `src/vbeModes.c`,
`src/vbe_module.c`, `include/vbe.h`, `include/vbeModes.h`, `vbe/Makefile.*`).
The firmware profile includes generated views from `xddx/gen/`; the sources
stay byte for byte upstream. These existing VESA adaptations are retained:

| Id | File | Upstream | Port | Reason |
| --- | --- | --- | --- | --- |
| I1 | `vbe.c`, `vbeModes.c` | `#include ...` | the directive as a comment on the same line | The including unit includes `xddx/include/xserver.h` and the views in dependency order. |
| B1 | `vbe.c` `VBEGetVBEInfo` | `while (modes[i] != 0xffff) i++;` and `xalloc(sizeof(CARD16) * i + 1)` | scan bounded by `XDDX_VBE_MODE_LIMIT` (512 entries), `xalloc(sizeof(CARD16) * (i + 1))` | A BIOS list without terminator must not run through kernel memory. Upstream allocates one byte too few for the terminator it then writes (heap overflow by one byte). |
| B2 | `vbe.c` `VBEInterpretPanelID` | `xf86CVTMode(...)`, then `hsync`/`vrefresh` ranges from that timing in floating point | one call `xddx_panel_ranges(pScrn, hsize, vsize)` | The CVT generator and the range arithmetic are floating point. The glue records the panel size for the display catalogue and sets the default ranges (see the design document, monitor section). |
| B3 | `vbe.c` `VBEInterpretPanelID` | `const float PANEL_HZ = 60.0;` | removed | Only used by the text B2 replaces. |
| B4 | `vbe.c` `GET_UNALIGNED2` | `(*(((CARD16*)(x) + 1))) << 16` | the operand cast to `CARD32` first | A segment of 8000h or more shifted into the sign bit of an `int` is undefined behaviour. The value is unchanged. |
| B5 | `vbe.c` `VBEGetModeInfo` | `xcalloc(sizeof(VbeModeInfoBlock), 1)` | `sizeof(VbeModeInfoBlock) + 1` | The upstream structure is 255 bytes, the BIOS block 256: for VBE 1.x and 2.0 upstream copies one byte past the allocation. The copies are unchanged. |
| B6 | `vbe.c` `VBEGetModeInfo` | `block->MaxPixelClock = *(CARD32*)(memory + 62)` | `memcpy` of the four bytes | Unaligned load; the value is unchanged. Keeps the host model clean under the alignment sanitizer. |
| M1 | `vbeModes.c` `VBESetModeParameters` | `pMode->HSync`, `pMode->VRefresh` in floating point | rounded integer quotients | Used for the log line only. |
| M2 | `vbeModes.c` `VBESetModeParameters` | `RefreshRate = ((double)PixelClock / (double)(HTotal * VTotal)) * 100` | the same quotient in 64-bit integers | As V1. |

fx-ddxcirrus also listed here a view `xf86Modes-selected.c` (then patch N1:
exact function bodies for HSync/VRefresh, default name, duplicate/equal,
reduced blanking, list addition/pruning and monitor sync validation).
fx-xddxinteg replaced it with the fx-ddxi740 selection `gen/mode_helpers.c.inc`
(E1/E2/E6 below), to which `xf86ValidateModesSync` was added; the native view
IDs N1-N5 now denote the vgaHW/I2C views of fx-ddxtrident/fx-ddxriva.

Definitions the server layer supplies where the module expects server headers:
`DEBUG_VERB` (2, defined by the including unit before `vbeModes.c`), and
`DebugF(...)` expanding to nothing (its only use formats clocks as doubles).
`src/vbe_module.c` (loader registration) is not compiled.

Savage adds pristine `xf86Modes.h`, `dri.h`, `xf86cvt.c` and `configure.ac`
to this same inventory. `ciuki/generate.py` extracts the original vgaHWInit
and KGA functions and VGA flags from `src/vgaHW.c` / `include/vgaHW.h`;
its reduced timing record uses integer HSync/VRefresh and resolved CRTC
fields. This compilation view is used by the checked shared VGA service.
No source in the imported inventory is modified.

## Native I2C (fx-ddxi740 continuation round 2)

`src/xf86i2c.c` is the complete, byte-for-byte release member
`hw/xfree86/i2c/xf86i2c.c` of the pinned 1.7.7 archive. The shared generator
renders `xddx/gen/xf86i2c.c.inc`, included only by `xddx/i2c.c`. It uses the
pristine `xf86i2c.h` already in this inventory. No upstream file is modified.

| Id | Location | Adaptation and reason |
| --- | --- | --- |
| I1 | Includes | Same include-comment view mechanism as VBE; the wrapper supplies `xddx.h` and `xf86i2c.h`, rather than unrelated full-server DIX headers. |
| I2 | `I2CUDelay` | Replace gettimeofday busy spin with `xddx_usleep(usec + 1)` for positive delays. The existing platform delay terminates with a frozen clock; retain the original minimum delay. Custom driver delay callbacks remain unchanged. |
| I3 | `xf86I2CBusInit` | Normalize nonpositive `RiseFallTime` to the upstream `RISEFALLTIME` constant. The clock-stretch countdown would otherwise never terminate. |
| I4 | `xf86I2CGetScreenBuses` | Recoverable `xrealloc`, using a temporary pointer. On failure free the partial output and return -1 with NULL output. The kernel cannot use X's fatal allocation semantics or dereference a failed allocation. |
| I5 | `xf86I2CBusInit` | Reject NULL buses; require the private link-time `xddx_driver_i2c()` capability. Default false preserves existing reviewed ports; a new port enables it after qualifying pin resources and newly reachable probes. Mach64 registration success otherwise enables TV-addon probing and changes reviewed register sequences. The protocol fixture explicitly enables the capability. |
| I6 | `xf86I2CBusInit` | Revalidate callbacks if `I2CWriteRead` is the generic implementation, too. Upstream sets it before validation, so a retry after failed initialization could otherwise register a bus with missing callbacks. |
| I7 | `xf86i2c.c` | Reject a 3D borrow and checked/held transport faults at probe, clock-stretch and byte-transaction boundaries. Preserve the owned EnterVT callback, which server.c invokes while still AWAY; the pin provider owns lease authority. Validate generic transaction extents and inspect the fault after custom byte callbacks and STOP. Synthetic pin data cannot establish ACK or successful completion. Keep the upstream protocol and cleanup order. |
| I8 | `xf86I2CBusInit` | Refuse registration without the platform delay service when the driver has no custom delay. An absent provider must not become a NULL callback on the first transaction. |

The wrapper's `xddx_i2c_forget` unlinks bus/device records through
upstream destruction with `unalloc = FALSE` before screen/server arena
reclamation. This preserves static-record ownership and prevents registry
pointers into freed arenas. Native DDC/EDID stubs and module availability
are unchanged; this import does not claim monitor probing support.
Unlinking checks both screen index and tracked allocation owner, including
arena-owned devices linked to static server-wide buses.
The shared freestanding libc vocabulary also supplies standard `strcmp`
(unsigned-byte comparison); it stays private inside each combined object.

## Native DDC readers (fx-ddxi740 continuation round 3)

Pristine release members `hw/xfree86/ddc/{ddc.c,interpret_edid.c,print_edid.c,
ddcProperty.c,Makefile.am,DDC.HOWTO}` extend this same inventory. The native
`xddx/ddc.c` wrapper compiles the complete first three sources, plus the
existing `edid.h` through generated views. Header order preserves the parse
macros without exposing `SETUP` to the server's identically named enum.
`ddcProperty.c` is retained but not compiled: it requires the full modes
subsystem (`xf86EdidMonitorSet`) and X root-window atom/property ownership.
At this round's boundary `xf86SetDDCproperties` still refuses and no whole-
DDC module is advertised; round 5 below supersedes that boundary.
DisplayID retains the upstream NULL reader. All pristine bytes are unchanged.

| Id | Location | Adaptation and reason |
| --- | --- | --- |
| D1 | DDC1, E-EDID and DisplayID entry points | Require private `xddx_driver_ddc()` (weak false), a live server and valid screen index before dereferencing `xf86Screens`. I2C readers also require non-NULL bus and transaction/address/stop callbacks. Existing ports retain reviewed behavior; enabling readers does not enable module loading. |
| D2 | DDC allocation/error paths | Recoverable option allocation; check device/fetch allocations; zero the DDC1 reconstruction buffer before shifting bytes; release temporary buffers on checksum/header/parser/allocation failures; destroy failed device records. `xf86InterpretEDID` retains caller ownership of raw data on failure, as upstream; the readers free their own unsuccessful raw blocks. |
| D3 | `xf86InterpretEDID` | Validate the fixed 128-byte base header/checksum before parsing. The private helper in `xddx/ddc.c` implements only this validation; interpretation stays upstream. Use recoverable `xcalloc` for the monitor. Callers must supply at least 128 bytes, as in the upstream API. |
| D4 | `xf86DoEEDID` | Validate base header before reading its extension count. Preserve the old pointer across realloc; free and return NULL on allocation or any extension read/checksum failure. Never parse uninitialized data or advertise incomplete raw data as complete. Original retry counts, device addresses and segment/STOP sequence are unchanged. |
| D5 | DDC1 SIGIO mask | The CiukiOS kernel has no SIGIO handlers; omit signal masking around the otherwise unchanged, bounded sample sequence. Driver callbacks remain responsible for bounded retrace access. |
| D6 | Serial/count parsing and HDMI CEA scan | Cast the high serial byte to unsigned before shifting into bit 31; read extension count as unsigned. CEA bytes are unsigned; validate count, data-block offset, record length and OUI length before access. Prevent malformed records reading beyond the extension; preserve valid HDMI results. |
| D7 | `get_cvt_timing_section` (CVT 3-byte code descriptor) | fx-ddxintel, shared since fx-xddxinteg. Descriptor byte 5 is the version (01h) and the four codes are bytes 6-17 (VESA E-EDID F8h layout), so decoding starts at byte 6; the 12-bit line count takes byte 1 bits 7:4 as its high nibble (`<< 4`); the aspect ratio is byte 1 bits 3:2 (00/04/08/0c); a code is in use when any of its bytes is nonzero, and an unused code does not stop the later ones. The bit layout and the skipped empty code agree with Linux v6.1 `drm_cvt_modes` (its `struct cvt_timing cvt[4]` begins at byte 5, on the version byte; the offset follows the descriptor table). Rates and formulas unchanged. |

I1 applies to these views too: wrapper-supplied header vocabulary, with every
include commented in the generated text. The wrapper supplies `fabs` through
the compiler builtin, which lowers to integer sign masking on the target.
Sign-comparison diagnostics are suppressed only around generated upstream
sources (`TestDDC1` compares its `int old` sample with an unsigned callback);
the including platform wrapper retains strict warnings and upstream types.
Native binary32 narrowing/division helpers are implemented in the shared
integer soft runtime, not in upstream source. Differential native arithmetic
and canonical target no-FPU/symbol gates cover this extension.

## EXA off-screen view (fx-deskaccel, 2026-11-18)


`src/exa_offscreen.c` and `include/exa.h` (release paths `exa/exa_offscreen.c`,
`exa/exa.h`) are imported byte for byte. `ciuki/generate.py` renders
`ciuki/exa_offscreen.inc`: the `ExaOffscreenArea` records of `exa.h` and the
complete routines ExaOffscreenKickOut, exaUpdateEvictionCost,
exaFindAreaToEvict, exaOffscreenAlloc, ExaOffscreenSwapOut,
ExaOffscreenMerge, exaOffscreenFree, exaOffscreenInit and ExaOffscreenFini
with their original `#line` locations, made `static`; no line is edited.
The user is the desktop (`apps/desktop/accel_backend.c`), CiukiOS's
counterpart of the X server. Its glue supplies `ScreenPtr`, `ExaScreenPriv`
(`info`, `offScreenCounter`, `numOffscreenAvailable`), `xalloc`/`xfree` from a
fixed pool of 32 area records, and `ExaOffscreenMarkUsed`'s one statement
(`last_use = offScreenCounter++`) without pixmap privates. Not compiled:
ExaOffscreenDefragment (moves pixmaps through `CreatePixmap` and the driver's
Copy hook; the desktop's caches are re-uploaded instead), ExaOffscreenEjectPixmaps,
ExaOffscreenSwapIn and exaEnableDisableFBAccess (X VT/pixmap-migration
lifecycle; an engine loss or offscreen epoch change re-initialises the
manager). The shared `xddx/include/xserver.h` declares `ExaDriverRec` with
the upstream field names and order of `struct _ExaDriver`.

## SiS native EDID parser (fx-ddxsis)

`src/interpret_edid.c` (`hw/xfree86/ddc/interpret_edid.c`) is imported byte for
byte, with its original notices, into the shared inventory, and compiled
once in the shared layer through the `ddc.c` view (fx-ddxi740 D3/D6,
fx-xddxinteg). `xddx/edid.c`
provides `xddx_interpret_edid_copy`: base-block header/version/checksum
validation and an owned 128-byte copy before the upstream `xf86InterpretEDID`;
the SiS `config.h` routes its driver call there.
This avoids retaining the SiS DDC routine's ephemeral buffer. No parser line
is changed; extension-block probing is not advertised by this base-block API.

## Rage 128 services (fx-ddxr128)

Pristine additions: `xf86Crtc.h`, `xf86RandR12.h`, `fbdevhw.h`, parser type
headers, `xf86i2c.c`, `ddc.c`, `interpret_edid.c`, `xf86EdidModes.c`, `xf86gtf.c`.
The already-vendored `xf86cvt.c` is now compiled in the native shared profile.
The exact source paths and hashes are in the existing inventory. No upstream
file is modified. `xddx/i2c.c` included the I2C implementation with an
initialization wrapper (enabled by the family hook `xddx_driver_i2c`) and a
lifetime cleanup hook (`xddx_i2c_forget`). fx-xddxinteg: the shared I2C,
DDC/EDID and EDID/CVT/GTF mode modules are now the single fx-ddxi740 set
(`i2c.c`, `ddc.c`, `monitor.c` over the I1-I6/D1-D6/E1-E5/P1 views below);
R128 enables them with `xddx_driver_i2c` and `xddx_driver_ddc`.
The CRTC/output and mode-list services are implemented once in `xddx/crtc.c`
against the pristine interface. The single-desktop profile has no RandR client
protocol or rotation requests. All device register callbacks stay in the DDX.


The lane's DDC view patch (then numbered D1, `xddx/gen/ddc.c.inc`): preserve
the old EDID pointer when extension-buffer reallocation fails, free it and
return NULL rather than dereference a failed allocation. fx-xddxinteg: the
same reallocation guard is the first part of fx-ddxi740's D4, which also
fails the read when an extension block cannot be read; the D1 id now denotes
fx-ddxi740's per-port DDC gate. The including DDC
wrapper provides inert SIGIO exclusion (there is no POSIX SIGIO source in
this presenter-serialized server). No upstream DDC/I2C transaction sequence
is replaced. `xddx_driver_i2c` and `xddx_driver_halt_on_fault` default false;
R128 opts into the new I2C initialization and latched-fault access suppression.
Existing family policies remain as before. Indirect PLL index writes may
preserve the wait budget through the optional `xddx_wait_preserve_write` hook.
The shared cursor service checks the opted-in fault exclusion before its CPU
upload to VRAM, which cannot be suppressed by the register-access wrappers.
This changes platform dispatch only; no upstream cursor sequence is edited.


## Native Trident service additions (fx-ddxtrident)

The pristine 1.7.7 `hw/xfree86/i2c/xf86i2c.c` and
`hw/xfree86/ddc/interpret_edid.c` are added to this shared inventory.
`xddx/generate.py` also writes native compilation views under `ciuki/gen/`:

- N1, `vgaHW.c`: after the `vgaHWRec` xnfcalloc, return FALSE on NULL before
  taking `&SavedReg`/`&ModeReg`. The native kernel cannot exit an X server
  process on OOM. The allocation-failure sweep exposed this dereference.
  (fx-ddxintel's `vga_native.c` made the same change; fx-xddxinteg keeps
  this one view.)
- N4, `vgaHW.c` (fx-ddxriva, merged into this view by fx-xddxinteg):
  `vgaHWGetHWRec` frees the already allocated SavedReg/ModeReg register
  arrays and clears the screen's vgaHW pointer before freeing the record when
  the second allocation fails (upstream leaks them and leaves the pointer
  dangling).
- N5, `vgaHW.c` (fx-ddxriva, likewise): `vgaHWCopyReg` zeroes the destination
  when its register allocation fails, so a later vgaHWFreeRegs never frees
  pointers copied from the source.
- N2, `xf86i2c.c`: replace only the default I2CUDelay time-of-day spin with
  `xddx_usleep(usec)`, using the existing scheduler-aware platform delay.
  The upstream protocol and timeout counts are unchanged. This also avoids
  a stalled-clock loop in the delay itself. fx-xddxinteg: superseded by
  fx-ddxi740's I2 (`xddx_usleep(usec + 1)`, the upstream loop's exit bound)
  in the single `gen/xf86i2c.c.inc` view; the `ciuki/gen/xf86i2c.c` view is
  removed.

Shared native vocabulary/services now provide the screen pixmap drawable
members, CreateScreenResources type, shadow declarations with unavailable
registration, EXA registration and screen-pixmap solid/copy/sync dispatch,
32-bit source/mask cursor interleaving, PC98 refusal, fixed-clock probe
refusal, and the bounded GammaBrightness numeric parser. EXA offset/pitch
queries use the registered screen pixmap; no offscreen X pixmap or Render
client is claimed. The pristine I2C code uses the shared freestanding strcmp subset; its symbol
is localized inside each port and adds no kernel library dependency.

PciChipsets entity tokens are recorded when xf86ConfigPciEntity binds the
PCI ID; xf86GetEntityInfo returns that token, rather than assuming it equals
the PCI ID. Existing ViRGE tables happen to use equal values; Trident does not.
DDC2 originally used a lane-local 128-byte reader; fx-xddxinteg replaced it
with the shared pristine `ddc.c` module (fx-ddxr128, view D1):
`xf86DoEDID_DDC2` runs upstream DDC2Init/DDC2Read with their retries and
checksum check, keeps the EEPROM device registered on the bus as upstream does,
and interprets through the shared parser. Native VBE remains unavailable; the
Trident release only dispatches DDC2.

The shared integer runtime gains binary32 narrowing/add/mul/div/conversion
and equality comparison, tested against the host IEEE unit. The native wait
supervisor has a one-million-read stalled-clock bound and unwinds later
waits immediately after an engine fault while retaining the error latch;
a synthetic status answer never becomes the platform's idle proof.
All these changes affect platform/server services only. No imported file or
chip register recipe is edited.

N3, `xf86i2c.c`: gate native bus registration on a shared weak capability
hook (default off, enabled by Trident), and add `xddx_i2c_forget(screen)` to
unregister buses with the original DestroyI2CBusRec routine. fx-xddxinteg:
the gate is fx-ddxi740's I5 (hook `xddx_driver_i2c`, which Trident defines,
with `xddx_driver_ddc` for the DDC module) and the cleanup its ownership-aware
`xddx_i2c_forget` in `xddx/i2c.c`. The tracked allocator invokes it before a screen
owner or the whole server is freed. This preserves earlier drivers' native
I2C capability choice and prevents a stale global bus list across arena
lifetimes. The cross-driver ASan regressions exposed that ownership gap.
Default host gates still run their i386 models; `CIUKI_DDX_NATIVE_ONLY=1`
only selects native model execution for a constrained host, without changing
source compilation, goldens or sanitizer settings.

## Native monitor policy and properties (fx-ddxi740 continuation round 5)

Pristine `modes/{xf86EdidModes.c,xf86Modes.c,xf86gtf.c,Makefile.am}` and
`common/xf86Mode.c` extend the pinned archive inventory. The previously
imported `xf86cvt.c` is used directly through its full generated view.
`monitor.c` includes the complete EDID/CVT/GTF views; `ddc.c` now also
includes the complete `ddcProperty.c` view. No pristine source is modified.

| Id | Location | Adaptation and reason |
| --- | --- | --- |
| I1 | All new full views | The established include-comment mechanism; wrappers supply the existing private native X vocabulary, parsed EDID header and pinned version macros. Views are written in UTF-8 like every kernel source: a UTF-8 upstream file is byte for byte; the one Latin-1 file (`xf86cvt.c`, a micro sign in two comments) is transcoded (fx-xddxinteg). No code byte changes. |
| E1 | `xf86Modes.c`, `xf86Mode.c` | Reproducibly select whole functions xf86ModeHSync, xf86ModeVRefresh, xf86DuplicateMode, xf86ModesEqual, xf86ModeIsReduced, xf86ModesAdd, xf86PruneDuplicateModes and xf86DeleteMode, retaining notices and original line locations. Configuration-parser, RandR and unrelated validation paths are not imported into the native server; its existing validation/CRTC implementation is unchanged. |
| E2 | Mode allocation/name creation; CVT, GTF and EDID detailed/HDTV modes | Recoverable checked allocation replaces fatal `xnf*` semantics. Every new record/name is checked before dereference, including CVT's HDTV fixup. xf86DuplicateMode frees its record if naming fails. A request-local failure latch discards incomplete staged policy. |
| E3 | `xf86EdidMonitorSet` | Rename upstream body to edid_monitor_set. The public wrapper validates the live screen, range counts and linear destination list; builds a fresh temporary mode list under the target arena owner; commits only on success. Existing default modes may be one contiguous allocation and are never passed to per-mode deletion. Caller EDID/raw buffers remain caller-owned. |
| E4 | `DDCModesFromEstIII` | Visit bit zero as well as bits 7..1, and reject reserved indices past the 44-entry table. Upstream misses one advertised mode per byte and can index beyond its table on malformed reserved bits. |
| E5 | `DDCModesFromStandardTiming` | Pass the actual array length: five timings for a detailed descriptor, eight for the EDID base. Upstream uses eight for both, reading beyond the last detailed descriptor. All timing calculations and selection rules are retained. |
| E6 | `xf86DeleteMode` | Free the record and name through `xddx_free_tracked`, which frees only live tracked blocks (fx-xddxinteg, from the fx-ddxsis deletion guard). Older ports keep their default modes in one compact pool with static names; upstream list unlinking is unchanged. Replaces the fx-ddxsis hand-written deletion and the fx-ddxr128/fx-ddxsis duplicates of the other selected helpers. |
| E7 | `xf86CVTMode`, `xf86GTFMode` | Reject dimensions outside 8..8192 x 2..8192, negative or nonfinite refresh and refresh above 240 Hz before the arithmetic (GTF also a zero rate); return NULL (fx-ddxchrome CVT1/GTF1, shared since fx-xddxinteg). Upstream's integer products could overflow and its float comparisons trust signalling NaNs. |
| E8 | `xf86DDCGetModes` | Return NULL for an absent decoded EDID before the vendor log line dereferences it (fx-ddxchrome EM4). |
| E9 | `xf86DDCGetModes`, standard timing descriptor | fx-ddxintel, shared since fx-xddxinteg. A 0xFA descriptor holds six standard timings; the pinned record keeps five and decodes unused 0x0101 entries as a 256-pixel mode. For EDID 1.x with raw data, all six are decoded from the descriptor with the unchanged base decoder (`xddx_decode_standard_timings` in `ddc.c`: missing entries are the unused code) and passed with count 6; E5 applies otherwise. Linux v6.1 `do_standard_modes`. |
| E10 | `DDCModesFromCVT` | fx-ddxintel, shared since fx-xddxinteg. Every CVT code is visited (an unused one no longer ends the list, consistent with D7) and the monitor's CVT modes are marked `M_T_DRIVER`, like its detailed, standard and DMT modes. |
| P1 | `ddcProperty.c` entry and allocation | Rename the upstream entry to set_ddc_properties; flag a failed property allocation. Compile its unchanged EDID1/EDID2 checksum/name/length and DisplayID selection logic. Wrapper macros stage the monitor policy and up to two property updates; the public entry validates raw capacity and exact live screen identity, then commits with no further allocation. A failed request frees staged modes/values and preserves prior policy/properties. |

The wrapper supplies xf86SetModeDefaultName with bounded integer name
formatting and recoverable allocation; xf86PrintModeline logs all timing
fields and flags directly, with no transient flag-string allocation or
floating-point formatting. These are platform diagnostics/name services,
not alternate timing algorithms. It supplies `rint` through a private
integer binary64 nearest-even operation and `fabs` through the compiler
builtin; target objects contain no FPU/SIMD. Binary32 addition and float-to-
integer conversion extend the existing private runtime. Native differential
checks compare addition and integral rounding with hardware/nearbyint.
Warnings for signed comparisons and unused spreadsheet intermediates are
suppressed only around the generated upstream mode sources.

Pending property storage preallocates every missing node in a two-entry
batch before replacing/linking anything. It retains generic X validation,
ordering, value ownership and replacement semantics from round 4. Atom
names may remain interned after a failed request, as with the X server.
Complete raw/EDID2 copies require measured arena capacity; base EDID1 keeps
the API's readable-128-byte buffer precondition. No X client protocol is
implemented. The existing native DDC opt-in now advertises the complete
reader/policy/property module; the default remains false for every current
card. Firmware VBE/DDC and 3dfx's historical loader exception are unchanged.

## Native monitor capability and Cirrus compatibility (fx-ddxcirrus)

The Cirrus recipe selected a build flag `XDDX_NATIVE_DDC` with a Cirrus-only
`xddx/monitor.c`. fx-xddxinteg: that flag and file are gone; Cirrus enables
the shared fx-ddxi740 modules with `xddx_driver_i2c`/`xddx_driver_ddc`, the
validation call below is a runtime `xddx_driver_ddc()` check, and its
pristine views (I1 only) and selection N1 are the shared I1-I6/D1-D6/E1-E6
views (`xf86ValidateModesSync` joined the E1 selection). Originally: Pristine 1.7.7 files added to this inventory are `xf86i2c.c`,
`ddc.c`, `interpret_edid.c`, `xf86EdidModes.c`, `xf86Modes.c` and
`xf86gtf.c`; the existing pristine `xf86cvt.c` is reused. Shared generated
views apply I1 (the including `xddx/monitor.c` supplies headers); N1 selects
exact utility function bodies from xf86Modes.c, leaving its unrelated X
configuration parser and duplicate CRTC implementation out. EDID parsing,
DMT data, established/standard/detailed modes, CVT/GTF arithmetic and monitor
quirks remain upstream. Their floating arithmetic uses the shared integer
runtime under target flags; binary32 narrowing and arithmetic bridges were
added and tested against hardware rounding.

`monitor.c` supplies integer-only width/height name formatting (the sole
format used by these sources), string duplication/comparison on the X
heap, nearest-even rint by IEEE binary64 bits, linear-list mode deletion,
a modeline log no-op (no X protocol clients) and no-op X SIGIO exclusion
(the platform serializes the caller). It forgets I2C registrations before
freeing a screen's allocation owner. `xf86SetDDCproperties` calls the
original xf86EdidMonitorSet in this profile, and mode validation uses the
original xf86ValidateModesSync and maxPixClock. Other profiles retain their
current DDC/I2C behavior.

The common native services gained, without a new platform record:

* `pci_device_has_kernel_driver`: the platform has already leased the
  function; a different/unbound function is refused. `xf86CheckPciMemBase`
  checks the assigned BARs without sizing or configuration writes.
* `xf86LoadDrvSubModule` uses the same built-in module-name registrations;
  `xf86IsPc98` is false (one definition, shared with fx-ddxtrident); `xf86UnclaimPciSlot` changes no platform leases.
  `xf86GetOptValULong` reads a processed numeric option.
* `inputstr.h` supplies the shared opaque native vocabulary (the lane's
  opaque `xf86Parser.h` stand-in gave way to the pristine imported header in
  fx-xddxinteg; `Rotation` comes from `xddx_dix.h`);
  `miPointerGetPosition` returns the server's recorded cursor coordinates.
* An empty `xf86XVListGenericAdaptors` initializes its output to NULL, as
  `common/xf86xv.c` does. Leaving that output uninitialized let Mach64's
  unconditional adaptor-list cleanup free a stale stack pointer. The native
  profile still has no XVideo client or generic adaptor dispatch.
* `xf86ValidateModes` accepts discrete linePitches and zero unspecified
  pitch/height maxima (Cirrus's calls); it verifies the existing frame's
  exact pitch and its pitch increment. It never silently changes the frame.
* Cursor realization accepts 32x32 and 64x64, and noninterleaved planes in
  addition to existing interleaves. Cursor destruction removes its server
  registration before freeing, since Cirrus frees its record in CloseScreen.
  Cursor image loads start a fresh wait budget and report a new engine
  fault from LoadCursorImage (Laguna uses HOST2SCR); an existing fault still
  permits independent cursor-register operations as before. The kernel
  quarantines a timed-out upload instead of declaring the CPU path safe.
* Copies on a driver declaring `ONLY_LEFT_TO_RIGHT_BITBLT` follow
  `xaa/xaaCpyArea.c`'s rightmost-first stripes for same-row rightward
  overlap. The registered XAA callbacks receive strips at most 16 pixels
  wide and no wider than the source/destination separation. Other copies
  retain the driver's DGA helper. This preserves Laguna's XAA restriction.
* Optional weak `xddx_indexed_wait` identifies indexed status reads, and
  `xddx_writes_allowed` lets a faulted port suppress following writes in the
  upstream callback. Defaults preserve other ports. Cirrus uses both: only
  GR31 data reads are supervised as status, and a latched fault inhibits
  more register writes. A poll ceiling also bounds a frozen clock (fx-xddxinteg: the shared
  1,000,000-read bound of fx-ddxtrident, a multiple of the 64-read check);
  timeout answers never establish CPU safety or authorize lease release.

No imported header/source was edited. All included-C definitions are
localized by each family's combined-object step and audited with nm and an
actual link of the six libraries.

## fx-ddxmga: native DDC composition and server services

Pristine additions (all xorg-server 1.7.7): `hw/xfree86/i2c/xf86i2c.c`,
`hw/xfree86/ddc/{ddc.c,interpret_edid.c,print_edid.c}`,
`hw/xfree86/fbdevhw/fbdevhw.h` and `mi/mizerarc.h`. The common inventory and
SHA256SUMS record their exact original paths and hashes; no imported file
is modified. The lane's recipe compiled these files as is, with
`X_GETTIMEOFDAY` supplied by the platform clock. fx-xddxinteg: MGA now
enables the single shared I2C/DDC/EDID modules (`xddx_driver_i2c`,
`xddx_driver_ddc`; views I1-I6, D1-D6, P1) instead; existing profile recipes
keep their absent-DDC behavior.

Shared services added for MGA: entity-instance and single-entity records
(fx-xddxinteg: these upstream-style incrementing entity-private indexes, 16
slots per screen configuration, replace the fx-ddxr128 single-index version
in `xddx/xserver.c`; MGA's `xf86SetDDCproperties` gave way to the shared
`ddcProperty.c` view), XAA internal declarations, unavailable Linux fbdev
and X GC dispatch boundaries, bitmap byte reversal, decimal frequency
parsing, binary32 soft-float helpers and missing freestanding string/math
vocabulary. New weak mapping/VRAM/disposal hooks preserve previous drivers.
The optional checked masked PCI configuration callback leaves authorization
with each platform provider; it serves the bound function, while fx-ddxsis's
`pci_write` serves discovered catalogue functions (both in
`pci_device_cfg_write_bits`). See `docs/design/xddx.md` and
`third_party/xf86-video-mga-2.0.1/PATCHES.md` for the complete boundary.

## Native scan timing services (fx-ddxriva round 4)

The byte-exact `src/xf86EdidModes.c` and `src/xf86Modes.c` are retained for
comparison in the single server inventory, not compiled as another X server.
The lane's `xddx/ddc.c` adapted the integer `DDCModeDoInterlaceQuirks` CEA
conversion and `DDCModeFromDetailedTiming` tiny/stereo refusals with the
upstream MIT notice. fx-xddxinteg: that hand-written reader/converter gave way
to the shared upstream modules (ddc.c over the D1-D6/P1 views, monitor.c over
xf86EdidModes.c E1-E6, which contains those same upstream functions); NV03
enables them with `xddx_driver_i2c`/`xddx_driver_ddc`.
The checked physical-address profile in `xddx/server.c` computes refresh as integer millihertz with the original
`xf86ModeVRefresh` interlace/doublescan factors before rounding. At equal
nominal refresh it prefers a native scan over its generated doublescan alias.
Legacy profiles and the default-catalogue predicate retain their previous
matching and register sequences; migrating them requires separate evidence.
The native mode records do not carry a VScan override. No GPU register recipe
or floating-point instruction is added; previous successful port digests
remain the regression oracle.

## OpenChrome source-compilation inventory

Pristine xorg-server 1.7.7 headers `xf86Crtc.h`, `xf86RandR12.h`,
`xf86Parser.h`, `xf86Optrec.h` and `shadow.h` are imported once for the
OpenChrome 0.6.0 source compilation. Original paths and byte hashes are in
UPSTREAM.json and SHA256SUMS. They are not edited and no compilation-view
patch is applied to them. The shared xddx DIX wrappers supply the render,
RandR and Damage types those declarations reference. These are compilation
vocabulary; the corresponding services are still absent. This import does
not advertise a working RandR/EXA/OpenChrome runtime owner.

## Native I2C / DDC / mode views (fx-ddxchrome rounds 2-3)

fx-ddxchrome generated its own views of `xf86i2c.c`, `ddc.c`,
`interpret_edid.c`, `xf86Modes.c`, `xf86Mode.c`, `xf86cvt.c`, `xf86gtf.c` and
`xf86EdidModes.c`, with native `i2c.c`, `ddc.c`, `edid.c`, `modes.c` and
`edid_modes.c` wrappers. fx-xddxinteg keeps one view per upstream file (the
fx-ddxi740 set above) and maps the lane's patch ids onto it:
I2C1 = I2, I2C2 = I4, I2C3 = I5 (same `xddx_driver_i2c` hook);
DDC1-DDC4, DDC7, DDC8, DDC11-DDC14, DDC16 = D2; DDC5, DDC6 = D4;
DDC9, DDC10, DDC15 = D1 (plus the per-port DDC gate); DDC17 (base-block
header) = D4's header check after the read, without an extra retry;
MODE1, MODE2 = E2 (`xf86DuplicateMode`); MODE3 = E1, which now also selects
`xf86ModeWidth`, `xf86ModeHeight` and `xf86ModeStatusToString`;
CVT1, GTF1 = E2 plus the new E7 input validation; CVT2, GTF2, EM1-EM3 = E2;
EM4 = the new E8. DDC18, EM5, CVT3, GTF3 and GTF4 only silenced warnings
(signedness, unused spreadsheet temporaries); the shared views are compiled
with those diagnostics suppressed, so they are not applied. `xddx_i2c_clear`
is the shared `xddx_i2c_forget`; `xf86SetDDCproperties` is the shared
`ddcProperty.c` view behind `xddx_driver_ddc`. The lane's GTF `rint` binding is
the shared `xddx_rint` (newlib `s_rint.c` since fx-xddxinteg round 2). Native EXA registration, screen-pixmap
dispatch and the nonmoving linear BO allocator remain shared glue in
`xddx/{exa,fbman}.c` (since fx-xddxinteg they replace the fx-ddxtrident EXA
registration and the linear-manager stub in `xserver.c`).

Native `xddx/crtc.c` adapts the 1.7.7 `xf86Crtc.c` registration, identity-mode
transaction, DPMS and EDID ownership sequences. Its source retains that file's
Keith Packard / Red Hat copyright and permission notice. Native differences:
bounded registration, checked allocation rollback, initialized unit gamma,
checked private-index allocation, missing-hook refusal, identity-only rotation,
latched-fault stops, array-mask repair on destruction, balanced raw EDID cleanup
and compat-monitor borrowing. fx-xddxinteg merged it with the fx-ddxr128
`crtc.c` into one file: these records/transactions (the 1.7.7 order: output
and CRTC fixups, prepare, mode_set, initial gamma, commit, rollback on
failure; DPMS outputs-last for On and first for Off) serve every port, and
the fx-ddxr128 single-desktop services (initial configuration, desired
modes, CRTC cursor fanout, kept firmware scanout, `randr_crtc` gamma bridge,
fbdevhw refusal) are added on the same records. RandR protocol/screen setup
and transform/rotation storage remain absent.
## Native VBE DDC and recoverable allocation failure (fx-ddxintel)

`src/interpret_edid.c` is imported byte for byte from the pinned 1.7.7 archive
(`hw/xfree86/ddc/interpret_edid.c`); its original notice remains in the file.
`ciuki/generate.py` produces these native compilation views, with exact-match
checks and without changing the pristine inventory:

| View | Complete adaptation |
| --- | --- |
| `ciuki/vga_native.c` (removed by fx-xddxinteg) | Was the complete `src/vgaHW.c` with one NULL check after vgaHWGetHWRec's xnfcalloc. That check is N1 of the one native vgaHW view (`ciuki/gen/vgaHW.c`, N1/N4/N5), which every native port compiles. |
| `ciuki/native_vbe.c` | Original `src/vbe.c` beginning through complete vbeDoEDID, ending before GET_UNALIGNED2. Retains VBEInit, VBEExtendedInit, vbeFree, vbeProbeDDC, VBEOptions, vbeReadEDID, vbeDoEDID, original notices/macros/sequence. Removes Xarch.h and dpmsconst.h includes (the shared vocabulary already supplies endianness; no DPMS routine selected). Adds NULL checks after the three xnfalloc calls (VBE record, options, returned EDID) and takes their original error returns. vbeDoEDID frees a block the shared parser rejects (the D2/D3 ownership rule: the parser leaves a rejected block to its caller; fx-xddxinteg). Replaces strcpy(page,vbeVersionString) by memcpy of the same string including NUL, avoiding an additional freestanding libc dependency. The native profile exposes DDC only, not firmware modesetting. |
| `ciuki/native_edid.c` (removed by fx-xddxinteg) | Was the complete pristine interpret_edid.c, renaming xf86InterpretEDID to xddx_parse_edid (also its internal caller) so the shared public X entry validates header/checksum and manages failure ownership first. Defines fabs as __builtin_fabs beside string.h to provide its previously implicit declaration and lower it to a sign-bit operation without another library. All original floating arithmetic, fields, version checks and quirks are retained. Since fx-xddxinteg the one parser is `ddc.c`'s view (D3 checks header and checksum and leaves a rejected block to its caller); `native_ddc.c` keeps only the VBE/int10 broker. |

The native recipe compiles each view separately; no new C source is textually
included by another C source. Existing ports that include compilation views
still undergo the shared six-port actual link/nm collision audit. Weak link
time hooks select DDC and release readiness without changing positional
xddx_driver initializers in existing ports. Platform callbacks remain in the
single xddx_services record. The full VBE firmware profile is unchanged.


## Native monitor catalogue (fx-ddxintel round 3)

Additional pristine files from the same pinned archive: modes/xf86EdidModes.c,
modes/xf86Modes.c, modes/xf86gtf.c and common/xf86Mode.c under hw/xfree86/.
Their paths and hashes are in UPSTREAM.json/SHA256SUMS; xf86cvt.c was already
imported. New native source views are separate translation units, not C
includes. All timing tables and GTF/CVT formulae remain original.

| View | Complete adaptation |
| --- | --- |
| native_edid_modes.c (removed by fx-xddxinteg: E2, E4, E5, E9, E10 of `monitor.c`'s view) | Complete xf86EdidModes.c. Remove unused Xatom/property/propertyst includes; replace the unused xf86Crtc include by shared xddx_modes declarations. Check detailed-mode and HDTV CVT allocations. Pass explicit standard-timing counts: eight base records; six raw descriptor records in a temporary array, or the five stored records when rawData is absent. This fixes the original eight-record read through the five-record ABI union and recovers the sixth raw record without changing its ABI. Established-III visits bit zero and bounds reserved tail bits to its actual table. CVT iteration skips empty entries and marks its returned modes M_T_DRIVER, matching the other EDID paths. |
| native_edid.c (additional changes; now D7 and E9's `xddx_decode_standard_timings`) | CVT descriptor codes start at byte 6; height high nibble shifts by four; aspect uses bits 3:2 (00/04/08/0c); nonempty means any nonzero byte and empty codes do not stop later ones. The original base standard decoder is also rendered under xddx_decode_standard_timings with explicit count for the temporary descriptor array. Layout/count checks follow Linux v6.1 drm_edid.h and drm_edid.c drm_cvt_modes/drm_est3_modes/do_standard_modes; no Linux timing code is imported. |
| native_modes.c (removed: E1/E2/E6 mode helpers; `xf86SetModeDefaultName` in `monitor.c`) | Complete named routines from xf86Modes.c: xf86ModeHSync, xf86ModeVRefresh, xf86SetModeDefaultName, xf86DuplicateMode, xf86ModesEqual, xf86ModeIsReduced, xf86ModesAdd, xf86PruneDuplicateModes, xf86ValidateModesSync; xf86DeleteMode from xf86Mode.c. Original notices/#line locations retained; prepend shared declarations and check duplicate-mode allocation. Names are optional diagnostic allocations. |
| native_xf86cvt.c (removed: E2/E7 of `monitor.c`'s view) | Complete xf86cvt.c. Use shared declarations in place of xf86Modes.h's unused parser/RandR dependencies. Check the mode allocation; do not memcpy a diagnostic name when its allocation failed. Original byte encoding in notices is preserved. |
| native_xf86gtf.c (removed: E2/E7 of `monitor.c`'s view) | Complete xf86gtf.c. Same shared declarations and mode-allocation check. Its rint was the fdlibm s_rint.c of the lane's duplicate newlib import; GTF uses the one `xddx_rint`, which since fx-xddxinteg round 2 is that same s_rint.c from the single import (`xddx/math/rint.c`), see third_party/newlib-xddx-math/PATCHES.md. |

The native server supplies bounded integer XNFprintf/xnfstrdup for mode
names. Since fx-xddxinteg the i810 VBE path uses the shared
`xf86SetDDCproperties` (ddcProperty.c view P1 and E3 staging, which also
notifies the platform's `monitor_edid` catalogue first) and `monitor.c`'s
`xf86PrintModeline`; mode selection prefers monitor timings to defaults at
the same requested rounded rate (server.c `find_mode`).
Primary decoder references:
https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_edid.c
and https://raw.githubusercontent.com/torvalds/linux/v6.1/include/drm/drm_edid.h.

## Native CPU pixmap and object privates (fx-ddxintel round 4)

Additional pristine imports from the same archive: `dix/privates.c`,
`dix/dixutils.c`, `dix/pixmap.c`, `fb/fbpixmap.c`, `mi/miscrinit.c` in `src/`;
`include/{privates,pixmapstr,dix,dixstruct}.h` in `reference/`. The latter
directory keeps quoted includes in the original DDX headers from selecting
unadapted internal server headers. All source bytes/notices and hashes are
retained. Views are separate translation units; no new C-including library.

| View | Complete adaptation |
| --- | --- |
| native_privates.h / native_callbacks.h | Original private API header uses shared native vocabulary instead of full dix.h; duplicate key/forward typedefs already supplied there are omitted. The callback records are copied from dixstruct.h, with its notice. Native DevPrivateKey is the original int pointer, selected by Intel's old-server compatibility path. |
| native_privates.c | Complete privates.c, substituting shared declarations for server includes. Start key numbering at 1 without an allocating initialization pass. Reject NULL, negative, out-of-table and copied/stale keys; reject NULL private-table addresses. Repeated AllocatePrivate returns the existing slot, avoiding duplicate requested storage/init callbacks. Publish slot state only after successful storage allocation, allowing OOM retry. Offset defaults for unsupported Window/GC/Cursor/Colormap objects become -1; Pixmap offset remains real. Replace offset growth by bounded (4096 types), failure-atomic global-owner growth, preserving original default offsets and -1 entries. Unknown offsets return -1 instead of asserting. Reset frees offsets lazily and clears descriptors as well as key values, preventing stale size/callback reuse on reopen. |
| native_callbacks.c | Exact generic callback-manager section of dixutils.c, with all original notices and shared declarations. Skip callbacks already deleted during dispatch, prevent double-deletion count inflation. Replace unchecked xnfrealloc of the tracking table with failure-atomic allocation and unwind the newly created list on failure. Lists/nodes/tracking arrays use the instance-global heap owner so screen-cache eviction cannot invalidate descriptor callbacks. Deferred list deletion, recursive dispatch and insertion order otherwise remain upstream. |
| native_pixmap.c | Complete dix/pixmap.c with shared includes. Validate AllocatePixmap arguments before size arithmetic; register each allocation with the native screen lifetime, unwinding both allocation and tracking OOM. FreeScratchPixmapsForScreen detaches and actually destroys the cached header, avoiding the pinned dangling pointer. Scratch reuse/borrowed-pointer detachment otherwise stays upstream. |
| native_fbpixmap.c | Original complete fbCreatePixmapBpp/fbCreatePixmap/fbDestroyPixmap section before ADDRECT (fbPixmapToRegion is not imported into this profile). Shared includes, 32-bit FbBits/padding, checked negative/oversized geometry, valid native depth/bpp, total-header size and int allocation-size conversion before allocation. Destroy rejects NULL/nonpositive refs, clears freed privates and frees only tracked heap pixmaps; the native embedded screen header and externally borrowed pixel pointer are never freed. Original pixel allocation, metadata, alignment, hint and reference-count behavior remain. |
| native_mipixmap.c | Original complete miModifyPixmapHeader plus notice and shared includes. Prevalidate the complete resulting geometry/depth/bpp/pitch before changing any field. Keep original full/partial update semantics, negative sentinels, pointer borrowing, inferred bpp/pitch and serial updates. |

Shared `objects.c` adds only native heap ownership, format/serial vocabulary
(NEXT_SERIAL_NUMBER follows include/gc.h), per-screen pixmap tracking and
end-of-generation cleanup. `fbScreenInit` installs the actual create/destroy/
modify callbacks and populates the full pinned DrawableRec/PixmapRec. The
screen header is embedded and borrows framebuffer memory. A stopped
generation releases all tracked CPU pixmaps and object privates before
screen-cache eviction; descriptors reset only after every screen is cleaned.
Format padding rejects arithmetic overflow. An independent oracle compiles
all record sizes/offsets against the pristine pixmapstr.h at both pointer
widths. Render/GC/window/resource-database/GEM services and full UXA remain
unimplemented and are not represented by success stubs here.

The shared no-client `xf86XVListGenericAdaptors` now initializes its output
to NULL before returning zero, as the pinned xf86xv.c does before its
enumeration loop. This fixes the invalid free exposed in Mach64's
ATIInitializeXVideo/ATIXVFreeAdaptorInfo when stack layouts changed; the
native server still advertises no generic XVideo clients/adaptors.

## fx-ddxintel round 5: complete integer region services

`src/miregion.c` and `reference/regionstr.h` are pristine X server 1.7.7
imports, tracked in UPSTREAM.json/SHA256SUMS. `ciuki/generate.py` creates:

- `native_regions.h`: all original macros and declarations, using the
  native Box/Region/RegData records instead of pixman's opaque typedefs;
  omit the redundant miscstruct include. No field changes.
- `native_regions.c`: whole miregion.c, including append, validation and
  span clipping. Substitute native includes and prefix the delegated pixman
  calls `xddx_region16_*`. Check rectangle/growth counts and allocation
  sizes, invalid input arrays, empty reset rectangles, extreme translations
  and invalid span arrays/counts; clamp positive span end arithmetic before
  signed overflow. Add no panic/fatal path.
- Allocation sweeps expose two pinned OOM defects. Match the existing
  pixman 0.46.4 validator/operation ownership: detach `badreg` immediately
  when ri[0] takes its storage; stop after a failed union round; check all
  append/overlap returns; route operation allocation failures (including
  AppendRegions) through one bail path that frees oldData and breaks the
  destination. Leave the band/sort/coalesce/overlap algorithms unchanged.
- `native_region16.c`: derive from the existing, unchanged
  `third_party/pixman/pixman-region.c`, SHA-256
  `d1b9ed3adfbc7565eda1c18e00490bc705b0d8fbe595c869827dfbf0487429e4`
  (0.46.4 pin, license and archive provenance in its README.md). Preserve
  copyright, replace library includes with the native header/configuration,
  instantiate BoxRec/RegionRec/RegDataRec with signed 16-bit coordinates and
  32-bit overflow temporaries, prefix exported functions `xddx_region16_*`,
  and map malloc/realloc/free to the shared tracked heap. Exclude `_print`,
  `_init_rectf`, `_intersect_rectf`, `_union_rectf`, `_translatef`,
  `_contains_pointf`, `_init_from_image` and its bitmap-only helper, which
  the integer server API never references. Supply recoverable assertion
  macros and one setter for X server empty/broken static pointers.
  No integer algorithm is changed and no new .c-including library is added.

The private native `xddx_regions.h` supplies the delegated prototypes,
integer configuration and span declaration. InitRegions binds the distinct
empty/broken sentinels on instance creation. Native DDX macros now implement
deep copy, real release, real empty state and region equality; the old
extent-only xddx_region_equal helper is removed. Region storage uses the
existing instance/screen heap ledger, so abandoned driver-private clips are
released at screen-cache eviction/instance teardown. There is no per-card
region algorithm and no new public SDK/syscall record or constant.

The region header's REGION_SZOF uses a checked inline byte-size calculation
before any capacity allocation, including REGION_INIT. An oversized request
returns zero bytes and the pinned optional-capacity macro falls back to the
empty sentinel. No native heap limit is changed.

`src/xf86xv.c` is a third pristine import from the same server archive.
`native_xvclip.c` selects only its complete xf86XVClipVideoHelper and original
notice. Replace its includes with xddx_regions.h; reject invalid/nonoverlapping
source/destination/region inputs before division or 16.16 arithmetic; replace
signed shifts with multiplication; widen the source-limit delta to an exact
double to avoid signed overflow while using the existing soft-float runtime;
propagate intersection failure and return actual region nonemptiness. Original
scaling/clipping/rounding formulas remain. This replaces the native TRUE stub;
it does not add an XVideo client path or color-key GC renderer. It compiles as
an independent unit and passes the target no-FPU/undefined-symbol audit.

Mixed degenerate YXBANDED input: when miRectsToRegion retains exactly one
valid box, select its compact (data == NULL) representation and free the
array, matching pixman's init_rects normalization. Its original YXBANDED
branch otherwise keeps an allocated single-box region that fails the
upstream canonical-region invariant. Test that case and append-to-self.

`reference/gc.h` is a fourth pristine import in this round. Generate its
exact CT_* definitions into the native region header: these are X server
internal clip-order tags (CT_UNSORTED=6, CT_YXBANDED=18), distinct from X
protocol rectangle-order values. The host test asserts the pinned constants.

## fx-xddxinteg round 5: one server for every port (no view change)

No compilation view changes in this round. The hooks the views call
(`xddx_driver_i2c` in I5, `xddx_driver_ddc`, `xddx_driver_halt_on_fault`,
`xddx_wait_answer`, ...) keep their names and defaults; they are no longer
replaced at link time by a port's own definition but dispatch to the hook the
running port registers in its descriptor (`src/kernel/drivers/video/xddx/
include/xddx.h` `struct xddx_hooks`), because the kernel now links one server
for every native port (`xddx/build.py` `link_ports`, `docs/design/xddx.md`).
The server is compiled with the default `xorg-server.h` configuration
(`RENDER`, `PANORAMIX`; `include/cursor.h` 57-60 then defines `ARGB_CURSOR`).

## Native optional services after Radeon unification

fx-gpuhist Round 12 continuation adds native resource/client storage and
historical private-index/block/wakeup glue in xddx/dix_resources.c and
dix_legacy.c. They follow the resource-ID, unlink/delete and callback ordering
of original dix/resource.c and dix/dixutils.c from the retained archive;
these original files and generated selected-definition views are unchanged.
Native Screen/Window views append separate legacy slots and tree callbacks,
without replacing keyed DIX privates. Resource teardown runs before extension
close after the existing owner release proof. Cleanup during callback dispatch
is refused. Limits, borrowed window/clip lifetime, failure tests and the held
whole historical DRI provider are documented in gpu-historical-ports.md.
No full DRI/GLX provider is advertised by the existing modern DRIScreenInit.

The incoming unified server remains authoritative. These selected original
helpers add its absent timer, I2C media, DRI record and XvMC record services
once; CRTC, regions, DDC, EXA and pixmap implementations are not duplicated.

| ID | Adaptation | Rationale |
| --- | --- | --- |
| U0 | xf86Modes.c | Select whole utility definitions with source locations |
| O1 | `WaitFor.c` | Allocate a zeroed timer record, including its native owner field. |
| O3 | `WaitFor.c` | Capture the allocation owner when TimerSet creates a record. Rearming keeps the original owner, matching the tracked heap block and preventing detach/free mismatches across screens. |
| O4 | `WaitFor.c` | An already-expired absolute timer's positive callback result is a new relative delay: recompute expires/delta before insertion. Upstream otherwise requeues the old past deadline. |
| O5 | `WaitFor.c` | DoTimer runs callbacks under their captured allocation owner. |
| O6 | `WaitFor.c` | Restore the caller's allocation owner after callback/rearm. |
| O7 | `WaitFor.c` | TimerForceOld also invokes the old callback under its captured owner and restores the caller's context. |
| O8 | `WaitFor.c` | An immediately expired absolute callback also runs under the timer's retained allocation owner. |
| T1 | `fi1236.c` | Use tracked xstrdup, and free the device on name allocation failure. |
| T2 | `fi1236.c` | Free the allocated name when detection gets a NACK. |
| T3 | `fi1236.c` | Free the allocated name when device registration fails. |
| T4 | `msp3430.c` | Use tracked xstrdup and check name allocation failure. Existing NACK/registration cleanup is retained. |
| T5 | `fi1236.c` | Bound the MT2032 XOK loop by 16 iterations (at most 480 ms across both upstream 15 ms waits per iteration), latch the existing fault and return. A device returning XOK=0/XOGC=0 forever otherwise hangs the kernel. No success is fabricated. |
| T6 | `fi1236.c` | Clear afc_timer_installed if scheduling the AFC callback fails. |
| T7 | `msp3430.c` | Initialize the two-byte read buffer, so a NACK cannot feed uninitialized data into chip classification. |
| T8 | `tda9885.c` | Return on a failed status transfer, preserving the previous decoded status. |
| L1 | dri.c | Leave native info-record X tree wrapper defaults unset while the full DRI context/drawable/GLX provider is absent. |
| L2 | dri.c | Make owned info-record destruction accept NULL for repeated refusal cleanup. |

The shared CRTC multiplexer now uses the checked pinned cursor selection
once, replacing its former mono-only callbacks (H1-H7). Cursor and CursorBits
remain the unified server records.

| ID | Adaptation | Rationale |
| --- | --- | --- |
| H1 | xf86Cursors.c | Use the native retained mono snapshot for recolour, rather than X cursor private storage. |
| H2 | xf86Cursors.c | Delegate the original position branches to native retained-hotspot glue: the original pixman homogeneous transform, pixel rounding and inverse cursor rotation, or the identity translation. Invalid positions hide the head without an integer conversion or MMIO position write. Continuation round 7 replaces the earlier identity-only adaptation. |
| H3 | xf86Cursors.c | Remove unused transform-only local variables. |
| H4 | xf86Cursors.c | Rename colour dispatch core; native wrapper retains colours. |
| H5 | xf86Cursors.c | Rename hide dispatch core for native VT/fault preflight. |
| H6 | xf86Cursors.c | Rename show dispatch core for native VT/fault preflight. |
| H7 | xf86Cursors.c | Rename position dispatch core; native wrapper retains position. |
| H8 | xf86Cursors.c | Rename mono image dispatch core; native wrapper snapshots the source. |
| H9 | xf86Cursors.c | Rename ARGB image dispatch core; native wrapper snapshots the borrowed view. |
| H10 | xf86Cursors.c | Rename initialization core; native wrapper handles allocation/registration rollback. |
| H11 | xf86Cursors.c | Replace the X mono cursor-resource callback with borrowed native dimension/VT/fault preflight. |
| H12 | xf86Cursors.c | Replace the X ARGB cursor-resource callback with borrowed native dimension/VT/fault/ARGB-head preflight. |
| H13 | xf86Cursors.c | Respect cursor_on when positioning; never expose a hidden native cursor. |
| H14 | xf86Cursors.c | Stop ARGB upload helpers at a fault (two sites). |
| H15 | xf86Cursors.c | Stop colour programming at a fault. |
| H16 | xf86Cursors.c | Do not mark a failed hide as completed. |
| H17 | xf86Cursors.c | Do not mark a failed show as completed. |
| H18 | xf86Cursors.c | Stop positioning before showing after a fault. |
| H19 | xf86Cursors.c | Stop mono upload at a fault. |
| H20 | xf86Cursors.c | Stop all six head-dispatch loops after a latched fault. |
| H22 | xf86Cursors.c | Remove the now-unused X screen local from colour dispatch. |
| H23 | xf86Cursors.c | Record successful ARGB uploads as ARGB; recolour must not alter their mono palette. |

## Native RandR records on the unified CRTC objects

Q1-Q28 retain the previously reviewed property/gamma adaptations under
unique IDs (the native VGA view already uses N1). Only record operations
are added; the unified crtc.c mode transaction is preserved.

| ID | Adaptation | Rationale |
| --- | --- | --- |
| Q1 | rrproperty.c | Remove the three X protocol event temporaries. |
| Q2 | rrproperty.c | Both property-delete event sites increment the native output serial. |
| Q3 | rrproperty.c | Property-change notification increments the native output serial. |
| Q4 | rrproperty.c | Remove the second free of valid_values in the pinned destructor. |
| Q5 | rrproperty.c | Delete-all uses the complete destructor, including metadata; clear the list/pending flag. |
| Q6 | rrproperty.c | Get uses the native callback bridge instead of X server screen-private state. |
| Q7 | rrproperty.c | Change uses the native callback bridge instead of X server screen-private state. |
| Q8 | rrproperty.c | Forward get-property to the native xf86Output callback. |
| Q9 | rrproperty.c | Forward pending changes to the native set-property callback. |
| Q10 | rrproperty.c | Free newly created metadata when a driver rejects a pending value. |
| Q11 | rrproperty.c | Validate formats, operation, input pointer and bounded length before allocation/copy. |
| Q12 | rrproperty.c | Bound the combined append/prepend size before integer narrowing/allocation. |
| Q13 | rrproperty.c | Store total item count after append/prepend. |
| Q14 | rrproperty.c | Prepend places old data after the new items, not after the old item count. |
| Q15 | rrproperty.c | Compare all bytes of pending/current values, accounting for 16/32-bit format. |
| Q16 | rrproperty.c | Validate metadata count, pointer and paired ranges before creating a property. |
| Q17 | rrproperty.c | Free new metadata when valid-value allocation fails. |
| Q18 | rrproperty.c | Keep pending properties dirty after a failed commit, so retry remains possible. |
| Q19 | rrproperty.c | NULL output query returns no property. |
| Q20 | rrproperty.c | Equal empty properties do not pass NULL buffers to memcmp. |
| Q21 | randr.c | First-output lookup returns NULL without a native screen registry. |
| Q22 | rrcrtc.c | Validate gamma ramp pointers and count (1..65536) before copies. |
| Q23 | rrcrtc.c | Missing native registry/gamma callback refuses the operation. |
| Q24 | rrcrtc.c | A driver fault latch propagates failure after gamma dispatch. |
| Q25 | xf86RandR12.c | Missing native CRTC refuses gamma dispatch. |
| Q26 | xf86RandR12.c | Reallocate for the new ramp size, fixing the old-size allocation before a larger copy. |
| Q27 | xf86RandR12.c | Green plane starts after the new red ramp. |
| Q28 | xf86RandR12.c | Blue plane starts after the new green ramp. |

## Damage and packed shadow on the unified pixmaps

These checked selections replace the old refusal placeholders. The native
transaction wrappers use the existing MI/pixman core, not another copy of it.
Pixmap deletion detaches consumers before freeing private storage.

| ID | Adaptation | Rationale |
| --- | --- | --- |
| W3 | shpacked.c | Read base/stride/bpp from the validated native pixmap rather than the X fb drawable macro. |
| W4 | shpacked.c | Stop and latch fault on refused, faulted, unaligned or non-whole-word/empty window spans; prevent a zero-progress loop. |
| W5 | damage.c | Suppress each of the four report callbacks after failed region accumulation. |
| W6 | shpacked.c | Rename the packed-copy definition to a private core; the public native entry validates registration/VT/geometry. |

| H24 | Allocate packed mono scratch for exclusively mono native CRTC heads; retain the original ARGB capacity for ARGB uploads or mono-to-ARGB conversion. | Packed scratch also accommodates rotated mono images. This avoids paying for two ARGB buffers in a mono-only driver without changing its arena limit or register sequences. Retained ARGB snapshots are allocated only when the ARGB callback is registered. |

Additional native bindings (no pristine input changes): read-only streams
and checked integer option parsing are io.c, timers/owner cleanup are timers.c,
and peripheral modules are media.c. CRTC cursor and RandR records attach once
to the unified crtc.c objects; original mode transactions and EDID algorithms
remain in that unit and monitor.c/ddc.c. Q1-Q28 uniquely name the prior RandR
adaptations. The complete earlier CRTC/I2C/EDID server duplicate in extended.c,
and the disconnected initial.c/dga.c/video.c/libm.c bodies, are retired.
The generator no longer retains stale views from those duplicate compositions.
E1 also selects the complete unmodified xf86ModeBandwidth definition.

Borrowed EDID copy/clone helpers are in edid.c. Damage and packed-shadow are
owned registrations over the existing MI/pixman implementation; regions.c is
only a failure-atomic wrapper and no longer includes another pixman .c file.
Native CPU/scratch pixmap deletion detaches damage/shadow consumers before
storage is reused/freed (ciuki/generate.py). The same generator appends a
nonallocating xddx_lookup_private helper to native_privates.c; EXA stores its
borrowed payload in an owned DIX private record, with current-instance and
tracked-pixmap checks. This supplies no BO allocation, migration or DRM lease.
Subpixel order is native screen metadata only. Every accepted PCI byte write
uses the existing platform's checked masked-update callback; failures latch
an owner fault and further byte writes are refused. No new panic path exists.

| E11 | Remove the trailing blank in the CVT documentary microseconds comment when generating the UTF-8 compilation view. | Keeps the generated diff whitespace-clean; no algorithm or pristine input changes. |

## fx-ddxmga round 7: native XAA scanline images (no view change)

The one native server dispatches registered scanline image callbacks using
the pinned 1.7.7 `xaaImage.c:XAAWritePixmapScanline` contract. Buffer-index
rotation, a pointer reread per row and final synchronization remain shared.
Unaligned native input is staged bytewise with zero dword padding without
reading past its final pixel. Device buffers use checked 32-bit MMIO in both
aperture profiles; RAM buffers use ordinary writes. Honor `NO_GXCOPY` and
`GXCOPY_ONLY` before calling the selected direct or scanline callback family.
This adds no upstream source, compilation view or public ABI changes and no
X GC or EXA migration implementation. Host tests check callback order,
rotated/replaced buffers, tails, device transfers and fault suppression.

## fx-ddxmga round 8: native resident EXA uploads (no view change)

The shared native image service dispatches the existing UploadToScreen
callback on the resident screen pixmap for GXcopy/full planemask, following
pinned 1.7.7 exa_accel.c:exaDoPutImage. Source span/address and signed pitch
checks precede dispatch; missing/refused callbacks return unsupported, faults
take precedence and success uses the existing synchronous mark/wait path.
The existing pristine exa.h callback layout is unchanged. This supplies no
pixmap migration, X GC or software-success placeholder. Shared host tests
exercise ordering, callback refusal/faults and rejected inputs.

## Intel continuation on the unified server: CPU bit engines

The retained `xorg-server-1.7.7.tar.bz2` has SHA-256
`54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff`.
The shared generator checks this archive separately from the extracted
file inventory; it excludes only this exact archive name from source paths.
Eight additional pristine files are in the same inventory: `fb/fb.h`,
`fb/fbrop.h`, and complete `fbsolid.c`, `fbblt.c`, `fbbltone.c`, `fbtile.c`,
`fbstipple.c`, `fbutil.c`. Their original notices are retained.

- `native_fbbits.h` selects fb.h's complete bit-engine vocabulary before
  the dash/GC/server definitions, plus FbPowerOfTwo/FbEvenTile/FbEvenStip
  and the verbatim prototypes for all imported engines. Replace includes
  with the shared `xddx.h`, use a private include guard, select 32-bit
  bitmap padding and four-byte glyph padding for the native little-endian
  profile, and supply the usual positive-modulus macro. `native_fbrop.h`
  is byte-identical to fbrop.h. There is no replacement ROP table/algorithm.
- All six C views change only `#include "fb.h"` to `native_fbbits.h`,
  except fbblt: its two MEMCPY_WRAPPED calls become memmove. A forward copy
  can have an overlapping source above/right of its destination while
  reverse is FALSE. The original memcpy spelling violates C's aliasing
  contract; memmove retains the intended source bytes. Both directions and
  all masks/ROPs are checked against an independent snapshot oracle.
- All six views compile as separate translation units, once in the shared
  server. No .c-including library or external pixman dependency is added.
  The private xddx_objects.h now uses the same FB word vocabulary instead
  of redeclaring FbBits/FB_MASK/FB_SHIFT.

Native `xddx/fb.c` validates storage/bounds/format and invokes these original
engines; it does not replace their pixel algorithms. It uses the upstream
generic odd-tile/odd-stipple path for unpadded borrowed sub-word patterns:
GC validation's replicated word padding is not implied. It masks writes to
the drawable depth, preserves row padding/other planes, normalizes pattern
origins before arithmetic and refuses aliased patterns or copy aliases
without a common base/stride. Framebuffer aliases additionally require the
exact native view, active VT ownership, the driver's shared writes_allowed
gate and successful engine synchronization (gate rechecked after the sync);
the existing shadow damage hooks bracket writes. Fault, timeout, away or
3D-borrowed states prevent writes. Recheck the gate after a pre-damage
callback too. Resolve the active screen before cached inactive layouts:
several cached headers can name the same aperture without gaining ownership.

The two former no-op XVideo color-key entry points call the same shared
GXcopy bitmap operation. This is the native equivalent of xf86xv.c's
IncludeInferiors screen-pixmap fill. It has no root-window/GC cache and
never translates/mutates the caller's clip. The Drawable variant accepts
native pixmaps only; no window GC, XVideo client or UXA admission is claimed.


## Shared GC rectangle/span dispatch (fx-ddxintel round 6)

Three byte-pristine paths join the existing 1.7.7 archive inventory:
`include/gcstruct.h` as `reference/gcstruct.h`, and `fb/fbfillrect.c`,
`fb/fbfillsp.c` as `src/`. `ciuki/generate.py` writes their views:

- `native_gcstruct.h`: preserve the original copyright, GCFuncs, GCOps
  and complete GC declarations verbatim, replacing only the include/guard
  preamble with the shared shim's existing vocabulary and the PixUnion
  declaration from pinned `include/pixmap.h` (PixmapPtr / unsigned long).
  The old reduced GC/GCOps shim is removed. The DIX privates view now
  retains the actual GC devPrivates offset; window/cursor/colormap offsets
  remain unavailable. Existing XAA fallback registration uses designated
  members and the pinned DDXPointPtr PolyPoint signature.
- `native_fbfillrect.c`, `native_fbfillsp.c`: replace `fb.h` with
  `xddx_gc.h`; rename the two exported routines to the internal
  `xddx_gc_raw_*` names and change their return type to int. Add a local
  error variable and a final zero return. Replace both `fbFill` calls
  in each routine with `xddx_gc_fill_box`, returning its error immediately.
  No clipping/order/coordinate code is changed.

`xddx/gc.c` provides the normal void FB symbols and checked errno-returning
native entry points. It validates bounded batches, GC/depth, pixmap storage
and pattern compatibility, intersects a temporary composite clip with
storage bounds and dispatches clipped boxes to the single FB bitmap engine.
The caller lends all GC/pattern/clip records synchronously; no record is
retained or mutated. Tile pixels, all GX/plane masks and origins use the
existing bitmap services. No GC/Window lifecycle or other GC operation is
claimed. Unsupported/malformed calls through the void FB entry latch the
existing server fault rather than returning fabricated success. No partial
GC ops table is installed. All new C views are separate translation units;
none includes another C file or adds another library/server instance.

The strict MGA model also exposed a pre-existing shim type split: pinned
`include/miscstruct.h:55` defines `DDXPointRec` as `xPoint`, whereas the
native shim had two separate anonymous records with equal storage. Restore
that exact alias so the complete GCOps PolyPoint signature agrees with
MGA's original callback. Neither the layout nor the upstream MGA source is
changed. The layout oracle also checks type compatibility explicitly.


## Shared scratch GC/client clips (fx-ddxintel round 7)

Import `mi/migc.c` byte-for-byte as `src/migc.c` from the retained original
1.7.7 archive. `ciuki/generate.py` creates `native_migc.c` with its complete
copyright, the unchanged `miDestroyGC` and `miDestroyClip` routines, and the
pixmap branch of `miComputeCompositeClip` under the private int-returning
`xddx_gc_raw_composite` name. Replace original includes with `xddx_gc.h`;
add a pScreen local, a final zero return, NULL/broken-region allocation checks and checks
of both REGION_INTERSECT return values. Preserve its clipping/origin logic.
The Window branch and other routines are not selected: they require the
actual Window/protocol services, not an extent-only substitute.

`xddx/gcstate.c` supplies the private native boundary: per-screen tracked
scratch GCs, default solid GXcopy values, cloning borrowed client regions
or X rectangle arrays, independent clip copies, failure-atomic composite
recomputation before every fill, and explicit/generation destruction of
regions and DIX privates. Recompute on temporary GC state with local pixmap
coordinates, so failed validation retains the old composite and client
region bytes. Validate the full ordering enum and bounded rectangle count.
Always canonicalize rectangle lists through CT_UNSORTED because native calls
have no DIX VerifyRectOrder pass, including claimed YXBANDED input. Reject
the shared broken-region OOM sentinel before copying into it.
An empty client region remains distinct from no client clip. Normal borrowed
GC fill callers remain synchronous and unchanged. The managed scratch API
borrows patterns/fonts/dashes; it installs no GCOps/GCFuncs table and claims
no complete protocol GC or Window dispatch. Cleanup runs before pixmaps in
the stopped generation. There is one shared server/library, no included C
file, no new panic path and no public SDK/syscall record change.

## Shared bitmap client clips (fx-ddxintel round 8)

The already byte-pristine `src/fbpixmap.c` also provides `fbPixmapToRegion`.
`ciuki/generate.py` selects its complete ADDRECT macro and bitmap conversion
routine, retaining the original copyright, into separately compiled
`native_fbbitmap.c`. Replace includes with `xddx_fb.h`; rename the routine
`xddx_fb_raw_bitmap_region`; check NULL/broken REGION_CREATE results and
ADDRECT's miRectAlloc result, destroying temporary regions on failure.
Remove fbPrepareAccess/fbFinishAccess (the checked wrapper performs shared
access validation/synchronization before conversion) and the DEBUG-only
FatalError block. Bit scans, run transitions, padding handling, extents and
vertical coalescing remain unchanged. No new pristine import or source hash
is needed: the whole original FB file was already retained and attested.

`xddx/fb.c` validates local padded depth/bpp-1 storage and ownership before
calling the converter; the checked API leaves the output untouched on error.
The normal `fbPixmapToRegion` entry returns NULL on error, and fbScreenInit
registers it as BitmapToRegion. `gcstate.c` snapshots borrowed bitmap clips
into managed GC regions and replaces old state only on success. It neither
changes source pixels/refcounts nor consumes a pixmap reference. NULL clears
the clip; zero bits install an empty region. Complete protocol ChangeClip
and other GC/Window operations remain unfinished. There is one shared
server, no included C file, new panic or public SDK/syscall ABI change.

## Radeon integration round 2: common vocabulary and provenance

Retain every Radeon and incoming MGA/Intel source/adaptation entry. The
shared EXA unit provides the existing tracked pixmap-private service and
the resident locked allocator once. The shared DIX screen keeps both the
Radeon metadata and BitmapToRegion callback; PictTransform has one definition.
Nearest/bilinear indices and the pinned include/misc.h modulus macro live
once in xddx_dix.h, consumed by both Render and FB. native_fbbits.h's generator
no longer adds a second modulus definition; no FB algorithm changes.
SHA256SUMS retains the exact source archive alongside the extracted inputs;
the inventory verifier validates both without treating the archive as a
member of its own original_paths mapping. All pristine inputs are unchanged.

## Radeon/OpenChrome integration round 3

Use the single pinned cursor selection in cursors.c rather than keeping a
second native multiplexer in crtc.c. Its checked wrapper accepts 32/64 square
geometries, snapshots exactly their realized byte count and rejects ARGB
images exceeding the registered dimensions. Hidden reload leaves hardware
untouched. Pure mono CRTCs keep their packed scratch allocation (H24).

| ID | Adaptation | Rationale |
| --- | --- | --- |
| H25 | xf86Cursors.c | Route the two mono-to-ARGB bit reads through a native helper that handles Interleave0 whole planes; all interleaved formats retain pinned get_bit decoding. |
| H26 | xf86Cursors.c | Route both rotated-mono bit reads through that same whole-plane-aware helper; pinned interleaved decoding is unchanged. |
| H27 | xf86Cursors.c | Route both rotated-mono bit writes through the corresponding whole-plane-aware helper; pinned interleaved packing is unchanged. |
| H28 | xf86Cursors.c | Remove whitespace on one newly selected inverse-coordinate helper's blank line. No semantic change. |

The presenter realizes format 0 as two whole planes, following pinned
ramdac/xf86HWCurs.c:RealizeCursorInterleave0; xf86Cursors.c's conversion
assumes interleaved rows. The helper selects the source/mask plane and its
row stride before the unchanged bit-order decoding. It uses the registered
height; pristine inputs remain untouched. Both incoming format/pixel tests
and existing retained/mixed-head/fault tests remain mandatory.

Retain the shared damage.c/shadow.c services (including the checked packed
updater returned by shadowUpdatePackedWeak), not overlapping refusal stubs.
Private file-backed mmap/munmap refuse with ENOSYS in the one per-instance
xddx_errno_location slot; no hosted mmap/errno symbol is interposed.

H11/H12 now register native UseHWCursor/ARGB predicates: no X resource
reference is retained, but the presenter receives explicit refusal for
unsupported dimensions, VT/fault state or rotated/transformed heads.
Reload restores mono colours without a redundant ARGB conversion before
replaying the one retained upload. The OpenChrome CRTC fixture supplies
actual mode dimensions for the pinned viewport check.

Detach clears the previous CRTC ARGB upload type so re-registering mono
cursors restores hardware colours. The configuration audit's ARGB predicate
exception uses the native callback name xddx_crtc_use_argb; other incoming
exceptions refer to the retained pinned helper names.


## fx-r300 Round 13 continuation: native EXA/DRI2 storage (no view change)

The native server's `exa_pixmaps.c` supplies driver/mixed pixmap lifecycle
over the existing tracked FB/MI headers and DIX privates, following the
retained 1.7.7 archive's exa_driver.c, exa_mixed.c and exa.c contracts.
The classic framebuffer EXA path remains separate. Native migration uses
full pixmap transfers instead of damage-region optimization; exported BOs
keep their driver-private identity until final destruction.
CPU pointers are hidden outside balanced access, including FB/GC failure
returns. Native storage allocation, callback/format validation and cleanup
use bounded failures, with no new FatalError/panic path in this server glue.

The native `dri2.c` implements the unchanged version-3 header's storage API
for tracked pixmap drawables, with copied metadata, primary master/auth
hooks, drawable references and transactional buffer-set reuse/replacement.
X client protocol/window resources and the later version-4 scheduling ABI
are not advertised. `FlushCallback` is owned by the existing DIX callback
manager and is cleared by its generation reset. All native allocations and
included-C definitions remain in the one shared-server composition.
No original X.Org source/header or inventory/hash changed.

### Continuation round 3: retained native DRI2 attachments

The private native `xddx/dri2.c` adds a retained attachment token over its
existing storage-only drawable registry. It retains one drawable reference,
copies export metadata, permits one presenter per drawable, and refuses
buffer replacement while retained. Queries/copies validate dimensions,
depth and bits per pixel; copy also checks its expected drawable, master,
VT, live screen and EXA CPU-access exclusion. Tokens monotonically exhaust
rather than wrapping and are never reset at screen teardown. Cancellation
after loss remains possible once CPU access ends; it does not revoke
independently opened GEM handles. Native mode/VT/3D handover/stopped teardown
cancel tokens before owner callbacks. The shared crtc.c mode/origin entries
also refuse CPU access and cancel before direct hardware callbacks, covering
calls which bypass the server's SwitchMode wrapper. Failed preflight does
not cancel. A refused transaction after preflight may conservatively cancel.
No DRI2 protocol, version-4 scheduler or synthetic completion is supplied.
No original server source/header bytes, public SDK ABI or hashes change.

## fx-r300 Round 12 (2026-11-27)

Imported hw/xfree86/dri2/dri2.h byte for byte from the retained, unchanged
1.7.7 archive, recorded in UPSTREAM.json and SHA256SUMS. The shared xddx
layer supplies private attachment-number constants (wire ABI facts), copy
scratch-GC dispatch and wakeup-mask vocabulary. This does not claim an X
DRI2 protocol server or complete DRI2 scheduling/event services. Those
native provider dependencies remain unresolved in the KMS source stage.

The shared declaration vocabulary also exposes the existing AddCallback,
DeleteCallback and XNFprintf signatures, the pending FlushCallback/socket
and block/wakeup APIs, the exact timeval** timeout callback argument, and
all subpixel-order constants. No existing record layout is changed. No successful missing-service
implementation, event source or public CiukiOS SDK ABI is introduced.

## Native block/wakeup platform service

The shared xddx events.c implements the native wait boundary in the order
of the retained 1.7.7 dixutils.c and WaitFor.c. It owns screen-scoped
registrations, delays deletion until callback return, snapshots additions
for the next dispatch, queries a real nonblocking readiness hook and runs
the existing pinned TimerCheck. ScreenRec's private vocabulary now carries
blockData/wakeupData. A sparse integer-token mask replaces POSIX fd bit
positions only in the native ATI view; this is no process-select ABI.
Ownership/destruction changes refuse during dispatch; screen/generation
cleanup removes callbacks before their closures are freed. Registrations
and readiness sets each have a checked native bound of 128. Allocation,
readiness and registration failures propagate; no X protocol or DRI2
version-4 scheduler is supplied. No original source/header bytes changed.
K2's existing xddx reference scanner includes callback/closure pointers;
registration is marked retained through xddx_destroy. Deleted callbacks stay
counted until dispatch returns. The intentional no-op callback uses the
exact shared signature, avoiding an incompatible function-pointer call.

## Round 13 continuation: common KMS mode helpers and cursor fault boundary

xddx/generate.py selects whole closest-mode, subpixel-order, covering-CRTC
and video-clip definitions from the already-retained xf86Crtc.c. No new
pristine server source is imported. C1 checks native config/NULL mode at
closest-mode entry; C2 checks video-clip pointers/config/dimensions; C3 handles
region-allocation failure; C4 validates the owning screen before subpixel
selection; C5 removes trailing whitespace from the new generated view.
Timing preferences, rotation/reflection order and CRTC clipping
remain the original algorithms. The one shared crtc.c includes this view.
Native xorgGetVersion returns the pinned server version.

| ID | Adaptation | Rationale |
| --- | --- | --- |
| C1 | xf86Crtc.c | xf86OutputFindClosestMode returns NULL for a NULL output/desired mode or a screen without a native CRTC configuration. |
| C2 | xf86Crtc.c | xf86_crtc_clip_video_helper refuses a missing native configuration, NULL destination/coordinate/region pointers and non-positive dimensions. |
| C3 | xf86Crtc.c | A failed REGION_INTERSECT (allocation failure) releases the local CRTC region and refuses the clip instead of using a broken region. |
| C4 | xf86Crtc.c | xf86CrtcSetScreenSubpixelOrder acts only on the current server's registered native screen with a CRTC configuration. |
| C5 | xf86Crtc.c, rrtransform.c | Remove trailing whitespace from the generated view only (a whole-file pass recorded in each view's header). No semantic change. |
| C6 | xf86Crtc.c | Select the complete 1.7.7 xf86PrepareOutputs, xf86PrepareCrtcs and xf86SetDesiredModes definitions. Name the latter's body xddx_SetDesiredModes_core behind native record/callback checks; guard the optional compatibility-output index. The transform call uses the common checked native mode transaction and pinned RRTransformCopy. |
| C7 | xf86Crtc.c | Stop preparatory DPMS callbacks at the first platform fault and check the fault after unused-output shutdown; a void callback cannot prove a successful restore. |
| C8 | xf86Crtc.c | Declare the CRTC outside RANDR_GET_CRTC_INTERFACE so the release's non-interface branch compiles; use unsigned output masks so output 31 has defined C shift semantics. |
| C9 | xf86Crtc.c | Use the existing native xf86NameCmp at the initial-rotation boundary. Retain the output probe, sort, preferred-mode and range inference bodies whole from 1.7.7. |
| C10 | xf86Crtc.c | Name the whole output-probe body xddx_ProbeOutputModes_core behind checked screen/configuration/range validation. Stop after checked detect/get_modes/mode_valid faults; retain mode-list ownership. OpenChrome opts in through its descriptor; previously qualified ports retain their mode policy. |
| C11 | Monitor.c | Import the complete pinned parser file and select its whole xf86findModes lookup. Use the existing native xf86NameCmp at that parser boundary. |
| C12 | xf86Crtc.c | Compare the nonnegative detailed-monitor loop index as unsigned against its fixed array extent. Preserve the original bound and body; compile strict host compositions without suppressing sign-compare warnings. |

Output probing continuation: E1's helper selection now also includes the
complete Flags/Size/Clocks/ReducedBlanking validators and
xf86GetConfigModes/xf86GetMonitorModes. These supersede the earlier E1 note
that those paths were unimported. Native configuration has no text-file Modes
section registry; explicit monitor records can carry already resolved links.
The E1 compilation view strips trailing whitespace, retaining line locations.
Mode duplication remains fallible, and the qualified initial-configuration
caller rejects any allocation failure observed by the mode allocator.
The upstream OutputOpts enumeration and direction table are retained in the
shared CRTC module. No protocol parser or new device algorithm is introduced.

Two checked platform services also use the existing multiple-aperture mapping
ledger: EXA validates its exact framebuffer base/extent there; the linear BO
manager validates the bound framebuffer BAR before the root pixmap exists.
Register, unrelated, short or ambiguous mappings cannot prove BO storage.
The cursor service permits registration before EnterVT, as upstream does;
its dispatch functions still require vtSema. The whole OpenChrome fixture
now exercises all these services with real active CRTC callbacks.

The server role's ARGB cursor dispatch now stops before ShowCursor when an
upload latches a new recoverable fault, as the mono upload already does.
A failing native TTM cursor view must never appear successful or be shown.
No new public ABI, platform fallback policy or panic path is introduced.

The LeaveVT dispatcher also retains ACTIVE/vtSema after a driver fault,
including the native DRM transport model without physical_read. A failed
DropMaster does not transfer hardware ownership or release mappings.

The private native C errno vocabulary supplies Linux-compatible EINTR=4 for the
DRM wakeup's transient interrupted-read handling. This is not a public SDK
header or a syscall ABI addition.

## Continuation round 2: native identity transform and scoped shadow access

The shared crtc.c provides xf86CrtcRotate's identity/translation branch, based
on the retained xorg-server 1.7.7 xf86Rotate.c. It publishes fixed/floating
forward and inverse transforms and bounds, retires old driver shadows through
their destroy callback and releases old filter parameters. It preserves the
native server's existing rejection of rotations/client transforms; complete
Render rotation composition remains an explicit shared-server dependency.
Original imported bytes are unchanged. Tests cover translation, bounds,
overflow, absent shadow destruction and failure-atomic unsupported requests.

The shared shadow.c can register a paired begin/end access callback around
the original packed-copy algorithm. Only a successfully begun access is
ended; copy/end failure retains damage. Begin failure performs no upload.
Mutation/reentrancy rules and the original packed callback ABI remain intact;
the new callbacks live outside the pinned shadowBufRec. Clean damage performs
no mapping. They are private server interfaces, not public SDK declarations.

DRI2ScreenInit records its callbacks/metadata before EXA initialization, as
the original Radeon KMS ScreenInit requires. Registration still verifies the
actual DRM primary master. Drawable/buffer/auth/connect operations refuse
until the EXA screen is ready. This changes registration order only; no new
DRI2 version, client scheduler or X protocol endpoint is advertised.

## Native EXA resident-area use accounting (fx-r300 continuation 4)

`xddx/exa.c` implements `ExaOffscreenMarkUsed`'s
`exa_offscreen.c:471-481` counter/last_use contract on the native locked-area
allocator. It resolves the entire resident pixmap span inside the usable
interval of one allocated area. Invalid/foreign/front-spanning pixmaps and
inactive/faulted screens leave counters untouched. Driver-owned BOs
(`EXA_HANDLES_PIXMAPS`) have no EXA allocator area, matching upstream's
absent `ExaPixmapPriv.area` branch. The unsigned counter is screen-local and
wraps as upstream. It grants no buffer identity, eviction, migration,
memory mapping or GPU access. This is shared platform glue; the retained
original source/header bytes and generated views are unchanged.

## Shared fixed-point Render service (fx-r300 continuation 5)

`xddx/transform.c` now implements the Render `PictureTransformPoint` import
through the exact integer helper closure of pixman 0.46.4. This follows
the retained X server 1.7.7 `render/matrix.c:76-81` delegation. The existing
private `pixman_transform_t` declaration uses upstream's named struct tag
and explicit int32_t fields (same layout). The wrapper copies fields to
avoid incompatible pointer aliasing. Original server inputs are unchanged;
the new pristine pixman source, pin and generated selection M1 are recorded
in `third_party/pixman/{README,PATCHES}.md`. Native NDEBUG and explicit NULL
checks introduce no panic/abort dependency. The independent rational test
keeps assertions and ASan/UBSan enabled; failure-output semantics match
pixman. The native server compiles the new unit once; source-stage import
oracles narrow accordingly. Existing test-only failure aliases were removed
so raw nm and links exercise the real shared definition.

## General packed shadow rotation (fx-r300 continuation 6)

Retained `src/shrotate.c` is byte-identical to
`xorg-server-1.7.7/miext/shadow/shrotate.c` in the pinned archive and the
online XQuartz tagged mirror. SHA-256:
`8e57c06d7c3dbdf70ba4461c904304ef36923c421fc7bf098e8d52922352a748`.
UPSTREAM.json/SHA256SUMS list it; its permission/copyright notice is retained.
It is compiled once as `xddx/gen/shrotate.c.inc` inside shared `shadow.c`.
No upstream file is modified. The deterministic view adaptations are:

- I1: use the shared server's includes and private native records.
- W7: read the zero-origin CPU shadow pixmap through its validated
  `devPrivate.ptr`/`devKind`/bitsPerPixel, as the existing W3 packed view.
- W8: name the implementation's internal core `xddx_shadow_rotate_core`;
  public `shadowUpdateRotatePacked` enters the shared guarded transaction.
- W9/W10: signed 64-bit source-word indices replace pointer traversal.
  Negative intermediate/past-row positions never form pointers outside
  the source; extreme padded strides cannot overflow a 32-bit temporary
  while walking the final output word's unused pixels.
- W11: refuse NULL, unaligned, empty/non-word bank windows and stop on a
  platform fault before writing. Damage survives and paired access unwinds.
- W12/W13: track the absolute output pixel in the rounded output word;
  synthesize zero only beyond the logical output width rather than reading
  pixels outside the source at odd-width/height reversed or quarter-turn
  edges. Define the whole-word shift as zero for bpp=32, avoiding C's shift
  by the type width. In-range traversal/word expansion/directions are unchanged.
- W14: initialize the returned bank size before every callback. A callback
  that omits this output cannot reuse a previous bank's length or expose
  an uninitialized size; W11 refuses it and retains damage.

| ID | Adaptation | Rationale |
| --- | --- | --- |
| W7 | shrotate.c | Read the zero-origin CPU shadow pixmap's validated devPrivate.ptr/devKind/bitsPerPixel instead of fbGetDrawable (as W3). |
| W8 | shrotate.c | Rename the definition to the private core xddx_shadow_rotate_core; the public shadowUpdateRotatePacked enters the guarded transaction. |
| W9 | shrotate.c | Declare the source position as signed 64-bit word indices instead of FbBits pointers. |
| W10 | shrotate.c | Compute the first source line as an index; no pointer is formed outside the source. |
| W11 | shrotate.c | Refuse NULL, unaligned, empty or non-whole-word bank windows and stop on a platform fault before writing; latch shadow_window_failed. |
| W12 | shrotate.c | Track the absolute output pixel of the rounded output word. |
| W13 | shrotate.c | Read no source pixel for the word-rounded output padding beyond the logical width; a whole-word bpp (32) shifts by zero, not by the type width. |
| W14 | shrotate.c | Reset the returned bank size before every window callback. |

The native binding accepts this routine's 1/4/8/16/32-bit inputs and the
pinned `shadowAdd` degree-to-RandR normalization (0/90/180/270). It checks
one rotation plus optional reflections and reuses the existing VT/instance,
damage, reentrancy and scoped-placement-view contract. The upstream generic
word algorithm does not implement 24-bit rotation; ordinary packed 24-bit
uploads remain supported. This service does not register a CRTC compositor,
Render shadow, whole-VRAM owner or successful native KMS activation.

The independent scalar oracle covers 5,760 size/format/transform/bank/damage/
pitch cases and 2,189,952 byte/guard comparisons, four extreme-stride metadata
cases (INT_MAX rounded down to word alignment), plus access, VT, recursive
callback, invalid-bank and teardown paths with ASan/UBSan. The source-stage
raw nm and sibling/module links audit definitions before symbol localization.

## Shared RandR transform service (fx-r300 continuation round 8)

Reverified the already retained pristine `randr/rrtransform.c` and
`randr/rrtransform.h` against the same xorg-server 1.7.7 archive. Their byte
hashes and original paths remain in UPSTREAM.json/SHA256SUMS. No upstream
file, archive, version or hash is changed by this continuation. The native header
restores the full consumed RRTransformRec, including filter parameters and
geometry, using the existing floating matrix record. It exposes the original
lifecycle/classification API and a checked native compute entry point.

- **I1** comments the source includes, as for the other views.
- **R1** uses the existing `struct pict_f_transform` name in the selected
  source; its matrix field layout matches the pinned pixman helpers.
- **R2** changes integer `abs(double)` in RRTransformRescale to floating
  `fabs(double)`. Fractional maxima must not be truncated before rescaling.
- **R3** gives the six original exported definitions private core names and
  static linkage, with their internal SetFilter calls adjusted. Checked
  wrappers own the native boundary. Original composition order, arithmetic
  and overflow rescaling otherwise remain intact.
- **R4** removes trailing whitespace in the generated view only.
- These four were labelled T1-T4 until fx-r300 continuation 14. T1-T8
  already identify the `fi1236.c`/`msp3430.c`/`tda9885.c` rows above, so
  the generator and the table now use R1-R4. No generated code byte changed;
  only the view's `Patches applied` comment did.
- Native wrappers check NULL/negative/overflowing parameter sizes before
  allocation, keep deep-copy/alias-safe replacement and OOM rollback, avoid
  zero-length memcmp on NULL parameters, initialize the whole record, and
  reset it after finalization. Filters remain borrowed server records. A
  malformed transform or a rank-losing fixed conversion leaves the checked
  outputs untouched; the classification-only upstream entry latches the
  ordinary native fault for such input. No new panic path is introduced.
- CRTC creation initializes both transform records; destruction finalizes
  both. The existing identity-only CRTC path now uses the checked shared
  matrix service and keeps its prior shadow/compositor refusal.

| ID | Adaptation | Rationale |
| --- | --- | --- |
| R1 | rrtransform.c | Use the native `struct pict_f_transform` name; its matrix layout matches the pinned pixman helpers. |
| R2 | rrtransform.c | RRTransformRescale uses floating `fabs` instead of integer `abs` on a double maximum, so fractional maxima are not truncated. |
| R3 | rrtransform.c | The six exported definitions become static private cores (internal SetFilter calls adjusted); checked wrappers in transform.c own the native boundary. |
| R4 | rrtransform.c | Remove trailing whitespace from the generated view only. No semantic change. |

The independent host oracle covers composition/forward/inverse geometry for
all rotation/reflection combinations and affine/projective client matrices,
filter ownership, aliasing, OOM, malformed input, overflow/rescale and CRTC
cleanup. The raw-object nm, target instruction and real sibling/module link
checks remain required before any production admission.

## Render picture layer (fx-r300 continuation 20)

`render.c` includes generated views of whole functions of the pinned
`render/picture.c` (SetPictureToDefaults, CreatePicture,
xRenderColorToCard32, createSourcePicture, CreateSolidPicture, ChangePicture,
transformIsIdentity, SetPictureTransform, ValidateOnePicture,
ValidatePicture, FreePicture, ReduceCompositeOp, CompositePicture,
PictureMatchFormat), `render/filter.c` (the filter-name table, filters,
aliases, convolution validation, SetPictureFilter, SetPicturePictFilter),
`render/mipict.c` (miCreatePicture through miComputeCompositeRegion; the
selection of miDestroyPictureClip runs on through miChangePictureClip,
because upstream closes the former with `}` followed by blanks),
`dix/dixutils.c` (ISOLatin1ToLower, CompareISOLatin1Lowered) and
`exa/exa_render.c` (exaOpReadsDestination, exaGetPixelFromRGBA,
exaGetRGBAFromPixel). The five sources are imported byte for byte
(UPSTREAM.json, SHA256SUMS). Names defined outside the selected functions
(`NEXT_VAL`/`NEXT_PTR`, `BOUND`, filter.c's name table) and the protocol
constants are the including unit's vocabulary, each citing its pinned
header. fbpict.c's fbComposite is split at its one hand-over between the
X records and pixman (`render.c` / `render_pixman.c`, both citing the
upstream lines); exaComposite's driver dispatch is ported in `render.c`
with the upstream lines cited. Design: `docs/design/f7-family-radeon-r300.md`
21.31.

| ID | Adaptation | Rationale |
| --- | --- | --- |
| K1 | picture.c `CreatePicture` | A drawable other than a pixmap, or a screen without a Render private, is refused with BadMatch before any allocation. The native server has no windows; the window branch would dereference window privates the stub record does not have. |
| K2 | picture.c `CreatePicture`, `FreePicture` | The window branches (picture chained on the window private; unchained on free) are removed; K1 makes them unreachable. |
| K3 | picture.c `FreePicture` | Free `filter_params` with the picture. 1.7.7 leaks them (SetPicturePictFilter allocates them; FreePicture never frees them); a rotated CRTC with a convolution filter would leak per redisplay. |
| K4 | mipict.c `miValidatePicture` | The window composite-clip branch is compiled out (`#if 0` around it and its `else`); pixmap clipping is unchanged. K1 makes it unreachable. |
| K5 | picture.c `xRenderColorToCard32` | The 16-bit alpha is converted to CARD32 before `>> 8 << 24`: the promoted int shift into bit 31 is undefined (C99 6.5.7; UBSan reported it on an alpha of 0x8000). The value is unchanged. |


## CRTC rotation shadow, xf86Rotate.c (fx-r300 continuation 20, pixman step 4)

`rotate.c` includes a generated view of whole functions of the pinned
`hw/xfree86/modes/xf86Rotate.c` (xf86RotateCrtcRedisplay,
xf86CrtcDamageShadow, xf86RotatePrepare, xf86RotateRedisplay,
xf86RotateBlockHandler, xf86RotateDestroy, xf86RotateFreeShadow,
xf86RotateCloseScreen, xf86CrtcFitsScreen, xf86CrtcRotate), imported byte for
byte (UPSTREAM.json, SHA256SUMS). `compGetWindowVisual`/`compWindowFormat`
(window helpers) are not selected. `EnableLimitedSchedulingLatency`/
`DisableLimitedSchedulingLatency` are native no-ops in `rotate.c` (no client
scheduler); `rotate.c` silences `-Wunused-but-set-variable` around the view
(1.7.7's unused `rotation_active`). `xf86CrtcRotate` is a checked wrapper in `rotate.c` around the
upstream body (X4); `crtc.c` calls it from `xf86CrtcSetMode`/
`xf86CrtcSetOrigin` as `xf86CrtcSetModeTransform` (1.7.7 :329) and
`xf86CrtcSetOrigin` (:418-420) do, when the CRTC is or becomes transformed;
`randr.c`'s `xf86CrtcCloseScreen` calls `xf86RotateCloseScreen` (:745).
Design: `docs/design/f7-family-radeon-r300.md` 21.32.

Continuation 20 kept two 1.7.7 rotation defects as pinned; continuation c21
backports both upstream fixes as listed patches R5 and X8 (lead decision
2026-11-29, see the next section).

| ID | Adaptation | Rationale |
| --- | --- | --- |
| X1 | xf86Rotate.c `xf86RotateCrtcRedisplay` | The composite source is the screen pixmap (`GetScreenPixmap`) with the root visual's format (`xddx_root_picture_format`, PictureMatchVisual for the root visual), not the root window: the native server has no windows (K1). Without a compositing manager the root window with IncludeInferiors reads the screen pixmap's pixels. |
| X2 | xf86Rotate.c `xf86RotateCrtcRedisplay` | Return when the CRTC has no shadow pixmap (`shadow_create` failed in `xf86RotatePrepare`, which 1.7.7 does not check) or no root format: 1.7.7 would build a picture on a NULL drawable. The next prepare retries `shadow_create` and damages the whole CRTC. |
| X3 | xf86Rotate.c `xf86RotateCrtcRedisplay` | Free the source picture when the destination picture or `SetPictureTransform` fails (1.7.7 returns and leaks it at every redisplay). |
| X4 | xf86Rotate.c `xf86CrtcRotate` | Renamed `xddx_xf86CrtcRotate_core` (static): `rotate.c` exports `xf86CrtcRotate` as the checked wrapper (16-bit geometry, a shadow only on a Render screen with the driver's three shadow hooks, the fault latch after the driver callbacks). |
| X5 | xf86Rotate.c (four calls) | `pixman_f_transform_bounds`/`pixman_transform_bounds` are called as `xddx_f_transform_bounds`/`xddx_transform_bounds`: the pinned pixman bodies (pixman-matrix.c M1 selection, transform.c) behind corner range checks. The kernel also links the whole pixman library under the upstream names (render_pixman.c), so the server's copies keep private names. |
| X7 | xf86Rotate.c `xf86RotateFreeShadow` | Renamed `xddx_xf86RotateFreeShadow_core` (static); `rotate.c` exports `xf86RotateFreeShadow`, which returns when the screen has no CRTC configuration (a driver's LeaveVT after a failed or 2D-only start; ATI's `RADEONLeaveVT_KMS` calls it with `HAVE_FREE_SHADOW`). 1.7.7 dereferences the configuration unconditionally. |
| X6 | xf86Rotate.c `xf86RotateCloseScreen` | After destroying the shadows, unregister and destroy the rotation damage and restore the wrapped `BlockHandler`, even while a CRTC is still transformed (1.7.7's `xf86RotateDestroy` then returns early). Otherwise the next server generation would keep a damage pointer the generation's damage release freed and a stale wrap. Upstream later reached the same end differently: `61afe950e6a1` (2014, the damage is destroyed with the screen pixmap, close forgets it) and `3319e7041ff8` (2014, the block handler unwraps itself when no damage remains); the native screen pixmap is borrowed, never destroyed, so close releases it explicitly. |


## Backported upstream rotation fixes (fx-r300 continuation c21)

Lead decision (directive fx-r300 c21, 2026-11-29): the X server stays on
1.7.7 (owner decision 2026-11-28); bug fixes from later upstream releases are
backported as listed patches. Both commits were read from the xserver
history (GitHub mirror `freedesktop-unofficial-mirror/xorg__xserver`,
read-only); no upstream file, archive or hash changes. Design:
`docs/design/f7-family-radeon-r300.md` 21.32 and 21.33.

- `80d1a548d6ce` (Keith Packard's RandR code, commit 2010-06-22, "rotation:
  fix cursor and overlap of one pixel", first in 1.9.0). `RRTransformCompute`
  translates a quarter turn by `height` (not `height-1`), a half turn by
  `width`/`height`, and each reflection by the whole extent, so a rotated
  CRTC shows the frame without the one-pixel shift and the transparent edge.
  The same commit changes `xf86_crtc_set_cursor_position`: the hotspot
  pixel's centre `(x + HotX) + 0.5` goes through `f_framebuffer_to_crtc` and
  the result is floored (1.7.7 transformed the corner and rounded with
  `floor(v + 0.5)`). On this server that branch is H2's native glue
  (`cursors.c` `xddx_crtc_position` -> `transform.c`
  `xddx_transform_position`), so the cursor half is a native change, shared
  by every port's cursor; `xddx_cursor_transform_test.c` (point oracle,
  positioning, and the new hotspot-on-the-scanned-out-pixel check for all 16
  rotations/reflections) and `xddx_randr_transform_test.c` carry the new
  expectations.
- `245cb8e94fd1` (2011-10-03, first in 1.12.0): only its `xf86RotateDestroy`
  hunk. The damage cleanup returns while a CRTC still has a shadow
  (`rotatedData`), not while one still has `transform_in_use`, which
  `xf86CrtcRotate`'s identity branch clears only after calling
  `xf86RotateDestroy`; the rotation damage no longer outlives an unrotation.
  The commit's other change, the `driverIsPerformingTransform` member
  (`XF86_CRTC_VERSION` 4) with its `xf86CrtcRotate`/cursor branches, is a
  1.12 driver ABI addition: the pinned 1.7.7 `xf86CrtcRec` does not have the
  member and no pinned DDX (ati 6.14.6 included) sets it, so it is not
  carried. In 1.7.7 every transformed CRTC has a shadow, so keying on
  `rotatedData` changes only the unrotation order defect.

| ID | Adaptation | Rationale |
| --- | --- | --- |
| R5 | rrtransform.c `RRTransformCompute` | Backport of `80d1a548d6ce`: rotation offsets `height`, `width`/`height`, `width` and reflection offsets the whole extent instead of `-1` (ten replacements, each line as the upstream commit writes it). The cursor half of the commit is native (H2 glue, `transform.c`). |
| X8 | xf86Rotate.c `xf86RotateDestroy` | Backport of the `xf86RotateDestroy` hunk of `245cb8e94fd1`: keep the rotation damage while any CRTC still has `rotatedData` instead of `transform_in_use`. `driverIsPerformingTransform` (1.12 ABI) not carried. |

## fx-gpumerge round 6: one native pixmap CopyArea

No retained upstream file changes. `xddx/gc_copy.c` is the shared pixmap
port of `mi/micopy.c`'s clipping and band/rectangle ordering. Its one
`xddx_exa_copy_boxes` backend follows `exa/exa_accel.c`'s `exaCopyNtoN`
including `EXA_TWO_BITBLT_DIRECTIONS`, `exaMarkSync` and the
`ExaCheckCopyNtoN` CPU-access fallback. The server has pixmap drawables
only, so drawable offsets are zero. ATI's private copy-only GC is removed;
every DDX uses these same scratch-GC entry points. Native synchronous
providers can additionally fence through their `sync_pixmap` hook.

## fx-chromeops: conditional XVideo compilation vocabulary

Import the complete unmodified 1.7.7
`hw/xfree86/common/xf86xvpriv.h` (SHA-256
`49035e77baae5b8b474d267ad292769642be5056a3eed63a404b13b812fca8b3`)
from the retained authenticated server archive. Native privates.h selects
the existing single DIX implementation; DestroyWindowProcPtr and NameForAtom
use the existing server signatures. XvMC's MPEG-1 and overlaid-surface
protocol flags are both 1, as in the upstream XvMC.h. This is vocabulary for
compiling the whole conditional VIA unit, not an XvMC resource service.
The protocol constants are checked against upstream videoproto 2.3.2
`XvMC.h`, SHA-256
`aa0c708ce394aedb18f72f6382ff7bd08734e25eace1a52f778cec5cf6aa5420`
([pinned file](https://github.com/freedesktop-unofficial-mirror/xorg__proto__videoproto/blob/videoproto-2.3.2/XvMC.h)).

## fx-chromeops: complete native XvMC server services

The generator now compiles all of pinned 1.7.7 `xf86xvmc.c`, and the entire
`Xext/xvmc.c`, including every protocol handler and resource destructor.
`reference/xvdix.h` supplies the original complete DIX records. These new
pristine files are extracted from the retained authenticated 1.7.7 archive;
UPSTREAM.json and SHA256SUMS record their bytes. Whole protocol headers live
in the shared videoproto 2.3.2 import, with their own provenance/hashes.
Only generated MC views normalize indentation and trailing whitespace;
pristine imported bytes remain unchanged.

| ID | File | Native adaptation |
| --- | --- | --- |
| MC1 | xvdix.h | Name two anonymous records for the existing native forward declarations; reuse its identical existing XvRationalRec and the three already declared native pointer typedefs, without C11-only repeated typedef declarations. No record fields/layout are changed. |
| MC2 | xf86xvmc.c | Whole DDX bridge: bind the actual XvMCScreenInit service; check private allocation, roll back the CloseScreen chain and both records on every failure, clear private pointers on close and retain all backing while children/owner prevent retirement. The public entry validates records and requires the native owner's explicit binding before invoking the whole core. |
| MC3 | xvmc.c | Whole extension: resource numbers and event/error bases belong to each native server; reserve DIX resource storage before DDX creation, commit before replying, preserve child reference counts on failed reply registration, reject foreign/duplicate IDs, zero protocol padding, validate geometry/refcount/reply bounds, and propagate refused destruction. Screen/private/extension failures roll back; CloseScreen refuses live children or denied owner retirement. Reuse type/extension registrations across failed ScreenInit retries. Express the original implicit CARD32 ID/count conversions explicitly for strict host sign-compare checking, retaining high-bit IDs. No decoder or device register logic is replaced. |
| MC4 | xvmc.c | Invoke the original void DDX destructors from the native resource guard before unlinking DIX names. Reserve retirement records before GPU allocation; cancel them on creation refusal. Keep original reference-count/free bodies, releasing bookkeeping with the final upstream record. Failed child/context destruction retains IDs, client identity and references; a completed child or device callback is never repeated after subsequent context/authority refusal. Retiring records permit cleanup only. The existing per-port release proof prevents clearing a transport fault from bypassing private quarantine. No device algorithm changes. |

Native storage glue (no generated patch ID): `xddx/xvmc.c` adds kernel-only
access to the actual active client's typed surface/subpicture on the expected
screen. Check generation/VT and owner idle, refuse retiring resources,
exclude same-screen resource mutation/reentry around a trusted callback,
and recheck client/authority/faults afterwards. No upstream protocol/resource
body or public ABI changes; no decoder, client pointer or raw device mapping
is supplied.

The small `xddx/xvmc.c` adapter borrows real registered XVideo port data and
uses the one native DIX resource database and copied extension dispatcher.
An explicit generation-bound owner callback authorizes every operation and
retirement; initialization alone is no GPU authority. No socket, raw client
MMIO mapping or successful DRI1 provider is introduced. VIA's whole DRI
screen/client lifecycle and secure libchromeXvMC frontend remain unconnected.

## fx-chromeops: native DRI1 entity and screen transaction (DRI-N1)

Import complete, pristine `hw/xfree86/dri/dristruct.h` from the same retained
1.7.7 archive. `xddx/dri_generate.py` selects all complete screen/entity,
context, drawable, tree, VT lock and record functions of `dri.c`. The Linux
SIGIO transport and Linux module/configuration callbacks are platform
boundaries. Native initialization requires an explicit owner and the
upstream kernel-swap personality: VIA's existing native ioctl path already
preserves each client image and restores the 2D baseline synchronously.
Other swap personalities refuse initialization; no successful SIGIO service
is substituted. The DRI2 master entry points retain their previous native
implementation when no DRI1 authority is installed.

DRI-N1 borrows the existing lock SAREA without zeroing its live client data,
records its actual extent, uses nonallocating private reads on absent
screens, bounds context sizes, checks private/tag allocation, rolls back
failed context creation and checks lock/unlock results before changing
nested lock counts. Close failures latch a private quarantine and retain
subsequent backing; a generic fault clear cannot retry a partially completed
close. A live-screen flag prevents arena cleanup without dereferencing
private storage after that arena has been freed. Restore the lower
DestroyWindow callback even when it is NULL. The drawable lock retains the
upstream compare/exchange loop, with a time/attempt bound and bounded growth;
an expired lock faults instead of stealing the lock. No new panic path.

Final integration audits optional native entry calls before upstream private
macros/indexing: null/out-of-range close, finish and device-info refuse
before dereference; device-info validates all outputs before writing any.
Close/lock/unlock retain the original no-private no-op; an existing private
still requires the active owner and original lock/quarantine checks. The
Radeon refusal fixture compares the complete constructor's eight upstream
default wrappers and exercises absent screens, invalid indices and unchanged
output sentinels. Canonical VIA DRI/master lifecycle and target/nm gates
regress these shared platform guards. Pristine source bytes stay unchanged.

Compile the complete original CRTC notification wrappers in the shared CRTC
view (guard a NULL configuration for notification). Extend the existing
native resource database's single-bucket query with the original
`LookupClientResourceComplex` next/value-before-callback rule. Context tags
belong to each shared libdrm descriptor and prevent premature close.
Complete libdrm 2.4.110 reserved-context, bus-ID and drawable wrappers join
LD1; validate counts and fix its reversed reserved-list error cleanup.
These are native storage/ownership adaptations, not VIA device algorithms.
No DRI1 client protocol, XvMC decoder frontend or runtime VIA admission is
claimed from the screen fixture alone.

| ID | File | Native adaptation |
| --- | --- | --- |
| DN1 | xf86Crtc.c | Compile the whole CRTC notification wrappers for DRI1. Notification checks an absent configuration before calling its registered observer; no mode or register sequence changes. |

DRI-N1 applies the original Xinerama gate in both native compile profiles,
using their common real enable flag. This keeps DRI instruction streams
configuration independent without changing the layout-safety oracle or
adding DRI functions to its exceptions. New owner hooks are appended to
the native service record. Context-size validation uses the allocation
record's integer-overflow bound, with no arbitrary context-size ceiling.
The host compilation view converts the original 32-bit XID/DRM handle
pointer tokens through `uintptr_t`, compares context handles in their
unsigned DRM type, and checks a nonnegative elapsed time before comparing
the unsigned timeout. Strict family builds retain their warning policy;
these conversions do not change the i386 protocol or device algorithms.

The private services record additionally carries a DRI1 retirement preflight
for external client references. The port checks it before any teardown;
busy preserves a usable screen for retry. The shared libdrm core supplies
the complete 2.4.110 `xf86drmMode.c:318–321` drmModeRmFB wrapper, using its
existing native errno service for the upstream DRM_IOCTL helper. A provider
without KMS returns the real ioctl error. The source remains authenticated
by the existing libdrm inventory; no successful KMS placeholder is added.

Native synchronous DRI1 request passes call the complete upstream
`DRIDoWakeupHandler`/`DRIDoBlockHandler`, checking the actual lock reference
count and preserving LeaveVT's retained lock while away. OpenChrome uses
these shared helpers around its native operations and after initial screen
entry; closing with live clients refuses before acquiring/changing state.
This supplies the ordinary X request/wait lock boundary on the native
presenter. It neither steals a client lock nor reimplements context swaps.

Native XvMC reference access additionally resolves target/past/future surfaces
atomically: all IDs belong to the active client, expected screen and the same
original context. A trusted callback borrows all records under the existing
resource mutation/reentry guard and captured retirement authority. Generation,
client and fault postconditions apply after it returns. This is native
transport/lifetime glue, with no new generated patch ID or upstream-source
change. Generic and actual VIA module fixtures cover the boundary.

Native context access uses that same typed DIX lookup and exclusion for
the original XvMC context (fx-chromefin Part 4). Validate active client,
screen, VT, original owner retirement proof and nonretiring context before
the trusted callback; reject mutation/reentry while it runs, and check
client/generation/fault after return. Generic tests cover null/foreign IDs,
VT/owner refusal, nested access, callback failure, late fault/generation
loss and retained destruction. This is native platform glue, with no
new generated patch ID, upstream record, SDK ABI or device algorithm.

The shared native XVideo dispatcher optionally returns the actual DDX
PutImage reply in addition to its original native error. Validation before
the callback leaves that output unchanged, and the original entry's error
and synchronization semantics are unchanged. This preserves VIA XvMC's
defined deferred-attribute reply 1 without concealing a missing callback or
fault. Shared fixtures cover unchanged sentinels, success, actual refusals
and a late callback fault. The native VIA fixture covers two contending
contexts and restoration of the deferred attributes on the next display.

Native XvMC CPU updates (fx-chromefin Part 5, no generated patch ID) extend
the existing typed context/surface access with a distinct stage and commit.
The trusted stage can fail; client, fault, active VT and generation are
rechecked before the commit. The commit only copies CPU metadata and cannot
allocate, invoke device/owner services, reenter the server or retain borrowed
records. The resource/reentry guard remains held through that final copy.
Original screen/protocol/destructor functions and source pins are unchanged.
Generic fixtures reject staging errors, late faults/generation/VT loss and
reentry; canonical VIA fixtures retain matrices on late authority refusal,
including after the actual module has completed the submitted frame.

Native XvMC mixed-child CPU updates (fx-chromefin Part 6, no generated patch
ID) extend that same transaction to typed surface/subpicture sets under one
original parent. Trusted commits copy only inline CPU metadata, keeping the
resource/reentry guard held. The single-child access postcheck now also
requires active state/vtSema after the final owner callback, matching the
context and multi-child transactions. Original 1.7.7 extension/bridge bodies
and hashes are unchanged. Generic fixtures cover wrong types, foreign clients,
distinct parents, staged failure, late fault/generation/VT loss and attempted
retirement/nested access during commit. VIA's whole original frontend
functions use this existing shared service for native metadata publication.

## 2026-12-21 — fx-chromerec Part 2: retained DOS display lifetime

Shared optional native vt_snapshot storage hook after DRI/client exclusion and the original engine/decoder waits, before original LeaveVT. Snapshot refusal aborts native preparation before hardware changes. Explicit XvMC generation rebind requires the original away/retained screen, no fault, no VT and no active resource callback. Original whole X.Org 1.7.7 DRI/XvMC definitions and generated views unchanged.

Source/version/immutable URLs are in UPSTREAM.json, section
`fx_chromerec_part2_2026_12_21`. No pristine source bytes change.
No failed restore, later idle answer or retained-session success certifies
recovery of a hung GPU or release of its quarantine. Exact host evidence
and remaining obligations are in `docs/validation/fx-chromerec.md` and
`build/codex/chromerec-report.md`.

The storage callback checks the complete active owned inventory and refuses foreign overlapping owners before LeaveVT. Common CPU/DOS aperture authority and native private VRAM authority never coexist; original DIX IDs and client records survive the physical storage transfer.

## 2026-12-21 — fx-chromerec Part 3: common retained recovery scope

Optional native recovery hooks and shared DRI provider phases exclude new
clients while retaining original X.Org records. The native scope composes
whole device callbacks, verifies device work, publishes retained storage,
and only then restores admission. A failed attempt preserves its fault and
quarantine. The same scope handles a verified return from DOS without a
second mode change or generation change.

Original X.Org 1.7.7 DRILock/DRIUnlock normalize the retained server lock so
the next Mesa lock takes the ctxOwner lost-context path. No pristine source
or generated original view changes. Source identity and protocol research
are in UPSTREAM.json `fx_chromerec_part3_2026_12_21`.

## 2026-12-21 — fx-chromerec Part 4: original DRI lock across recovery

Whole original X.Org 1.7.7 DRI lock/unlock/block/wakeup functions and their
generated views remain unchanged. The native server acquires DRILock
before provider PREPARE closes admission, verifies its actual shared lock
ownership, and keeps it through STOP/init/START/device tests/publication.
Original DRIUnlock and, for a retained native VT request, its original block
handler release the corresponding references only after the certificate.
A bounded lock refusal restores the earlier fault and performs no hardware
step. Provider-preparation failure releases a newly acquired ordinary
server lock; a retained VT keeps its existing lock. No whole userspace
SAREA restore is part of recovery. Source identity, native adaptation and
regression evidence are in UPSTREAM.json `fx_chromerec_part4_2026_12_21`.


## fx-chromerec Part 5 — 2026-12-21 (review r2)

Native recovery invokes original DRIUnlock after provider ABORT with hardware admission closed by lost and clients_paused. The lock is not retained on a failed recovery. Unlock count (1..2), locking context and actual SAREA holder are checked before COMMIT. COMMIT failure takes ABORT/unlock too; the checked successful commit and unlock have no intervening yield or callbacks. No original function or generated body is modified.

Primary source and host evidence: `docs/validation/fx-chromerec.md`.

If the preflight itself fails on nesting, ABORT normalizes the verified server holder to one reference and calls original DRIUnlock. It never unlocks a foreign holder. Host tests inject excess references through original DRILock, require no provider COMMIT, and check the actual shared lock is released after ABORT.


## fx-chromerec Part 6 — 2026-12-21 (review r3)

Native dri.c/xddx_dri.h and xddx.h retain the ordinary server lock and
provider admission through native DOS return postconditions; server.c
defers ENTER_COMMIT (or recovery COMMIT) until that transaction completes.
Definitive abort runs original DMA cleanup through the existing provider
and original DRIUnlock with clients lost/paused. Native drm.c accepts the
provider's budgeted LOCK contention without the generic retry-timeout fault;
dri.c reports busy so 2D and LeaveVT can retry before hardware work. Recovery
lock contention also precedes common render recovery admission.

Before COMMIT, recover_unlock_ready checks dri_native_authorized as well as
reference count/context/holder. After COMMIT, a nonzero unlock result keeps
the certificate and records xddx_recover_unlock_failed. Generated whole
X.Org 1.7.7 functions remain unchanged. See the Part 6 UPSTREAM key and
docs/validation/fx-chromerec.md for primary sources and tests.

Private xddx_services.h adds ENTER_VERIFY without changing existing event
values. Native return_lock runs after provider ENTER_PREPARE restores the
trusted SAREA snapshot, since away userspace can overwrite its alias.
server.c keeps provider ring/lost/pin/staging verification immediately after
EnterVT; only admission COMMIT is deferred.

Native server.c xddx_leave takes the ordinary DRI wakeup reference
(xddx_dri1_resume, original DRIDoWakeupHandler/DRILock) after provider
authorization and before LEAVE_PREPARE, so original LeaveVT runs with the
server lock held as in X.Org's dispatch loop and waits for a client holder
through the provider budget. It is a no-op when the port already resumed
(chrome_port work_begin) and for families without a DRI screen private
(only VIA supplies dri1_authorize/dri1_vt).


## fx-chromerec Part 7 — 2026-12-22 (review r4)

The generated DRIUnlock (dri_generate.py, regenerated
gen/dri_native.c.inc) checks `dri_native_holder`, the screen's own DRI1
identity, instead of `dri_native_authorized`, which also requires the
current display generation. Linux v6.1.100 registers DRM_IOCTL_UNLOCK as
DRM_AUTH only (drm_ioctl.c:611), so the server's own release never depends
on a pause or generation gate; taking the lock (DRILock) keeps the full
authorization. Native xddx_dri1_pause uses the same holder identity before
releasing and still reports -EIO when the authorization is gone afterwards.

Native dri.c adds `xddx_dri1_lock_depth` and `xddx_dri1_recover_rollback`,
which call original DRIUnlock at most twice, only while the reference count
is above the recorded depth, and stop if a call does not decrement it. This
is the rollback the openchrome recover_owned uses when common render
recovery admission refuses; a retained LeaveVT reference survives it as
server.c:733 keeps it. Whole generated X.Org 1.7.7 function bodies are
unchanged apart from the recorded authority check.

Primary sources and host evidence: `docs/validation/fx-chromerec.md`.
