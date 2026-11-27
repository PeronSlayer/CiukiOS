# xf86-video-mga 2.0.1: CiukiOS compilation and platform changes

**No upstream file is modified.** `upstream/` is the complete release
archive, retained as `xf86-video-mga-2.0.1.tar.xz`, SHA-256
`27a33b70837965bb4a5f27fd260be085ca5bba837a4e62907f093c2f205603ab`.
The archive URL and license are in `UPSTREAM.json`; per-file notices and
`COPYING` remain intact. `SHA256SUMS` covers all 55 pristine release files.
`ciuki/generate.py --check` verifies the archive, inventory and views.

The recipe compiles all common C sources from `src/Makefile.am`, plus its
XAA `mga_arc.c` and optional `mga_exa.c`. Configuration retains XAA as the
default and accepts upstream's `AccelMethod=EXA`. `mga_dri.c` is the X server
DRI1 registration layer and still needs shared owner-backed X DRI/libdrm
services before it can be compiled. The existing CiukiOS Mesa 7.11.2 / Linux
MGA owner supplies WARP/DMA authority, not those X registration services.
The complete DDX source, including EXA and X DRI, is retained in the
inventory. This is not a full X protocol server.

| Item | Adaptation | Reason / effect |
| --- | --- | --- |
| 1 | `ciuki/config.h`: release macros, `HAVE_XAA_H`, `USE_XAA`, `USE_EXA`; no `MGADRI` or X loader | Reproduce the native shared server configuration. Heap names map to the one tracked xddx platform heap. |
| 2 | `mga_driver.c` view: after selecting BARs set `iload_bar = -1` | Use the driver's existing MMIO ILOAD fallback; do not map BAR2 as a second alias or misclassify it as framebuffer. All G-series engine, DAC, BIOS, output, DGA, Xv, shadow and XAA source is compiled. |
| 3 | `mga_bios.c` view: the 128 KiB stack array becomes a tracked zeroed allocation, released on every parser exit | Respect the kernel's 4096-byte frame limit. The parser and defaults remain upstream. Allocation failure returns FALSE after installing upstream defaults. |
| 4 | `mga_bios.c` view: replace the prefix-only `pci_device_read_rom` call with checked `xddx_video_bios(..., 0x20000)` | PInS and BIOS output information live beyond 1 KiB. Read the POSTed primary adapter's shadow only after signature, declared length and PCIR vendor/device/display-class checks. Missing/short BIOS retains upstream defaults. |
| 5 | `mga_merge.c` view: `%f`-only `sscanf` becomes `xddx_scan_float` | Preserve the positive decimal monitor-range grammar without importing scanf into the kernel. Other merge code remains intact; CiukiOS exposes one primary head, not an X multi-screen layout. |
| 6 | `ciuki/mga_port.c`: driver descriptor, mode preflight, waits, generation/disposal hooks and prefix wrappers | Chip programming is upstream. Generation hooks retire pointers the driver's CloseScreen frees and avoid double destruction of its cursor. Disposal unregisters persistent I2C buses before their tracked memory is freed. |
| 7 | Shared `xddx` mapping and VRAM hooks | MGA maps its WC framebuffer before registers. Its BAR identity determines mapping kind; measured usable VRAM populates the driver's Device videoRam override, avoiding destructive MGACountRam while a presenter owns pixels. Existing drivers retain their previous defaults. |
| 8 | Optional native DDC source composition in shared `xddx` | Compile pristine xorg-server 1.7.7 `xf86i2c.c`, `ddc.c`, `interpret_edid.c`, `print_edid.c`; import `fbdevhw.h`, `mizerarc.h` once. The shared `native_services.c` supplies single-entity and server registrations. Native VBE/int10 and Linux fbdev modules stay unavailable. |
| 9 | Shared checked masked PCI configuration service | MGA DAC restore requires OPTION, OPTION2 and OPTION3 writes. The platform serializes and verifies those offsets, refuses BAR/ROM/command writes, and latches failed updates. Providers without this callback retain the prior refusal behavior. |
| 10 | Shared wait supervision: FIFO byte, engine busy byte, retrace/status and scanline count | The existing 500 ms engine / 40 ms retrace bounds apply. A poll-count ceiling also terminates a stopped clock. No replacement engine or PLL recipe is introduced. |
| 11 | Shared binary32 runtime additions and libc vocabulary | Double-to-float RNE conversion, binary32 multiply/divide/subtract, equality and unsigned conversion serve upstream arithmetic. Target builds use no x87/SSE; native differential tests check conversion against the CPU. `fabs`, comparison/copy strings, byte reversal and time access stay local to the combined object. |
| 12 | Kernel `matrox/ddx.c`, existing `driver.c` and 3D return hook | Existing display/marker/quarantine authority remains. DDX owns production 2D/cursor/DPMS and mode/VT programming. Primary/secondary/WARP DMA must be idle before upstream `MGAStormEngineInit` reestablishes the 2D state. The four existing DOS native tuples borrow the quiescing framebuffer lease. |
| 13 | `mga_port_rebind` and kernel native RGB565 publication | Preserve the upstream saved desktop while the application framebuffer lease is published. Hide/sync, withdraw aliases and release mode claims before fbdev takes ownership; after new claims update cached MGA/vgaHW/pixmap mapping pointers only, without ScreenInit or another snapshot. Engine stop detaches; provider end reacquires and executes the original LeaveVT. Indexed Win32 leases retain firmware fallback pending the separate DAC/retrace contract. |

Continuation adaptations:

- `mga_exa.c` view reads drawing-engine busy as `INREG8(Status+2) & 1`
  instead of `INREG(Status) & 0x10000`: the same hardware bit, using the
  bounded byte engine-poll supervisor. Cache flush and FIFO writes remain
  upstream. Stopped-clock and busy-engine fixtures exercise termination.
- Round 8's `mga_exa.c` view includes private `xddx.h` for fault reporting
  and replaces only UploadToScreen's raw ILOADBase store loop with checked
  32-bit MMIO through the existing ColorExpandBase fallback. FIFO chunks
  and waits follow upstream mgaSubsequentImageWriteScanline; bytewise
  source assembly zeroes dword tails without reading source padding.
  Failed setup/waits or checked writes return FALSE before more upload
  data. The register setup/launch and success mark remain upstream.
  The one shared server dispatches resident EXA image uploads for GXcopy,
  validates signed pitch/source span and propagates faults before sync.
- `ciuki/mga_port.c` retires EXA generation records on failed start, clears
  pointers already freed by CloseScreen, reports EXA acceleration and rebinds
  its memoryBase with the MGA and screen-pixmap pointers. The shared EXA
  solid/copy/sync and resident locked-byte allocator are defined once in
  xddx; Render/migration/Xv dispatch remains outside the native interface.
- Native indexed publication supersedes item 13's indexed limitation for
  the accepted 640x480x8 tuple. Palette loads use the original LoadPalette,
  followed by its queued G400+ block callback synchronously (also after
  ScreenInit/SwitchMode/EnterVT colormap installation). Palette changes
  while away remain deferred until EnterVT. A scoped
  register-base change accesses no dormant framebuffer pointer or engine
  state. Temporary claims/aliases are released, with failed releases kept
  for provider-end retry. Vblank uses MGAAdjustFrame's out-of/into-retrace
  transition at 0x1FDA, bounded by 40 ms and one million reads. 800x600x8
  with 800-byte pitch still fails upstream's pitch granularity.
- Continuation round 3 propagates the shared server's checked destroy result
  through private `mga_port_destroy`; the kernel retains the port and VGA
  guards on refusal and retries destruction before releasing them. Native
  startup preflights transport callbacks, the packed DAC formats, byte pitch,
  visible/VRAM/cursor extents and upstream mode limits before owner changes
  or hardware access. Indexed cursor requests require exact RGB colors;
  palette indices are refused before image/hide operations rather than
  interpreted through zero RGB masks. These are platform glue changes; no
  pristine source or register sequence changes.
- Continuation round 4 disables native drawing/cursor/DPMS before detach
  withdraws aliases, including a refused resource release. Startup refuses
  leftover VGA claims or aliases before changing the release authority; the
  existing stop/end path must finish cleanup before reattachment. The host
  fixture injects every VGA claim/activation/map failure and each partial
  release, and checks no hardware writes on refused operations/startup.
  The retained WARP return refuses an inactive/detached owner; inactive sync
  uses the platform idle proof instead of a closed/dormant DDX screen.
  No pristine source, compilation view or server ABI change is involved.
- Continuation round 5 preserves the active mode/DAC metadata and every
  mapping/claim when provider end refuses an attached application. New
  provider prepare/begin and retained application reattachment refuse pending
  mode-register/cursor cleanup, including palette callbacks and failed
  pre-ScreenInit acquisition. Mode switching requires a live transaction;
  framebuffer uploads check the original borrowed resource's generation,
  range and QUIESCING state before touching pixels. The host platform
  fixture covers every provider claim/activation/map failure, partial
  cleanup retries and no side effects on refusal. These guards introduce
  no upstream, generated sequence, shared server or public ABI changes.

XAA GC/pixmap cache and Xv are registration services in the shared native
server. CiukiOS dispatches its drawing requests directly through the
registered XAA primitive callbacks, cursor and DPMS, rather than through X
GC or Xv protocol requests. Unsupported GC dispatch latches an explicit
fault if reached; it does not fabricate drawing. Multi-screen `MergedFB`
and a second independent head are not exposed by CiukiOS's single-display
contract. Upstream output selection, DAC, dual-head and merge source is
retained, but this port does not claim those OS capabilities.

Continuation round 6 changes only shared platform transfer glue, not
pristine or generated driver code: `xddx/server.c` recognizes the single
register aperture as a device scanline buffer and uses checked dword
transfers, as it already did for multi-aperture buffers. Shared
`XAAMoveDWORDS` uses the same MMIO service for the driver's indirect
scratch-buffer transfers. The driver's bit order, FIFO waits/chunking,
clipping and MaxBlitDWORDS splitting remain intact. The host board model
consumes original pattern/ILOAD register writes and compares full scanouts
against independent bit/pixel oracles at every supported depth; EXA's
unregistered monochrome operations explicitly refuse without writes.

Continuation round 7 adds shared native scanline image dispatch and a private
`mga_port_image` forwarding wrapper. Follow pinned X server 1.7.7
`xaaImage.c:XAAWritePixmapScanline`: setup/rectangle, selected buffer,
subsequent scanline, rotating buffer index and synchronous completion.
Stage exact source bytes with zero dword padding, including unaligned inputs
and the final row without readable padding. Checked MMIO serves device
buffers and RAM serves scratch. Preserve MGA's `NO_GXCOPY` flag and original
FIFO chunks/ILOAD sequence. No pristine or generated driver code changes.
The host model checks all 15 permitted raster operations against independent
byte/pixel oracles, with narrow/wide rows and rebound mappings; unsupported
EXA image dispatch and MGA GXcopy uploads refuse before hardware writes.
Shared host tests cover rotating/replaced buffers, device staging in both
aperture profiles, callback failures and stopped dispatch on faults.

`src/kernel/drivers/video/matrox/build.py` uses the common xddx link and
localization step. Only `mga_port_*` is exported; host target tests link the
port together with the existing MGA Linux DRM adapter and with every other
DDX, and audit `nm`, allowed undefined symbols and no FPU/SIMD instructions.
