# xf86-video-i740 1.3.6 adaptation ledger

Pristine `upstream/` contains every file in the signed release tag; none is
edited. `UPSTREAM.json` pins the tag, commit, Git blob IDs and measured
SHA-256 inventory. `tag-record.json` retains the signature and GitHub's
verification result. Exact release archive bytes are still unavailable;
archive authentication/comparison remains an admission requirement.

`ciuki/generate.py` creates/checks compilation views of every C/header file.
Unchanged files receive only a generated-file comment. There is one shared
X server, supplied by `xddx/build.py`; no server implementation is copied here.

`ciuki/compare_release.py` is a read-only release comparison utility. It
measures supplied archive bytes, compares distributed tag files against the
retained SHA-256/Git blob records, and inventories generated release files.
It never extracts/imports files, updates provenance or admits the candidate.
Its source-comparison result does not authenticate the original release;
synthetic parser fixtures in the host test provide no release provenance.
Archive, decompressed tar, file and member-count bounds cover metadata as
well as payloads. Links, special files and ambiguous paths are refused.

- **I1 — `src/i740.h`, INREG/OUTREG family:** replace six volatile pointer
  macros with the existing checked xddx MMIO services. Preserve each access
  width, offset, value and order; the services supervise deadlines and leases.
- **Configuration:** enable XAA and the upstream libpciaccess branch against
  server ABI 6, with package version 1.3.6. Preserve upstream's disabled host
  color expansion and unaccelerated 32-bpp path. No new chip programming.

- **I2 — seven C units, allocation calls:** route `malloc/calloc/realloc/free`
  to the shared server's `xalloc/xcalloc/xrealloc/xfree`. Host and target use
  the same tracked allocation arena; mixing libc frees with server allocations
  is invalid. No allocation algorithm or size is otherwise changed.
- **I3 — `src/i740_macros.h`, five WAIT macros:** call the platform's bounded
  implementation of the original predicates (indexed BitBLT busy, MMIO BLT
  busy, LP/HP FIFO occupancy). Deadline 100 ms, cap 262,144 reads for a frozen
  clock. A failed read/dead register or timeout latches a fault, suppressing
  later writes; no reset or command replay. The two overlay flip loops in
  `i740_video.c` are upstream `#if 0` and remain disabled/unchanged.
- **I4 — `src/i740_driver.c`, allocation failures:** check the result of
  I740GetRec's `xnfcalloc`, the entity record and the clock-range allocation.
  Replace the visual loop's before-array decrement with a checked decrement.
  Refuse ScreenInit after a failed save before any mode initialization.
- **I5 — `src/i740_driver.c`, boot attachment:** ModeInit can retain the
  firmware mode after verifying the saved width, height, pitch, color layout
  and non-interlaced scanout. Skip ScreenInit's blanking and AdjustFrame in
  this profile. Explicit mode changes and VT return take the original mode
  calculation/programming. In `i740_video.c:I740SetupImageVideo` suppress
  only the initial overlay reset while keeping the firmware picture; CPU
  registration of the complete Xv adaptor is retained.
- **I6 — `src/i740_driver.c`, save/restore flags:** add `VGA_SR_CMAP` to
  the full mode/font snapshot and restoration. The native palette API can
  change the firmware/DOS colormap, so mode/font flags alone are insufficient.
- **I7 — `src/i740_video.c:I740QueryBestSize`:** route its direct `stderr`
  diagnostic through `xf86DrvMsg`. No hosted FILE objects in the kernel.
- **I8 — generation lifetime:** the generated `i740.h` tracks the upstream
  offscreen image registration. The generated video unit stores/frees that
  record, uninitializes the adaptor's clip region, frees its linear storage
  and adaptor, and restores the block handler in `ciuki_i740_video_fini`.
  The port's generation callback releases DGA/I2C records and failed-start
  XAA/cursor records before the server frees its own generation storage.
  `i740_i2c.c` frees a bus whose registration failed instead of leaking it.
- **I9 — `src/i740_driver.c:I740Probe`:** PROBE_DETECT does the same pinned
  Intel/Real3D device-table match without allocations, as xddx_open requires.
  Normal probing runs upstream's complete Probe; free its first vendor's
  temporary match list before the second vendor overwrites the pointer.
- **I10 — `src/i740.h`, `I740Save`, `I740Restore`, `I740EnterVT`,
  `I740ModeInit`, `I740LeaveVT`, `I740CloseScreen`, `I740LoadCursorImage`:**
  add VT-owned snapshots of the seven cursor registers, extended cursor
  palette, overwritten cursor backing, extended start address, DPMS and the
  eight overlay control/color-key registers modified by DoRestore/ResetVideo.
  Save the DAC mask before vgaHW's colormap save changes it; refresh its raw
  palette on each save because vgaHW caches its first colormap. Require full
  font/text allocations for a text-owner snapshot. Refresh all snapshots at
  EnterVT. Mark ownership before the first programming write, and retain
  mappings/records on a restoration fault instead of unmapping in CloseScreen.
  Restore borrowed backing and cursor state before the saved cursor enable
  bit, then read back cursor/palette/mode/DPMS/start/overlay state and restore
  the saved screen-off bit and DAC mask. Snapshot helpers use only existing
  upstream accessors and register definitions. The normal mode calculation,
  cursor upload and drawing sequences remain upstream's. No reset/replay.
- **I11 — `src/i740_cursor.c:I740CursorInit`:** reject a cursor start exactly
  at 4 MiB as well as larger offsets. Upstream's CURSOR_BASEADDR masks encode
  only offsets through 0x3ff000; 0x400000 would wrap to visible offset zero.
  The port's image/show admission also checks the encoded limit and mapped
  1024-byte extent before any write. The host tests force that exact boundary.

`ciuki/i740_port.c` is the platform/server-role adapter, not a replacement
register driver. It registers only per-port hooks and forwards primitives
to xddx. Release requires both FIFOs, MMIO busy and indexed busy to prove
idle. Faulted close/destroy retains the instance and mappings until the
owner explicitly clears the fault to retry the stop proof; submitted copies
are never replayed. There is no hardware-3D hook or new panic path.
Native pattern colors are narrowed to their framebuffer storage width
before calling XAA: upstream's signed `-1` background is a transparency
sentinel, whereas an opaque all-ones native pixel must remain opaque.
Cursor RGB components are narrowed to six bits when retaining a firmware
mode without DAC_8_BIT; explicit default modes use the driver's eight-bit DAC.
Kept boot attachment also refuses a nonzero scanout origin, mismatching
engine color width or an already enabled firmware cursor; kernel ownership
glue still has to preserve any firmware cursor backing before widening that
qualification.

`src/kernel/drivers/video/i740/{platform,ddx}.{c,h}` and `owner.c` supply
the private resource transport, display-event adapter and candidate display
owner. They do not duplicate the server or program registers. They remain
outside canonical registration while archive authentication and admission
are unfinished; the donor is still the sole registered i740 owner. The
candidate's native legacy DOS modes are qualified by the host fixture;
delegated RGB565 Win32 publication now uses the same retained instance and
original desktop snapshot. `i740_port_suspend` drains upstream's idle
predicates, calls upstream HideCursor and checks its enable bit before
blocking the port entry points. Transport handoff then revokes every alias
and releases mode claims before fbdev commits its own new generation.
Reacquisition remaps stable windows and checks layout/identity/generations;
`i740_port_resume` does not call EnterVT or overwrite the original save.
Published accelerator stop repeats this transfer; provider end reacquires
the current quiescing frame and performs normal checked restoration and
destruction. A failed proof retains authority/snapshot for retry. Indexed
publication stays refused without the separate indexed-lease DAC contract.
The private transport maps a page-rounded prefix with the presenter's cache
policy after claiming its exact offscreen tail; this also covers 800x600's
partial boundary page. No upstream file or generated source view changes
for this transaction, and no server implementation is copied into the port.

The shared rectangular framebuffer cache, framebuffer-backed mono-pattern
dispatch and bit-unit pitch validation live only in `xddx/{fbman,server,
xserver}.c`; their contract is in `docs/design/i740-ddx-port.md` and
`docs/design/xddx.md`. Existing ports do not enable the new offscreen hook.

This source selection is preparatory. The production donor owner remains
registered until lifecycle, ownership, drawing and failure tests qualify its
whole replacement.

fx-i740 round 3: `ciuki/i740_port.c` adds `i740_port_offscreen_end`, the first VRAM byte the DDX
does not use (the scanout, the cursor/overlay page of `I740CursorInit`, and every framebuffer
manager allocation through the shared `xddx_fbman_end`); the kernel's 3D session places its planes
above it. Glue only; no upstream file or generated source view changes.

fx-gpuedges (2026-12-08): `i740_port_offscreen_end` no longer counts the resident band (the
presenter's off-screen rows), through `xddx_fbman_end_except`: the 3D OPEN retires that band
through the presenter's prepare step before it places its planes, and the owner allocates no band
while a 3D session holds them. `i740_port_resident_band` frees an area it allocated in the same
call when the server refuses its rows (it was never published), as XAA frees an offscreen area it
cannot use; a band published earlier still goes back only through `i740_port_resident_rows(p, 0)`
after the display was homed. Glue only; no upstream file or generated source view changes.
