# xf86-video-vmware 13.4.0 in CiukiOS: changes to upstream

**No upstream file is modified.** `upstream/` is the release archive
(`xf86-video-vmware-13.4.0.tar.xz`, SHA-256
`aed31ee5ed5ecc6e2226705383e7ad06f7602c1376a295305f376b17af3eb81a`, fetched
from <https://www.x.org/releases/individual/driver/>) byte for byte;
`SHA256SUMS` lists all 89 files and `ciuki/generate.py --check` (run by
`tests/host/test_vmware_ddx.py`) verifies them.

fx-svga round 2 compiles the **legacy path** of the DDX on the shared X server
layer `src/kernel/drivers/video/xddx` (server ABI 1.7.7): every `.c` file of
`vmware_drv_la_SOURCES` (`upstream/src/Makefile.am:37-64`): `bits2pixels.c`,
`vmware.c`, `vmwarecurs.c`, `vmwarectrl.c`, `vmwarexinerama.c`,
`vmwarevideo.c`, `vmwaremodes.c`, `vmware_bootstrap.c`, `vmware_common.c`.
Recipe: `src/kernel/drivers/video/vmwaresvga/ddx/build.py` (one relocatable
object, only `vmware_port_*` global). `vmware.c` is compiled from the
generated view `ciuki/gen/vmware.c`: the upstream file plus the exact-match
insertions below (items 5–8), each marked `CiukiOS view (PATCHES.md item N)`;
no upstream line is removed or edited. The vmwgfx path (`vmwgfx/`, `saa/`)
is not compiled (item 1).

## Items

| # | Where | What and why |
| --- | --- | --- |
| 1 | `ciuki/config.h` | What autoconf would write for an i386 host with xorg-server 1.7.7, libpciaccess and **neither libdrm nor xatracker**: `HAVE_XORG_SERVER_1_1_0/1_2_0/1_5_0/1_7_0` (`configure.ac:75-90`; `>= 1.12.0` at `:92` fails). `BUILD_VMWGFX` stays undefined: `configure.ac:116-117` (`PKG_CHECK_MODULES([LIBDRM]...)`) and `:119-128` (`xatracker >= 0.4.0`, Mesa's Gallium `xa` frontend) set `BUILD_VMWGFX=no`, so `:151-153` never runs `AC_DEFINE([BUILD_VMWGFX])`. `vmware_bootstrap.c` then hooks the legacy path (`:296-300` `VMwarePciProbe` → `vmwlegacy_hookup`; `:232-258` `VMwarePreinitStub` logs "Driver was compiled without KMS- and 3D support."). This matches fx-gpuplat lead decision D3 (2026-11-25): vmware 13.4.0 where UMS works keeps modes in the DDX. |
| 2 | recipe flags (`DEFINES`) | `-DRENDER=1 -DPANORAMIX=1` for every source of the object: what xorg-server 1.7.7's generated `xorg-server.h` defines for a default build (`xorg-server-1.7.7/configure.ac:1062` `AC_DEFINE(RENDER)`, `:1002` `AC_DEFINE(PANORAMIX)` with Xinerama on by default). With `RENDER`, `xddx_dix.h` defines `ARGB_CURSOR` as `include/cursor.h:58-60` does, so `xf86CursorInfoRec` has one layout in the driver and the server role and the alpha cursor (`vmwarecurs.c:143-191`, `:316-320`) is compiled. |
| 3 | `ciuki/config.h` | 13.4.0 calls the C allocator (xorg-server 1.13 removed `xalloc`) and mixes it with X server allocations (`xnfcalloc`'ed `driverPrivate` released with `free()` in `VMWAREFreeRec`); `malloc/calloc/realloc/free` name the one X server heap of the port. |
| 4 | `ciuki/vmware_port.c` (`xddx_wait_port`, `xddx_wait_keep`) | `vmwareWaitForFB` (`vmware.c:200-204`) loops on `SVGA_REG_BUSY` without a bound, through the index/value port pair (`outl(indexReg, SVGA_REG_BUSY)` before every `inl(valueReg)`). The two link-time hooks of `xddx.h` make that loop one supervised engine wait: the index write of the wait does not end it, and past `XDDX_ENGINE_BUDGET_US` the read is answered 0 with the fault `engine_timeout` latched (the port then refuses FIFO work; host test "wedged device"). No upstream byte changes. |
| 5 | `ciuki/gen/vmware.c` (3 insertions), `ciuki_vmware_fifo_mapped` | `VMWAREInitFIFO` returns `void` and keeps a stale pointer when `pci_device_map_range` fails (`vmware.c:1062-1071`), and `VMWAREScreenInit` ignores `VMWAREMapMem`'s result (`:1408`) before `memset(pVMWARE->FbBase, ...)`. The view ends `VMWAREScreenInit` (after `VMWAREInitFIFO` and after `VMWAREMapMem`) and `VMWAREEnterVT` with `FALSE` instead of dereferencing a mapping the platform refused. Host tests "FIFO mapping refused", "framebuffer mapping refused". |
| 6 | `ciuki/gen/vmware.c` (1 insertion), `vmware_port_attach` | An attached screen (the firmware/presenter frame at the device's current size, the driver's own default mode, `vmware.c:630-643`) keeps its frame: the `memset` of `FbSize` bytes at `:1413` is skipped; the full-screen `SVGA_CMD_UPDATE` that follows shows the kept frame. Explicit modes clear as upstream. |
| 7 | `ciuki/gen/vmware.c` (2 functions appended) | `ciuki_vmware_stop_fifo`/`ciuki_vmware_init_fifo` call the static `VMWAREStopFIFO`/`VMWAREInitFIFO` for the FIFO hand-over to the vmwgfx kernel port (one FIFO user, `docs/design/f7-family-vmware-svga3d.md` S3): `vmware_port_fifo_release` drains (`vmwareWaitForFB` until `NEXT_CMD == STOP`, item 12) before stopping; `vmware_port_fifo_reclaim` is `VMWAREEnterVT`'s FIFO step. |
| 8 | `ciuki/gen/vmware.c` (1 insertion) | `VMWAREPreInit` saves the VGA state (`VMWARESave` → `vgaHWSave`, `vmware.c:372-376`) before anything sets `hwp->IOBase`: only `VMWAREScreenInit` calls `vgaHWGetIOBase` (`:1393-1394`), and xorg-server 1.7.7's `vgaHWGetHWRec` leaves it 0 (`third_party/xorg-server-headers/src/vgaHW.c:1625-1716`). The CRTC index/data and input-status-1 accesses would then address ports 04h, 05h and 0Ah, the ISA DMA controller. The view calls `vgaHWGetIOBase` right after `vgaHWGetHWRec`. Upstream defect, found by the host model (it flagged the read of port 0Ah). |
| 9 | `ciuki/vmware_port.c` (`xddx_display_modes`) | An explicit mode is a server run whose `Display` subsection names it (`hw/xfree86/common/xf86Mode.c:1463-1475` puts named modes first), so `VMWAREPreInit` takes its size as the virtual size (`vmware.c:699-701`); the legacy driver never programs less than its virtual size (`VMWAREModeInit`, `:884-885`), so a smaller explicit mode is a new server generation. |
| 10 | `ciuki/vmware_port.c` (`generation_end`) | `VMWAREScreenInit` appends its default modes and the hardware maximum to `pScrn->modes` at every generation (`vmware.c:1548-1560`, untimed `VMWAREAddDisplayMode` entries). In a server that lives as long as the kernel they would accumulate; the closed generation's entries are removed, and the driver's pointers to records the server freed are cleared. |
| 11 | `ciuki/vmware_port.c` (`vmware_port_cursor_move`, `vmware_port_cursor_show`) | fx-svga round 3 (the DDX as the SVGA II 2D owner, `src/kernel/drivers/video/vmwaresvga/ddx.c`). The cursor's position and visibility are register writes only (`vmwareSetCursorPosition` → `vmwareShowCursor`/`vmwareHideCursor` → `vmwareWriteCursorRegs`, `vmwarecurs.c:194-262`: `SVGA_REG_CURSOR_ID`, `_X`, `_Y`, `_ON`; no FIFO word), so the port no longer answers `-EBUSY` for them while the FIFO is lent (item 7). The kernel owner keeps the FIFO lent between its own FIFO operations (the CiukiOS presenter draws by CPU and relies on framebuffer traces, which the device runs only while the FIFO is disabled, `svga_reg.h:1059-1063`), and moves the cursor at pointer rate without enabling the FIFO. The cursor *image* (`SVGA_CMD_DEFINE_CURSOR`/`_ALPHA_CURSOR`, FIFO commands) still needs the FIFO. When the FIFO is lent to the vmwgfx kernel port, the owner glue refuses cursor calls itself (the cursor is hidden before that lend, design S3). No upstream byte changes. |
| 12 | `ciuki/vmware_port.c` (`vmware_port_fifo_release`, `struct vmware_drain`) | fx-vmsvga. Before the FIFO hand-over (item 7) stops the FIFO, it must be empty: `SVGA_REG_CONFIG_DONE` 0 stops the device reading it (VMware SVGA Device Developer Kit `doc/svga_interface.txt`, which also defines empty as `SVGA_FIFO_NEXT_CMD == SVGA_FIFO_STOP`). Every reference treats `SVGA_REG_BUSY` 0 after one sync as a drained FIFO and never syncs again: upstream's `vmwareWaitForFB` (`vmware.c:200-204`: `SVGA_REG_SYNC` 1, then loop while `SVGA_REG_BUSY`), Linux vmwgfx `vmw_device_fini` (one sync and BUSY loop, then `CONFIG_DONE`) and `vmw_fifo_idle` (BUSY == 0), and the devkit's `SVGA_SyncToFence` ("This will drain the entire FIFO"; a BUSY 0 before the fence "might be a bug in the SVGA device"); `svga_reg.h:633-634` ("The FIFO is sync'ed once BUSY is zero") and `:679-681` (BUSY "reads as FALSE when the FIFO has been completely drained") say the same. The repeated sync is therefore a CiukiOS safeguard, not upstream behaviour: CiukiOS stops the FIFO (`CONFIG_DONE` 0) after every window, which neither upstream (FIFO enabled for the life of the screen) nor Linux does, so a BUSY 0 that came early would stop a FIFO with commands still in it. That VMware returns BUSY 0 early is inferred from its counters below, not proven on VMware; the next VMware run's `fifo release resynced=` lines confirm or refute it (if they appear, the lead revisits the per-window stop, decision D2 of fx-vmsvga). On VMware Workstation 26.0.1 the owner quarantined the engine after its ninth FIFO window (one `SVGA_CMD_DEFINE_CURSOR`, 16 928 bytes): `windows=9 window_failures=1 cursor_images=9 reason=ddx_fault` (`build/codex/vmware-cd-install-serial.txt:3208`), the counters of a definition that succeeded and a release that returned `-EIO`, which after a fault-free definition only `fifo_not_drained` (`BUSY` 0, `NEXT_CMD != STOP`) produces; the fault string itself was not logged then. The release now runs the driver's own `vmwareWaitForFB` again, with a 50 µs pause between syncs, until the FIFO is empty or `XDDX_ENGINE_BUDGET_US` has passed (checked after each sync, whose BUSY wait has its own budget: at most about 2× `XDDX_ENGINE_BUDGET_US` in all); past the budget `fifo_not_drained` is latched as before and nothing is stopped. Each release records its drain (`struct vmware_drain`: syncs, elapsed time, `SVGA_FIFO_MIN/MAX/NEXT_CMD/STOP` after the last sync, the word at `STOP` when not empty) and the port counts the releases that needed more than one sync (`vmware_info.drains_resynced`, `.resyncs`), so the owner can report the failing operation from the serial alone. Host test scenario "vmware ws: BUSY 0 before the FIFO is empty" (`vmware_owner_test.c`, model profile `SVGA_VMWARE_WS`, `stale_syncs`). No upstream byte changes. |

## Server-side (xddx) additions this port uses

Recorded in `src/kernel/drivers/video/xddx/` (shared, used by no earlier port
unless stated; every earlier DDX host test still passes):
`ShadowFBInit2` damage callbacks (`xddx_damage_begin/_end`); the
`HARDWARE_CURSOR_SOURCE_MASK_NOT_INTERLEAVED` realization; `xddx_cursor_use`
(the core cursor record shown to `UseHWCursor`) and `xddx_cursor_argb`
(`UseHWCursorARGB`/`LoadCursorARGB`, `ARGB_CURSOR` servers only);
`xf86DestroyCursorInfoRec` by the driver itself (`vmwareCursorCloseScreen`) no
longer double-frees the server role's record; option strings are heap copies
the driver may free (`vmware.c:1356`, `:1369`); dix `AddExtension`/
`CheckExtension`/`CloseDownExtensions` registrations (VMWARE_CTRL, VMware
Xinerama), `noPanoramiXExtension = TRUE` as `os/utils.c` defaults;
`xf86DuplicateMode`, `xf86ModesAdd`, `xf86EnableDisableFBAccess`,
`fbCreateDefColormap`, `GetImage`/`CopyWindow` screen hooks, `xstrdup`,
`xf86BlockSIGIO`; `strcpy`/`strncpy`/`strcmp`/`atoi` in the C subset; and
binary32 soft-float (`__addsf3`/`__subsf3`/`__mulsf3`/`__divsf3`/`__fixsfsi`/
`__truncdfsf2`) for `vmwaremodes.c:132-137` (a `float` mode clock), checked
against the host's arithmetic.
