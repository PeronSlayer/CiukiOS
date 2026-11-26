# Riva 128 DDX port contract

Directive: `fx-ddxriva`. This replaces the independent NV03 drawing recipes
with the complete `riva_sources` closure of X.Org xf86-video-nv 2.1.17 on
the shared [xddx layer](xddx.md). It does not admit NV04 or later GPUs and
does not claim hardware 3D for NV03.

## Research and decisions before implementation

Primary sources:

- [X.Org release index](https://www.x.org/releases/individual/driver/) and
  [exact release archive](https://www.x.org/releases/individual/driver/xf86-video-nv-2.1.17.tar.bz2).
- [Upstream release tag, preserved mirror](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-nv/tree/xf86-video-nv-2.1.17),
  annotated tag `2a812445e80f980c15223a192ef5970d375f9159`, commit
  `71321d0ddecf1ab5327c754353d31db5d1f3c6bf`. The connected GitHub reader
  supplies upstream source when the shell cannot resolve the download host.
  Git blobs must match their recorded object hashes; this does not replace
  verification against the release archive.
- [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt):
  PreInit, ScreenInit, SwitchMode, EnterVT, LeaveVT and CloseScreen define
  distinct lifecycle events. Exact interfaces follow the repository's
  pinned xorg-server 1.7.7 headers, not this newer explanatory document.
- Windows 98 Resource Kit chapter 24, `wrkc24_3.htm`, "Display Driver
  Overview" (owner's read-only extraction): generic drawing and display
  initialization fallback belong to common services. This is architectural
  context, not a specification of NVIDIA registers or the X server ABI.

Repository comparison: the old `riva128/engine.c` copies selected engine
tables and drawing/cursor sequences, uses VBE modes, and accepts RGB565.
Upstream `RivaPreInit` accepts depths 8, 15 and 24 only. The replacement
must therefore reject depth 16/RGB565 rather than quietly treating it as
RGB555. It keeps the existing truthful `R3D_NOT_IMPLEMENTED` status.

`src/Makefile.am:riva_sources` includes cursor, DAC/mode calculation, DGA,
driver lifecycle, hardware arbitration/PLL/state, setup/DDC, shadow and XAA.
All are compiled; the NV04+ `nv_*` and G80 sources are not another NV03
owner. NV03 has upstream DDC2/I2C but no mobile flat-panel programming
path; panel functionality from newer NVIDIA chips must not be invented.

## Platform and lifecycle

One registry owner claims BAR0, the BAR1 instance window and reserved video
memory, plus VGA ports/aperture where required. The DDX never acquires its
own CiukiOS ownership. Upstream maps several small register windows and
also maps the full BAR0 aperture: the shared native xddx mapping service
must track these independently, preserve their physical addresses, and
release every successful map after partial initialization failure.

Compilation views translate volatile register lvalues to checked MMIO
access without changing width, order or the driver's calculation. FIFO
free-count and Busy loops use common time and iteration supervision;
post-fault writes are suppressed. A stopped clock cannot make a wait
unbounded. A fault never authorizes CPU drawing without a fresh idle proof.

Boot attachment retains the firmware scanout and verifies its pixel format,
pitch and zero origin. Explicit application modes execute upstream mode
calculation, state loading and VGA helpers. LeaveVT restores the saved
firmware state; entering again uses upstream EnterVT. Presenter ownership
serializes cursor, 2D, mode and DOS/firmware handoffs. NV03 has no established
Mesa/DRM owner to receive a fabricated 3D handback.

DDC executes the upstream driver's I2C callbacks through shared X server
services. Missing/invalid EDID leaves the common mode catalogue; it is not
a successful monitor identification. Unsupported X-only facilities must
fail explicitly. DPMS and cursor calls reach the upstream registered hooks.

### Continuation: failed transitions retain ownership

The X.Org DDX design sections “VT Switching” and “End of server generation”
assign restoration to LeaveVT/CloseScreen and disposal only to the completed
generation. Comparing that sequence with the checked native server found
that it could discard mappings after quiesce failed. For the physical-address
profile, a failed drain must return before mode programming, LeaveVT or
CloseScreen disposal; a failed restoration must retain the active screen,
its VT flag and its mappings for retry. Destroy returns negative errno and
likewise retains the port on failed close. The NV03 CloseScreen view checks the access fault
before upstream unmap/free. Legacy profiles retain their existing upstream
reset-on-leave behavior. This extends the existing checked-start recovery
rule to mode/VT/end-of-generation transitions; no chip sequence changes.

Invalid layout tuples must be rejected before the NV03 wrapper closes a
kept or explicit screen. The register model must verify retained maps and
scanout on timeout, successful retry after idle, and allocation-free final
destruction. These are host recovery checks, not hardware qualification.
Partially failed palette/DPMS updates require full restoration too; the
display-dirty marker clears only after the whole saved state was restored.

### Continuation: incomplete ScreenInit is still an owner

The same upstream lifecycle source shows that `RivaScreenInit` installs its
CloseScreen wrapper only at the end. A checked failure before that point
cannot be disposed through CloseScreen, and a retry must not overwrite its
saved firmware snapshot. The shared server retains this incomplete screen as
the current owner in the closed state (no drawing entry points), with an
explicit failed-start marker. Enter, close and destroy first finish its
recovery; a failed recovery retains all records and mappings.

An optional private server hook, `int xddx_driver_abort_start(ScrnInfoPtr)`,
performs the driver's original idle and LeaveVT operations before the shared
server releases failed-start allocations/maps. Its default refuses checked
recovery rather than assuming safety. NV03 uses upstream RivaSync and
LeaveVT only when ModeInit established a VT restoration obligation; failures
before mode programming need no engine restore. The VT flag clears only
after restoration succeeds. This requires no public ABI or DRM service.
Fault injection must cover initial kept attachment, refusal during recovery,
repeated teardown, and restart with both the same and a different layout.
Successful mode/register sequences remain upstream's.
The production failed-start restore helper retains those maps until final
close/destroy, allowing the owner's final idle proof before lease release.
Idle on a closed generation refuses without polling its stale pointers.

## Admission and evidence

### Continuation: EDID interlace and refresh rates

NV03's upstream PreInit allows interlace and doublescan. The native DDC
adapter must therefore preserve interlaced detailed timings rather than
discard them. Follow X server 1.7.7
[`DDCModeFromDetailedTiming` and `DDCModeDoInterlaceQuirks`](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/modes/xf86EdidModes.c):
reject stereo and tiny descriptors, preserve the interlace flag, and convert
the seven upstream CEA field-height tuples to frame height with an odd
vertical total. (fx-xddxinteg: these are now the pinned
functions themselves, in the shared `monitor.c` view of xf86EdidModes.c,
instead of the lane's integer adaptation in a NV03-specific `xddx/ddc.c`;
NV03 enables the shared I2C/DDC/EDID modules with `xddx_driver_i2c` and
`xddx_driver_ddc`.) The checked physical-address profile's integer refresh calculation follows
[`xf86ModeVRefresh`](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/modes/xf86Modes.c):
double for interlace and halve for doublescan before rounding. Halving the
generated default mode's dimensions and clock does not already account for
the extra doublescan factor. No GPU programming or new public API is needed.
When a native scan and its generated doublescan alias have the same rounded
refresh, retain the native scan. Small doublescan-only modes remain selectable.
The existing legacy profiles and `xddx_default_mode` catalogue retain their
qualified matching behavior: applying scan factors there changes ViRGE's
low-clock PLL selection and needs that lane's separate review and evidence.
Host models must cover ordinary and CEA interlace, stereo refusal and exact
refresh matching, while preserving the earlier successful register digests.

The new low-clock regression also exposed upstream `CalcStateExt` ignoring
`CalcVClock` failure and passing zero to arbitration. Its generated view
must refuse that result before arbitration or mode programming, preserving
all successful PLL/arbitration calculations and the existing bounded recovery
contract. A low clock with no upstream PLL solution is a refusal, not a
substitute clock or a new panic path.

The exact archive, SHA-256 inventory, notices and complete patch list are
required. Host gates compile the whole closure, audit undefined/global
symbols and i686 FPU use, and link alongside every existing xddx port.
The source-closure oracle reads the pinned upstream `src/Makefile.am`
`riva_sources` assignment independently of the build recipe: every listed C
unit must be built and every listed C/header must have a generated view.
Counting objects against the recipe alone cannot detect a recipe omission.
The register model exercises explicit modes, kept scanout, formats, XAA,
cursor image/colors/position, DPMS, palette, VT cycles, allocation/map
failures, stalled/frozen-clock waits and safe fallback. Kernel ownership
tests exercise durable attempts, claims, activation and release failures.
Model results do not qualify physical silicon. Real NV03 boards and tester
logs remain the lead's runtime evidence; no QEMU or image build is run by
the implementer.

## Continuation on the unified server

The NV03 port uses the one native X server described in
[xddx.md](xddx.md#one-x-server-for-every-native-port-fx-xddxinteg-round-5-2026-11-25).
Its nine driver units (the eight upstream C files and `riva_port.c`) keep
their driver configuration; server sources use `server_sources()`,
`server_includes()` and the default `SERVER_DEFINES`, without a driver
include directory. No server implementation belongs in this port.

The host register model and production-owner fixture must exercise this
same source/configuration split, including the full shared math closure.
The target gate must use the canonical `ddx_port_objects`,
`xddx_server_objects` and `link_ports` helpers. Measure the NV03-only
relocatable object separately from the server and report text/data/bss
both before collection and after the canonical link. A host object-size
measurement does not establish final image boot-map headroom.

The shared DDC host gate follows the same explicit sandbox selection as the
NV03 gate: `CIUKI_SKIP_H1=1` skips i386 execution after compiling and linking
the H1 binary. With that variable absent, the full i386 gate still runs.
Native reader, fault and arithmetic coverage remains enabled in the sandbox.

This follows upstream's single-server/module boundary (X server 1.7.7
`hw/xfree86/loader/dlloader.c`, `DLLoadModule`/`DLFindSymbol`) and NV
2.1.17's [`RivaEnterVT`, `RivaLeaveVT`, `RivaCloseScreen`](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-nv/blob/xf86-video-nv-2.1.17/src/riva_driver.c#L200).
The existing retained-failure, idle-before-release and saved-state rules
still apply. The exact release archive and real-board qualification remain
separate admission requirements.
