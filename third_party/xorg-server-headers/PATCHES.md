# xorg-server 1.7.7 files vendored for the DDX ports: changes to upstream

## Native multi-aperture and NV03 additions

The pristine inventory additionally imports `hw/xfree86/i2c/xf86i2c.c` and
`hw/xfree86/fbdevhw/fbdevhw.h` from the same pinned archive. The latter is
interface vocabulary only: Linux fbdev entry points return refusal.
`xddx/i2c_generate.py` generates the shared native views under
`xddx/ciuki/gen/`, separate from the firmware-profile `.inc` views:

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

## Native scan timing services (fx-ddxriva round 4)

The byte-exact `src/xf86EdidModes.c` and `src/xf86Modes.c` are retained for
comparison in the single server inventory, not compiled as another X server.
`xddx/ddc.c` adapts the integer `DDCModeDoInterlaceQuirks` CEA conversion and
`DDCModeFromDetailedTiming` tiny/stereo refusals with the upstream MIT notice.
The checked physical-address profile in `xddx/server.c` computes refresh as integer millihertz with the original
`xf86ModeVRefresh` interlace/doublescan factors before rounding. At equal
nominal refresh it prefers a native scan over its generated doublescan alias.
Legacy profiles and the default-catalogue predicate retain their previous
matching and register sequences; migrating them requires separate evidence.
The native mode records do not carry a VScan override. No GPU register recipe
or floating-point instruction is added; previous successful port digests
remain the regression oracle.
