# fx-hlshell: Half-Life menu on the flat panel, game/menu transitions

Directive: `docs/directives/fx-hlshell.md`. Written 2026-12-06 (host evidence
only; no QEMU, no image build). The implementer's report with the
verification table is `build/codex/hlshell-report.md` in the worktree.

## 1. Flat-panel expansion of a smaller full-screen mode

### Sources

- S3 Inc., *Savage4 Register Reference* RE046-B (1999-04), "Flat Panel
  Registers", printed pp. 55-58 (local copy
  `legacy/local/docs/s3-savage/RE046-B_Savage4_Registers_199904.pdf`; public
  copy https://old.vgamuseum.info/images/stories/doc/s3/savage4_registers.pdf):
  - SR54, Horizontal Compensation 1: bits 3-2 GRAPH EXP, where 11b means
    "expansion enabled up to the horizontal panel size". Bit 4 is HCE
    (horizontal centring).
  - SR55, Horizontal Compensation 2: per-mode-class bits. Bit 2 is 640C
    (320/640-column graphics), bit 3 is 800C and bit 4 is 1024C. "Horizontal
    expansion for all other modes not controlled by these bits is controlled
    by SR54_3-0."
  - SR56, Vertical Compensation 1: the same GRAPH EXP field, and VCE
    (vertical centring).
  - SR57, Vertical Compensation 2: bit 2 is 350G, bit 3 is 200/400G, bit 4 is
    480G, bit 5 is 600G and bit 6 is 768G.
  - SR58-SR5A and SR5B bits 7-1 are read-only results of these choices.
- xf86-video-savage 2.3.9 (pinned in `third_party/xf86-video-savage-2.3.9`;
  mirror https://github.com/NetBSD/xsrc/tree/trunk/external/mit/xf86-video-savage/dist/src):
  - `savage_regs.h`: HZEXP_COMP_1 0x54, VTEXP_COMP_1 0x56, EC1_EXPAND_ON
    0x0c, EC1_CENTER_ON 0x10.
  - `savage_streams.c` InitStreamsForExpansion only *reads* these bits, to
    scale the overlay by the hardware factor tables Xfactors/Yfactors.
  - `savage_driver.c` SavageSave/SavageWriteMode save and restore SR54-SR5B
    on the mobile series.
  - `OPTION_LCD_CENTER` is declared but unused.
  - Upstream never writes the expansion choice; it leaves it to the video
    BIOS.
- Linux `drivers/video/fbdev/savage/savagefb_driver.c`
  (https://github.com/torvalds/linux/blob/master/drivers/video/fbdev/savage/savagefb_driver.c)
  saves and restores SR54-SR5B only for S3_SAVAGE_MX. It does not choose
  expansion either.
- The T23's own S3 video BIOS chooses full expansion with centring. For VGA
  mode 0Dh the private physical logs record `[dosvm] fullscreen_s3_mode ...
  sr54=1f sr55=1f sr56=1f sr57=7f`: GRAPH EXP=11b, HCE/VCE and every class
  bit.
- Windows: IBM's S3 SuperSavage display driver package (Windows 2000
  generation, `SSAV1014.INF`, 2003) declares the user preference
  `PanelCenterExpandMode`. Its control-panel DLL `S3DUOVUE.DLL` carries the
  strings `&Center`, `&Expand`, `PanelExpand` and `PanelCenter`, and the
  miniport `S3SSAVM.SYS` carries `PanelCenterExpandMode`. The local copy is
  under `third_party/Ultimate Windows Driver Pack .../Driver/D/A0400/`, read
  only for these strings. ThinkPad manuals assign Fn+F8 to "screen
  expansion" on or off (ThinkPad T21 manual,
  https://laundry.manualsonline.com/manuals/mfg/ibm/t21.html?p=54). The T23
  manual page was not reachable (HTTP 403).

### Decision

After every BIOS mode set in a lease, the Savage platform sets the flat-panel
registers for full expansion with centring, as the T23 BIOS itself does for
DOS modes. It writes this only when:

- the adapter is a mobile Savage driving an LCD;
- the mode is smaller than the panel;
- display3d.cfg does not say `panel=center`.

The previous SR54-SR57 values are kept and written back when the lease ends
(LeaveVT), the same save/restore upstream does for the mobile series. With
`panel=center` nothing is written: the BIOS's own choice stays, which is the
1:1 centred picture the netlog shows today.

The picture size comes from the hardware's own factor table. The largest
factor in upstream's `Xfactors`/`Yfactors` that fits 640x480 on a 1024x768
panel is 3/2, so the expected picture is 960x720, centred. This size is
inferred from the upstream table. The SR59/SR5B readback in the log record
`[savage-ddx] step=panel-fit` confirms it on the hardware.

Other families:

- mach64: upstream already stretches (`ATIMach64Calculate`).
- Trident: upstream CyberStretch defaults off and is kept as upstream.
- NeoMagic: has no mode provider.
- rage128/radeon panel stretch: not audited in this round. The radeon KMS
  settings record carries the setting unchanged.

## 2. Game/menu transitions

### Sources

- `ChangeDisplaySettings`
  (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa):
  a NULL mode with flags 0 returns to the registry mode. `CDS_FULLSCREEN`
  means "the mode is temporary in nature". The system sends
  WM_DISPLAYCHANGE to all applications after a dynamic change.
- Raymond Chen, *The Old New Thing*, 2008-01-04
  (https://devblogs.microsoft.com/oldnewthing/20080104-00/?p=23923):
  temporary (CDS_FULLSCREEN) changes do not reposition windows.
- Windows 98 Resource Kit, chapter 24 (wrkc24_3): Windows 98 changes the
  resolution dynamically, without restarting.

Conclusion: Windows performs both mode sets of Half-Life's restore+set pair,
and the desktop is the picture between them. CiukiOS keeps both sets and the
desktop between them (no coalescing). Instead it removes its own costs inside
each set.

### Measured before (private trial netlog, boot 141, read only)

| Step | Cost |
| --- | --- |
| leave_vt, the upstream wait | 40.1 ms |
| Restore to the desktop mode (native-return path, register path) | 272 ms |
| 640x480 set (native-driver path, BIOS 4F02 plus the panel relight) | 906 ms |
| First HL lease | 585 ms |

### Change

The Savage BIOS mode catalogue (VBE 4F00h, then one 4F01h per mode plus the
4F14h refresh queries) was re-enumerated by every new DDX context. Upstream
enumerates it once, at PreInit. The platform now keeps it per boot and per
depth, and forgets it after a failed transaction or a power resume. In the
host model the BIOS calls per lease drop from 44 (first lease) to 3 for each
later menu or game set.

New log records measure each step on the hardware:

- `[savage-ddx] step=cost op=begin|set|end ms= bios_calls= bios_ms= catalogue=`
- `[display] transition-cost mode= path= begin_ms= provider_ms= clear_ms= end_ms= total_ms=`

## 3. Menu drawing

The private netlog shows hl.exe at about 900 ms/s of user CPU on the menu,
and gdi32 reports `stretch-rop rop=ee 196x26 -> 460x193@16` at about 39 M
cycles per call. The stretched ROP blit is now done as Wine's dibdrv
StretchBlt does it: stretch the source into a temporary DIB of the source
format, then apply the ROP with the Wine blt. On the host this takes 0.56 ms
instead of 4.51 ms (8.1x), with byte-equal output.
