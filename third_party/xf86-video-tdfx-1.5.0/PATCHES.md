# xf86-video-tdfx 1.5.0 in CiukiOS: changes to upstream

**No upstream file is modified.** `upstream/` is the release archive
(`xf86-video-tdfx-1.5.0.tar.bz2`, SHA-256
`2f4580e1f66901dd578d6e1f73df8150fd4b8480eb0c9653d4c5d8e0f8e78561`, fetched
from <https://www.x.org/releases/individual/driver/>, the same bytes from
<https://xorg.freedesktop.org/archive/individual/driver/>) byte for byte;
`SHA256SUMS` lists all 37 files and `ciuki/generate.py --check` verifies them.

Version choice: 1.5.0 (2019) is the last release. Its `compat-api.h` keeps
the pre-1.13 server ABI (`SCRN_ARG_TYPE`, `xf86ScreenToScrn`, ...) that the
shared layer reproduces (xorg-server 1.7.7, video ABI 6), and it is the only
release with `XSERVER_LIBPCIACCESS` probing and the per-board maximum clock
table (`MaxClocks`, Voodoo3 2000/3000 by subsystem id).

Compiled: `tdfx_drv_la_SOURCES` of `upstream/src/Makefile.am` in its order
without the `if DRI` sources: `tdfx_accel.c tdfx_dga.c tdfx_driver.c
tdfx_hwcurs.c tdfx_io.c tdfx_priv.c tdfx_sli.c tdfx_video.c`. Six are
compiled as they are; `tdfx_driver.c` is compiled from its generated view
`ciuki/gen/tdfx_driver.c`, which only **inserts** lines (items 4 and 5; the
host gate checks that every upstream line is present, in order). Not
compiled: `tdfx_dri.c` (no X DRI extension, item 1). `tdfx_priv.c` uses the
generated reset-delay adapter described in item 12 below.

| # | Adaptation | Where | Reason |
| --- | --- | --- | --- |
| 1 | `config.h`: `PACKAGE*`, `VERSION`, `HAVE_XAA_H`; not defined: `TDFXDRI`, `TDFXDRI_DEVEL`, `XFree86LOADER`; `<stdlib.h>` and `<string.h>` included as the server's `misc.h`/`os.h` do | `ciuki/config.h` | The configuration an i386 xorg-server 1.7.7 build has without the DRI extension: the Mesa 7.11.2 tdfx driver runs over the kernel's own DRM glue (`drivers/video/tdfx/mesa_*.c`), not through `tdfx_dri.c`. |
| 2 | `malloc`/`calloc`/`realloc`/`free` name the X server heap (`xddx_malloc` ...) | `ciuki/config.h`, `xddx/xserver.c` | 1.5.0 calls the C allocator and mixes it with `xnfcalloc` (`TDFXGetRec`/`TDFXFreeRec`). One heap, supplied by the platform (as for xf86-video-mach64 6.9.7). |
| 3 | `inb/outb/inl/outl`, `MMIO_IN*/MMIO_OUT*`, `usleep`, `gettimeofday`, `pci_device_cfg_read_u32` are platform service calls; `pci_device_cfg_write_u32` is refused and counted | `xddx/include/xddx_dix.h`, `xddx/xserver.c` | Every access goes through the CiukiOS leases (BAR0 register window, BAR2 I/O block and the VGA registers it decodes, VGA ports, the FIFO/cursor page at the top of video memory, the A0000h window) and through the register model on the host. Configuration writes: `TDFXInitChips` rewrites BAR0/BAR1 with the values it just read, `cfgInitEnable` (bit 10 set, then restored) and `cfgPciDecode`/`busSnoop1`; for the single chip upstream enables (`numChips = 1`) the refusal leaves the BIOS assignment those writes reproduce, and the PCI configuration stays the platform's. |
| 4 | **Video memory layout.** After `allocateMemory`, `ciuki_tdfx_layout` sets `fbOffset = 0`, `cursorOffset = top − 4 KiB`, `fifoOffset = cursorOffset − 256 KiB` (`CMDFIFO_PAGES` = 64), and the DRI-disabled values `texSize = −1`, `backOffset = videoRam`, `depthOffset = −1` | `ciuki/generate.py` → `ciuki/gen/tdfx_driver.c`, `ciuki/tdfx_port.c` | Upstream puts the cursor at 0 and the FIFO at 4 KiB, the frame after them. CiukiOS keeps the frame where the firmware and its presenter have it (offset 0 of BAR1), so the kept firmware scanout (item 5) needs no start-address change and application modes publish the LFB at BAR1. The DRI-disabled branch is upstream's own (no X DRI here); `backOffset` at the top keeps `TDFXSetLFBConfig`'s tiled LFB region empty, so the CPU sees the FIFO, cursor and the Mesa port's heap linearly. A frame that does not fit below the FIFO fails ScreenInit. |
| 5 | **Firmware scanout kept** (lead rule fx-gap61 tdfxddx: at boot the firmware mode stays untouched unless a mode change is requested). While `ciuki_tdfx_scanout_kept()`: `TDFXSave` does not write `vgaInit0` nor call `vgaHWEnable`; `TDFXModeInit` copies the running `vidProcCfg`, stride, start address, screen size, PLL, DAC mode and `vgaInit0` into `ModeReg` (after checking that they are the frame PreInit validated: video processor and desktop on, linear, start = `fbOffset`, pixel format, stride, size, none of the `VIDPROCCFGMASK` overlay/interlace bits `TDFXInitVideo`'s overlay reset would clear) and runs only the engine part of `DoRestore` (upstream's own lines: sync, `hwCurPatAddr`, clip0/clip1, `vidProcCfg`, src/dst base, sync); `TDFXAdjustFrame` does not write the start address. A refused frame fails ScreenInit before any display register is written and shuts the FIFO `TDFXInitFifo` installed (`TDFXShutdownFifo`). | `ciuki/generate.py` → `ciuki/gen/tdfx_driver.c`, `ciuki/tdfx_port.c` | Upstream's ScreenInit always programs a mode (`TDFXModeInit`: VGA CRTC, PLL, DAC mode, CLUT) and pans. On real hardware a PLL rewrite can make a CRT resynchronise even with the same value. LeaveVT of a kept screen restores the engine state, the cursor address and the firmware's `vidProcCfg` (cursor off), and shuts the FIFO; the picture never changes. An explicit mode (`tdfx_port_enter`) closes the kept screen and runs upstream unchanged. |
| 6 | Sub-modules `vbe`, `int10` absent; `ddc` present as registrations (EDID readers find no monitor); I2C buses do not initialise | `xddx/xserver.c`, `ciuki/tdfx_port.c` (`modules`) | `TDFXPreInit` returns FALSE without the `ddc` module. The firmware broker and the monitor service own the video BIOS and EDID, as for ViRGE and Mach64. Consequences in upstream code: no int10 soft boot (CiukiOS binds only the POSTed primary adapter), "Unable to init I2C Bus." is logged, the default mode list applies. |
| 7 | X server objects are registrations only: fb, mi, XAA GC layer, pixmap cache, offscreen manager, Xv dispatch, DGA; `BlockHandler`/`WakeupHandler` no-ops; `miSetZeroLineBias`, `UpdateCurrentTime`, `xf86LoaderCheckSymbol` (built-in vgaHW entry points) | `xddx/xserver.c`, `xddx/include/*` | CiukiOS draws through its display service; the server role calls the registered entry points directly in the server's order (`docs/design/tdfx-ddx-port.md`). XAA's 64-bit cursor interleave and the programmed-origin 8x8 pattern call were added to the shared server role for this driver. |
| 8 | Reads of status (0h) and of the command FIFO 0 read pointer (`SST_FIFO_RDPTRL0`, 8002Ch) are supervised as one wait group; past 500 ms the status reads idle with 31 free entries and the read pointer equals the driver's write pointer | `ciuki/tdfx_port.c` (`waits`), `xddx/xserver.c` | `TDFXSync`, `TDFXMakeRoomNoProp`, `TDFXSyncFifo`, `GetReadPtr` and `TDFXMakeSpace` loop without a time bound (`TDFXSyncFifo` resets the FIFO after 3 s and retries three times). `engine_timeout` latches; no register write is added or removed. |
| 9 | One driver instance per boot | `xddx/server.c` | The driver's statics, as one X server process. |
| 10 | The second non-write-combined mapping of a driver is video memory | `xddx/xserver.c` | `TDFXMapMem` maps BAR0 and then BAR1, both `PCI_DEV_MAP_FLAG_WRITABLE` only. |
| 11 | `xf86ValidateModes`' memory check follows `xf86CheckModeSize` (videoRam); the aperture limit applies only when positive | `xddx/xserver.c` | `TDFXPreInit` passes `availableMem = videoRam − 4096 − (CMDFIFO_PAGES << 12)`, which is negative (KiB minus bytes); the real server checks memory against `videoRam` and its `miScanLineWidth` ignores the aperture for linear formats. |

Upstream behaviour kept as it is (observed by the host model, listed for the
hardware trial): `TDFXCountRam` writes `dramInit1` (delay/refresh values;
not on Banshee) and sets `miscInit1` bit 0 (and the 2D block-write disable on
SDRAM) at every PreInit; `TDFXSetLFBConfig` writes `lfbMemoryConfig`;
`TDFXInitVideo`'s overlay reset writes `vidProcCfg` with the overlay bits
cleared (a kept frame using them is refused), `rgbMaxDelta` and the chroma
key; the DAC table is read with index read-back loops at ScreenInit; the
2D engine runs only through command FIFO 0 (`TDFXInitFifo` at ScreenInit and
EnterVT, `TDFXShutdownFifo` at LeaveVT); every screen-to-screen copy syncs
the engine first (`TDFXSubsequentScreenToScreenCopy`); `FLUSH_WCB()` reads
port 80h when the FIFO wraps.

## 12. Original ResetFifo primitive (fx-tdfxops)

`ciuki/gen/tdfx_priv.c` retains the complete upstream `TDFXResetFifo`
register sequence and `InstallFifo` call. Its two `gettimeofday` busy loops
become `ciuki_tdfx_reset_wait`: at least two seconds per reset assertion,
one-millisecond platform delay slices, a finite slice cap and rejection of
a reversed clock. A failed delay returns while the fault/resources remain
retained. A wrapper exposes the original static routine to the port.

`tdfx_port_reset_fifo` requires the existing serialized owner. It saves
readable 2D context, invokes that original routine, syncs its newly installed
FIFO, requires three *raw platform* idle observations with empty FIFO, then
restores the readable registers with PCI-room checks and readback. It never
replays a command register, changes a mode or infers completion from xddx's
synthetic timeout answers. Success clears the port fault; failure retains it.
All 3D users must be invalidated by the caller before reuse. The production
driver now invokes this primitive after a bounded 2D/FIFO failure, invalidates
the old 3D service and advances its reset epoch first. The FIFO-loan checkpoint
(`tdfx_port_engine_context`, `tdfx_port_reset_fifo_to`) restores the desktop's
Y origin and readable context after a client failure. `TDFXInitFifo` restores
the upstream FIFO sync dispatch after a loan (ResetFifo's internal
InstallFifo alone does not). Failed operations keep their errors and damage;
the presenter acknowledges only a completed reset for subsequent batches.
Failed reset or rollback retains the fault and leases. No new upstream bytes
or generated view are introduced by this binding.

The recipe also links the original Glide VSA-100 board routines from
`third_party/glide3x/ciuki/`; their separate licence, provenance and changes
are recorded there. They are not reclassified as X.Org MIT source.

## 13. Offscreen multi-chip platform binding

The operational 2D DDX remains the single desktop owner. The kernel lends
its FIFO under the presenter, initializes offscreen slaves through the
complete original Glide `initSlave`, delivers independent verified per-die
streams through the existing all-die DDX FIFO protocol, and resolves both
present paths back into the leased desktop. No upstream DDX source or
generated DDX view changes for this continuation. Glide's source identity,
private exports, adaptations and licence remain in its own PATCHES/UPSTREAM
records. The original DDX reset still recovers the master; abandoned slaves
use original Glide reset and require raw idle/state readback before fresh
service admission. Neither interrupted draws nor old contexts are replayed.

## 14. Production offscreen FSAA platform binding

No original or generated DDX source changes. The existing original Napalm
AA-plan/sample-read/format-pack functions are bound through the kernel engine
record to Mesa's checked offscreen owner. The master keeps its DDX mode and
scanout. One-chip VSA-100 now supplies the same reversible snapshot as paired
boards, using its existing master resources without a slave BAR relocation.
Verified physical streams select independent primary/secondary attachments;
all participating FIFOs must finish before the original desktop state returns.
Failures retain the existing writer/claim/recovery policy. See continuation 9
in `docs/design/tdfx-ddx-port.md` and `build/codex/tdfxops-report.md`.
