# xf86-video-mga 2.0.1: CiukiOS compilation and platform changes

**No upstream file is modified.** `upstream/` is the complete release
archive, retained as `xf86-video-mga-2.0.1.tar.xz`, SHA-256
`27a33b70837965bb4a5f27fd260be085ca5bba837a4e62907f093c2f205603ab`.
The archive URL and license are in `UPSTREAM.json`; per-file notices and
`COPYING` remain intact. `SHA256SUMS` covers all 55 pristine release files.
`ciuki/generate.py --check` verifies the archive, inventory and views.

The recipe compiles all common C sources from `src/Makefile.am`, plus its
XAA `mga_arc.c`. Configuration selects XAA (xorg-server 1.7.7 includes it),
not optional EXA. `mga_dri.c` is the X server DRI1 registration layer; it is
not compiled because the existing CiukiOS Mesa 7.11.2 / Linux MGA owner
supplies that service. The complete DDX source, including EXA and X DRI,
is retained in the inventory. This is not a full X protocol server.

| Item | Adaptation | Reason / effect |
| --- | --- | --- |
| 1 | `ciuki/config.h`: release macros, `HAVE_XAA_H`, `USE_XAA`; no `USE_EXA`, `MGADRI` or X loader | Reproduce the native shared server configuration. Heap names map to the one tracked xddx platform heap. |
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

XAA GC/pixmap cache and Xv are registration services in the shared native
server. CiukiOS dispatches its drawing requests directly through the
registered XAA primitive callbacks, cursor and DPMS, rather than through X
GC or Xv protocol requests. Unsupported GC dispatch latches an explicit
fault if reached; it does not fabricate drawing. Multi-screen `MergedFB`
and a second independent head are not exposed by CiukiOS's single-display
contract. Upstream output selection, DAC, dual-head and merge source is
retained, but this port does not claim those OS capabilities.

`src/kernel/drivers/video/matrox/build.py` uses the common xddx link and
localization step. Only `mga_port_*` is exported; host target tests link the
port together with the existing MGA Linux DRM adapter and with every other
DDX, and audit `nm`, allowed undefined symbols and no FPU/SIMD instructions.
