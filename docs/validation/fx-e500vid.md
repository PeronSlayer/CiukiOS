# fx-e500vid: video BIOS adapter I/O, full-screen containment, Mach64 at 24 bpp

Directive: `docs/directives/fx-e500vid.md`. Written 2026-12-06 17:06 (host
evidence only; no image, no QEMU).

## Evidence (Compaq Armada E500, boot 138, upd13m)

- Adapter `1002:4c4d` (ATI Rage Mobility, Mach64 family) at 01:00.0;
  `[display] mode_driver=vesa engine_driver=mach64`.
- Desktop mode `1024x768x24 pitch=3072` (VBE mode 118h, packed 24 bpp);
  `[accel] mach64 ready=0 ... reason=format_unsupported`.
- Duke3D full screen: `[biosvm] fullscreen_port_fault port=20e0 width=2`,
  `[v86] step=io error=-1 port=20e0 ... reason=policy`, INT 10h 4F00h faults
  at `c000:2112` (`in ax,dx`, DX=20E0h), `family_quarantine family=video
  reason=port_denied`, `fullscreen_begin ... bios_calls=1 desktop_sets=0
  client_sets=0 result=-5`, then `mode_failure mode=280 stage=bios-switch
  error=-5`, `fullscreen_restore provider=firmware-vga primary_result=-5
  fallback_result=-5`, `[console] desktop: present failed (errno=19)`.
  `fault_ports distinct=1`: the BIOS touched no other port before the fault.

## Causes

1. Port 20E0h is the Mach64 block I/O register CONFIG_CHIP_ID: block select
   38h (`atiregs.h`: `CONFIG_CHIP_ID IOPortTag(0x1bu, 0x38u)`), byte offset
   38h * 4 = E0h, added to `CPIOBase`, which for block I/O decoding is PCI
   BAR1 (`atiprobe.c`: `pATI->CPIOBase = PCI_REGION_BASE(pVideo, 1,
   REGION_IO); pATI->CPIODecoding = BLOCK_IO;`, `atimach64io.h` `ATIIOPort`),
   xf86-video-mach64 6.9.7. The firmware video VM lent only the VGA ranges
   (and Bochs DISPI under QEMU); every other port was refused
   (`video_io_policy`), so the Rage Mobility BIOS's VBE controller query
   could not identify its own chip.
2. The refusal quarantined the video family. The display's return then asked
   the same BIOS for the desktop mode (`biosvm_video_fullscreen_end`, then
   `restore()` through the BIOS switch); both failed, the frame was never
   committed again and the desktop had no framebuffer (errno 19) while the
   adapter still showed the last image.
3. The loader picks the desktop depth by rank (`src/boot/ciukldr/video.inc`
   `mode_rank`): 32 bpp +0, 24 bpp +1, 16 bpp +20, anything else +30. This
   BIOS lists no 32 bpp mode, so packed 24 bpp (118h) wins over 16 bpp
   (117h). The Mach64 driver accepted only 5-6-5 and x8-8-8-8
   (`m64_format`), hence `format_unsupported` and software composition
   (`slow-turn ... top=render top_ms=243..484`).

## Primary sources

- Windows 3.x/9x VMM I/O trapping: the IOPM is clear at VMM initialisation
  and only ports a VxD traps (Install_IO_Handler) are virtualised; all other
  ports are accessed directly. Microsoft KB 100947 "Port Trapping in Windows
  3.0/3.1", https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/100/947.HTM ;
  Windows 95 DDK Install_IO_Handler, https://techshelps.github.io/MSDN/WIN95DDK/HTML/S31EF.HTM .
  (The KB states it for Windows 3.x enhanced mode; the Windows 95 DDK keeps
  the same Install_IO_Handler/IOPM model. Windows 98 Resource Kit ch. 28:
  VxDs virtualise only the resources they manage.)
- X.Org int10 (xorg-server 1.7.7, `hw/xfree86/int10/helper_exec.c`):
  `x_inb/x_inw/x_inl/x_outb/x_outw/x_outl` forward every port except the
  PCI configuration mechanism #1 (emulated) and the PIT timer emulation to
  `inb(Int10Current->ioBase + port)`; `os-support/linux/lnx_video.c`
  `xf86EnableIO` grants `iopl(3)`. X therefore lets the video BIOS touch any
  port, its adapter's I/O BARs included.
- Linux VGA arbiter (`drivers/pci/vgaarb.c`, `vga_arbiter_add_pci_device`):
  the legacy VGA owner is a VGA-class function decoding I/O
  (`PCI_COMMAND_IO`).
- xf86-video-mach64 6.9.7 24 bpp acceleration (`third_party/xf86-video-mach64-6.9.7/upstream/src`):
  `atipreinit.c` `XModifier = bitsPerPixel / UnitOf(bitsPerPixel)` (3 at
  24 bpp), maxPitch `ATIMach64MaxX / XModifier`; `atimach64.c` 24 bpp
  `dp_pix_width` 8 bpp source/destination with `DP_CHAIN_24BPP_888`,
  `DST_PITCH = displayWidth * XModifier >> 3`, CRTC `PIX_WIDTH_24BPP` (5);
  `atimach64accel.c` fills, copies and 8x8 mono patterns with x and width
  tripled and `DST_24_ROT_EN | SetBits((x / 4) % 6, DST_24_ROT)`; scanline
  colour expansion with `TRIPLE_BITS_24BPP`; no solid lines, no
  `PIXMAP_CACHE`/`OFFSCREEN_PIXMAPS`/`LINEAR_FRAMEBUFFER` at XModifier != 1.
- Linux atyfb (`drivers/video/fbdev/aty/atyfb_base.c`, v6.1) maps the same
  register file through the auxiliary aperture or the linear-aperture tail,
  with block I/O as the PCI I/O resource.

## Decisions implemented

1. **Adapter I/O BARs for the video BIOS** (`src/kernel/vm/biosvm.c`
   `video_adapter`, `claim_video_bars`, `video_io_policy`,
   `biosvm_task_switch`). Every video transaction leases, with the VGA
   ranges, each sized I/O BAR (`PCI_RES_IO`, not disabled/unset) of the one
   PCI VGA-compatible function (class 03h/00h, normal header) with I/O
   decode on, exactly its extent, above 0FFh and outside the VGA ranges, at
   most two ranges. Trapped accesses of width 1, 2 or 4 that lie wholly in a
   leased BAR reach the hardware; during the DOS full-screen mode chain the
   BARs join the native TSS bitmap like the VGA ranges. Another device's
   ports, a function without I/O decode, two VGA functions (ambiguous
   owner) and a BAR another owner still holds stay refused; a busy BAR is
   skipped without quarantining the family. This is narrower than both
   references (they pass every untrapped port).
2. **Containment** (`biosvm_video_fullscreen_intact`, `display.c`
   `display_fullscreen_end`). A failed full-screen entry that issued no mode
   set, state restore or panel call, wrote no port and never ran with the
   native bitmap leaves the desktop's mode in force. When the firmware
   return then fails, the display commits the saved desktop frame as the
   mode in force (`[display] fullscreen_restore provider=mode-in-force`),
   the desktop presents again and the DOS session continues windowed
   (`DISPLAY_FULLSCREEN_WINDOWED`, `entry_windowed` records the refusal for
   the session). A touched or successful entry keeps the firmware restore
   path unchanged.
3. **Mach64 at packed 24 bpp** (`drivers/video/mach64/engine.c`
   `m64_format`, `ddx.c` `m64ddx_describe`, `driver.c`). 8-8-8 packed frames
   are a 2D format: depth 24, 24 bits per pixel (`Pix24Use24`), CRTC pixel
   width 5 for the kept-scanout check, the engine's 8 bpp DST_PITCH limit
   (byte pitch / 8 <= 1023). Fills and copies go through the DDX as above.
   CiukiOS-side limits at 24 bpp: the 8x8 mono pattern stays in software
   (the pattern registers select per destination byte; the DDX triples only
   colour-expansion bits), no resident offscreen rows (the DDX keeps no
   offscreen pixmaps there), no 3D (`m64_format_3d`; the setup engine and
   Mesa 7.11.2 mach64 render 16/32 bpp; the DRI present blit refuses 24 bpp).

## Not changed (proposal to the owner)

The loader's depth rank keeps preferring packed 24 bpp over 16 bpp when no
32 bpp mode exists. Windows 98 has no automatic "deepest depth" rule: the
depth is chosen in Display Properties (Resource Kit ch. 24 "Configuring the
display"; KB 227071 documents High Color (16 bit) as the setting for its
multimedia tutorial). Proposal: rank 16 bpp before packed 24 bpp (32 bpp
stays first). See the report for the trade-off.

## Host evidence

See `build/codex/e500vid-report.md` (verification table).
