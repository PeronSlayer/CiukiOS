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

When the lease ends, upstream LeaveVT restores the desktop's SR54-SR5B,
which SavageSave captured at ScreenInit. Round 1 also wrote back values it
had read after the lease's BIOS mode set. Round 2 (section 4, H1) removed
that write. With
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

## 4. Round 2 (2026-12-06): fixes from the independent review of 9544b016e

The review (lead scratch `hlq3-review.md`, verdict SHIP WITH FIXES) found six
defects (H1-H6) and the open user32 addendum. Each fix below has a host case
that fails with that fix reverted. The mutant runs are recorded in
`build/codex/hlshell-report.md`, Round 2.

### Sources

- xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/src`):
  - `savage_driver.c` 2239-2264, SavageLeaveVT: `SavageWriteMode(pScrn,
    vgaSavePtr, SavageSavePtr, FALSE)` on `psav->SavedReg`. Its `mode` is 0,
    so SavageWriteMode takes its register branch. That branch writes
    `restore->SR54[0..7]` ("Restore flat panel expansion registers", 2726).
  - `savage_driver.c` 2269, SavageSave: it saves SR54-SR5B on the mobile
    series, and it runs in ScreenInit before the first mode set. So upstream
    already gives the desktop its own panel values back at LeaveVT.
  - `savage_driver.c` 2207-2236, SavageEnterVT: SavageSave, then
    SavageModeInit (the BIOS 4F02h on the mobile series).
  - `savage_driver.c` 982-988, SavageGetPanelInfo: the CR6B ACTIVE_DISPLAYS
    bits (CRT 01h, LCD 02h, TV 04h, CRT2 20h, DUO 80h).
  - `savage_streams.c` 492, InitStreamsForExpansion: `if( PanelSizeX == 1408 )
    PanelSizeX = 1400;`.
- The T23's video BIOS programs SR54-SR57 on every mode set: after mode 0Dh
  they read `1f/1f/1f/7f`, and after the VESA modes the centred values
  (private physical logs, `[dosvm] fullscreen_s3_mode`). The reviewer's probe
  modelled exactly this.
- Wine 10.0 `dlls/win32u/dce.c` (GitHub mirror `wine-mirror/wine`, tag
  wine-10.0):
  - `update_visible_region(struct dce *)` runs only from `update_dc` when
    `dc->dirty` is set.
  - `invalidate_dce(WND *win, const RECT *old_rect)` sets the dirty flag. Its
    comment says it is "called from SetWindowPos()".
  - A paint therefore reuses the cached visible region.

### Decisions

- **H1.** Nothing of ours is written to SR54-SR57 when a lease ends; upstream
  LeaveVT restores the ScreenInit snapshot. The firmware recovery replaces
  LeaveVT with a BIOS 4F02h of the desktop mode. There, and only when the
  lease wrote expansion, the platform writes the same ScreenInit snapshot,
  read from the DDX (`savage_ddx_saved_panel`). The host BIOS model now
  programs SR54-SR57 on every 4F02h, as the T23 BIOS does.
- **H2.** `savage_ddx_panel_active` applies upstream's 1408 -> 1400 fix-up.
  An SXGA+ panel's native 1400x1050 mode is therefore native, and no
  expansion is written for it.
- **H3.** Expansion belongs to lease transactions only. The DPMS and
  suspend/resume transactions the platform opens itself on the desktop mode
  never write it. Every transaction starts with no expansion written.
- **H4.** After EnterVT (SavageModeInit and the BIOS 4F02h), a lease
  transaction gets its expansion again.
- **H5.** The boot's BIOS mode list is kept with the CR6B active-display bits
  and with the display resume count (`display_power_resumes`, counted at the
  entry of `display_power_resume`, so every resume path counts). If either
  differs, the list is forgotten. A refused or empty 4F00h answer is never
  kept.
- **H6.** `ciuki-update display3d` and the terminal's `DISPLAY3D` keep the
  file's `panel=` value when they rewrite another key. They also accept
  `panel=expand|center`, and write the key only when it is `center`.
- **Addendum (user32 `primary_qualifies`).**
  - The leased screen's primary-window check is now kept for the generation
    of its exact inputs. Those inputs are, for each top-level window: its
    stacking, rectangle, style, surface, drawn state, partial-drawn state,
    menu and lease. The GDI lease state is also an input.
  - The inputs are compared at every present, in one pass over the slots
    with no handle lookups.
  - When nothing but pixels changes, the check does not run. Any change
    computes it again, so a window shown above the primary still takes the
    screen at once.
  - Host model (launcher page, 24 controls, a settings section with 16
    controls, 8 hidden top-level windows, an animated control):
    - 108 `primary_qualifies` runs per animation frame before, 0 after;
    - per present, 54 runs and 9.69 us (16 bpp) / 10.08 us (32 bpp)
      before, 0 runs and 3.58 us / 4.37 us after (ASan -O1 host build;
      timings vary between runs, the run counts do not).
- **Information (H8).** During a lease the `panel=` setting decides, not the
  ThinkPad's own Fn+F8 state. The owner is to be asked about a Center/Expand
  control.
