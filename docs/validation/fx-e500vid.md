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

## Round 2 (2026-12-06 17:57): the video BIOS's port access follows Windows 9x and X

Lead decision on the Round 1 report (directive section "Round 2"). Host
evidence only; no image, no QEMU.

### Sources

- Windows 9x: the VMM's I/O permission map starts clear and only ports a
  VxD traps with Install_IO_Handler are virtualised; every other port is
  accessed directly (Microsoft KB 100947; Windows 95 DDK Install_IO_Handler,
  links above). The video BIOS therefore reaches every port no VxD owns.
- X server int10 (xorg-server 1.7.7 `hw/xfree86/int10/helper_exec.c`):
  `x_inb`/`x_inw`/`x_inl`/`x_outb`/`x_outw`/`x_outl` forward every port to
  `inb(Int10Current->ioBase + port)` (the `port < 0x0100` "Don't interfere
  with mainboard" branch is compiled out, `#ifdef __NOT_YET__`), except PIT
  channel 0 reads and the 43h latch (emulated) and PCI configuration
  mechanism #1 (`pciCfg1in`, `pciCfg1out`, `pciCfg1inw`, `pciCfg1outw`,
  `pciCfg1inb`, `pciCfg1outb`): 0CF8h-0CFBh update a private `PciCfg1Addr`
  at any width, 0CFCh-0CFFh read or write the configuration space of the
  function `pci_device_for_cfg_address(PciCfg1Addr)` through libpciaccess.
- PCI Local Bus Specification 3.0, 3.2.2.3.2 (CONFIG_ADDRESS/CONFIG_DATA;
  a master abort reads all ones); PCI-to-PCI Bridge Architecture
  Specification 1.2, 3.2.5.18 (Bridge Control bit 3, VGA Enable).
- Linux `drivers/pci/vgaarb.c` v6.1 `vga_is_boot_device`: the default VGA
  device is the firmware framebuffer's device (`vga_is_firmware_default`),
  else the first legacy VGA device (I/O and memory decode on, every bridge
  above it with VGA Enable).
- FreeVGA (http://www.osdever.net/FreeVGA/vga/vga.htm): the standard
  sequencer (SR00-04), graphics (GR00-08) and CRT controller (CR00-18)
  registers, the index registers, and the Miscellaneous Output register
  (written at 3C2h, read at 3CCh); CR11 bit 7 protects CR00-07.
- Intel 82371AB PIIX4 datasheet, Real Time Clock: 256 bytes of CMOS RAM, the
  extended (upper) 128-byte bank at index 72h / data 73h, enabled by RTCCFG
  U128E. The E500 boot log names the PIIX4 ISA bridge (`[pirq] router=PIIX/ICH
  at=00:07.0 id=8086:7110`).
- xf86-video-mach64 6.9.7 `atimach64accel.c`: `ATIMach64AccelInit` registers
  the Mono8x8 pattern hooks at every XModifier
  (`HARDWARE_PATTERN_PROGRAMMED_BITS | HARDWARE_PATTERN_SCREEN_ORIGIN`);
  `ATIMach64SubsequentMono8x8PatternFillRect` triples x and width and sets
  `DST_24_ROT_EN | SetBits((x / 4) % 6, DST_24_ROT)` at 24 bpp; only
  colour expansion gets `TRIPLE_BITS_24BPP`.

### Decisions implemented

1. **Unclaimed ports** (`src/kernel/vm/biosvm.c` `video_free_claim`,
   `video_other_bar`, `video_io_policy`; `src/kernel/core/registry.c`
   `registry_port_free`). In the broker's own video transactions a port at
   or above 100h that no registry reservation overlaps (driver, firmware or
   discovered, any state but released) and that no other PCI function
   decodes in a sized I/O BAR reaches the hardware at widths 1, 2 and 4. The
   4-port block around the access is leased to `firmware-video` when free as
   a whole, else the access alone, at most 8 ranges, released with the other
   leases. Ports claimed by other drivers (ATA, i8042, COM/LPT, audio, the
   PIC/PIT/DMA/RTC reservations, PCI configuration) stay refused. Ports
   below 100h keep the monitor's virtual devices (PIC, PIT, 61h, delay
   ports) and fault otherwise: the motherboard range belongs to the
   kernel's owners as Windows 9x's VPICD/VTD/VDMAD/VKD trap it, and the APM
   SMI command port must not be raised from the monitor (fx-apm2). This is
   the one remaining restriction against X (which forwards that range too).
2. **PCI configuration mechanism #1** (`video_pci_config`), emulated as X
   does: a private CONFIG_ADDRESS updated at any width (a byte at 0CF9h,
   the Intel reset control register, never reaches the chipset), data
   cycles issued with interrupts off only when the address names the
   BIOS's own card; any other function reads all ones and its writes are
   dropped (X would reach every device; the directive limits it to the
   card). Own-card writes pass through as in X and are logged
   (`[biosvm] step=pci_config ... result=own`, first four per transaction).
   A borrowed Savage DDX call runs on that driver's leases and keeps the
   old refusal for configuration and unclaimed ports (no change on the T23).
3. **Two video cards** (`video_adapter`, `video_vga_routed`,
   `video_framebuffer_bar`): with several I/O-decoding VGA functions the
   BIOS's card is the boot card as Linux picks it (firmware framebuffer
   first, then the first legacy VGA route); `[biosvm] step=adapter_io
   adapters=N bdf=.. result=boot_card how=firmware_fb|legacy_vga`. The other
   card's BARs are another device's ports. Only when neither rule names a
   card is no BAR lent; the unclaimed-port rule applies in every case.
4. **Recovery after harmless writes** (`undo_note_vga`, `undo_replay`,
   `biosvm_video_fullscreen_reapply`; `display.c display_fullscreen_end`).
   The decisive criterion is that the mode in force can be re-applied
   natively. During a full-screen entry every write to a register whose
   prior value reads back without side effects (the VGA index registers,
   SR00-04, GR00-08, CR00-18, Miscellaneous Output) is journaled with that
   value, the VESA driver's and the panel repair's own VGA writes included.
   A failed entry whose writes are all journaled is put back by the kernel,
   newest first (a CR11 protection change or an I/O-select change is undone
   after the registers written under it), then read back; on success the
   display commits the desktop frame as the mode in force
   (`[biosvm] step=mode_in_force ... reason=replayed result=0`,
   `[display] fullscreen_restore provider=mode-in-force`). Any other write
   (attribute controller, DAC, extended index, adapter BAR, unclaimed or
   configuration port), a call with the native VGA bitmap or a journal
   overflow (48 registers) makes the entry non-reapplicable
   (`reason=extended|register|config|native|overflow`); the display then
   asks the firmware restore as before. Extended indices are not pre-read
   because chip extensions have read side effects (Trident SR0B selects the
   old/new register bank on a read).
5. **No frozen screen** (`display.c`, after the restores): when the
   firmware restore (or a native provider's end and the firmware restore)
   fails too, the desktop's own frame is committed again, unverified
   (`[display] fullscreen_restore provider=mode-in-force verified=0`). The
   frame buffer is the card's memory whatever the mode; the accelerator's
   start checks the scanout before using the engine; the desktop runs and
   draws instead of failing every present with errno 19 behind the DOS
   program's last picture. A native provider is told the end did not
   recover. A KMS hand-back keeps its own restore.
6. **APM port 0072h** (`apm_io`, `src/kernel/fs/fs_cmos.inc`
   `fs_cmos_bios_upper`). Boot 138: `[v86] step=io error=-1 port=0072
   width=1 write=1 value=00000078 reason=policy`, fault at F000:72B6, bytes
   `9c fa 3d 80 00 73 08 e6 72 e6 ed e6 ed e4 73 9d c3`: pushf; cli;
   cmp ax,80h; jae; out 72h,al; out EDh,al (x2); in al,73h; popf; ret, a
   read of the PIIX4 upper CMOS bank inside INT 15h 5300h (installation
   check). `apm_io` passed 70h/71h through the CMOS owner but refused
   72h/73h, so APM was quarantined (`state=1 ... connected=0`). Same class as
   the video refusal (an unclaimed chipset port the firmware needs); fixed
   the same way as 70h/71h: 72h is the call's private index, each 73h access
   is one index/data cycle with interrupts off through the sole CMOS
   accessor, which selects the standard index again afterwards (a chipset
   that aliases 72h/73h onto 70h/71h keeps the kernel's index). The wider
   unclaimed-port rule is not applied to APM: its port window is fx-18's
   FADT-derived policy (decision for the lead).
7. **Mach64 24 bpp patterns** (`drivers/video/mach64/driver.c op_pattern`).
   The upstream path is kept where it is exact: a pattern whose every row
   is all ones or all zeros draws the same whichever x (byte or pixel)
   selects the bit, so it goes through the unchanged upstream Mono8x8 hooks
   (x and width tripled, DST_24_ROT). Other patterns stay in software: at
   24 bpp the engine indexes the 8-bit pattern row by its x, a byte, while
   an 8-pixel pattern repeats every 24 bytes; only uniform rows are periodic
   in 8 bytes. Upstream XAA submits them anyway (its output then depends on
   the chip's unverified 24 bpp pattern indexing); CiukiOS does not.
8. **Default depth** unchanged (lead: owner decision pending).

### Host evidence

`build/codex/e500vid-report.md`, Round 2 verification table.
