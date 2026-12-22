# 3dfx DDX port (fx-gap61, lane tdfxddx)

Directive `fx-gap61` (G5, owner 2026-11-19), AGENTS.md driver method rule 3:
the 2D of a GPU family comes from its X.Org DDX, ported whole onto the shared
`xddx` services. The 3dfx Banshee / Velocity / Voodoo3 / Voodoo4 / Voodoo5
2D owner is now **xf86-video-tdfx 1.5.0**; the Haiku-derived engine of f2-117
(`tdfx-2d.md`, `tdfx/engine.c`) is retired. The Mesa 7.11.2 tdfx driver over
the Linux tdfx DRM module (fx-mesatdfx, family id 9) and the f7-28 owner run
on the new owner record.

## Sources (primary) and what they decided

| Source | Decision |
| --- | --- |
| [xf86-video-tdfx 1.5.0](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2), SHA-256 `2f4580e1…78561` (same bytes from xorg.freedesktop.org; signed 2019-02-16) | The last release; libpciaccess probing with the per-board clock table; XAA; `compat-api.h` for the pre-1.13 server ABI the shared layer reproduces. Imported unmodified: `third_party/xf86-video-tdfx-1.5.0/` (`PATCHES.md` lists every adaptation). |
| Its `configure.ac`, `src/Makefile.am` | The build: 8 sources, `tdfx_dri.c` only with the X DRI extension (absent). |
| `tdfx_driver.c` (`TDFXPreInit`, `TDFXCountRam`, `TDFXInitChips`, `TDFXScreenInit`, `allocateMemory`, `TDFXModeInit`, `DoSave`/`DoRestore`, `CalcPLL`, `TDFXEnterVT`/`TDFXLeaveVT`, `TDFXDisplayPowerManagementSet`), `tdfx_priv.c` (command FIFO), `tdfx_accel.c` (XAA), `tdfx_hwcurs.c`, `tdfx_io.c`, `tdfxdefs.h`, `tdfx_priv.h` | Memory from the strapping registers through the BAR2 I/O block; BARs from configuration space; all 2D through command FIFO 0 in video memory; mode programming through VGA CRTC + `vidProcCfg`/PLL/DAC mode; DPMS through `dacMode` bits 1 and 3; 64x64 two-plane cursor with 64-bit interleave. |
| [xorg-server 1.7.7](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2) (SHA-256 `54c4d32b…926ff`, as `xddx.md`): `hw/xfree86/common/xf86Mode.c` (`xf86CheckModeSize`, `xf86InitialCheckModeForDriver`), `mi/mibank.c` (`miScanLineWidth`), `ramdac/xf86HWCurs.c` (`RealizeCursorInterleave64`), `xaa/xaaBitOrder.c`, `mi/miline.h` | The server behaviour the shared layer now reproduces for this driver (below). |
| Glide3x h5 `incsrc/h3defs.h`, `h3regs.h` (`third_party/glide3x`) | Independent cross-check of `vidProcCfg` bits (desktop tiled, overlay/interlace bits of `VIDPROCCFGMASK`), configuration registers (`cfgInitEnable`, `busSnoop1` on Banshee/Voodoo3 vs `cfgPciDecode` on VSA-100), command FIFO registers. |
| PCI Firmware Specification 3.0 §5.1.1, Linux `drivers/pci/rom.c` | Validation of the C0000h video BIOS image (signature, PCIR, vendor, class). |
| Windows 98 Resource Kit (read-only `build/rskt`), ch. 24 display drivers | Generic display path remains the fallback when a driver fails; monitor power through the display driver's DPMS states. No book text copied. |

## Shape

```
display registry / fbdev ── tdfx/driver.c  leases, services, marker, quarantine, owner record, mode provider
                             tdfx/ddx.c     event mapping (start=attach, stop=LeaveVT, 2D, cursor, DPMS, FIFO hand-over)
                             ─ tdfx_port_* ─ third_party/xf86-video-tdfx-1.5.0/ciuki/tdfx_port.c
                                              upstream/src/*.c (+ ciuki/gen/tdfx_driver.c)
                                              xddx: xserver.c, server.c, softfloat.c, vgaHW.c, xaaROP.c
tdfx/tdfx3d_owner.c, mesa_platform.c ── owner record (struct tdfx_engine) + fifo_release/fifo_reclaim
```

Build: `src/kernel/drivers/video/tdfx/build.py` → `tdfx_ddxport.o` exporting
only `tdfx_port_*` (`scripts/build_kernel.py`, the shared xddx DDX loop).

## Resources (driver.c)

| Lease | Why (upstream) |
| --- | --- |
| BAR0, 2 MiB + 4 KiB (MMIO) | `TDFXMapMem` asks for 32 MiB; the driver reaches I/O registers, the command FIFO registers (80000h) and 2D (100000h) only through `reg_read/reg_write`, which bound the mapped window. The 3D owner shares it. |
| BAR2, 256 ports | `tdfx_io.c` PIO access (`TDFXCountRam` at PreInit) and the VGA registers it decodes at B0h–DFh (`vgaHW` `PIOOffset = BAR2 − 300h`, `USE_PCIVGAIO` for video ABI < 12). |
| VGA ports 3C0h–3DFh, 3B0h–3BBh | Exclusive VGA ownership while the DDX runs (an explicit mode disables legacy decode through `vgaInit0`). |
| Port 80h, read only | `FLUSH_WCB()` on a FIFO wrap. |
| BAR1 + top − 260 KiB (FIFO and cursor page) | The only part of video memory the driver dereferences (CiukiOS layout, `PATCHES.md` item 4). The 3D owner's heap ends below it (`engine.cursor_offset`). |
| A0000h, 64 KiB (optional) | `vgaHWMapMem` on the primary adapter; without it the port runs as a secondary head. |
| Configuration space (read) | `TDFXInitChips`, through the `config_read` service; writes refused. |
| C0000h video BIOS image (read) | `rom` service (`pci_device_read_rom`, `xddx_video_bios`); xf86-video-tdfx 1.5.0 consumes it only through int10 soft boot (absent; CiukiOS binds the POSTed primary adapter) and the disabled `TDFXInitWithBIOSData`. Its validation is logged at start (`bios=`). |

No PCI configuration writes, BAR sizing, bus mastering, interrupts or AGP.

## Events

| CiukiOS | DDX |
| --- | --- |
| driver start (after the activation marker) | `PciProbe` → `TDFXPreInit` → `TDFXScreenInit` with the firmware's mode **kept** (`tdfx_port_attach`): layout, `TDFXInitFifo`, `TDFXSave`, engine-only `TDFXModeInit`, XAA, cursor, Xv registration. A firmware frame that is not the validated screen is refused before any display register is written; then the firmware path stays. Activation probe (fill, copies, pattern, cursor registers) under `fbdev_accel_probe`; raster differences are diagnostics only. |
| FILL / COPY / PATTERN, sync | XAA `SetupForSolidFill`/`ScreenToScreenCopy`/`Mono8x8PatternFill` (programmed origin), `TDFXSyncFifo`, all through command FIFO 0. |
| cursor set/move/show | `RealizeCursorInterleave64` image at the cursor page, `TDFXSetCursorColors` (8-8-8; no hardware cursor at 8 bpp), `TDFXSetCursorPosition`, show/hide through `vidProcCfg` bit 27. |
| DPMS | `TDFXDisplayPowerManagementSet` (`dacMode` bits 1/3). |
| 3D owner section (`tdfx3d_owner.c` enter/leave, every Mesa submission and VRAM copy) | `fifo_release`: `TDFXSyncFifo` + `TDFXShutdownFifo`; `fifo_reclaim`: `TDFXInitFifo` (upstream's LeaveVT/EnterVT FIFO steps). 2D answers `-EBUSY` while lent. Every lend happens inside a presenter 3D section (`fbdev_render3d_enter`), Mesa submissions and copies included (`mesa_platform.c` lend/give_back, as the Savage owner brackets its BCI), so no lend overlaps a desktop request, the cursor, LeaveVT or the mode provider. |
| stop (mode change, exclusive lease, DOS full screen, shutdown) | 3D owner closed first, cursor hidden, `TDFXLeaveVT` (kept: engine state, cursor address, firmware `vidProcCfg`, FIFO off), leases released. |
| application / DOS VBE mode (mode provider) | `tdfx_port_enter`: the kept screen is closed; `TDFXScreenInit`/`TDFXModeInit` program the legacy tuple (640x480, 800x600 at 8/16 bpp) with upstream's `CalcPLL`; the LFB is BAR1 + 0. Provider end: `TDFXLeaveVT` restores every saved register (VGA, PLL, DAC mode, CLUT, desktop). |
| engine hang | xddx wait supervision: 500 ms, `engine_timeout`, quarantine; no leases released without an idle proof. |

## Shared layer additions (xddx)

On top of the xddx state of lane mach64ddx2 (adopted byte for byte, so both
lanes merge cleanly in either order): the optional `config_read` service;
link-time port hooks `xddx_wait_answer` and `xddx_driver_modules` with weak
defaults (no record any other port initialises positionally changes);
`xddx_subsystem` for subdevice matching; `xddx_wait_begin` at every server
request; `pci_device_cfg_*`; a second non-write-combined mapping is video
memory; `xf86CheckModeSize` memory check; `RealizeCursorInterleave64`; the
programmed-origin 8x8 pattern call; `gettimeofday`, `currentTime` as a
`TimeStamp`, `BlockHandler`/`WakeupHandler`, `miSetZeroLineBias`,
`UpdateCurrentTime`, `XAAReverseBitOrder`, `xf86LoaderCheckSymbol`,
`xf86InitInt10` (failed soft boot), `__floatsisf`. See `xddx.md`.

## Decisions

1. **Kept firmware scanout at boot**, explicit modes only for applications
   and DOS VBE tuples (lead rule for this lane).
2. **CiukiOS layout** (frame at 0, FIFO + cursor at the top): needed by (1)
   and by the presenter's frame at BAR1.
3. **Configuration writes refused**: for one chip they would only reproduce
   the BIOS assignment; VSA-100 SLI boards are refused by the probe.
4. **STRETCH dropped**: XAA has no stretch blit; the Haiku engine's
   row-replication STRETCH was the only one; scaled commands use the
   software path (`test_display_driver_model.py`).
5. **Banshee (121a:0003), Velocity (0004) and Voodoo4 (0007)** are now
   matched (upstream `tdfx_device_match`); 3D stays on 0005/0009 as before.

### fx-tdfxall amendment (2026-11-25)

Decisions 3 and 5 are amended by [f7-family-3dfx-voodoo.md](f7-family-3dfx-voodoo.md)
section "fx-tdfxall": a Voodoo5 board (two or four VSA-100 dies) is no longer
refused as such. Upstream 1.5.0 drives one chip (`TDFXFindChips` "Disable the
secondary chips for now"); the port does the same on the master die after a
read-only proof that no die is in an SLI/AA configuration, and refuses only
boards that are (`[tdfx] board refused reason=...`). Configuration writes stay
refused. 3D also covers 121a:0007. Evidence: `docs/validation/fx-tdfxall.md`.

## Host evidence

`tests/host/test_tdfx_ddx.py` (integrity, model + 45 digests native and
soft-float, target objects), `test_tdfx.py` (kernel glue on the model: leases,
activation, refusals, failures, FIFO hand-over, stop, mode provider),
`test_xddx.py` (five ports linked together, Mach64 included), `test_s3virge_ddx.py`,
`test_vesa_ddx.py`, `test_savage_ddx.py`, `test_tdfx3d*.py`,
`test_mesa_tdfx*.py`, `test_display_driver_model.py`. Model evidence only;
hardware qualification is the lead's (`docs/validation/fx-gap61-tdfxddx.md`).

## fx-tdfxops: ownership audit and finite Mesa FIFO waits

The operational single-chip DDX is already selected by `tdfx_driver` on the
unified xddx server. This audit does not establish completion of fx-tdfxops:
second-chip SLI, complete upstream texture admission and reset recovery are
still missing. The older evidence requirements above do not reinstate the
tester gate superseded by fx-gpugates.

The retained upstream versions are xf86-video-tdfx 1.5.0, Mesa 7.11.2 tdfx,
Linux v6.2 tdfx and Glide commit
`2f226f0f9225ce8ee83e6a4a7042981e719d19ee`. This change imports no upstream
unit and changes no upstream bytes or generated compilation view. Their
PATCHES/UPSTREAM records continue to describe the existing ports.

Primary source comparison:

| Source | Finding and platform decision |
| --- | --- |
| [DDX 1.5.0 `src/tdfx_priv.c`](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2), `InstallFifo`, `TDFXSyncFifo`, `TDFXShutdownFifo` | Keep the existing install, NOP, completion and shutdown protocol. The platform's `mesa_transport.c` needs a finite read bound in addition to its clock deadline. Both PCI-room and drain polls now terminate on clock reversal or one million unsuccessful polls, retaining the existing two-second deadline. A failed drain returns before FIFO shutdown or register restoration; its owner retains the ring and quarantines. This is containment, not reset recovery. |
| [Glide h5 `minihwc/linhwc.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/linhwc.c), `hwcInit`, `hwcInitRegisters` | DRI sets `h3nwaySli=1`, `numChips=1`; it does not operate a Voodoo5 slave. |
| [Glide h5 `minihwc/lin_mode.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/lin_mode.c), `mapSlavePhysical`, `initSlave`, `hwcSetSLIAAMode` | Non-DRI code relocates decode/BARs, initializes slave timing/DRAM, and configures SLI/AA and the video mux. Those paths are not connected to the port's DRI client, verifier, resource authority or restore transaction. The new directive requires that implementation; the old master-only policy does not discharge it. |
| [Linux v6.2 `tdfx_drv.c`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm/tdfx/tdfx_drv.c?h=v6.2) | The complete module registers legacy DRM and PCI IDs, with no reset, command or SLI ioctl to port. Its completeness does not supply the missing multi-chip owner. |
| Mesa 7.11.2 `tdfx_context.c` `tdfxInitGlide`, from the [release archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/) | Mesa requires `grDRIOpen/Position/ImportFifo/InvalidateAll/ResetSAREA/BufferSwap`; compiling non-DRI Glide alone cannot replace that interface. |

`mesa_platform.c` now samples the owner's heap, scanout and pitch inside
`fbdev_render3d_enter/leave`, as submissions and transfers already do. The
previous unlocked `vidDesktopStartAddr` read could race LeaveVT, DOS handback
or mapping revocation. A refused/stale section or unreadable scanout returns
no owner, without overwriting a live owner snapshot. This closes the unlocked
OPEN access recorded in fx-gap61-tdfxddx, decision 5.

The Windows 98 Resource Kit `wrkc24_3.htm:203-214` was read from the owner's
read-only copy: DIB fallback and generic display fallback provide context;
they do not specify SLI, FIFO reset or device ownership. No book text is copied.
Source hashes, obligation dispositions and host evidence are in
[fx-tdfxops validation](../validation/fx-tdfxops.md) and
`build/codex/tdfxops-report.md`.

## fx-tdfxops continuation: original board and layout routines

The continuation ports the original VSA-100 programming routines into the
kernel's DDX object, adds the original ResetFifo primitive, and replaces
invented texture size arithmetic with Glide's original layout routines.
**Operational dual-chip admission is still incomplete.** The current driver
has not yet supplied the slave resource/rollback/submit/present binding for
the new board API, and automatic reset recovery still needs its caller's
3D invalidation and recovery transaction. No tier is promoted on that basis.

The input versions remain Glide
`2f226f0f9225ce8ee83e6a4a7042981e719d19ee`, xf86-video-tdfx 1.5.0,
Mesa 7.11.2 and Linux v6.2 tdfx. No original vendored source is edited.
Every generated view retains the original notice and is reproducible with
its `generate_*.py --check` gate. Adaptations are recorded in the two ports'
PATCHES/UPSTREAM records and the release notice inventory.

| Original source | Port and decision |
| --- | --- |
| [Glide `lin_mode.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/lin_mode.c), board section `CFG_READ` through end | Compile the whole section: `mapSlavePhysical`, `initSlave`, master VGA capture, slave VGA programming, every SLI/AA mux branch and disable. Checked callbacks replace only platform accesses. Reservation must precede BAR/decode writes; failures suppress later accesses. Signed video-field shifts are made unsigned with identical register bits. |
| [Glide `h3cinit.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/cinit/h3cinit.c), `h3InitVga`, `h3InitResetAll` | Compile both complete callees; route register/port access through the same owner callbacks, without floating point or process mappings. |
| [Glide `gsst.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gsst.c), `_grEnableSliCtrl`, `_grDisableSliCtrl` | Compile complete per-chip render-mask routines, including pixel-sample sharing and Y-origin reversal. These are actual register programming entry points, not a second hand-written mask encoder. |
| [DDX 1.5.0 `tdfx_priv.c`](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2), `TDFXResetFifo` | Retain its complete reset sequence and FIFO install. Bound only its two delay loops. Require raw idle/readback proof and readable 2D context restore; no command replay or scanout programming. |
| [Glide `ditex.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/ditex.c), tables and `_grTexTextureMemRequired` / `_grTexCalcBaseAddress` | Use the complete upstream tables/routines inside the kernel memory validator. Preserve the compressed minimum blocks, signed aspect, split parity, alignment and the 256 anchor with negative offsets for larger textures. The old TBIG sum beginning at 2048 was wrong. |
| [Glide `gtex.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gtex.c), `_grTexCalcMipmapLevelOffsetTiled`, `grTexSource`, `grTexMultibaseAddress` | Compile the complete tiled-offset routine with an explicit stride in place of its context field. Decode the client's hardware format/bases, compute each accessed physical rectangle, and require the complete footprint inside its owned texture extent. FXT1, DXT1/2/3/4/5, tiled and multibase textures now pass this boundary when their actual footprints are owned. |
| [Linux v6.2 `tdfx_drv.c`](https://github.com/torvalds/linux/blob/v6.2/drivers/gpu/drm/tdfx/tdfx_drv.c) | Its complete registration has no reset/SLI ioctl or texture allocator. It cannot provide the missing multi-chip ownership transaction. |

The GitHub connector successfully read the pinned primary sources during
this continuation. The Windows 98 Resource Kit `wrkc24_3.htm:202-214` was
read from the owner's read-only copy: generic/DIB fallback does not specify
SLI, reset or texture layout and is not substituted for those source paths.

Host fixtures cover the pair's exact relocation/timing/mask values,
one/two/four-chip mux paths, Y-origin reversal, per-access fault injection,
unsupported mux rejection, and frozen/reversed clocks. The reset fixture
checks a recovered hang followed by real drawing, unchanged scanout, a
persistent hang and a frozen timer. The Mesa fixture checks accepted and
hostile compressed/multibase/tiled/TBIG footprints with transactional
refusal, followed by the original complete client sessions. Exact commands,
results, remaining integration and outside-sandbox reruns are in
`build/codex/tdfxops-report.md`.

## fx-tdfxops continuation: production ownership and reset calls

The production recovery transaction uses the complete upstream
`TDFXResetFifo` described above. The presenter excludes drawing, mode changes,
and FIFO borrowers throughout reset. A borrower checkpoints the desktop's
readable engine context before lending FIFO 0; recovery restores that context,
not the interrupted client's destination or Y origin. Every affected 3D
consumer is invalidated before reset. Failed commands are never replayed.
The failed fence still reports partial damage; after a successful reset the
presenter can keep the accelerator for subsequent batches. A failed reset
retains the fault and all claims. A reset cannot repair a guard violation or
an inaccessible device, and does not qualify a lost 3D context again.

Sources: [xf86-video-tdfx 1.5.0](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2)
`tdfx_priv.c:TDFXResetFifo/InstallFifo/TDFXSyncFifo`; the
[pinned Glide board code](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/lin_mode.c)
and `gsst.c:_grEnableSliCtrl` still require an independent multi-chip memory
and presentation transaction. The new reset caller does not establish that
transaction or complete dual-chip admission.

The production board binding reserves each slave's complete 32 MiB register
decode and the shared slave framebuffer decode before `mapSlavePhysical`
can write PCI configuration. It maps only the register window actually used
by the port. Configuration writes are restricted to that transaction's own
functions and the upstream BAR/decode/init/command registers; PCI status
write-one-to-clear bits are excluded. Failure and stop restore the saved
assignments before dropping the claims. Failed rollback retains them. This
ownership step alone does not enable SLI rendering or promote the ledger.

## fx-tdfxops continuation: individual-chip framebuffer readback

The next dependency is Glide's complete non-DRI read/resolve transaction:
`minihwc.c:6215-6887` at commit
[`2f226f0f9225ce8ee83e6a4a7042981e719d19ee`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/minihwc.c).
Compile the complete `hwcReadRegion565`, `hwcReadRegion1555`,
`hwcReadRegion8888` and `hwcAAReadRegion16` bodies. Retain their per-chip
BAR remapping, snoop/SLI/AA read controls, tile-mark changes, sample
accumulation and restoration. Kernel code uses the upstream scalar branch
and checked LFB reads rather than dereferencing a physical/process pointer.
Offscreen format is an explicit input, since the desktop overlay format
does not describe an offscreen attachment. Individual-chip readback also
applies to 32-bit offscreen surfaces without a configured scanout resolve.

Two source defects need listed adaptations: the 16-bit readers' initial
`src_x*4` must be `src_x*2`; and the one-chip 16-bit path cannot fetch the
uninitialized `memBase1[1]`. Use the source's same temporary decode on one
chip, supplied by the resource owner. No failure can make the original
routine's unconditional return into a success: the adapter snapshots all
touched configuration and LFB controls, latches access errors, and attempts
an independent bounded rollback with a fresh error latch. A rollback
failure retains the owner's mappings and leases. Output is published only
after successful readback and restoration.

The Linux v6.2 tdfx registration supplies no framebuffer resolve ioctl.
Mesa 7.11.2 still requires the Glide DRI interface. These facts require a
platform bridge to the non-DRI routines, not replacement of Mesa by a
different driver. Windows 98 Resource Kit `wrkc24_3.htm:202-214` supplies
fallback policy, not a framebuffer readback algorithm. The source was
rechecked online and the book was read at the owner's read-only path.

Fresh 3D admission after a completed original DDX reset requires retiring
the old service, not reviving its contexts. The family records the reset
epoch before invalidation and records completion only after the DDX's raw
idle/readback proof. The worker's service reservation runs an optional
private backend recovery callback. It pins the unchanged mode, restores
the full saved 3D baseline with a fence and independent 2D self-check, then
retires old queued jobs, DRM state and resource shadows under the DRM
lifetime exclusion. Old handles and fences stay invalid: the service's
handle/sequence counters never rewind. No failed draw is replayed.

After all old claim aliases are revoked, a fresh background Q1-Q4 run
recreates the owner and service at the same display generation. Reset
failure, a guard violation, stale epoch/mode, an active request, failed
restore or failed lease retirement leaves admission closed. Marker I/O
and qualification run outside the presenter. Other families keep their
existing quarantine policy unless they supply the optional callback.

A same-mode reset also revokes requests already copied by the transport.
Linux v6.2 [`drm_ioctl.c`](https://github.com/torvalds/linux/blob/v6.2/drivers/gpu/drm/drm_ioctl.c)
keeps the original `drm_file` identity across user copy and dispatch. The
CiukiOS service can instead be retired and recreated at the same mode, so
the private transport records a monotonic request epoch before copying.
Retirement advances it while holding the service reservation; direct
callers recheck after waiting for that reservation, and worker jobs recheck
before dispatch. Saturation keeps the route closed. Queued/copying calls
cannot bind to a replacement client, even if a driver reuses a context
number. No public wire record or SDK ABI changes. The owner's read-only
admission-pending callback covers both the initial and fresh Q1-Q4 worker,
so clients retry a transient zero-feature answer while that worker runs.

## fx-tdfxops continuation: reversible multi-chip mode transaction

The original `lin_mode.c:364-1544` changes more than PCI assignment: it
resets each slave, copies PLL/DRAM timings, programs its VGA CRTC/sequencer/
attribute state and video processor, then enables SLI/AA snooping and the
video mux. The six-control assignment snapshot cannot authorize that call.
The platform must capture these controls before initialization, preserve
the PCI STATUS write-one-to-clear bits, select exactly one relocated VGA
I/O decoder at a time, and restore the saved output last. Raw idle on every
chip precedes restoration; a failed proof retains the transaction and all
claims. Readback of restored controls is required before releasing authority.
DRAM command ports and FIFO/triangle commands are never replayed as state.

Primary sources were reread online at the pinned Glide commit through the
GitHub connector: [lin_mode.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/lin_mode.c),
[minihwc.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/minihwc.c),
[gsst.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gsst.c),
and [linhwc.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/linhwc.c).
The [Linux v6.2 registration](https://github.com/torvalds/linux/blob/v6.2/drivers/gpu/drm/tdfx/tdfx_drv.c)
again supplies no SLI command interface. The owner's read-only Resource Kit
`wrkc24_3.htm:202-214` describes fallback, not this device transaction.
This platform transaction does not replace the original programming bodies.

The audited empty `tdfxDDReadBuffer` is a separate upstream defect. Mesa
7.11.2 `main/buffers.c:500-504` sets the selected read renderbuffer before
calling the driver; `tdfx_span.c` already computes the pitch from that
renderbuffer, but locks the buffer cached by the draw callback. The colour
span lock must use its actual `driRenderbuffer.backBuffer` for reads and
writes, keeping pointer, pitch and attachment consistent. Read and draw
selection remain independent. This is a listed upstream bug fix, tested
through the complete Mesa/Glide/DRM chain with distinct front/back images.

Final SLI/AA output uses the same pinned `minihwc.c:7656-8217`: all nine
`hwcCopyBuffer{8888,565,1555}{,Shifted,Dithered}` functions and the complete
format/dither dispatcher of `hwcAAReadRegion`. The platform supplies the
already resolved component sums, source format and owned output storage;
it performs no hardware access or allocation in this phase. Integer/extent,
alignment, sample-range and overlap checks precede any output write.
The original error diffusion carries across rows, so packing individual
rows separately is not equivalent to packing the requested region.

Listed source fixes are unsigned dither-mask shifts, avoiding an end-line
pointer beyond the allocation, and the 1555 dither red shift (7 minus the
sample shift, as the original non-dithered 1555 function, rather than 8).
The latter put red in bits 11-15 instead of the format's 10-14. Tests use
independent integer pixel-format arithmetic, distinct row padding and all
three source/output formats, one/two/four/eight samples and both dither
settings. This closes final packing as a dependency; it does not connect
the still-missing multi-chip provider or establish a production present.


## fx-tdfxops continuation: all-die completion and production handback

The pinned Glide `glide3x/h5/glide3/src/fifo.c:1017-1040` samples each
slave's read pointer before reclaiming command space. A completed master
cannot prove the board idle. The original DDX 1.5.0 `tdfx_priv.c`
`InstallFifo`/`TDFXSyncFifo`/`TDFXShutdownFifo` protocol remains the transport
protocol; the platform now coordinates independently owned die interfaces
through `tdfx_fifo_submit_group`. Each member supplies its already verified
stream, physical layout and optional counters. Complete grammar, packet
capacity, FIFO extent and distinct interface checks run before any MMIO;
a malformed tail cannot execute an earlier valid chunk. Every member is
snapshotted before the first write. FIFO1 is checked as well as FIFO0.
All participating rings are installed and filled, then all are drained,
before any is disabled or any desktop state returns. Unequal stream lengths
keep independent positions. An unproved writer retains board authority;
failed readable-state restoration returns an error. This API performs no
SLI state encoding, layout translation or command replay after failure.

The production single-chip `tdfx_fifo_submit` now uses that same group
transport with one member. **The multi-chip production caller remains
missing:** the DRI client still reports one chip and the physical layouts,
per-die state, swap, resolve and both present paths are not connected.
The group fixture therefore establishes the transport dependency, not
operational SLI/FSAA or a second chip contributing pixels.

Separately, actual driver FIFO lending and reclaim now invoke the existing
Napalm raw idle proof for every discovered die. STATUS and both FIFO
enable/depth pairs must be idle before CPU access or desktop reuse. This
also gates assignment rollback at stop/DOS/firmware handback. An enabled
empty slave FIFO1, queued depth, busy status or failed read retains every
claim and excludes CPU access. Partial activation failure stops the master's
DDX FIFO before the whole-board proof and assignment rollback. This fixes
the previous rollback ordering, where the still-enabled desktop ring
prevented a complete-board proof.

Primary sources, read online at Glide commit
`2f226f0f9225ce8ee83e6a4a7042981e719d19ee`:
[Glide fifo.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/fifo.c),
[lin_mode.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/lin_mode.c),
[linhwc.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/linhwc.c),
[minihwc.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/minihwc.c),
[DDX 1.5.0](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2)
and [Linux v6.2 tdfx](https://github.com/torvalds/linux/blob/v6.2/drivers/gpu/drm/tdfx/tdfx_drv.c).
Linux still supplies no family SLI/reset ioctl. The read-only Resource Kit
`wrkc24_3.htm:202-214` supplies fallback policy, not a hardware sequence.
No upstream source was newly imported or included as a `.c` file; the private
API and original-unit inventory are recorded in Glide's PATCHES/UPSTREAM.
Exact commands, results and mandatory continuation work are in
`build/codex/tdfxops-report.md` round 6.

## fx-tdfxops continuation 7: operational split-scanline Mesa provider

This section supersedes the earlier missing-production-caller statements
for split-scanline SLI. The complete Mesa 7.11.2 tdfx/Glide3x client now
reaches two/four independently owned VSA-100 dies through the actual
`mesa_owner.c` and `mesa_platform.c`. The desktop DDX keeps its mode and
scanout. Multisample visuals/production FSAA and the Voodoo1/2 gaps listed
below remain incomplete; this is not a claim that the lane is complete.

The primary sources were reread online through the GitHub connector at
Glide commit `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`:

| Source | Operational use |
| --- | --- |
| [lin_mode.c:364-427](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/lin_mode.c) `initSlave` | The complete original slave PLL/DRAM/VGA initialization, inside the existing reversible control snapshot. Offscreen slaves do not need the scanout mux or snooped CPU aperture that the source's full video mode configures. |
| [gsst.c:3928-4020](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gsst.c) `_grEnableSliCtrl`, `_grDisableSliCtrl`; `:2155-2198` band/height calculations | Original per-die render/compare/scan masks, chip-count log2 and Y-origin reversal. The platform captures the original routine's output instead of implementing another mask encoder. One-line bands support arbitrary window heights. A partial last band permutes those masks and gives each die its physical Y origin, preserving the logical H-1-Y attachment. |
| [minihwc.c:6215-6887,7656-8217](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/minihwc.c) | Complete original per-chip readers and final format packers gather packed scanlines from independent owned apertures. Both fullscreen and clipped-window presentation use them. The 16-bit X-offset correction remains listed in Glide's PATCHES record. |
| [h3cinit.c `h3InitResetAll`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/cinit/h3cinit.c) and [DDX 1.5.0 `TDFXResetFifo`](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2) | Original reset on abandoned offscreen slaves and original DDX reset on the master; raw queue/status and saved-control restoration must complete before fresh service admission. No interrupted command or old context is resumed. |
| [linhwc.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/linhwc.c), [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/), [Linux v6.2 tdfx](https://github.com/torvalds/linux/blob/v6.2/drivers/gpu/drm/tdfx/tdfx_drv.c) | DRI's original one-chip logical interface and Mesa's required `grDRI*` API stay intact. Linux's complete module supplies no SLI command implementation. The platform bridges the verified virtual screen to physical die authority. |

`driver.c` reserves every slave's complete register and framebuffer decode
before relocating any BAR. After original `mapSlavePhysical`, slave BAR1s
receive disjoint addresses inside those claims. Only the detected VRAM
extent is mapped. The master heap remains its existing 3D owner's claim;
the same card offsets are privately owned on each slave. FIFO, textures,
linear front and tiled back/depth therefore never share physical storage
between dies. Temporary stream/staging allocations happen before presenter
entry and use the service allocator; none is a process MMIO mapping.

`mesa_sli.h` translates the **already completely verified** logical stream.
It preserves vertices and GL state, replicates texture packets, substitutes
the original per-die SLI masks, maps attachment Y to packed per-die rows,
and completes every participating FIFO before any state or authority is
returned. A dry pass validates all translation/extent/capacity decisions
before entry. Packet-5 front writes keep their byte-disable masks and row
ownership. Cross-die swap/copy uses a row stage with overlap ordering;
these copies and resolved presentation are CPU work, not GPU blit evidence.
SWRast is not used to supply a claimed GPU result.

A private copied topology query reports physical chips, band height and
sample count. Glide's original `realNumChips` identity field then reports
Voodoo5 for a paired board; its logical DRI interface remains one screen.
No public ABI or installed SDK header changes. A multi-chip owner missing
any authority callback refuses OPEN instead of silently using the master.

Offscreen initialization and restoration run inside one presenter/FIFO
loan. The unchanged master PLL is never rewritten; only changed readable
controls are restored and read back. `SST_CHIP_MASK_ALL_CHIPS` is a legal
all-ones register value, checked against a separate live STATUS read.
Stop, DOS/firmware handback and mode transitions retain every claim on any
unproved die. Same-mode recovery invalidates old consumers first, resets
offscreen slaves and the master through their original source paths, proves
all queues and restores the snapshot, then uses the existing fresh Q1-Q4
service-retirement path. Failed reset or rollback keeps admission closed.

Host evidence includes the complete client on two/four dies at 16/32 bpp,
independent physical texture memories, actual per-die colour/depth fastfill,
both Y origins at heights 1/2/3/5/33/65/479/481, swaps, fullscreen/clipped
window output, byte-masked row-crossing front uploads, overlapping linear
front copies, refused entry/tail, all-die retained faults and original
offscreen initialization/rollback access injection. Complete WGL paired
sessions cover capability queries, window boxes, fullscreen swaps, resident
textures and shared contexts at both pixel depths. The model counts
triangle delivery; it does not establish physical triangle rasterization,
timing or CRT behavior. Exact commands/results are in the report.

Remaining implementation: production multisample visual/AA wiring;
Voodoo Graphics/Voodoo2 whole-source initialization replacement/account,
custom INI DAC parser/execution integration, exact tracking of arbitrary
stores through returned LFB lock pointers, and the iterated-alpha/W LFB fog
model discrepancy. The read-only Windows 98 Resource Kit
`wrkc24_3.htm:202-214` describes fallback; it supplies none of these device
algorithms. No private book text is redistributed.

## fx-tdfxops continuation 8: original FSAA configuration

The next dependency is the original sample topology and offset configuration,
not an independently encoded AA register. At pinned Glide commit
`2f226f0f9225ce8ee83e6a4a7042981e719d19ee`,
[`gpci.c:1461-1734`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gpci.c)
initializes the complete jitter tables and
[`gsst.c:1699-2023,3887-4020`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gsst.c)
chooses the SLI groups, samples per chip, secondary-buffer enable and table
index, then programs `aaCtrl` and `sliCtrl`. The generated kernel view will
retain these complete blocks/functions. Exact decimal jitter defaults become
integer 3.4 values at generation time, avoiding kernel floating point; the
obsolete `*_DEF_VAL` constants are explicitly not equivalent.

This planning/capture dependency alone does not establish production FSAA.
The live client still needs sample selection, physical secondary attachments,
all-sample transfer/swap/resolve, presentation and matching host evidence.
The complete Linux v6.2 tdfx module has no AA ioctl or allocator to supply
those platform services. No unsupported sample topology may silently reduce
its sample count or publish a successful plan.

Implemented: whole-source topology/table selection and `_grAAOffsetValue`
capture, plus independent-aperture gather of every primary/secondary sample
through the original readers. `test_tdfx_napalm.py` checks 120 exact
format/topology/band/origin combinations, subrectangles, access faults,
override bounds and contributor mismatches; canonical objects retain the
private namespace and contain no FPU/SIMD. In four-chip forceOldAA the
original selection and render-mask routines disagree, exactly as upstream's
"doesn't work yet" note warns. Capture preserves the original result;
gather checks actual contributors and refuses an inconsistent count before
reading. PATCHES/UPSTREAM record every generated adaptation. These helpers
do not yet have a production multisample caller. The ledger remains partial.

## fx-tdfxops continuation 9: live offscreen FSAA transaction

Connect the original AA plan to the virtual DRI screen through a private,
copied configuration request before its first submission. The request reserves
secondary colour/depth storage from the client's existing exclusive heap and
returns the reduced texture extent before Mesa initializes its texture manager.
It cannot change an active client's layout. Original `gsst.c:2883-2916`
programs primary and secondary bases using `SST_BUFFER_BASE_SELECT`; original
`_grAAOffsetValue` supplies jitter controls, and `_grEnableSliCtrl` supplies
sample-sharing masks. Physical AA controls never enter client authority.

Each sample keeps its own storage across LFB uploads, swaps and presentation.
Colour reads/presents use original sample gather and format packing; depth reads
select the primary sample. CPU writes replicate to all samples that own the row.
Split rows are derived from the original masks, including reversed Y at partial
last bands. Offscreen begin/end retains the existing reversible all-die snapshot,
FIFO/presenter exclusion and retained-writer policy. No video mux or desktop mode
change is needed for an offscreen resolve. Primary sources are the pinned
[Glide gsst.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gsst.c),
[minihwc.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/minihwc.c)
and the complete [Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/).
Verification and any unconnected paths are recorded in the continuation report;
this section alone does not establish lane completion.

## fx-tdfxops continuation 10: copied jitter overrides

The original pinned [Glide gpci.c:1326-1333,1461-1734](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gpci.c)
reads 28 distinct AA2/AA4/AA8 X/Y offset variables. Its conversion truncates
the signed value after multiplication by 16, adds 8, then masks to seven
bits. The existing original table capture accepts a callback but production
did not supply it. Carry a presence mask and all 28 encoded values across
the private copied configuration request; validate before replacing the
verifier and retain them in its immutable configuration for both Y origins
and resolve. The client performs floating-point conversion; the kernel
performs none. Values outside the defined signed-char conversion range are
refused before configuration, rather than invoking upstream C undefined
behavior. This changes neither public ABI nor installed SDK headers.

The original `gsst.c` four-chip `forceOldAA` branch selects four SLI
groups/two samples per chip but `_grEnableSliCtrl` still divides the chip
index by two. Its selected offset table also describes one sample per
chip, rather than a primary/secondary pair. Correct the generated original
bodies in precisely that branch: select the existing two-sample-per-chip
table, extend its legacy four entries periodically to eight, and use divisor
one when old AA was requested. This preserves the complete original register
routine and both original jitter families, while matching its declared
four-way/two-sample allocation. Verify unique row ownership, exactly two
contributors per row, sample-preserving swap and resolve in both Y origins.

## fx-tdfxops continuation 11: original INI parser and executor

Primary inputs remain Glide commit
`2f226f0f9225ce8ee83e6a4a7042981e719d19ee`:
[CVG parse.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/parse.c),
[CVG dac.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/dac.c),
[SST-1 parse.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/sst1/init/initvg/parse.c)
and its adjacent `dac.c`; records/constants come from CVG `sst1init.h`.
The web endpoint did not return these files in this continuation; source
comparison uses the pinned local bytes, verified by the generator against
`SHA256SUMS`. The complete parser helpers, six-operation interpreter and
100-attempt DAC search are generated whole for both sources. Every
adaptation, license notice, namespace and exact source file is listed in
`third_party/glide3x/ciuki/PATCHES.md` and `UPSTREAM.json`.

Decision: use the original file parser for the actual four Glide clients'
setting fallback, after the existing environment/CVG-registry precedence.
Own parsed records through binding retirement, isolate each parser's
tokenization/stack and check all field, allocation and callback boundaries.
Long command lines use allocated scratch, including the documented
256-command case. A malformed file/failed allocation publishes no parser;
a DAC callback error prevents later hardware callbacks. The original
non-Linux CVG file-discovery branch uses `.var`, while the shipped example
and contract use `.ini`; platform discovery accepts both, `.var` first.
The payload input hash now includes every new original-source compilation
view, rather than relying on unchanged upstream `SHA256SUMS`.

The [ARB multisample specification](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_multisample.txt)
was checked against the pinned Mesa tdfx implementation: `tdfx_screen.c`
offers only a zero-sample visual; `tdfx_context.c` has no multisample
extension and `tdfx_render.c:735-739` controls ordered line AA. Explicit
visuals additionally require sample-state and per-sample behavior. They
are still incomplete. Parser/interpreter callbacks also do not replace
the whole kernel initialization units or establish production custom
DAC detection/clock/video transactions. Exact returned-pointer LFB store
events and inherited active SLI/AA adoption remain incomplete. No family
admission tier is promoted by this continuation.

## fx-tdfxfin: integration with returned heaps and reset retirement

The integration's resident-row handoff returns an idle qualified 3D heap
to the desktop. Mesa QUERY may inspect that parked address plan, while OPEN
must reacquire the exact claims before reading registers or submitting work.
The parked QUERY therefore takes presenter exclusion but does no MMIO;
the post-reservation OPEN refreshes its scanout snapshot under the same
exclusion. The physical mapping, live claim, device loss, generation and
reset epoch all gate subsequent accesses. A failed snapshot leaves the old
owner record unchanged. Retain the integration's system-GL capability and
resident-release hooks alongside the family's all-die reset hooks.

Primary comparison: xf86-video-tdfx 1.5.0
[`tdfx_priv.c:TDFXResetFifo`](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2)
resets the engine and reinstalls its FIFO without a mode change; pinned
Glide [`lin_mode.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/lin_mode.c)
supplies the slave reset/restore transaction. Those bodies remain whole.
The Linux v6.2
[`tdfx_drv.c`](https://github.com/torvalds/linux/blob/v6.2/drivers/gpu/drm/tdfx/tdfx_drv.c)
has no family reset or SLI ioctl and is a legacy driver, with no render
minor. Its absence of render-node support is preserved.
The online Mesa archive, X.Org archive index and Khronos multisample
specification were available; pinned GitHub/raw-file endpoints did not
return source, so implementation comparison uses the pinned local bytes.
The read-only Resource Kit `wrkc24_3.htm:203-214,459-467` was reread for
fallback and secondary-display criteria; no private text is redistributed.

A completed reset must also retire an idle parked service, whose claims
and aliases were already returned with idle proof. There is no old 3D
writer or mapped heap on that path: skip old-baseline writes, retire its
handles under the shared DRM exclusion, and queue fresh qualification.
An active heap still requires full baseline emission, a fence and the
independent 2D check before retirement. Lost contexts are never resumed.
Tests distinguish both lifecycles and count qualification's earlier alias
revocations separately from runtime reset retirement.

## fx-tdfxfin: original default DAC detection

The saved continuation 12 already connects the complete original custom INI
DAC detection, graphics/video clocks and video-mode transactions to the
copied kernel owner requests. It supersedes continuation 11's missing
production-caller statement. The front/capability preselection path still
uses the default query, so a DAC detectable only through a custom file is
not yet covered by that integration.

The default query now also calls the complete original per-chip
`sst1InitDacDetect`, `sst1InitDacDetectICS`, `sst1InitDacDetectATT`,
`sst1InitDacDetectTI` and DAC read/write functions in the existing generated
source view. Primary sources are pinned Glide
[`cvg/init/dac.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/dac.c)
and
[`sst1/init/initvg/dac.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/sst1/init/initvg/dac.c).
Their complete original detection bracket, ICS/ATT/TI search order,
100-attempt bounds and restoration run through the same checked hardware
callbacks as the custom transactions. The old detection transcriptions are
removed. A private stack-owned context takes the original no-file branch;
only the existing owner enumeration conversion is CiukiOS glue. No original
or generated upstream bytes change, no allocation or public ABI is added,
and the kernel retains its existing relay-safe failure exit.

Native fixtures cover both chip variants, all three DACs, unknown identity,
restoration and injected failure at every callback; failed calls publish
no DAC type. The kernel/client namespace audit includes the added private
entry point before archive extraction. The remaining whole-init port,
explicit multisample GL/WGL semantics, exact returned-pointer store events
and inherited active SLI/AA adoption are still incomplete. Verification is
recorded in `build/codex/tdfxfin-report.md`; this is no admission promotion.

## fx-tdfxfin Part 2: original built-in programming and configured selection

Primary comparison uses pinned Glide commit
`2f226f0f9225ce8ee83e6a4a7042981e719d19ee`,
[`cvg/init/dac.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/dac.c)
and
[`sst1/init/initvg/dac.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/sst1/init/initvg/dac.c).
The seven complete per-chip indexed-addressing, built-in graphics/video PLL
and video-mode functions now compile in the same checked source view as
the original detection/INI transactions. `voodoo_hw.c` no longer transcribes
those register sequences. The existing original clock-search outputs remain
integer inputs; no floating-point kernel algorithm is introduced. Indexed
save state is per transaction, and a valid zero snapshot is restored too.
Callback failure stops subsequent accesses, including the original bounded
200000-read settling loop. The status-read platform seam retains the prior
kernel wrapper's 500 ms settling deadline and detects clock reversal; the
original read cap bounds frozen time. Time is sampled every 1024 reads,
preserving the replaced wrapper's cadence. The kernel supplies the private
monotonic-microsecond callback for built-in and custom transactions. No
post-timeout unreset or other hardware callback executes. Full adaptations and file identities are in
Glide `ciuki/PATCHES.md`/`UPSTREAM.json`.

Default DAC detection cannot decide whether to load a client that carries
the custom DAC program. The new private copied `CM_VOODOO_IDENTITY` request
returns only the binding's recorded PCI device/revision with no hardware
access. Front DLL attach uses it before loading the original chip library.
OpenGL loads the selected module from identity, then obtains its private
configured-query procedure through the existing `cm_get_proc` boundary.
That procedure binds the actual INI-aware client, runs QUERY_INI when a DAC
file is configured, copies memory information only on success and retires
temporary RAM-window/parser/binding resources. An active context answers
from its existing binding. Neither a public SDK header nor the mandatory
26-export module interface changes. This supersedes the custom-only-DAC
preselection exclusion in the preceding section.

The [ARB multisample specification](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_multisample.txt)
was reread against Mesa 7.11.2 `tdfx_screen.c:361-388`,
`tdfx_context.c:77-138` and `tdfx_render.c:735-739`. They offer zero-sample
visuals and ordered line smoothing. Glide h5 `distate.c:2666-2677,2776-2784`
toggles original jitter; it supplies no corresponding GL coverage/alpha
state integration. Explicit visual selection, per-sample framebuffer and
coverage semantics therefore remain missing; no extension/count is newly
advertised. The [Mesa archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
and Khronos specification were reachable online; pinned GitHub/raw Glide,
Linux v6.2 tdfx and X.Org 1.5.0 endpoints returned access errors, so device
comparison uses the existing hash-checked primary bytes. The read-only
Resource Kit `wrkc24_3.htm:203-214,459-467` supplies fallback and secondary
display context, not DAC/AA/LFB programming; no private text is copied.

Remaining original-init units include register defaults, information/FBI/
TMU sizing, video timing/buffers, delay/monitor, gamma, FIFO/relay and
shutdown. Exact arbitrary returned-pointer LFB access events remain absent;
baseline/sentinel comparison cannot recover identical-value stores or their
width/order. Inherited active SLI/AA still encounters `driver.c:die_state`;
its live decode/sample storage and full original-state restoration need a
transaction before those refusals can be removed. The Part 2 report retains
these as implementation gaps, separately from external LSan/i386/H1 tests.

The i386 runtime skip does not suppress host compilation/linking of the
complete registry fixtures. This exposed the module recipe's GNU C99 mode
for private parser glue using C11 `max_align_t`
([N1570, section 7.19](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf)); private units now compile
as C17 on both targets while upstream Glide keeps GNU C99. Native custom
queries cover both original clients; the i386 fixtures additionally assert
that querying during a live fxMesa session leaves the binding and hardware
untouched. Their execution remains the lead's external gate. The supported
language modes follow the [Clang manual](https://clang.llvm.org/docs/UsersManual.html#differences-between-various-standard-modes).

## fx-tdfxfin Part 3: remaining original initialization bodies

Research before implementation compares the hash-checked pinned Glide
`cvg/init/{sst1init,util,video,gamma}.c` and
`sst1/init/initvg/{sst1init,util,video,gamma}.c`. The
[pinned source](https://github.com/sezero/glide/tree/2f226f0f9225ce8ee83e6a4a7042981e719d19ee)
and raw-file web requests failed; the GitHub connector subsequently read
the pinned CVG idle and SST-1 gamma-table bodies, h5 multisample enable and
Linux v6.2 tdfx registration. Full generation uses hash-checked local bytes.
The [ARB multisample specification](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_multisample.txt)
and [Mesa release index](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
were accessible. The read-only Resource Kit `wrkc24_3.htm:203-214,459-467`
was checked for fallback and secondary-display criteria; it specifies no
device initialization or sample algorithm. No private text is copied.

Decision: replace further kernel transcriptions with complete generated
original functions, retaining their per-chip register layouts, source
notices and call order. Platform adaptations provide checked owned accesses,
explicit board state, finite waits and delay services. The one-board
Voodoo1/2 contract continues to supply no SLI peer. Ordinary access failure
suppresses later accesses; the separate relay-safe fault exit remains the
owner's responsibility. The generator verifies source hashes and rejects
unknown access forms. Exact imported functions and adaptations are recorded
in Glide's PATCHES/UPSTREAM records, with host evidence in the Part 3 report.

This does not equate forced FSAA with an explicit multisample visual. The
pinned Mesa tdfx visual/state hooks still lack coverage, alpha-to-coverage,
alpha-to-one and per-sample GL framebuffer integration. Exact arbitrary LFB
pointer access events and inherited live SLI/AA adoption also require their
own complete platform transactions; the existing refusal gates cannot be
removed on the strength of the initialization port.

## fx-tdfxfin Part 4: original register and information lifecycle

The original per-chip `sst1InitRegisters` and complete `info.c` dependency
closure now replace their kernel transcriptions, as do the original clock
selection/mode/clock wrappers and `sst1InitShutdown`. `sli.c` supplies the
original detection helpers on the existing single-board authority domain.
The source/version/function inventory and every platform adaptation are in
Glide's `ciuki/PATCHES.md` (Part 4), with provenance in `UPSTREAM.json`.
The generator checks the original hashes and retains internal linkage.

Primary comparison: pinned Glide
[`cvg/init/sst1init.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/sst1init.c#L421-L490),
[`info.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/info.c#L515-L565)
and the SST-1
[`info.c`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/sst1/init/initvg/info.c#L350-L415).
Unlike the former common transcription, these preserve each chip's memory
tests, register defaults, cache and TMU-revision policy. Sized LFB accesses
and owned PCI/reset/clock services supply the platform boundary. Original
unsigned `%u` scans use decimal conversion, as distinct from `%i` base
inference ([C11 N1570, 7.21.6.2](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf));
bounded conversion refuses overflow without changing its destination.

The original DAC programmer supervises its mandatory 200000 settling reads
with the existing 500 ms interval; completion renews the next ordinary
200 ms wait while preserving monotonicity and failure latching. A missing
optional INI clock entry remains a false return for the original caller,
so CVG shutdown can execute its warning-and-continue branch. Real access
errors retain authority and take the existing relay-safe fault exit.
SST-1's different original false return for a missing 30 MHz INI entry is
retained too. The platform preserves its existing optional low-power-clock
policy only after a separate register/relay/idle proof. A matching program
that runs and fails cannot take that exception, and a missing clock is
never reported as programmed.

Original CVG `sst1InitAllocBuffers{,Direct}` also replaces the buffer-count
transcription. The primary
[`video.c:703–770`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/video.c#L703-L770)
and
[`sst1init.h:257–262`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/sst1init.h#L252-L264)
define four logical layouts with register values 0/0/1/2: 2C0Z and 2C1Z
deliberately share a field encoding. Execute all four original allocation
branches and preserve refusal for invalid combinations. This is a whole
source-method replacement, with no claimed two-color encoding defect.

Full video initialization/timing selection and floating-point gamma entry
points remain unported. The original host-verified PLL table remains the
clock arithmetic boundary; arbitrary runtime PLL computation is not newly
implemented. Exact returned-pointer LFB events, explicit multisample
GL/WGL state/per-sample semantics and inherited live SLI/AA adoption remain
open. The Part 4 report separates those implementation gaps from sandbox
verification exclusions; no support tier or hardware claim is promoted.
## fx-tdfxfin Part 5: remaining original initialization

Source comparison for this continuation uses Glide commit
[`2f226f0`](https://github.com/sezero/glide/tree/2f226f0f9225ce8ee83e6a4a7042981e719d19ee),
particularly `cvg/init/video.c`, `sst1/init/initvg/video.c`, both
`gamma.c` files, and `cvg/init/canopus.c`. The original video callers
mutate selected timings, honor environment overrides, initialize memory
and clocks, and call floating-point gamma entry points. The existing
integer clock table and handwritten video wrapper do not execute that
whole dependency closure.

The implementation retains these original bodies and uses the existing
integer-only display soft-float runtime and single pinned newlib math
import privately in the add-in module. Its combined object must expose
only the owner's `voodoo_*` interface; no generic math or runtime symbol
may escape. Canonical compiler flags and the no-FPU/frame audits apply.
Original timing tables become per-board copies so overrides cannot mutate
another board or session. Existing owned-access and bounded-wait services
continue to supervise all original hardware accesses. A successful original
return does not override a latched platform failure.

Part 5 adds 17 complete original functions (100 total in these two views),
including the whole video callers/selectors, gamma entries, runtime PLL
searches and Canopus callees. The fixed clock table remains a host oracle.
Each original timing initializer is copied before mutation, and the private
owner mode is translated from the final timing. Geometry and allocation
extents remain checked. The original source inventory, private math recipe,
numeric adapters, fresh-storage clearing policy and every adaptation are
listed in Glide's `ciuki/PATCHES.md` (Part 5).

Two original CVG gamma-endpoint defects are corrected in the generated
view: inverted zero predicate and green/blue values shifted into red. The
original clock-dispatch wrapper also dropped the init7 board-identity bit
that `info.c:532–534` adds, making the `CANOPUS_ID` branch unreachable. The
generated view retains that bit; direct integer-clock and programming
fixtures cover its caller. Original vendored bytes and hashes remain
unchanged. This is not a physical Canopus qualification.

`VOODOO.CKM` obtains its hardware closure from `voodoo/build.py`; the
existing relocatable link helper keeps only `voodoo_*` global. It imports
neither an X server nor generic math symbols. The canonical i686 object
audit checks FPU/SIMD absence, the normal frame bound and external-symbol
namespace. A separate sanitized native fixture runs the production fdlibm
under private names and compares the register results with the host libm.
The original gamma arithmetic remains intact; conversion and elapsed-time
supervision are platform services.
The module specification's internal `private_recipes` list keeps this
initializer outside the DDX/shared-server recipe registry. The real module
stage fixture covers compilation, imports/type versions, descriptor,
manifest and the single exported `ckm_module` symbol.
The new production-fdlibm sanitizer fixture exposed negative signed shifts
in original pow/sqrt exponent encoding. C11 6.5.7 requires defined unsigned
arithmetic for those bit operations; private hash-checked whole-source
views add only the two uint32_t casts. Shared X server source selection
and original newlib bytes/hashes are unchanged.

Default kernel gamma executes original GammaRGB, and supplied control
points execute original GammaTable. The continuation below connects
application scalar/RGB entries to those complete original bodies too.
Paired Voodoo1/2 authority remains unfinished.

[`ARB_multisample`](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_multisample.txt)
requires coverage/alpha controls and per-sample framebuffer semantics;
forced physical FSAA alone is insufficient. Exact arbitrary returned-pointer
LFB events and inherited live SLI/AA adoption remain separate obligations.
The read-only Resource Kit `wrkc24_3.htm` display-driver/secondary-display
sections supply platform context, not these chip algorithms. No private
text is redistributed. Results and any unimplemented closure are recorded
in `build/codex/tdfxfin-report.md`.

Part 5 continuation source check (2026-12-21): the pinned original
[`cvg/init/gamma.c:53–204`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/gamma.c#L53-L204)
and [`sst1/init/initvg/gamma.c:45–177`](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/sst1/init/initvg/gamma.c#L45-L177)
were retrieved from the connected primary-source repository. CVG scales
both scalar and RGB calls by the first resolved user settings. SST-1
overrides scalar channels once, but its RGB entry uses the supplied values
directly. Forward the entry kind, binary64 values and four resolved setting
strings over a private copied request; invoke those complete original
kernel bodies. Resolve environment/registry/file precedence in the client,
where those platform sources live, and retain the original arithmetic and
override policy in the kernel. Return the actual loaded control points to
keep partial GammaTable updates consistent. No user pointer or hardware
mapping crosses this request. Invalid layout/nonfinite arguments are
rejected before device access. This replaces the remaining client gamma
arithmetic and handwritten override policy; it does not close paired-board
authority, exact LFB events, multisample semantics or inherited SLI/AA.

The remaining whole-initialization caller surface also includes application
video overrides/alternate timings. Client `init_cvg.c:find_timing` and the
SST-1 adapter still normalize timing requests themselves; only files with
DAC definitions cross QUERY_INI/OPEN_INI. Kernel `vinit_getenv` consequently
does not receive every process/registry or CFG-only video setting. The new
gamma request transports its four gamma settings only. Complete generated
kernel video bodies and direct INI fixtures do not establish that missing
caller transport or its optional branches.

## fx-tdfxfin Part 6: copied original video callers

Research before implementation (2026-12-21) rechecks pinned Glide
[CVG video.c:115–180](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/video.c#L115-L180)
and [SST-1 video.c:160–235](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/sst1/init/initvg/video.c#L160-L235).
The original entries select and mutate the complete alternate timing, with
process/registry/file overrides taking precedence where the original caller
specifies. Sending just normalized width/height/refresh discards that behavior.
Carry raw resolution/refresh ordinals, every timing field (float clocks as
binary32 bits), and resolved setting strings over a private copied request.
Generate the setting inventory from the hash-checked original video units;
retain it for the session, including later monitor/shutdown callees. Validate
the complete request before access, and check final allocation geometry before
the memory mapper can expose it. CFG-only files use built-in DAC programming;
the presence of settings does not imply a custom DAC. Initialization of newly
assigned storage remains mandatory under the existing isolation policy.
Return the actual original default gamma control points too; the client
must preserve untouched entries in a partial GammaTable update rather
than assuming a different default ramp.

The connected primary-source repository also supplied original CVG
`sli.c:35–100`, h5 `lin_mode.c:265–345` and Linux v6.2 `tdfx_drv.c:35–90`.
Paired initialization needs real peer PCI/BAR ownership and whole original
setup/shutdown, while live VSA adoption needs inherited decode/sample storage.
Those transactions cannot be supplied by removing the existing refusal.
The [ARB multisample specification](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_multisample.txt)
and [Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
still distinguish explicit multisample semantics from forced FSAA. The
read-only Resource Kit display-driver and secondary-display sections provide
platform context only. No private text is redistributed.

## fx-tdfxfin Part 7: original paired initialization

Research before implementation (2026-12-21) compares the pinned complete
[CVG sli.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/sli.c)
and [SST-1 sli.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/sst1/init/initvg/sli.c).
The connected primary-source repository supplied both setup entries and
the CVG shutdown entry. CVG uses an independently addressed slave with
PCI snooping; SST-1 changes the slave BAR to the master's address and
switches PCI ownership for access. Consequently a peer token must identify
a separately owned board, and register addressing must not change the
original current-board/configuration selection. Retain the complete
original setup, shutdown and SST-1 PCI-owner routines with checked
accesses, bounded waits and transaction-local state. An absent peer grants
no additional access. Their resource binding, live rendering/storage and
complete handback need separate caller evidence; compiling the routines
alone does not close paired admission.

The same source comparison finds the live CVG AllocBuffers caller still
returns false and SST-1's original triple-buffer flag is not reflected in
the owner's storage accounting. Preserve original allocation logic and
prove the actual buffer/FIFO boundary before admitting those callers.
The pinned h5 lin_mode.c relocation source was also retrieved; it does
not capture arbitrary inherited live framebuffer/sample contents.
[ARB_multisample](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_multisample.txt)
and the [Mesa archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
remain the explicit multisampling references. The X.Org archive endpoint
was unavailable; its hash-checked vendored release is retained. The
read-only Resource Kit wrkc24_3.htm:203-214,459-467 supplies fallback and
secondary-display context, not a paired-board or sample algorithm.

The paired clock fixture also reaches CVG `sli.c:488-543`: recalculate
both strap clocks, select their minimum, reprogram both DACs and reconcile
memory sizes. Original `dac.c:983-1045` saves initEnable, sets only DAC
remapping and restores that saved value. The private DAC service must
therefore preserve an already-owned pair's existing topology bits; it
must reject changing any of those bits or introducing them without a
reciprocal peer. This is preservation authority, not new decode authority.
CVG `dac.c:562-577` and `video.c:923-954` also index the original global
board array for a proxy DAC. Its checked view must resolve that index to
the owned root/peer records instead of performing array arithmetic on the
current record; recursive clock selection retains the original current-
board save/restore behavior. The two-domain fixture covers that branch.

## fx-tdfxfin Part 8: binding the original paired initialization

Research before implementation (2026-12-21) rechecks pinned Glide
[CVG sli.c:49–125](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/sli.c#L49-L125),
[SST-1 sli.c:43–105](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/sst1/init/initvg/sli.c#L43-L105)
and [CVG util.c:610–715](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/util.c#L610-L715),
retrieved from the connected primary-source repository. CVG retains separate
BARs and snoops the master's command window; SST-1 temporarily shares the
master's BAR and switches PCI read ownership. The original routines own
those programming algorithms. The binding must own both complete decodes
before either can run, provide the real board count during detection, and
retain both domains after an unproved writer. Boot resource reservation
does not itself establish that a ribbon connects two cards: original
strap/setting detection and setup decide that at the first request.

Keep the original video selection and pair's packed buffer offsets together
with the verifier/FIFO extent. Validate both timing values before sharing
their original timing identity. Completion, cleanup and assignment handback
must account for both independent devices. A missing peer, incomplete
storage transaction or failed rollback must not become a successful paired
session. The primary-source h5 relocation code, Linux legacy registration,
Mesa release index and ARB_multisample were rechecked separately; they do
not provide the missing exact pointer-access or explicit multisample API
semantics. The read-only Resource Kit display-driver and secondary-display
sections provide platform context only. Verification and remaining code
obligations are recorded in the Part 8 report.

Implemented result: the add-in binding now owns both full PCI/BAR domains;
the owner executes both original initializers, video paths, SLI setup and
shutdown. SST-1 BAR writes are restricted to its owned peer and the two
reserved bases, with hardware readback before decode routing changes.
Original packed spacing is captured and checked per card. Native fixtures
exercise both real binding domains, command snooping/shared decode, fills,
texture replication, readback, lifecycle and retained failure. A repeated
terminal callback cannot erase a failed pair's retention state. No tier
promotion follows from these host models. Optional monitor/master routing,
SST-1 triple-buffer storage, exact pointer events, explicit multisample API
semantics and inherited active VSA adoption remain open; the Part 8 report
also records the external default-LSan and i386 execution gates.

## fx-tdfxfin Part 9: monitor routing and SST-1 storage

Research before implementation, 2026-12-21: the pinned original
[CVG gsst.c:820–1005](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/glide3/src/gsst.c#L820-L1005)
selects the monitor-bearing card after video initialization. Its
[monitor detector](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/cvg/init/video.c#L1256-L1337)
and the complete per-card video/SLI routines remain the programming authority.
The platform must route FIFO, reads, relay, gamma, textures and shutdown to
the selected physical master, retain both reservations, and restore enumeration
order before another discovery/open. Logical board identities can be normalized
before publishing OPEN; this must not fabricate monitor detection or assume
that the first PCI function drives the monitor. An unconnected pair keeps
the original first-card default. Monitor probes respect presenter ownership.

The original [SST-1 triple-buffer selector](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/sst1/init/initvg/video.c#L1113-L1128)
must execute before its complete video entry, as its own contract requires.
The [SST-1 specification, sections 5.1, 5.44 and 6.10](https://www.bitsavers.org/components/3dfx/Voodoo1_SST-1_Spec_r1.61_199912.pdf)
describes the third displayable slot as the auxiliary buffer: SST-1 triple
buffering has three color slots and no independent depth/alpha attachment.
Three color plus one auxiliary is a hardware-inexpressible request, not
four independent physical buffers. Preserve original clearing and mapper
programming, check the actual framebuffer/FIFO extents and honor the real
caller counts, including the original SST_TRIPLE_BUFFER override. All three
color slots must be owned and cleared before client access. No success can
stand in for a missing store or unsupported physical attachment.

The connected primary-source repository supplied the original Glide ranges
and Linux v6.2 legacy tdfx registration. The official Mesa 7.11.2 archive,
X.Org driver index and ARB_multisample specification were rechecked; they
supply no missing exact-pointer, explicit multisample or inherited-state
algorithm. Read-only Resource Kit wrkc24_3.htm:203–214,459–467 gives platform
fallback/secondary-display context only. No private text is redistributed.

Implemented result: both original CVG monitor results select the physical
master before the single logical screen is admitted. The complete board
objects, independent parser/I/O authority, reserved bases and timing pointers
move together; clean shutdown restores enumeration order. The original
override and a physically paired but SLI-disabled configuration use the same
route. The selected peer's hang retains both domains and refuses reopen.

SST-1 requests now reach the complete original pre-video triple selector.
The listed generated video/sli view reserves every actual slot before the
low-memory FIFO and clears the third color with original synchronized swaps
and back clear, returning to the initial front. The copied read boundary
corrects the original adjacent-32-pixel third-color defect, including the
original CVG AllocBuffers/restore bracket for an independent auxiliary.
Client patches 0009–0014 retain actual counts/completed buffer bookkeeping
and prevent a second correction. Original vendored bytes and the complete
106-function inventory are unchanged; both PATCHES records list the changes.

The [SST-1 specification, sections 5.1, 5.24 and 6.22](https://www.bitsavers.org/components/3dfx/Voodoo1_SST-1_Spec_r1.61_199912.pdf)
also requires a separate pending-swap proof in triple mode: engine idle can
precede display completion. OPEN and readback use the existing deadline and
read cap, sample both participating selectors, and refuse publication on an
unresolved counter or inconsistent selector. The native fixture independently
delays display completion after engine idle and exercises both a progressing
deadline and frozen-clock timeout. The host model's physical three-slot
rotation and absent SST-1 auxiliary are cross-checked against
[MAME mame0270 voodoo.cpp](https://github.com/mamedev/mame/blob/mame0270/src/devices/video/voodoo.cpp);
no emulator code is copied into the runtime.

Native register models and the four actual client init adapters provide host
evidence. Complete original i386 Glide triple sessions are compiled/linked
here and require execution outside the sandbox. No physical timing or image
qualification follows. Exact arbitrary pointer access events, explicit
GL/WGL multisample semantics and inherited active VSA adoption remain code
obligations, separately from those execution gates.

## fx-tdfxfin Part 10: individual copied accesses and protected origins

The private `CM_VOODOO_LFB_ACCESS` record carries an aperture offset,
16/32-bit width, load/store operation and value. The binding copies the
record before acquiring its existing board reservation. Stores use the
complete existing record verifier and original LFB lock/unlock sequence;
loads fence the engine, keep the current hardware read controls and route
the physical row to its owned die. Failed or malformed requests publish no
read value. No register, framebuffer or process pointer enters the record.
The literal ABI oracle covers the command, operations, record size and
every field offset, although this protocol remains private.

Both protected `fbiInit3.yOrigin` fields are captured before OPEN publishes
the session, using the original SST-1 CPU-owner switch for its shared BAR.
Original CVG SLI uses height for both origins; SST-1 uses height for its
master and height minus one for its slave. See the [primary-source account](f7-family-3dfx-voodoo.md#fx-tdfxfin-part-10-copied-individual-lfb-accesses).
The record/packet verifier now checks participating physical rows, including
wrapped rows under origin reversal. A coherent copied load translates a
slave's row using its own protected origin. Buffer reallocation retains
these origin readbacks. No protected register algorithm is rewritten.

Native fixtures cover both chip families and both actual Glide client
generations, same-value additive stores, overlapping 16/32-bit stores,
read/write aliases, read swizzle, reversed pair ownership, the physical
master selected by the original monitor detector, and refusals before I/O.
The host chip model now implements the vendor-documented read origin,
word-swap and byte-swizzle controls; runtime reads leave them to hardware.
No additional upstream source, generated body or listed source patch changes.

This command does not intercept an application's pointer instructions.
The existing returned-pointer window still compares final values. Explicit
GL/WGL multisampling and inherited active VSA storage adoption also remain
unfinished; the Part 10 report distinguishes these code gaps from the
external i386/H1/LeakSanitizer execution gates.

## fx-tdfxfin Part 11: returned-pointer LFB interception

The application pointer returned by `grLfbLock` addresses the board
window's reserved, never-mapped LFB range. Glide's session open registers
that range with the private `CM_VOODOO_LFB_TRAP` command (address, bytes,
enable; 32-bit addresses only). A user page fault inside a registered range
reaches the binding's `user_fault` add-in hook, which runs the shared core
executor `user_trap_execute` (`src/kernel/vm/user_trap.c`). Each window
operand of the faulting instruction becomes one owner LFB access through
the Part 10 verifier, row routing and origin checks, with the actual byte
lanes and width of the instruction. Ordinary instructions use the existing
x86 decoder; the executor adds the read-modify-write, string, x87, MMX and
SSE memory forms listed in the [primary-source account](f7-family-3dfx-voodoo.md#fx-tdfxfin-part-11).

Glide flushes its command stream when a lock is taken and on every store
while a lock is held, so trapped pixel accesses follow earlier commands in
program order. Client patches 0010/0011 are removed: the original CVG Glide3
raw-read refusal and read-region swap correction run unchanged. The kernel
READ_BUFFER copy keeps its own correction. Instructions the executor does
not implement leave the fault to the ordinary exception path; that list is
recorded in the family contract and the Part 11 report.

## fx-tdfxfin Part 11: inherited SLI/AA adoption and multisample contract

`driver.c` no longer refuses a Voodoo4/5 whose own dies still snoop or
route SLI/AA video or LFB accesses. Probe stays read-only and records the
inherited dies; `start` binds the board before `tdfx_ddx_start`
(`board_acquire`: captured configuration, original `mapSlavePhysical`
relocation) and runs the original disable branch of `hwcSetSLIAAMode`
inside `tdfx_port_napalm_begin`'s capture/rollback (`board_adopt`). The log
line is `[tdfx] board adopted result=… reason=die_… at=… value=… dies=…
inherited=…`. Every failure before `board_commit` (adoption, DDX start,
missing primitive) restores the inherited board exactly and leaves the
firmware path. After commit, handback restores the firmware decodes with
the disable branch's controls computed on the captured configuration
(`baseline_io`, no device access), as Glide's `hwcRestoreVideo` leaves the
board. Another VSA-100 adapter in an SLI/AA chain, an unknown topology and a
multifunction master without dies are still refused. Sources and the
rejected alternatives are in the
[family contract](f7-family-3dfx-voodoo.md#3-inherited-active-vsa-sliaa-adoption).

The Mesa 7.11.2 tdfx GL/WGL multisample contract is upstream's: zero-sample
visuals, core `GL_ARB_multisample` state, forced FSAA below GL; see
[the family contract](f7-family-3dfx-voodoo.md#2-glwgl-multisample-semantics-voodoo45).

## fx-tdfxfin Part 12: every trapped instruction form

A window fault of an instruction no Part 11 executor implements now runs a
copy of it on the processor: the operand is copied between the window and
a per-thread scratch at the same page offset, the copy addresses it by an
absolute displacement in a flat data segment and runs once with EFLAGS.TF,
and the single-step #DB completes it through the binding's new `user_step`
add-in hook (`voodoo_user_step`: the session's window takes the stores
through the same owner LFB access as Part 11). Exceptions of the copy are
the original instruction's; signals and suspensions see the original
frame. #AC and DR0-DR3 data breakpoints behave as on the bare page. The
XSAVE family raises #UD (CR4.OSXSAVE clear). Sources, decisions and the
remaining refusals are in the
[family contract](f7-family-3dfx-voodoo.md#fx-tdfxfin-part-12-the-remaining-trapped-window-instruction-forms).

## fx-tdfxfin Part 13: review r1 board findings

Lead decisions of `docs/directives/fx-tdfxfin.md` Part 13 for the tdfx
findings of review r1 (`build/codex/evidence/tdfxfin-review-r1.md`):

- **DOS native mode (finding 1).** `mode_adapter`, `single_adapter` and
  `enter` require a normalized board (`probe_normalized`). An inherited
  SLI/AA board that the desktop has not adopted keeps the firmware VBE
  path for DOS, as before this lane; after a committed adoption the board
  reads back normalized and DOS native mode is admitted again.
- **Rollback failure (finding 2).** When the DDX refuses a mode or the
  adoption fails, a failed `board_unadopt`/`board_release`/`release` keeps
  the claims and mappings, sets `blocked`, `engine.touched` and
  `cpu_safe = false`, and records `fault("board_rollback_failed")`.
- **Enabled slave command FIFO (finding 9).** Before the original
  `mapSlavePhysical` relocation, `board_acquire` reads each slave's
  `cmdBaseSize0`/`cmdBaseSize1` (BAR0 + 0x80024/0x80054, enable bit 8)
  read-only through the firmware BAR0. An enabled ring refuses adoption
  with no mutation: `[tdfx] board refused reason=slave_ring
  at=bb:dd.f value=size0/size1 fallback=firmware`, and the board keeps the
  firmware path. A slave that does not answer (all ones) gives no proof
  and is not refused; that residual stays unverified on hardware.
- **Inherited-state predicate (finding 10).** `die_state` tests every
  field that the original disable branch (`lin_mode.c:1514-1549`) and X's
  `TDFXDisableSLI` (`tdfx_sli.c:17-75`) write on the board's own dies:
  the cfgInitEnable bits the branch clears (mask `0x4ffff800`: snoop,
  swap, quick sampling, init-register snoop), every bit of cfgVideoCtrl0
  (a slave may keep the HSYNC/VSYNC tristate the branch writes there),
  cfgSliLfbCtrl, cfgAALfbCtrl, cfgVideoCtrl1 (0x84), cfgVideoCtrl2 (0x88),
  cfgAADepthBufferAperture (0x90) and cfgSliAAMisc (0xac). A normalized
  board is the branch's fixed point, which a committed adoption leaves.
- **Topology snapshot (finding 11).** `probe` fills a caller-owned
  `struct topology` (`probe_board`); only `adopt` sets the driver's
  `board`, and `start` uses that one snapshot through adoption.

Host evidence: `tests/host/test_tdfx.py` scenarios `inherited_release`,
`inherited_primitive`, `board_slave_ring` and the topology field table;
the Part 13 reverted-fix check makes `topology` fail without the finding 1
gate and `inherited_release` fail without the finding 2 record. The
adoption record of the original disable branch is in
`third_party/glide3x/ciuki/PATCHES.md` (Parts 11/12).
