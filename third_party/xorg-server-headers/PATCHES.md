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

## Native VBE DDC and recoverable allocation failure (fx-ddxintel)

`src/interpret_edid.c` is imported byte for byte from the pinned 1.7.7 archive
(`hw/xfree86/ddc/interpret_edid.c`); its original notice remains in the file.
`ciuki/generate.py` produces these native compilation views, with exact-match
checks and without changing the pristine inventory:

| View | Complete adaptation |
| --- | --- |
| `ciuki/vga_native.c` | Complete `src/vgaHW.c`, adding one NULL check after vgaHWGetHWRec's xnfcalloc. X normally exits on failure; this kernel profile returns FALSE. |
| `ciuki/native_vbe.c` | Original `src/vbe.c` beginning through complete vbeDoEDID, ending before GET_UNALIGNED2. Retains VBEInit, VBEExtendedInit, vbeFree, vbeProbeDDC, VBEOptions, vbeReadEDID, vbeDoEDID, original notices/macros/sequence. Removes Xarch.h and dpmsconst.h includes (the shared vocabulary already supplies endianness; no DPMS routine selected). Adds NULL checks after the three xnfalloc calls (VBE record, options, returned EDID) and takes their original error returns. Replaces strcpy(page,vbeVersionString) by memcpy of the same string including NUL, avoiding an additional freestanding libc dependency. The native profile exposes DDC only, not firmware modesetting. |
| `ciuki/native_edid.c` | Complete pristine interpret_edid.c, renaming xf86InterpretEDID to xddx_parse_edid (also its internal caller) so the shared public X entry validates header/checksum and manages failure ownership first. Defines fabs as __builtin_fabs beside string.h to provide its previously implicit declaration and lower it to a sign-bit operation without another library. All original floating arithmetic, fields, version checks and quirks are retained. |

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
| native_edid_modes.c | Complete xf86EdidModes.c. Remove unused Xatom/property/propertyst includes; replace the unused xf86Crtc include by shared xddx_modes declarations. Check detailed-mode and HDTV CVT allocations. Pass explicit standard-timing counts: eight base records; six raw descriptor records in a temporary array, or the five stored records when rawData is absent. This fixes the original eight-record read through the five-record ABI union and recovers the sixth raw record without changing its ABI. Established-III visits bit zero and bounds reserved tail bits to its actual table. CVT iteration skips empty entries and marks its returned modes M_T_DRIVER, matching the other EDID paths. |
| native_edid.c (additional changes) | CVT descriptor codes start at byte 6; height high nibble shifts by four; aspect uses bits 3:2 (00/04/08/0c); nonempty means any nonzero byte and empty codes do not stop later ones. The original base standard decoder is also rendered under xddx_decode_standard_timings with explicit count for the temporary descriptor array. Layout/count checks follow Linux v6.1 drm_edid.h and drm_edid.c drm_cvt_modes/drm_est3_modes/do_standard_modes; no Linux timing code is imported. |
| native_modes.c | Complete named routines from xf86Modes.c: xf86ModeHSync, xf86ModeVRefresh, xf86SetModeDefaultName, xf86DuplicateMode, xf86ModesEqual, xf86ModeIsReduced, xf86ModesAdd, xf86PruneDuplicateModes, xf86ValidateModesSync; xf86DeleteMode from xf86Mode.c. Original notices/#line locations retained; prepend shared declarations and check duplicate-mode allocation. Names are optional diagnostic allocations. |
| native_xf86cvt.c | Complete xf86cvt.c. Use shared declarations in place of xf86Modes.h's unused parser/RandR dependencies. Check the mode allocation; do not memcpy a diagnostic name when its allocation failed. Original byte encoding in notices is preserved. |
| native_xf86gtf.c | Complete xf86gtf.c. Same shared declarations and mode-allocation check. Add the formerly implicit rint declaration and resolve it to private xddx_rint from the existing pinned fdlibm import. |

The native server supplies bounded integer XNFprintf/xnfstrdup for mode
names; modeline printing is a diagnostic no-op like existing PrintModes.
It invokes original xf86EdidMonitorSet without X root-window properties,
validates sync/clock ranges plus the existing platform veto, and prefers
monitor timings to defaults at the same requested rounded rate.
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
