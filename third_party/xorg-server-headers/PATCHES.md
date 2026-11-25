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

## OpenChrome source-compilation inventory

Pristine xorg-server 1.7.7 headers `xf86Crtc.h`, `xf86RandR12.h`,
`xf86Parser.h`, `xf86Optrec.h` and `shadow.h` are imported once for the
OpenChrome 0.6.0 source compilation. Original paths and byte hashes are in
UPSTREAM.json and SHA256SUMS. They are not edited and no compilation-view
patch is applied to them. The shared xddx DIX wrappers supply the render,
RandR and Damage types those declarations reference. These are compilation
vocabulary; the corresponding services are still absent. This import does
not advertise a working RandR/EXA/OpenChrome runtime owner.

## Native I2C / DDC views (fx-ddxchrome round 2)

`src/xf86i2c.c`, `src/ddc.c` and `src/interpret_edid.c` are pristine imports
from `hw/xfree86/i2c/` and `hw/xfree86/ddc/` of the same 1.7.7 archive.
The common generator produces `.inc` views; native `i2c.c`, `ddc.c` and
`edid.c` provide the shared server vocabulary before including them.
The I1 include-comment transformation also applies to these three views.
Every further source edit is an exact-match entry in `xddx/generate.py`:

| Id | File / operation | Adaptation and reason |
| --- | --- | --- |
| I2C1 | `xf86i2c.c`, default delay | Use synchronous `xddx_usleep(usec)` instead of a wall-clock busy spin. Preserve delays, protocol and finite clock-stretch counts; a frozen clock cannot hang this delay. Driver-provided delay hooks stay intact. |
| I2C3 | `xf86I2CBusInit` | Require the per-port I2C capability, preserving the qualified refusal for ports that have not qualified their bus hooks. |
| I2C2 | `xf86I2CGetScreenBuses` | Check the fallible realloc before publishing it; free the old list and return an empty result on failure. X's fatal allocator is fallible here. |
| DDC1 | `resort`, absent header | Free both buffers before returning NULL. |
| DDC2 | `xf86DoEDID_DDC1` | Check the options allocation before memcpy. |
| DDC3 | `DDC2MakeDevice` | Check device allocation before dereference. |
| DDC4 | `DDC2MakeDevice` | Free a device whose registration failed. |
| DDC5 | `xf86DoEEDID` | Check extension-buffer realloc without losing the original pointer. |
| DDC6 | `xf86DoEEDID` | Reject a failed extension transfer, rather than publishing incomplete/uninitialized extension bytes. |
| DDC7 | `xf86DoEEDID` | Free raw data on checksum/interpretation failure. |
| DDC8 | `xf86DoEDID_DDC1` | Free raw data if interpretation fails. |
| DDC9 | EEDID entry point | Validate the screen index, screen pointer and bus before table access. |
| DDC10 | DisplayID entry point | Validate the screen index, screen pointer and bus before table access. |
| DDC11 | `GetEDID_DDC1` | Handle a failed sample allocation and free a sample buffer without a start bit. |
| DDC12 | `GetEDID_DDC1` | Free samples if the decoded block allocation fails. |
| DDC13 | `GetEDID_DDC1` | Zero the decoded buffer before shift/OR construction, avoiding reads of uninitialized bytes. |
| DDC14 | `GetEDID_DDC1` | Free decoded data on checksum failure. |
| DDC15 | DDC1 entry point | Validate screen index and pointer before table access. |
| DDC16 | `resort` | Free input if the output allocation fails. |
| DDC17 | `DDC2Read` | In addition to checksum validation, require the EDID header on base block 0. Extension headers remain unrestricted by this base-header check. |
| DDC18 | `TestDDC1` | Keep the unsigned callback sample in an unsigned variable. Removes a signedness warning without changing comparison bits. |

`xddx_i2c_clear` unregisters upstream buses/devices before their allocation
owner is discarded; it does not alter bus traffic. The native profile has no
SIGIO signal handler, so the DDC wrapper's signal-mask hooks have no action.
EDID parsing is otherwise unchanged. `xf86SetDDCproperties` remains refused:
RandR output/monitor-mode policy still needs its separate implementation.
Native EXA registration, screen-pixmap dispatch and the nonmoving linear BO
allocator are shared server glue in `xddx/{exa,fbman}.c`; they do not change
an upstream register sequence or implement X Render/pixmap migration.

I2C3 adds the `xddx_driver_i2c()` admission check at bus registration.
Its weak default refuses registration, preserving the existing ports'
qualified behaviour; the service model explicitly opts in. The future
OpenChrome descriptor must opt in only with its bus callback evidence.
This is the same shared module, not a family-private I2C implementation.

### Native mode service views (round 3)

The pristine `src/xf86Modes.c` and `src/xf86Mode.c` are from the same 1.7.7
archive. `src/xf86cvt.c` was already in the inventory. Native `modes.c`
supplies integer-only diagnostic formatting and checked default names.

| ID | Adaptation |
| --- | --- |
| MODE1 | Return NULL when duplicate-mode allocation fails. |
| MODE2 | Free the partial duplicate and return NULL if name allocation fails. |
| MODE3 | Select complete named H/V rate, width/height, duplicate, equality, append and status-string functions with their original notices; other mode/config parser functions are not compiled by this view. No selected function body is removed. |
| CVT1 | Reject invalid/nonfinite or unbounded CVT inputs before arithmetic, and return NULL on record allocation failure. |
| CVT2 | Free the CVT record and return NULL if name allocation fails. |

The complete pristine `xf86EdidModes.c` and `xf86gtf.c` join the single
inventory. Native `edid_modes.c` retains their mode/quirk policy and tables.
MODE3 additionally selects reduced-blanking detection and duplicate pruning.

| ID | Adaptation |
| --- | --- |
| GTF1 | Validate bounded dimensions/rate before GTF arithmetic and return NULL on allocation failure. |
| GTF2 | Free GTF record and return NULL on name-allocation failure. |
| EM1 | Return NULL on detailed-mode allocation failure. |
| EM2 | Free detailed-mode record and return NULL on name-allocation failure. |
| EM3 | Skip the HDTV standard-timing fixup if its CVT allocation failed. |
| EM4 | Return NULL for absent decoded EDID. |

| ID | Adaptation |
| --- | --- |
| EM5 | Cast the compile-time DMT table count to int for the existing int iterator; preserve the loop and keep native strict sign warnings enabled. |

`modes.c` binds GTF's `rint` name to the shared integer bit implementation
in native host and freestanding builds. This supplies the fixed rounding
contract without requiring a host libm dependency from existing DDX recipes.

| ID | Adaptation |
| --- | --- |
| CVT3 | Explicitly consume upstream's calculated VBackPorch temporary, retaining strict unused-variable diagnostics. |
| GTF3 | Explicitly consume upstream's calculated v_back_porch temporary. |
| GTF4 | Explicitly consume upstream's calculated v_frame_rate temporary. |

Native `xddx/crtc.c` adapts the 1.7.7 `xf86Crtc.c` registration, identity-mode
transaction, DPMS and EDID ownership sequences. Its source retains that file's
Keith Packard / Red Hat copyright and permission notice. Native differences:
bounded registration, checked allocation rollback, initialized unit gamma,
checked private-index allocation, missing-hook refusal, identity-only rotation,
latched-fault stops, array-mask repair on destruction, balanced raw EDID cleanup
and compat-monitor borrowing. It does not implement initial configuration,
RandR protocol/screen setup, transform/rotation storage or cursor fanout.
