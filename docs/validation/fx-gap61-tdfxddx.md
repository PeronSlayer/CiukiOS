# fx-gap61 (G5) lane tdfxddx — 3dfx 2D from the X.Org DDX

Directive `docs/directives/fx-gap61.md` (in git history) (G5 gpufamilies), AGENTS.md driver
method rule 3. Design and sources: [tdfx-ddx-port.md](../design/tdfx-ddx-port.md);
every adaptation of upstream: `third_party/xf86-video-tdfx-1.5.0/PATCHES.md`.

## Rows before / after

| Row (`os-feature-inventory.md`) | Before | After |
| --- | --- | --- |
| F7 3dfx Banshee/Voodoo3/VSA-100 | done (host) for 3D; "Open: 2D still the Haiku-derived engine (xf86-video-tdfx DDX port on xddx not started), hardware qualification" | done (host): 2D is the complete xf86-video-tdfx 1.5.0 DDX on xddx; open: hardware qualification |
| f2-117 `tdfx` 2D (video-driver-families) | Haiku r1beta5 engine: FILL/COPY/STRETCH, 32x32 cursor, Voodoo3 and VSA-100 only | upstream DDX: XAA fill/copy/8x8 pattern/colour expansion through command FIFO 0, 64x64 cursor, DPMS, mode setting for application/DOS modes, VT switch; Banshee (0003), Velocity (0004), Voodoo3 (0005), Voodoo4 (0007), Voodoo5 (0009) single chip; STRETCH dropped (software path) |

## Sources

- xf86-video-tdfx 1.5.0: <https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2>,
  SHA-256 `2f4580e1f66901dd578d6e1f73df8150fd4b8480eb0c9653d4c5d8e0f8e78561`
  (identical from <https://xorg.freedesktop.org/archive/individual/driver/>; detached
  signature by RSA key C922784178BFFDB0, 2019-02-16).
- xorg-server 1.7.7: <https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2>,
  SHA-256 `54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff`
  (`xf86Mode.c`, `mibank.c`, `xf86HWCurs.c`, `xaaBitOrder.c`, `miline.h`, `misc.h`).
- Glide3x h5 `incsrc/h3defs.h`, `h3regs.h` (`third_party/glide3x`): vidProcCfg,
  configuration registers, command FIFO registers (cross-check only).
- PCI Firmware Specification 3.0 §5.1.1 and Linux `drivers/pci/rom.c`: ROM image validation.
- Windows 98 Resource Kit ch. 24 (read-only): generic display fallback, DPMS through the driver.

## Decisions

1. **Firmware mode kept at boot** (lane rule): `tdfx_port_attach` runs PreInit and
   ScreenInit but `TDFXModeInit` loads only the 2D engine state; the running display
   registers must be the validated frame (desktop on, linear, start 0, format, stride,
   size, no overlay/interlace bits) or the start is refused before any display register
   is written. Explicit modes (application/DOS VBE tuples) run upstream unchanged and
   LeaveVT restores the firmware's registers.
2. **Layout**: frame at offset 0; command FIFO (256 KiB) and cursor page at the top of
   video memory; DRI-disabled values (no X DRI). The 3D owner's heap ends below the FIFO.
3. **Video BIOS image**: served (`rom`, C0000h, validated); upstream 1.5.0 consumes it
   only through int10 soft boot (absent; primary adapter only) and a disabled function.
   Compatible with lane mach64ddx2's `xddx_video_bios` (adopted unchanged).
4. **PCI configuration writes refused** (counted, logged); reads served.
5. **3D coexistence**: the f7-28 owner and the Mesa tdfx port borrow FIFO 0
   (`engine.fifo_release/fifo_reclaim` = upstream LeaveVT/EnterVT FIFO steps) around
   every register section; the owner's inherited-FIFO refusal accepts the 2D owner's own
   ring only.
   **Serialisation (merge into wt/beta-img53L, 2026-11-20).** The lane assumed that the
   Mesa submissions were serialised with the 2D owner; the merge checked every producer
   of FIFO 0 and the 2D registers:
   - desktop 2D requests, cursor, DPMS, `op_stop` (LeaveVT) and `fbdev_render3d_cache`
     run under the fbdev presenter mutex (`drivers/fbdev.c`);
   - the DOS VBE mode provider runs inside the fbdev change transaction, after `op_stop`
     (presenter held, `changing` set);
   - the f7-28 3D owner's register sections open with `fbdev_render3d_enter`
     (`tdfx3d_owner.c` enter), presenter held;
   - the Mesa DRM controls, uploads, reads and presents run on the display worker
     (`render3d_transport.c` `w32_render3d_poll` -> `display_present_drm_control`, which
     drops `lease_lock` before `drm_dispatch`) and reached `mesa_platform.c` submit/memory
     **without the presenter**: they could lend (drain and disable) the DDX's FIFO while a
     desktop request, the cursor or LeaveVT was using it, and the transport's
     save/restore of the 2D registers raced the desktop's writes. Two submitters at once
     also hit the transport's busy check and quarantined the engine.

   Fix (the Savage owner's model: `savage3d_owner.c` enter = `fbdev_render3d_enter`
   around `savage3d_mesa_submit`/`savage3d_mesa_transfer`): every Mesa submission or
   copy is one presenter 3D section; the FIFO is lent inside it and given back before
   it ends; every failure path leaves the section. A refused section (mode change,
   generation, busy presenter: -EBUSY) touched nothing and no longer quarantines the
   client (`mesa_owner.c` `refusal`). Host test `test_tdfx_mesa_platform.py`: one
   desktop 2D producer and two Mesa submitters on threads against a shared chip model
   (68000 register accesses, 2400 lends, no access outside the presenter, no overlap);
   the pre-merge `mesa_platform.c` fails it (quarantine from the busy FIFO, register
   accesses without the presenter), as it fails the refused and transport scenarios.
   The one remaining unlocked access is the read of `vidDesktopStartAddr` when a client
   opens (`tdfx3d_mesa_owner`), a side-effect-free register read.
6. **Failed start falls back**: every refusal or failure before activation releases all
   leases with the firmware's picture untouched and no FIFO left enabled; an engine that
   stops answering is quarantined with its leases retained.
7. **xddx contract**: extended without changing any record other ports initialise
   (link-time hooks, optional service, internal fields); lane mach64ddx2's xddx state and
   its `s3v_port.c` initialisers are taken byte for byte, so either merge order is clean
   for `src/kernel/drivers/video/xddx` (their `xddx.md`, `test_xddx.py`,
   `test_display_driver_model.py` and `build_kernel.py` edits touch the same lines as
   ours and need a union merge).

## Host evidence (2026-11-20, worktree wt/tdfxddx)

| Command (from `tests/host`, `nice -n 19`) | Exit | Result |
| --- | --- | --- |
| `python3 -m unittest test_tdfx_ddx` | 0 | integrity + view; 45801 model checks native and 32-bit soft-float; 45/45 golden digests both builds; i686 objects, 25 `tdfx_port_*` exports, no FPU/SIMD |
| `python3 -m unittest test_tdfx` | 0 | 11 lifecycle scenarios (identity, activation 16/32, previous attempt, mode provider, claim/map failures, refused frame, overlay bits, VRAM mismatch, hang) + target objects |
| `python3 -m unittest test_xddx` | 0 | vesa, s3virge, s3savage, tdfx linked together (after the merge: + mach64, five ports) |
| `python3 -m unittest test_s3virge_ddx` | 0 | ViRGE PASS (golden digests unchanged) |
| `python3 -m unittest test_vesa_ddx` | 0 | 8 tests |
| `python3 test_savage_ddx.py` | 0 | Savage DDX gates PASS |
| `python3 -m unittest test_tdfx3d` | 0 | incl. new `h5-ddx`/`h3-ddx` (FIFO lent around every register section) |
| `python3 -m unittest test_tdfx3d_gl` | 0 | |
| `python3 test_mesa_tdfx.py` | 0 | Banshee/Voodoo3/VSA-100 Mesa + Glide3x |
| `python3 test_mesa_tdfx_wgl.py` | 0 | |
| `python3 -m unittest test_display_driver_model` | 0 | 22 drivers, STRETCH table now empty |
| `python3 -m unittest test_tdfx_mesa_platform` (merge) | 0 | concurrent, refused, fault, transport; FIFO only inside the presenter |

## What a real Voodoo3 must show (serial)

Voodoo3 2000, 16 MiB, firmware 1024x768x16 (values in angle brackets vary):

```
[display] mode_driver=tdfx engine_driver=tdfx
[tdfx] ddx (WW) Unable to init I2C Bus.
[tdfx] start result=0 reason=active pci=121a:0005 sub=121a:0036 mode=1024x768x16 pitch=2048 kept=1 vram=16777216 ddx_vram_kb=16384 maxclock=300000 fifo=fbf000 cursor=fff000 accel=1 hw_cursor=1 vga_window=1 config_writes_refused=5 bios=<size>/c0000 arena_peak=<~60000>
[accel] driver=tdfx ready=1 quarantine=0 cpu_ready=1 reason=active ops=<n> engine_timeouts=0 retrace_timeouts=0 fifo_releases=<n> fifo_reclaims=<n> kept=1 dropped_ports=0
```

A Voodoo3 3000 shows `sub=121a:003a maxclock=350000`. The picture must not blink or
change at the start line (kept=1). A DOS VBE game in 640x480x16 shows
`[display] native_tdfx phase=enter mode=111 result=0` and on exit
`[display] native_tdfx phase=restore result=0`, with the desktop's mode back. The 3D
probe keeps its existing lines (`[3d] probe driver=tdfx result=qualified reason=Q1_Q4 ...`);
`fifo_releases` equals `fifo_reclaims` afterwards.

Failure signatures: `reason=start_address|stride|pixel_format|screen_size|desktop_off|desktop_tiled|overlay_bits`
(firmware frame not kept, firmware path stays), `ddx_vram_kb` different from
`vram/1024` (memory count mismatch, start refused), `engine_timeouts>0` (quarantine).
