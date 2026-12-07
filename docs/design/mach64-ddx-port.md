# Mach64 DDX port (fx-gap61, lane mach64ddx)

Directive `fx-gap61` (G5, owner 2026-11-19), AGENTS.md driver method rule 3:
the 2D of a GPU family comes from its X.Org DDX, ported whole onto the shared
`xddx` services. The ATI Mach64 / Rage Pro / Rage LT Pro / Rage Mobility 2D
owner is now **xf86-video-mach64 6.9.7**; the Haiku-derived engine of f2-114
(`mach64-2d.md`) is retired. The Mesa 7.11.2 mach64 driver over the drm.git
mach64 module (fx-mesamach64) runs on the new owner.

## Sources (primary) and what they decided

| Source | Decision |
| --- | --- |
| [xf86-video-mach64 6.9.7](https://www.x.org/releases/individual/driver/xf86-video-mach64-6.9.7.tar.xz), SHA-256 `50d78abf…481ba`; the 6.9.6 and 6.10.0 archives from the same directory compared | 6.9.7 is the last release that builds against pre-1.18 servers (6.10.0 dropped that); 6.9.7 − 6.9.6 = `boolean` rename, typos, EXA Render fixes. Imported unmodified: `third_party/xf86-video-mach64-6.9.7/` (`PATCHES.md` lists every adaptation). |
| Its `configure.ac`, `src/Makefile.am` | The i386 build: CPIO and DGA sources, TV-out, XAA; EXA only with the server's `exa` module, DRI only with the X DRI extension. |
| `atipreinit.c`, `atiprobe.c`, `atividmem.c`, `atimach64.c`, `ativalid.c`, `aticonsole.c`, `atimode.c` | Probe through BAR2 (+400h block 0) and BAR1 block I/O; the panel (LTPro/XL/Mobility) is read from `CONFIG_STATUS64_0`, `LCD_INDEX/LCD_DATA` and the shadow CRTC registers when the BIOS has no panel table; the panel clock from the PLL; modes smaller than the panel are stretched; `ATILeaveVT` restores the whole saved state. |
| [xorg-server 1.7.7](https://www.x.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2) `hw/xfree86/common/xf86Mode.c` (`xf86InitialCheckModeForDriver`), `ramdac/xf86HWCurs.c` (`RealizeCursorInterleave1`), `xaa/xaaBitmap.c`, `mi/miline.h`, `dix/dixutils.c` | The server behaviour the shared layer now reproduces for this driver (below). |
| [Linux v6.12 `drivers/video/fbdev/aty/atyfb_base.c`](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/aty/atyfb_base.c), [`include/video/mach64.h`](https://github.com/torvalds/linux/blob/v6.12/include/video/mach64.h), `mach64_accel.c` | Independent cross-check of register numbers, the auxiliary aperture (Linux uses BAR2 + C00h, X uses BAR2 + 400h: the 4 KiB aperture decodes the 2 KiB register file twice) and the engine semantics the host model implements. |
| [Linux v6.12 `drivers/pci/rom.c`](https://github.com/torvalds/linux/blob/v6.12/drivers/pci/rom.c) `pci_get_rom_size`; PCI Firmware Specification 3.0, 5.1.1 (PCI data structure) | Option ROM layout used to accept the C0000h image: 55h AAh, "PCIR" at the word at 18h, vendor at +4, base class at +0Fh. |
| Linux v6.12 `atyfb_base.c` `init_from_bios`, `aty_init` (round 2) | The ATI BIOS records its segment in `SCRATCH_REG1` bits 0-6 (C0000h + n * 2 KiB): the image is taken only when that is C0000h. ROM table pointer at 48h, frequency table at +10h (same as `ati_bios_clock`); default reference 14.31818 MHz without a BIOS table. |
| Owner/lead decisions 2026-11-20 (directive fx-gap61, round 2) | Firmware scanout kept at boot, BIOS image to the driver, no Mach64-only self-test, register mirror confirmed, all upstream chip ids, provider, fallback. |
| Windows 98 Resource Kit (read-only `build/rskt`): ch. 24 `wrkc24_3.htm` (display drivers, Energy Star/VESA DPMS monitor power), ch. 30 `wrkc30_4.htm` (power schemes, monitor off) | Monitor power is driven through the display driver's DPMS states; the generic display path remains the fallback when a driver fails. No book text is copied. |

## Shape

```
display registry / fbdev ── mach64/driver.c  leases, services, marker, quarantine, 3D owner record
                             mach64/ddx.c     event mapping (start=ScreenInit, stop=LeaveVT, 2D, cursor, DPMS, DRI)
                             ─ m64_port_* ─  third_party/xf86-video-mach64-6.9.7/ciuki/m64_port.c
                                              upstream/src/*.c (+ ciuki/gen/atipreinit.c)
                                              xddx: xserver.c, server.c, softfloat.c, vgaHW.c, xaaROP.c
mach64/engine.c ── owner record + 3D register transport; m64_dri_restore -> m64_port_dri_sync
mach64/mesa_platform.c, mach64_3d*.c ── unchanged consumers of the owner record
```

Build: `src/kernel/drivers/video/mach64/build.py` → `mach64_ddxport.o` exporting
only `m64_port_*` (`scripts/build_kernel.py`, the shared xddx DDX loop).

## Resources (driver.c)

| Lease | Why (upstream) |
| --- | --- |
| BAR2 page (MMIO), or BAR0 + 7FF000h without BAR2 | `ATIMapApertures` register page; block 1 at +0, block 0 at +400h (tail page: +800h/+C00h); also the 3D transports' view (+800h/+C00h). |
| BAR1, 256 ports | `inr/outr` (CPIO, `ATIIOPort`), `ATIMach64ProbeIO` block I/O. 32-bit accesses through the new `port_in32/port_out32` services. |
| VGA ports 3C0h–3DFh, 3B0h–3BBh | `ativga.c`, vgaHW save/restore. |
| 46E8h, 102h (optional) | `ATIFindVGA` wake sequence; writes dropped when not leasable. |
| A0000h, 64 KiB | `pci_device_map_legacy` in `ATIMapApertures` (fails PreInit if absent). |
| Last page of video memory (cursor) | `CursorOffset = VideoRAM − 1 KiB` (below the MMIO area on tail-MMIO and pre-264VT-B chips); the only part of the linear aperture the driver dereferences. Without it: Option `SWCursor`. |
| C0000h shadow (read-only copy) | The video BIOS image for `ati_bios_clock` (xddx.md amendment); not leased, never written. |
| Provider: the fbdev LFB lease, borrowed | 1 MiB application frame, only between `prepare` and `end` (`RS_QUIESCING`). |

No PCI configuration writes, BAR sizing, bus mastering, interrupts or AGP.

## Events

| CiukiOS | DDX |
| --- | --- |
| driver start (after the activation marker) | Read-only precheck: the firmware's accelerator CRTC is on (`CRTC_EN`, `CRTC_EXT_DISP_EN`), its pixel width, pitch and zero offset are the presenter's frame (otherwise `fallback=firmware reason=firmware_*`). Then `m64_port_attach` at the firmware framebuffer's geometry (`m64ddx_describe`): PciProbe → ATIPreInit → a fresh ATIScreenInit with the **firmware scanout kept** (PATCHES.md item 13): ATIModeSet loads only the cursor registers, the GUI reset and the draw engine. The programmed screen must equal the presenter's frame (`geometry_mismatch` otherwise, LeaveVT). Then the activation pixel probe (fill + copy, cursor registers) under `fbdev_accel_probe`. |
| FILL / COPY / PATTERN, sync | XAA `SetupForSolidFill`/`ScreenToScreenCopy`/`Mono8x8PatternFill` (via the driver's DGA hooks), `ATIMach64Sync`. |
| cursor set/move/show | `xf86CursorInfoRec`: `RealizeCursorInterleave1` image at `CursorOffset`, `SetCursorColors`, `SetCursorPosition`, show/hide. |
| DPMS | `ATISetDPMSMode` (CRTC sync disables, LCD power on the panel): an explicit power action. |
| stop (mode change, exclusive lease, DOS full screen, shutdown) | 3D owners closed first, idle proof, `ATILeaveVT`; while kept it restores the engine and cursor state, `ATILock` the lock registers (the mode was never changed); leases released. `[mach64] ddx LeaveVT result=0 picture=kept`. |
| application / DOS mode (mode provider `begin`, `set_mode`) | `m64_port_enter` on the application's layout: an explicit mode change. The kept screen is closed first, ScreenInit saves the firmware state (OldHW) and programs the mode; on a panel ATIMach64Calculate stretches it to the native size. |
| provider `end` | `ATILeaveVT` restores every register ScreenInit saved (CRTC, PLL, DSP, LCD panel, DAC, palette, VGA): the firmware mode. `[display] native_mach64 phase=restore result=0 picture=restored`. |
| published application mode (Win32 present handoff) | The engine starts on the mode the provider programmed (no attach); its stop stops only the engine and cursor; the provider's end restores. |
| after each DRM submission / present | `m64_port_dri_sync`: upstream `ATIMach64Sync` NeedDRISync restore. |
| engine hang | xddx wait supervision: 500 ms, `engine_timeout`, quarantine; the firmware picture stays (`fallback=firmware reason=engine_timeout picture=kept`); fbdev keeps a rejecting guard until the status registers prove the engine idle. |

## Lead decisions 2026-11-20 (round 2, fx-gap61 mach64ddx2)

1. **Firmware panel and scanout kept at boot** (f2-114 rule). Implemented as
   PATCHES.md item 13 plus `m64_port_attach`. In the host model, on the
   E500-like Rage Mobility (and Mobility at 32 bpp, LT Pro, XL, Rage Pro,
   Rage IIc, tail-MMIO 264VT-B) attach, 2D, cursor, DRI hand-back,
   LeaveVT and re-attach leave the picture snapshot (CRTC timings, pitch,
   offset and display bits, DSP, every PLL register, LCD panel registers,
   DAC width and palette) identical, with zero CRTC resets, blanks, PLL,
   DAC-data, panel-off or CRTC/DSP writes. What still runs in PreInit and
   ATIUnlock/ATIModeSave (register-access selects in `LCD_GEN_CNTL`, VGA
   CRTC protection bits, `GEN_TEST_CNTL` GUI resets, `SCRATCH_REG0`
   detection, the 46E8h/102h wake) is upstream's access protocol and does
   not change the picture in the model; it is listed for the E500 trial.
2. **Video BIOS image** reaches the driver (xddx.md amendment
   "Video BIOS image", PATCHES.md item 12): `ati_bios_clock` takes the
   reference clock from the BIOS clock table (model: 29.5 and 14.32 MHz
   tables reach `refclk`); 14.318 MHz remains the documented fallback when
   the image is absent, invalid, not ATI's or not at C0000h.
3. **No Mach64-only self-test** (`config/area-selftest.lst` unchanged); the
   generic `kernel.display.2d_engine` check and the log lines are the runtime
   evidence.
4. **Register mirror confirmed on the E500** by the lead: driver.c reads the
   identity at BAR2 + C00h, the DDX uses BAR2 + 400h.

## Chips (all of upstream's Mach64PciChipsets)

The PCI table, `m64ddx_device` and the port's chip table equal upstream's 34
ids (host gate `test_chip_tables`). Quirks, all upstream's:

| Chips | Quirk | Where |
| --- | --- | --- |
| no BAR2 (88800, 264CT/ET/VT, early 3D Rage, 264VT-B variants) | Registers at the 8 MiB aperture tail: page BAR0 + 7FF000h, block 1 at +800h, block 0 at +C00h (ATIMach64Probe, ATIPreInit); cursor image below the MMIO area (AcceleratorVideoRAM − 2 KiB), inside the register page when VRAM is 8 MiB | driver.c `register_page`, `acquire`; model scenario "264VT-B tail MMIO" |
| every chip (fx-e500cursor) | The cursor page the driver maps is ATIPreInit's `CursorOffset` (atipreinit.c 1783-1852): VideoRAM from `MEM_CNTL`, LinearSize from `CONFIG_CNTL`, minus the 2 KiB MMIO tail without BAR2 or before the 264VT-B, never the firmware's VBE total. After the start the port's own `CursorOffset`/`pCursorImage` must be inside the mapped page, else the cursor is refused (`[mach64] cursor refused`) and the port restarts with Option "SWCursor"; every image upload is checked the same way. The VBE total still bounds the presenter, the resident rows and the 3D heaps. Round 2: without a mapped cursor page (SWCursor, or the image in the register page) the framebuffer base is a reserved, never-mapped window (`aperture_trap.h`), not `&engine` | `m64_port_cursor_offset`, driver.c `acquire`, `cursor_mismatch`, `cursor_guard`; fixture `e500cursor` |
| block I/O absent (sparse I/O only) | Not probed (upstream needs Option "probe_sparse") | driver.c `probe` |
| 4 MiB aperture (early 88800GX) | Not probed; identity check fails closed | driver.c |
| 88800GX/CX | Depth 8 only, 16-pixel pitch unit, 6-bit DAC: no accelerated 16/32-bpp desktop, no native provider modes (firmware VBE) | `m64_port_mode_valid`, provider `supported` |
| before 264VT-B | `MEM_CNTL` size table (512 KiB…16 MiB); FIFO_STAT+GUI_STAT wait group | `m64_port_video_ram_kb`, `waits` |
| old chip-ID encoding; early 3D Rage answering as 264VT | Accepted as upstream `ATIMach64ChipID` does | `m64_port_chip` |
| 264VT/GT version bits | 264VT-B / 3D Rage II | `m64_port_chip` |
| DRI | 3D Rage Pro and later only (atiscreen.c); `mach64_mesa_display` and the 3d=probe diagnostic refuse older chips | driver.c |

## Mode provider (applications and DOS)

As the other DDX families (ViRGE): `supported` admits the legacy VBE tuples
whose pitch the DDX can set (0x101 640x480x8, 0x111 640x480x16, 0x114
800x600x16; 0x103's 800-byte pitch is not a 64-byte multiple on the 264VT-B
and later and stays on the firmware VBE path), on a single display adapter,
with an 8-bit DAC. `begin` takes the leases, enters the mode
(`m64ddx_lease_begin`), maps the 1 MiB LFB; `set_mode` switches;
`lfb`/`write`/`publish` as ViRGE; `end` runs LeaveVT and checks the
picture against the firmware snapshot taken at the last driver start;
three failed restores disable the provider for the boot. `indexed_dac_bits`
is 8 (ATIPreInit `rgbBits`).

## Fallback (never a black screen)

Every refusal before the engine is proved returns the firmware picture to
fbdev's software renderer and logs
`[mach64] fallback=firmware reason=<why> picture=<untouched|kept|changed>`:
`picture` is `untouched` when the DDX never ran, otherwise the read-back of
`CRTC_GEN_CNTL` (display bits) and `CRTC_OFF_PITCH` against the values found
at start. Reasons: `framebuffer_not_bar0`, `lease_refused`,
`chip_id_mismatch`, `firmware_vga_mode`, `firmware_depth_mismatch`,
`firmware_pitch_mismatch`, `probe_refused`, `mode_refused`,
`geometry_mismatch`, `no_primitive`, `presenter_busy`, `activation_failed`,
`engine_timeout`. With the scanout kept, none of the DDX paths reprograms
the mode, so the firmware picture is what remains in every case.

## Shared layer additions (xddx)

All additive; ViRGE (1040 golden digests), Savage and VESA suites unchanged:
`pci_id_match`/`PciProbe` probing; `pci_device_map_legacy`; `inl/outl` and
optional 32-bit port services; grouped status waits (`xddx_wait.group`) and
port-decoded waits; `ValidMode(MODECHECK_INITIAL)` with CRTC timings; screen
pixmap hooks (`GetScreenPixmap`, `ModifyPixmapHeader`); scanline colour
expansion; 1-bit cursor interleave; `BIT_ORDER_IN_BYTE` handling for 8x8
patterns; `xf86InitFBManagerArea`, offscreen-linear refusals, Xv generic
adaptor/offscreen image registrations, I2C stubs, absent-vbe/int10 entry
points that latch a fault if reached; `NoopDDA`, `SetTimeSinceLastInputEvent`,
`PixmapBytePad`, `REGION_UNINIT`, `MMIO_MOVE32`, `xf86ServerIsExiting`; the
freestanding libc subset gained `stdio.h` (integer-only `snprintf`),
`ctype.h`, `strcasecmp`/`strncasecmp`/`strerror`, `getpagesize`, `abs`;
`softfloat.c` gained exact binary32 widening and comparisons. Fixed a
use-after-free in `xddx_enter`'s PreInit-failure path.

## Round-1 decisions (superseded by the lead decisions above)

Round 1 entered the shell screen with a full ModeInit at the firmware's
geometry, had no BIOS image, no provider and the f2-114 whitelist only.

## Host evidence

`tests/host/test_mach64_ddx.py` (integrity of the four generated views,
chip tables, model + 77 digests native and soft-float, kernel glue, the
driver.c fixture `mach64_driver_test.c` + `mach64_driver_model.c`, target
objects, wiring), `test_xddx.py` (four ports
linked together), `test_s3virge_ddx.py`, `test_savage_ddx.py`,
`test_vesa_ddx.py`, `test_mach64.py`, `test_mach64_3d.py`,
`test_mesa_mach64.py`, `test_display_driver_model.py`. Model evidence only;
E500 qualification is the lead's (log lines in
`docs/validation/fx-gap61-mach64ddx.md`).

## fx-gpugates: functional admission supersedes evidence holds

The owner's driver rule 1 and fx-gpugates supersede historical requirements in
this record to wait for a board, tester, qualified profile or pixel-reference
result. Implemented paths attempt bring-up on the running machine. Successful
command completion and safe ownership/restoration authorize use; bounded hangs,
bus faults and memory-containment failures quarantine the affected path for this
boot and keep unproved writers' resources retained. Attempts and fallback causes
are recorded. Comparisons and field reports remain diagnostics.

This amendment does not complete an absent port or invent a hardware capability.
Upstream chip tables describe programming differences, not tested-board lists;
explicit user settings and live resource/protocol checks still apply. See the
[source/decision record](../validation/fx-gpugates.md) and the family ledger in
`config/hardware-support.json` (implementation tiers are independent of report
status).

Activation counts raster mismatches without EIO. The production activation host fixture independently covers mismatched raster, command failure, idle timeout, cursor failure and restoration after idle. The DDX programming and live register checks remain unchanged.
