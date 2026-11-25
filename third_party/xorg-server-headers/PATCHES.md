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

## SiS native EDID parser (fx-ddxsis)

`src/interpret_edid.c` (`hw/xfree86/ddc/interpret_edid.c`) is imported byte for
byte, with its original notices, into the shared inventory, and compiled
once in the shared layer (`xddx/build.py` SHARED, fx-xddxinteg). `xddx/edid.c`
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
file is modified. `xddx/i2c.c` includes the I2C implementation (since
fx-xddxinteg its native view N2 below) with an initialization wrapper (enabled
by the family hook `xddx_driver_i2c`) and a lifetime cleanup hook
(`xddx_i2c_forget`); its strcmp dependency uses a private helper.
The CRTC/output and mode-list services are implemented once in `xddx/crtc.c`
against the pristine interface. The single-desktop profile has no RandR client
protocol or rotation requests. All device register callbacks stay in the DDX.


DDC view D1 (`xddx/gen/ddc.c.inc`, generated by `xddx/generate.py`): preserve
the old EDID pointer when extension-buffer reallocation fails, free it and
return NULL rather than dereference a failed allocation. The including DDC
wrapper provides inert SIGIO exclusion (there is no POSIX SIGIO source in
this presenter-serialized server). No upstream DDC/I2C transaction sequence
is replaced. `xddx_driver_i2c` and `xddx_driver_halt_on_fault` default false;
R128 opts into the new I2C initialization and latched-fault access suppression.
Existing family policies remain as before. Indirect PLL index writes may
preserve the wait budget through the optional `xddx_wait_preserve_write` hook.
The shared cursor service checks the opted-in fault exclusion before its CPU
upload to VRAM, which cannot be suppressed by the register-access wrappers.
This changes platform dispatch only; no upstream cursor sequence is edited.

| Id | File | Upstream | Port | Reason |
| --- | --- | --- | --- | --- |
| D1 | `ddc.c`, `xf86DoEEDID` | Assign `xrealloc` directly to the live EDID pointer | Assign to a temporary; on failure free the old block and return NULL | A bounded kernel allocation failure must not become a NULL write during extension acquisition. |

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
  a stalled-clock loop in the delay itself.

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
both now live in the `xddx/i2c.c` wrapper of fx-ddxr128 (hook
`xddx_driver_i2c`, which Trident defines), so the view carries only N2. The tracked allocator invokes it before a screen
owner or the whole server is freed. This preserves earlier drivers' native
I2C capability choice and prevents a stale global bus list across arena
lifetimes. The cross-driver ASan regressions exposed that ownership gap.
Default host gates still run their i386 models; `CIUKI_DDX_NATIVE_ONLY=1`
only selects native model execution for a constrained host, without changing
source compilation, goldens or sanitizer settings.
