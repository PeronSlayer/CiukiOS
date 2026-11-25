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
| N1 | `xf86Modes.c` | server mode utilities and X config parser | exact function bodies for HSync/VRefresh, default name, duplicate/equal, reduced blanking, list addition/pruning and monitor sync validation | Native monitor module needs those services; the X config parser and duplicate CRTC implementation are outside the native service role. |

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

## Native monitor capability and Cirrus compatibility (fx-ddxcirrus)

The Cirrus recipe selects `XDDX_NATIVE_DDC` in the single shared native
profile. Pristine 1.7.7 files added to this inventory are `xf86i2c.c`,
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
  `xf86IsPc98` is false; `xf86UnclaimPciSlot` changes no platform leases.
  `xf86GetOptValULong` reads a processed numeric option.
* `inputstr.h`/`xf86Parser.h` supply the shared opaque native vocabulary;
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
  more register writes. A 1,048,576-poll ceiling also bounds a frozen clock;
  timeout answers never establish CPU safety or authorize lease release.

No imported header/source was edited. All included-C definitions are
localized by each family's combined-object step and audited with nm and an
actual link of the six libraries.
