# xorg-server 1.7.7 files vendored for the DDX ports: changes to upstream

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
The device-independent part of the server (dix, mi, fb, protocol headers),
libpciaccess and the C library subset are not vendored: the shared service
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
| I1 | All new full views | The established include-comment mechanism; wrappers supply the existing private native X vocabulary, parsed EDID header and pinned version macros. |
| E1 | `xf86Modes.c`, `xf86Mode.c` | Reproducibly select whole functions xf86ModeHSync, xf86ModeVRefresh, xf86DuplicateMode, xf86ModesEqual, xf86ModeIsReduced, xf86ModesAdd, xf86PruneDuplicateModes and xf86DeleteMode, retaining notices and original line locations. Configuration-parser, RandR and unrelated validation paths are not imported into the native server; its existing validation/CRTC implementation is unchanged. |
| E2 | Mode allocation/name creation; CVT, GTF and EDID detailed/HDTV modes | Recoverable checked allocation replaces fatal `xnf*` semantics. Every new record/name is checked before dereference, including CVT's HDTV fixup. xf86DuplicateMode frees its record if naming fails. A request-local failure latch discards incomplete staged policy. |
| E3 | `xf86EdidMonitorSet` | Rename upstream body to edid_monitor_set. The public wrapper validates the live screen, range counts and linear destination list; builds a fresh temporary mode list under the target arena owner; commits only on success. Existing default modes may be one contiguous allocation and are never passed to per-mode deletion. Caller EDID/raw buffers remain caller-owned. |
| E4 | `DDCModesFromEstIII` | Visit bit zero as well as bits 7..1, and reject reserved indices past the 44-entry table. Upstream misses one advertised mode per byte and can index beyond its table on malformed reserved bits. |
| E5 | `DDCModesFromStandardTiming` | Pass the actual array length: five timings for a detailed descriptor, eight for the EDID base. Upstream uses eight for both, reading beyond the last detailed descriptor. All timing calculations and selection rules are retained. |
| E6 | `xf86DeleteMode` | Free the record and name through `xddx_free_tracked`, which frees only live tracked blocks (fx-xddxinteg, from the fx-ddxsis deletion guard). Older ports keep their default modes in one compact pool with static names; upstream list unlinking is unchanged. Replaces the fx-ddxsis hand-written deletion and the fx-ddxr128/fx-ddxsis duplicates of the other selected helpers. |
| E7 | `xf86CVTMode`, `xf86GTFMode` | Reject dimensions outside 8..8192 x 2..8192, negative or nonfinite refresh and refresh above 240 Hz before the arithmetic (GTF also a zero rate); return NULL (fx-ddxchrome CVT1/GTF1, shared since fx-xddxinteg). Upstream's integer products could overflow and its float comparisons trust signalling NaNs. |
| E8 | `xf86DDCGetModes` | Return NULL for an absent decoded EDID before the vendor log line dereferences it (fx-ddxchrome EM4). |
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
the shared `xddx_rint` (`ciuki_sf_rint`). Native EXA registration, screen-pixmap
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
