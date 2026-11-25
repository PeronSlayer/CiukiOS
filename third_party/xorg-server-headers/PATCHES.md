# xorg-server 1.7.7 files vendored for the DDX ports: changes to upstream

**No upstream file is modified.** The imported files are taken byte for byte from
`xorg-server-1.7.7.tar.bz2` (SHA-256
`54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff`);
`UPSTREAM.json` gives each file's path in the release, `SHA256SUMS` its digest
and `src/kernel/drivers/video/xddx/generate.py --check` verifies them.
The exact release archive is retained here too, separately identified by
UPSTREAM.json's archive/archive_sha256 fields and covered by SHA256SUMS.
The Radeon provenance gate compares every imported file with its archive member.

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

## Radeon round 5: native modes, screen records and CRTC cursors

Added pristine complete randr/rrtransform.c and modes/xf86Cursors.c from the
same archive. U0 selects Init/Fini/Equal/SetFilter/Copy transform record helpers,
the pinned mode-transform/desired/single/closest-mode/prepare/disable/subpixel
functions, the pinned RandR12PreInit definition, and CRTC cursor conversion,
colour, viewport, image, visibility and initialization functions. Original
source lines and every notice are retained. Rotation/shadow transforms,
initial output configuration, and X cursor/input resource functions remain
unported. Native preflight refuses unsupported rotation/transform requests.

The native randr.c binding follows the pinned CRTC screen hook order and
CreateObjects12 ordering, with independent ramps/properties and no X resource
IDs or client events. It allocates every record before publishing, binds
output resources after the previous screen resource hook, and detaches before
normal close, native record destruction or heap release. This is a native
registry, not an implementation of the X RandR protocol.

The native cursors.c binding owns snapshots and uses the selected algorithms
for mono/ARGB conversion, viewport distribution and visibility. Native reload
replaces the pinned X input-device/DevPrivateKey/FreeCursor ownership path.
UseHWCursor/UseHWCursorARGB are NULL because no X cursor registry is provided;
native uploads dispatch LoadCursorImage/LoadCursorARGB directly with borrowed
views. X-only ownership code is not replaced by a success stub. The shared
CreateCursorInfoRec allocator reserves the full pinned ARGB record, so its
optional trailing hooks fit regardless of the caller's macro configuration.

| Id | File | Adaptation and reason |
| --- | --- | --- |
| S1 | xf86Crtc.c | Rename the complete mode-transform definition to a private core; native preflight wraps it. |
| S2 | xf86Crtc.c | Refuse adjusted-mode allocation failure before mode-record mutation or callbacks. |
| S3 | xf86Crtc.c | Stop after a fault latched by an output fixup. |
| S4 | xf86Crtc.c | Stop after a fault latched by a CRTC fixup. |
| S5 | xf86Crtc.c | Stop after a fault latched by lock; preserve the unlock-needed return value. |
| S6 | xf86Crtc.c | Use the explicit native identity-only rotation check; unsupported transforms/rotation refuse. |
| S7 | xf86Crtc.c | Count output prepare attempts and stop at a fault. |
| S8 | xf86Crtc.c | Count CRTC prepare attempts and stop at a fault. |
| S9 | xf86Crtc.c | Count CRTC mode programming attempts and stop at a fault. |
| S10 | xf86Crtc.c | Count output mode programming attempts and stop at a fault. |
| S11 | xf86Crtc.c | Count CRTC commit attempts and stop at a fault. |
| S12 | xf86Crtc.c | Count output commit attempts and stop at a fault. |
| S13 | xf86Crtc.c | Count gamma programming attempts and stop at a fault. |
| S14 | xf86Crtc.c | Do not mark a faulted mode active. |
| S15 | xf86Crtc.c | Release the saved transform and propagate faults, including unlock failure. |
| S16 | xf86Crtc.c | Initialize the gamma storage to the pinned SetInitialGamma linear ramp (i << 8). |
| S17 | xf86Crtc.c | Rename desired-mode dispatch to a private core for native snapshot/preflight. |
| S18 | xf86Crtc.c | Retain the old mode record; the dispatcher has no skip-equal test requiring it to be cleared. |
| S19 | xf86Crtc.c | Rename single-mode dispatch to a private core for native route/record snapshots. |
| S20 | xf86Crtc.c | Stop single-mode dispatch immediately after a mode failure. |
| S21 | xf86Crtc.c | Identity-only native mode dispatch allocates no rotation shadow; omit its destroy call. |
| S22 | xf86Crtc.c | Deliver the native configuration notification callback instead of an X extension notification. |
| S23 | xf86Crtc.c | Notify native observers only after successful single-mode dispatch. |
| S24 | xf86Crtc.c | Count output DPMS attempts and stop prepare/disable loops at a fault (two sites). |
| S25 | xf86Crtc.c | Count CRTC DPMS attempts and stop prepare loops at a fault (both preprocessor branches). |
| S26 | xf86Crtc.c | Propagate a fault in desired-mode preparation before modesetting any CRTC. |
| S27 | rrtransform.c | Clear freed transform params/count, making native finalization repeatable. |
| S28 | rrtransform.c | Reject invalid transform filter counts and missing parameter storage before allocation. |
| S29 | xf86Crtc.c | Count unused-CRTC DPMS attempts and stop at a fault. |
| S30 | xf86Crtc.c | Fix the pinned non-RANDR_GET_CRTC_INTERFACE branch using an undeclared crtc variable. |
| S31 | xf86Crtc.c | Refuse adding CRTCs while a native registry is attached; hotplug is not implemented. |
| S32 | xf86Crtc.c | Refuse adding outputs while a native registry is attached; hotplug is not implemented. |
| S33 | xf86Crtc.c | Detach a native/borrowed registry before destroying its CRTC. |
| S34 | xf86Crtc.c | Detach a native/borrowed registry before destroying its output. |
| S35 | xf86Crtc.c | Wrap unused-function dispatch in the same native VT/configuration/fault preflight. |
| S36 | xf86Crtc.c | Count major-mode hardware attempts at the actual callback, after fallible allocations. |
| H1 | xf86Cursors.c | Use the native retained mono snapshot for recolour, rather than X cursor private storage. |
| H2 | xf86Cursors.c | Use the exact identity-coordinate branch; native preflight rejects transforms. |
| H3 | xf86Cursors.c | Remove unused transform-only local variables. |
| H4 | xf86Cursors.c | Rename colour dispatch core; native wrapper retains colours. |
| H5 | xf86Cursors.c | Rename hide dispatch core for native VT/fault preflight. |
| H6 | xf86Cursors.c | Rename show dispatch core for native VT/fault preflight. |
| H7 | xf86Cursors.c | Rename position dispatch core; native wrapper retains position. |
| H8 | xf86Cursors.c | Rename mono image dispatch core; native wrapper snapshots the source. |
| H9 | xf86Cursors.c | Rename ARGB image dispatch core; native wrapper snapshots the borrowed view. |
| H10 | xf86Cursors.c | Rename initialization core; native wrapper handles allocation/registration rollback. |
| H11 | xf86Cursors.c | Omit the X mono cursor-resource callback at the native boundary. |
| H12 | xf86Cursors.c | Omit the X ARGB cursor-resource callback at the native boundary. |
| H13 | xf86Cursors.c | Respect cursor_on when positioning; never expose a hidden native cursor. |
| H14 | xf86Cursors.c | Stop ARGB upload helpers at a fault (two sites). |
| H15 | xf86Cursors.c | Stop colour programming at a fault. |
| H16 | xf86Cursors.c | Do not mark a failed hide as completed. |
| H17 | xf86Cursors.c | Do not mark a failed show as completed. |
| H18 | xf86Cursors.c | Stop positioning before showing after a fault. |
| H19 | xf86Cursors.c | Stop mono upload at a fault. |
| H20 | xf86Cursors.c | Stop all six head-dispatch loops after a latched fault. |
| H21 | xf86Crtc.c | Detach native cursor state before destroying a CRTC. |
| H22 | xf86Cursors.c | Remove the now-unused X screen local from colour dispatch. |
| H23 | xf86Cursors.c | Record successful ARGB uploads as ARGB; recolour must not alter their mono palette. |

Software mode/route restoration is not hardware rollback. Faulted commits
remain quarantined for the future display owner; these source-service tests do
not qualify the complete Radeon lifecycle or physical scanout.

## Radeon round 4: outputs, EDID modes and native property records

Added pristine complete `modes/{xf86EdidModes,xf86gtf}.c`,
`common/xf86Mode.c` and `randr/rrproperty.c` from the same archive. The
generator's explicit whole-definition selection (U0) now also selects
DeleteMode, ModeIsReduced/PruneDuplicateModes/PrintModeline and its add helper,
OutputIgnored/Create/Destroy/SetEDID/SetEDIDProperty/GetEDIDModes/GetEDID,
and every property record operation (excluding X protocol request handlers).
The pinned OutputOpts enum and option table accompany the CRTC selection.
Every selected fragment retains its source line. The full GTF and EDID mode
files retain their tables, quirks and complete functions. The CRTC selection
still does not supply mode commit/rollback, screen setup or cursor distribution.

The native property record has no X clients. Its three event sites increment
an output serial; the xddx bridge forwards set/get callbacks to the native
xf86Output using the pinned xf86RandR12 callback semantics (an output without
a handler accepts stored values; a missing native output is refused). Root
window properties are not exported. Compatibility monitor metadata is populated
by the pinned EdidMonitorSet; the output owns its EDID, while the compatibility
monitor borrows it. The xddx wrapper around GetModes drops its whole result on
any nested allocation failure, using the instance's allocation-failure counter.

| Id | File | Adaptation and reason |
| --- | --- | --- |
| U3 | xf86Modes.c | Keep the old flags buffer if realloc fails; do not dereference NULL. |
| U4 | xf86Modes.c | Refuse modeline log formatting when its flags allocation fails. |
| C5 | xf86Crtc.c | Native output creation clones the pinned option schema; no xorg.conf Monitor parser exists. |
| C6 | xf86Crtc.c | Free cloned options when an output is ignored. |
| C7 | xf86Crtc.c | Free cloned options if output-array growth fails. |
| C8 | xf86Crtc.c | Optional destroy callback; detach/free owned EDID and options. |
| C9 | xf86Crtc.c | Free EDID raw bytes as well as its record; allow same-pointer replacement; clear stale dimensions. |
| C10 | xf86Crtc.c | Bounds-check the compatibility output index before the pinned inline accessor. |
| C11 | xf86Crtc.c | Do not print a NULL EDID when debugging removal. |
| E1 | xf86EdidModes.c | Refuse a detailed mode when its record allocation fails. |
| E2 | xf86EdidModes.c | Free a detailed mode when its name allocation fails. |
| E3 | xf86EdidModes.c | Check the HDTV CVT result before changing its timing fields. |
| E4 | xf86EdidModes.c | Include bit zero in each Established Timings III descriptor byte, as indexed by the pinned table. |
| E5 | xf86EdidModes.c | Ignore reserved bits beyond the 44-entry Established Timings III table. |
| E6 | xf86EdidModes.c | Rename the core GetModes definition for the transactional OOM wrapper; internal callers still use the public wrapper. |
| G1 | xf86gtf.c | Validate dimensions/frequency and record allocation before arithmetic. |
| G2 | xf86gtf.c | Free a mode when default-name allocation fails. |
| N1 | rrproperty.c | Remove the three X protocol event temporaries. |
| N2 | rrproperty.c | Both property-delete event sites increment the native output serial. |
| N3 | rrproperty.c | Property-change notification increments the native output serial. |
| N4 | rrproperty.c | Remove the second free of valid_values in the pinned destructor. |
| N5 | rrproperty.c | Delete-all uses the complete destructor, including metadata; clear the list/pending flag. |
| N6 | rrproperty.c | Get uses the native callback bridge instead of X server screen-private state. |
| N7 | rrproperty.c | Change uses the native callback bridge instead of X server screen-private state. |
| N8 | rrproperty.c | Forward get-property to the native xf86Output callback. |
| N9 | rrproperty.c | Forward pending changes to the native set-property callback. |
| N10 | rrproperty.c | Free newly created metadata when a driver rejects a pending value. |
| N11 | rrproperty.c | Validate formats, operation, input pointer and bounded length before allocation/copy. |
| N12 | rrproperty.c | Bound the combined append/prepend size before integer narrowing/allocation. |
| N13 | rrproperty.c | Store total item count after append/prepend. |
| N14 | rrproperty.c | Prepend places old data after the new items, not after the old item count. |
| N15 | rrproperty.c | Compare all bytes of pending/current values, accounting for 16/32-bit format. |
| N16 | rrproperty.c | Validate metadata count, pointer and paired ranges before creating a property. |
| N17 | rrproperty.c | Free new metadata when valid-value allocation fails. |
| N18 | rrproperty.c | Keep pending properties dirty after a failed commit, so retry remains possible. |
| N19 | rrproperty.c | NULL output query returns no property. |
| N20 | rrproperty.c | Equal empty properties do not pass NULL buffers to memcmp. |
| N21 | randr.c | First-output lookup returns NULL without a native screen registry. |
| N22 | rrcrtc.c | Validate gamma ramp pointers and count (1..65536) before copies. |
| N23 | rrcrtc.c | Missing native registry/gamma callback refuses the operation. |
| N24 | rrcrtc.c | A driver fault latch propagates failure after gamma dispatch. |
| N25 | xf86RandR12.c | Missing native CRTC refuses gamma dispatch. |
| N26 | xf86RandR12.c | Reallocate for the new ramp size, fixing the old-size allocation before a larger copy. |
| N27 | xf86RandR12.c | Green plane starts after the new red ramp. |
| N28 | xf86RandR12.c | Blue plane starts after the new green ramp. |

The pristine complete randr/randr.c, randr/rrcrtc.c and modes/xf86RandR12.c
are also imported. U0 selects only RRFirstOutput, RRCrtcGammaSet and
xf86RandR12CrtcSetGamma. Their rrScrPriv access maps to the native per-screen
registry in the private ScreenRec vocabulary; xddx_randr_init initializes
this borrowed registry with the pinned gamma callback. This creates no
CRTC/output objects or X protocol endpoints. Missing registration is a
failure. Native tests verify primary/CRTC output ordering, resizing from
two to 512 entries under OOM, plane offsets, VT/inactive dispatch and refusal.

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

## Radeon compilation stage (fx-ddxradeon)

The shared inventory adds pristine 1.7.7 headers, with release paths and hashes
in UPSTREAM.json: xf86Crtc.h, xf86Optrec.h, xf86Parser.h, xf86RandR12.h,
rrtransform.h, shadow.h, fi1236.h, i2c_def.h, msp3430.h, tda9885.h, uda1380.h,
xf86xvmc.h and xvmcext.h. The already imported xf86Modes.h is reused. No
imported server file is changed and no server inventory is copied per card.

The native vocabulary gains Rotation, `_X_INLINE`, consumed Drawable members
and a Drawable inside the screen pixmap, CreateScreenResources/GetWindowPixmap
slots, opaque XvMC handles, RandR CRTC/output/property/transform types and core
atom/rotation/subpixel/XvMC constants. As in xddx_dix.h, these are private
server records keeping only the consumed members, not an ABI for an external X
server library. compiler.h supplies byte-based unaligned 16/32-bit loads/stores
for the ATOM interpreter; these are checked on unaligned host buffers with
ASan/UBSan. The freestanding C vocabulary gains opaque FILE, assert (through
the existing FatalError fault latch), errno, fcntl and libm declarations.

Declarations for RandR output properties/gamma, scratch pixmaps, EXA pixmap
private lookup, damage/region intersection, arbitrary PCI config access and
missing C services do **not** implement them or report successful registration.
The Radeon compilation inventory still leaves these services unresolved. This
stage is not wired into the canonical kernel or display owner. See
`docs/design/radeon-ddx-port.md` and the source-stage dependency audit; full
lifecycle/DDC/EDID/VT/KMS admission remains required.

## Radeon round 2 shared services

The same pinned archive additionally supplies pristine `src/xf86i2c.c`,
`src/interpret_edid.c`, `src/ddc.c` and `src/xf86Modes.c`; the already imported
`src/xf86cvt.c` is reused. All original paths and hashes are in UPSTREAM.json.
`xddx/generate.py` records the following exact-match changes in generated views;
no imported server file is modified. The generated views are consumed only by
the opt-in native `xddx/extended.c`, not the existing firmware server profile.

- I1: suppress include directives as for the existing VBE views. The wrapper
  supplies the shared native headers and standard C declarations, and defines
  `_PARSE_EDID_` before any EDID header. Upstream unused-variable/sign-compare
  diagnostics are locally suppressed, with sanitizer checks retained.
- U0: select complete definitions of ModeHSync, ModeVRefresh, ModeWidth,
  ModeHeight, ModeBandwidth, DuplicateMode, SetModeDefaultName, ModesEqual and
  ModesAdd from xf86Modes.c (all with the `xf86` prefix). Preserve the copyright
  header and original source locations. Configuration-file parsing and the
  server's global default-mode database are not imported. U1/U2 check failed
  mode and name allocations, returning NULL and freeing the partial clone.
  `bits_to_bytes` follows upstream include/misc.h, `(bits + 7) >> 3`.
- R1: replace the file-static I2CBusList with the current xddx instance's list.
  Shared heap teardown unlinks a screen's registrations before freeing its
  allocations; full teardown detaches the whole list. No bus I/O is invented.
- R2: replace I2CUDelay's wall-clock polling with xddx_usleep, using the
  platform delay service.
- R3/R4: CVT checks mode/name allocation failures. Refuse invalid dimensions
  (outside 8..8192 horizontal, 1..8192 vertical, or interlaced height <2) and
  invalid refresh values (zero selects upstream's 60 Hz default, otherwise
  1..240 Hz, finite). These are conservative source-stage input limits, not
  a hardware admission table; the upstream timing arithmetic is unchanged.
- R5: EDID extension count is unsigned. R6/R7 bound CEA data-block traversal
  to offsets 4..127, validate each block's length before accessing its OUI,
  and parenthesize the vendor-tag comparison (fix its original precedence).
  The complete-raw-data flag still requires an actually complete caller-owned
  buffer; the E-DDC reader sets it only after successful extension reads.
- R8: replace a zero/negative RiseFallTime with the upstream default, so a
  clock-stretch timeout always makes progress. R9: safely handle failure of
  the bus-list array reallocation, freeing the partial array and returning 0.
- D1..D7: DDC1 handles a failed sample allocation, frees failed decoding,
  checksum/header and resort allocations, and initializes each decoded byte.
- D8/D9: DDC1 checks the option allocation and frees an uninterpretable block.
- D10/D11: DDC2 checks device allocation/registration failure and frees the
  partial device. D12 checks extension-buffer reallocation and every extension
  read; failure frees the buffer and returns NULL. D13 frees a block when base
  read/checksum or interpretation fails. DDC1's SIGIO masking is an explicit
  no-op in this serialized kernel server, which has no Unix SIGIO endpoint.

Shared C services gain tracked xstrdup/XNFprintf, va_list logging, the target
string operations declared in libc/string.h, and conventional 256-byte PCI
block reads with partial-count/error propagation. PCI block writes return
the existing platform refusal with zero bytes written. No new permitted
undefined symbol is added. Binary32 compiler runtime changes are CiukiOS
integer code in xddx/softfloat.c, not changes to an imported server file.

Patch-id index (the generated-view integrity gate checks both directions):

| Id | File | Change |
| --- | --- | --- |
| R1 | xf86i2c.c | Instance-owned registration list |
| R2 | xf86i2c.c | Platform delay |
| R3 | xf86cvt.c | Input and mode-allocation checks |
| R4 | xf86cvt.c | Name-allocation check |
| R5 | interpret_edid.c | Unsigned extension count |
| R6 | interpret_edid.c | CEA offset bounds |
| R7 | interpret_edid.c | CEA tag precedence and block bounds |
| R8 | xf86i2c.c | Positive timeout progress step |
| R9 | xf86i2c.c | Bus-array reallocation failure |
| D1 | ddc.c | Failed DDC1 samples |
| D2 | ddc.c | Free samples without a start bit |
| D3 | ddc.c | Free samples when decoded-block allocation fails |
| D4 | ddc.c | Initialize each decoded byte |
| D5 | ddc.c | Free checksum failure |
| D6 | ddc.c | Free original block when resort allocation fails |
| D7 | ddc.c | Free both resort blocks without a header |
| D8 | ddc.c | DDC1 option-allocation check |
| D9 | ddc.c | Free failed DDC1 interpretation |
| D10 | ddc.c | DDC2 device-allocation check |
| D11 | ddc.c | Free failed device registration |
| D12 | ddc.c | Check complete extension allocation and reads |
| D13 | ddc.c | Free failed DDC2 base read or interpretation |
| U0 | xf86Modes.c | Select whole utility definitions with source locations |
| U1 | xf86Modes.c | Clone-allocation check |
| U2 | xf86Modes.c | Clone-name failure cleanup |

## Radeon continuation: CRTC records, timers and multimedia I2C

The complete pristine `hw/xfree86/modes/xf86Crtc.c`, `os/WaitFor.c` and
`hw/xfree86/i2c/{fi1236,msp3430,tda9885,uda1380}.c` are added to the single
archive inventory. `extended.c` includes generated views, never modified
upstream files. The CRTC selection contains ConfigInit, SetSizeRange,
Create, Destroy, InUse and DPMSSet; the timer selection contains DoTimer,
TimerSet, TimerForce, TimerCancel, TimerFree and TimerCheck. Complete multimedia
module definitions are included. No RandR configuration or protocol endpoint
is supplied by these selections. Identity matrix initialization uses the
same fixed/double representations as the pinned records. The timer record
adds a screen-allocation owner; pending lists belong to the current instance.
The native BlockHandler checks timers. A runtime consumer must drive that
handler periodically before claiming autonomous tuner/Xv operation.

| Id | File | Adaptation and reason |
| --- | --- | --- |
| C1 | `xf86Crtc.c` | ConfigInit checks allocation failure, latches the existing server fault and returns before dereferencing NULL. |
| C2 | `xf86Crtc.c` | ConfigInit checks private-index exhaustion before using a negative index. |
| C3 | `xf86Crtc.c` | Create frees its gamma allocation if growing the CRTC pointer array fails. |
| C4 | `xf86Crtc.c` | Destroy calls the optional driver destructor only when non-NULL. |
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

The including unit redirects usleep to the platform delay and allocator calls
to the shared tracker. FI1236's header deliberately undefines NUM, so the
multimedia headers/views follow the EDID views in this composition. Static
loader module presence is derived from the linked server composition; the
XAA version request path uses pinned xaa.h 1.2.1 and video ABI 6.0. Missing
modules and unsupported requirements are refused. No shared kernel-symbol
allowlist is expanded.

## Radeon round 6: regions, explicit native damage and packed shadow

Pristine server 1.7.7 miext/{damage/damage.c,shadow/shadow.c,shadow/shpacked.c}
and include/regionstr.h are retained with original paths and hashes. The
region reference header is stored as src/regionstr.h so its quoted include
name cannot override the native regionstr shim. U0 selects the complete
pinned damage reporting, Empty/Region/PendingRegion, explicit DamageDamageRegion
and SetReportAfterOp definitions. The native damage.c binding replaces X
window/GC interception and DevPrivateKey lists with per-instance native pixmap
registrations. Explicit regions are clipped to the drawable bounds, translated
to its origin and accumulated under the registration's allocation owner.
All five pinned report levels and after-operation accumulation are retained.
Window registrations and callback-time registry/heap destruction are refused.
There is no X Damage extension, window tree, drawing interception or client
endpoint; native writers must explicitly report their completed writes.

The region core reuses third_party/pixman/pixman-region.c (0.46.4, pristine,
SHA-256 d1b9ed3adfbc7565eda1c18e00490bc705b0d8fbe595c869827dfbf0487429e4;
not part of the X server archive). Its integer algorithms are instantiated
with private static linkage, signed-16-bit boxes, native region records and
tracked allocations. Allocation-producing wrappers use an independent temporary
so a refused operation preserves the destination, including alias cases.
Translation outside the whole signed-16-bit plane empties the region before
an overflowing int addition can occur. Floating-point convenience functions
are unreferenced and not emitted. Native region macros are enabled only in
the extended composition; existing limited profiles retain their composition.
The core's original notices are preserved in the view and third_party/pixman.

The native shadow.c binding keeps the pinned shadowBufRec prefix and complete
packed-copy algorithm, replacing global X handler/GetImage/private registries
with the native screen's BlockHandler/CloseScreen chain and explicit flush.
The pixmap is borrowed and retained by its native owner. Setup, add/remove,
normal close, scratch-pixmap destruction and owner/all release detach state;
all callbacks run in the retained allocation context. Fault/VT/geometry/stride/
rotation preflight prevents unsupported dispatch. Failure retains all dirty
regions for recovery; partial framebuffer writes are not rolled back.
Backward-compatibility damage has independent storage, synchronized at flush.
There is no claim of EXA, rotation, X GetImage or Radeon lifecycle admission.

| Id | File | Adaptation and reason |
| --- | --- | --- |
| W1 | pixman-region.c | Omit the whole diagnostic print definition; no native FILE/stderr endpoint. |
| W2 | pixman-region.c | Omit the whole a1-image conversion definition; no native pixman image endpoint. |
| W3 | shpacked.c | Read base/stride/bpp from the validated native pixmap rather than the X fb drawable macro. |
| W4 | shpacked.c | Stop and latch fault on refused, faulted, unaligned or non-whole-word/empty window spans; prevent a zero-progress loop. |
| W5 | damage.c | Suppress each of the four report callbacks after failed region accumulation. |
| W6 | shpacked.c | Rename the packed-copy definition to a private core; the public native entry validates registration/VT/geometry. |

## Radeon round 7: initial configuration and video boundary bindings

U0 now selects additional whole xf86Crtc definitions into xf86Initial.c.inc
from the same pristine source (with OutputOpts/device option enums/tables),
mode-status formatting, duplication and validation/pruning helpers; it selects
DGA enumeration/republication and the unchanged legacy no-op compatibility
functions, and XvMC adaptor allocation/destruction. Original source paths,
notices and hashes remain in each view. The full pristine xf86DiDGA.c,
xf86xv.c, xf86xvmc.c and exa.c are retained and compared with archive members.

| Id | File | Adaptation and reason |
| --- | --- | --- |
| J1 | xf86Initial.c (xf86Crtc.c) | Rename initial configuration core behind bounded native preflight/recovery. |
| J2 | xf86Initial.c (xf86Crtc.c) | Rename discovery core behind bounded native preflight/recovery. |
| J3 | xf86Initial.c (xf86Crtc.c) | Use discovery core inside the initial transaction; stop on nested fault/OOM. |
| J4 | xf86Initial.c (xf86Crtc.c) | Check device option allocation. |
| J5 | xf86Initial.c (xf86Crtc.c) | Check all three scratch arrays and enter common cleanup. |
| J6 | xf86Initial.c (xf86Crtc.c) | Stop after output collection if faulted. |
| J7 | xf86Initial.c (xf86Crtc.c) | Stop after target selection on any nested allocation refusal. |
| J8 | xf86Initial.c (xf86Crtc.c) | Both early failures use common cleanup, including enabled array. |
| J9 | xf86Initial.c (xf86Crtc.c) | Refuse incomplete recursive CRTC assignment after OOM. |
| J10 | xf86Initial.c (xf86Crtc.c) | Propagate initial gamma allocation refusal. |
| J11 | xf86Initial.c (xf86Crtc.c) | Undersized configuration uses common cleanup. |
| J12 | xf86Initial.c (xf86Crtc.c) | Always free CRTCs/modes/enabled arrays; return only complete success. |
| J13 | xf86Initial.c (xf86Crtc.c) | Stop recursive assignment on fault/OOM. |
| J14 | xf86Initial.c (xf86Crtc.c) | Check and free both preferred arrays on partial allocation refusal. |
| J15 | xf86Initial.c (xf86Crtc.c) | Check aspect scratch allocation. |
| J16 | xf86Initial.c (xf86Crtc.c) | Do not select fallback modes after a failed heuristic allocation. |
| J17 | xf86Initial.c (xf86Crtc.c) | Do not select user preferences after a fault. |
| J18 | xf86Initial.c (xf86Crtc.c) | Check gamma allocation before pointer arithmetic. |
| J19 | xf86Initial.c (xf86Crtc.c) | Refuse discovery dispatch on fault/OOM. |
| J20 | xf86Initial.c (xf86Crtc.c) | Stop immediately after a failed detection callback. |
| J21 | xf86Initial.c (xf86Crtc.c) | Validate bounded returned modes; retain failed result for cleanup. |
| J22 | xf86Initial.c (xf86Crtc.c) | Suppress mode-valid callbacks after fault/OOM. |
| J23 | xf86Initial.c (xf86Crtc.c) | Do not replace compatibility modes after a failed discovery. |
| J24 | xf86Initial.c (xf86Crtc.c) | Bounds-check the absent compatibility-output case. |
| J25 | xf86Modes.c | Free partial duplicated list on allocation refusal. |
| J26 | xf86Crtc.c | Refuse CRTC creation during discovery callbacks. |
| J27 | xf86Crtc.c | Refuse output creation during discovery callbacks. |
| J28 | xf86Crtc.c | Refuse CRTC destruction during discovery callbacks. |
| J29 | xf86Crtc.c | Refuse output destruction during discovery callbacks. |
| J30 | xf86Initial.c (xf86Crtc.c) | Stop outer probing before any further callbacks after failure. |
| J31 | xf86Initial.c (xf86Crtc.c) | Detection wrapper restores allocation owner and validates returned status. |
| J32 | xf86Initial.c (xf86Crtc.c) | Mode-discovery wrapper restores owner and validates physical dimensions. |
| J33 | xf86Initial.c (xf86Crtc.c) | Mode-validation wrapper restores allocation owner. |
| J34 | xf86Initial.c (xf86Crtc.c) | Propagate native DGA mode-publication failure to the fault latch. |
| J35 | xf86DiDGA.c | Guard mode republication with native identity/format/list validation. |
| J36 | xf86Initial.c (xf86Crtc.c) | Size the proposed layout from desiredX, not the inactive current x. |
| J37 | xf86Initial.c (xf86Crtc.c) | Size the proposed layout from desiredY, not the inactive current y. |
| J38 | xf86Initial.c (xf86Crtc.c) | Suppress preferred scratch allocation after a prior failure. |
| J39 | xf86Initial.c (xf86Crtc.c) | Suppress aspect scratch allocation after a prior failure. |

Native initial.c snapshots inactive CRTC/gamma/routing/published-mode/options/
virtual-size records on the tracked heap. Detection's latest EDID/status stay
owned by the output; no I2C/hardware rollback is implied. The shared generated
defmodes.inc provides the exact native default-table representation. Native
Monitor sections/rotation/panning are refused. Standalone probing is limited
to pre-configuration records, and initial configuration rejects an already
published RandR/DGA endpoint. Recursive assignment is bounded to two CRTCs/eight
outputs/512 returned modes; cleanup is allocation-free and cycle-safe with a
1024-record hard limit. Over-limit remainders stay in the allocation tracker
for failed-owner teardown. Gamma planes are saved/restored independently.
The existing heap and scratch-header release guards also reject discovery-time
reentrancy. Native DGA availability/republication uses existing screen-owned
records; legacy DiDGAInit/DiDGAReInit return TRUE without registration exactly
as the pinned server does. No concurrent client access is granted.

Native video.c binds the exa.c driverPriv accessor to an instance-bound borrowed
pixmap slot; it implements no EXA allocation/migration. Its Xv foreground fill
binds the pinned GC operation to bounded native CPU pixmap writes, with region
clipping, origin translation, depth-mask preservation and explicit damage. An
X Window/GC/include-inferiors endpoint is absent and refused. XvMC ScreenInit
returns FALSE because the extension provider is absent, matching the pinned
routine's first refusal; no protocol records/hooks are created. Adaptors are
allocated/freed by the selected pinned definitions. ATI's separate ledger
records cleanup of its created adaptor after this refused registration.


## Radeon round 8: DRI1 and EXA source boundaries

Added the pristine complete dri/dri.c, dri/sarea.h and kdrive/ephyr/xf86dri.h,
plus render/picture.h and render/picturestr.h reference inputs from the same
hashed 1.7.7 archive. Their paths/digests are in both manifests. No imported
file changed. U0 selects five whole DRI utility definitions and the two whole
EXA allocation/stride definitions from the already-retained exa.c. Native
wrappers compile those views only in the opt-in source-stage recipes.

| Id | File | Adaptation and reason |
| --- | --- | --- |
| L1 | dri.c | Leave native info-record X tree wrapper defaults unset while the full DRI context/drawable/GLX provider is absent. |
| L2 | dri.c | Make owned info-record destruction accept NULL for repeated refusal cleanup. |

Native dri.c supplies DRIScreenInit's explicit absent-provider refusal without
mutating descriptors or installing hooks. It does not supply working SAREA,
contexts, locks, drawable buffers, GLX visuals or kernel DRM calls. The loader
advertises only DRIQueryVersion and DRICreatePCIBusID under the DRI1 source
profile; GlxSetVisualConfigs/drmAvailable remain unavailable. Its private errno
slot belongs to the current instance under the retained display lease and is
not a kernel/global libc symbol. Real providers must write it for libdrm-style
failures. Host fixtures use the host libc errno; no host TLS is interposed.

The private xddx_dri.h supplies consumed callback/window/validation vocabulary
for the unchanged DRIInfoRec header. GL/glxint.h declares the consumed glproto
visual record with the original SGI license notice, without a GLX provider;
GL/glxtokens.h uses the two values already retained in Mesa GL/glx.h. Private
freestanding sys/types.h supplies DRM declaration types; sys/ioccom.h reuses
the existing SDK private command encoding, never host ioctls. No public SDK or
native process ABI record changed.

The private xddx_render.h supplies consumed picture/source/format/transform
vocabulary from the retained reference inputs and their pixman packed-format
encoding. Existing randrstr.h supplies the transform record; driver radeon.h
supplies xFixedToFloat. The pinned include/misc.h modulus macro is retained as
a macro instead of an accidental unresolved function. CreatePixmap and
DestroyPixmap fields have their pinned signatures, without registering a
pixmap implementation. The pinned CopyWindow callback signature replaces its
previous unused void(void) placeholder. Native RegionCreate/Destroy wrappers
own tracked region headers, use the real region core and honor allocation
refusal; size is only a reserve hint and no uninitialized rectangles appear.
No EXA screen/migration/offscreen/render implementation is manufactured.
