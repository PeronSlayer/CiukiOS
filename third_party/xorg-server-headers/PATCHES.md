# xorg-server 1.7.7 files vendored for the DDX ports: changes to upstream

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
| I5 | `xf86I2CBusInit` | Reject NULL buses; require the private link-time `xddx_native_i2c_enabled()` capability. Default false preserves existing reviewed ports; a new port enables it after qualifying pin resources and newly reachable probes. Mach64 registration success otherwise enables TV-addon probing and changes reviewed register sequences. The protocol fixture explicitly enables the capability. |
| I6 | `xf86I2CBusInit` | Revalidate callbacks if `I2CWriteRead` is the generic implementation, too. Upstream sets it before validation, so a retry after failed initialization could otherwise register a bus with missing callbacks. |

The wrapper's `xddx_i2c_forget_screen` unlinks bus/device records through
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
| D1 | DDC1, E-EDID and DisplayID entry points | Require private `xddx_native_ddc_enabled()` (weak false), a live server and valid screen index before dereferencing `xf86Screens`. I2C readers also require non-NULL bus and transaction/address/stop callbacks. Existing ports retain reviewed behavior; enabling readers does not enable module loading. |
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
