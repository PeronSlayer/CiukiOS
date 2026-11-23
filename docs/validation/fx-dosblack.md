# fx-dosblack: the flat panel goes dark in a DOS full screen

Research and host evidence from 2026-11-23 (worktree `wt/dosblack`, base
`5cb2dc62d`). Directive `docs/directives/fx-dosblack.md`. Host evidence
only: the trial figures below come from the lead's trial logs, read in
place. The next trial decides.

## 1. Symptom and evidence

Trial machine (S3 SuperSavage IX/C `5333:8c2e`, 1024x768 panel), upd12p
(build `24aac5493dad`), boot 66:

- Warcraft II (game 4, generation 35167) ran full screen from tick 6218806
  to 6267730, in modes 3, 257 and 19. It returned with `cause=request`. The
  owner then used the Start menu for 12.7 s (`interact kind=menu
  frames=362`) and launched Quake, so the panel was lit after this session.
- Quake (game 3, generation 36609):
  - Entry at tick 6288981. The steps were vm-park, vga-save,
    grant-suspend, desktop-revoke, then video-claim (81 ms). The VESA
    driver's LeaveVT followed: `4F04h DL=02h` (restore of the ScreenInit
    snapshot), `4F02h BX=C118h`, then `AX=0003h`.
  - `fullscreen_ports ... policy=direct ... crtc=shadow sr_guard=s3`.
  - The guest set mode 13h through the BIOS (`fn=0013 io_traps=558`). The
    first frame was an `aperture-write`.
  - A `background` return came 5 s later (`4F02h C118h` only), followed by
    a re-entry in mode 19 and the hotkey return.
  - The panel was dark from the start of the game and stayed dark after
    both returns to the desktop (mode 280).
- Every `fullscreen_sr_restore` of the boot reads `diff=0 rows=0000
  lock=06->06`. The 16 guarded sequencer rows never changed, and SR08h was
  06h, which leaves the S3 extension space unlocked, for the whole time the
  guest owned the sequencer ports.
- No DPMS or monitor-power record exists in the boot. In the kernel, the
  panel enable bit (SR31h bit 4) is written only by the Savage DDX's
  `SavageDPMS`, reached through `monitor_power`, so nothing in the kernel
  ever switched the panel on again.
- Boot 67 followed a warm reboot (the kernel's ACPI/keyboard reset
  sequence, `docs/validation/fx-reboot43.md`). The desktop rendered (the
  lead's framebuffer capture), the backlight read 7/7, and the panel stayed
  dark. Boot 68 followed a held power-off and the panel was lit.
- The display records of boots 67 and 68 are identical apart from times.
  Both detect `panel=1024x768 source=savage-registers`, which requires
  CR6Bh bit 1 (ActiveLCD), so the BIOS still marked the panel active. The
  boot logs carried no panel-register state, so they cannot show which
  register held the panel dark.

Earlier sessions:

| Date, boot, build | Entry / return | Result |
| --- | --- | --- |
| 2026-11-16 boot 1 `58b59fd2` | Quake, direct ports, `sr_guard=s3`. Entry: 4F04h query+save, then AX=0003h. Return: 4F04h restore, 4F03h, 4F01h | worked |
| 2026-11-19 boots 24, 30 | Warcraft II, Wolfenstein 3D, Duke Nukem 3D through the VESA driver as today, including a restore-only entry (boot 24, generation 101098) | no dark panel reported |
| 2026-11-23 boot 66 | Warcraft II worked; Quake went dark | regression report |

From upd12n (`dc66d4e46`) to upd12p (`24aac5493`), the DOS full-screen flow
gained only the fx-gamesquit screenshots (`a8ff32e87`, `46c561542`). Boot 66
has no `fullscreen_snapshot` record, so they did not run. The other changes
to `core/display.c` in that range are present-lease gamma and DAC width.
`biosvm.c`, the VESA driver, `vga_hardware.c` and `arch/vga_io.h` are
unchanged. No commit in that window executes in this flow. The register
write that darkened the panel cannot be named from these logs, because no
register state was recorded.

## 2. What the code allowed

1. **The guest owns an unlocked S3 sequencer.** The direct profile of
   fx-t30-dosvga (`a5177558a`, guard `7b08b5151`, 2026-11-07) hands 3C4h
   and 3C5h to the game. The adapter's SR08h stays at the BIOS's 06h (the
   S3 unlock), and the guard restores only the clock and expansion rows.
   SR31h (the panel output), SR0Dh (sync/DPMS) and the panel-size
   registers are neither saved nor restored. Any write to them by a guest
   or a firmware call outlives the session.
2. **Nothing switches the panel on.** Neither the return (the VESA
   driver's EnterVT `4F02h`), the Savage 2D re-attach nor the boot ever
   writes SR31h. Once the panel is dark it stays dark.
3. **The Savage keeps its state across the kernel's warm reboot.** This is
   the owner's observation: dark after the reboot, lit after a power cycle.
   The video BIOS POST then did not relight it.

## 3. Primary sources

- X.Org xf86-video-savage 2.3.9, the tree's own import
  (`third_party/xf86-video-savage-2.3.9/upstream/src`):
  - `savage_driver.c` 4492-4546 `SavageDPMS`. For `MT_LCD`/`MT_DFP`
    outside the Twister+UseBIOS branch, DPMS on is `VGAOUT8(0x3c4, 0x31);
    /* SR31 bit 4 - FP enable */` followed by `| 0x10`. Off clears the bit.
    SR0Dh is written only for `MT_CRT`.
  - 975-1073 `SavageGetPanelInfo`. CR6Bh bit 1 is `ActiveLCD`, and the
    panel size is in SR61h, SR66h, SR69h and SR6Eh. Without ActiveLCD,
    DisplayType becomes `MT_CRT`.
  - 1999-2009: the mobile series (Savage/MX and SuperSavage) is `MT_LCD`.
  - `savage_vbe.c` 191 `SavageSetPanelEnabled`, the S3 BIOS `4F14h
    BX=0003h` call, is used upstream only for the Twister family.
- Linux v6.12 `drivers/video/fbdev/savage/savagefb_driver.c`
  (<https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/savage/savagefb_driver.c>):
  - `savagefb_blank`: UNBLANK/NORMAL set SR31h bit 4 ("SR31 bit 4 - FP
    enable"); the suspend and powerdown levels clear it. The CRT branch
    uses SR0Dh.
  - `savagefb_resume` calls `savage_init_hw`, `savagefb_set_par`,
    `fb_set_suspend(info, 0)`, then `savagefb_blank(FB_BLANK_UNBLANK)`.
  - `savage_init_hw` keeps `DISP_LCD` only when `cr6b & ActiveLCD`.
  - `savagefb_set_par_int` restores SR08h, SR30h and (MX only) SR54h-SR5Bh,
    and never writes SR31h.
- S3 RE046-B (Savage4 register reference, as cited in
  `docs/design/supersavage-fullscreen.md`): writing 06h to SR08h unlocks
  the extended sequencer registers, and any other value locks them.
- A research pass (an agent's report, not re-read here) also found the
  Haiku S3 accelerant writing SR31h bit 4 for DPMS on. It found no
  documented SuperSavage panel power-sequencing register (no data book
  online) and no T23-specific warm-reboot quirk.

## 4. Decision and implementation

The active panel is switched on exactly as the upstream DPMS "on" does,
whenever the system holds the adapter, and every DOS entry, mode set,
revocation and return records the panel state.

- `ciuki/panel.h` `ciuki_panel_savage_power(io, enable, out)` reads CR6Bh,
  SR08h, SR0Dh, SR30h and SR31h. With `enable` set, it writes SR31h |= 10h
  for an active panel (CR6Bh bit 1) only. It gives back CR38h, CR39h,
  SR08h and both indexes. Its actions are `inactive`, `off`, `on` and
  `enabled`.
- Boot (`panelprobe/panel_detect.c`), after the Savage panel probe:
  `[display] panel_power phase=boot source=savage-registers cr6b= sr31=A->B
  sr0d= sr30= sr08= action=`.
- DOS full screen behind the firmware provider with the `s3savage` driver
  bound (`dosvm_fullscreen.c`):
  - Grant and guest mode set: the panel rule, then the guard snapshot. The
    guard rows now include SR0Dh, SR31h, SR39h, SR61h, SR66h, SR69h and
    SR6Eh (`rows` bits 16-22).
  - SR08h is 00h while the guest owns the ports: a game reaches only
    SR00h-SR04h unless it unlocks the S3 extensions itself. The BIOS's
    lock value is restored at every revocation, before any firmware call.
  - Revocation: the rows are restored, then the panel rule runs again.
  - Return: after the provider's restore (`4F02h` of the desktop mode),
    the panel rule runs once more, while the service still holds the
    adapter.
- Records:
  - `[dosvm] fullscreen_panel vm= generation= phase=grant|mode|revoke|return
    cr6b= sr31=A->B sr0d= sr30= sr08= action=`
  - `[dosvm] fullscreen_scanout vm= generation= phase=grant|mode|revoke
    source=loaded|adapter|shadow misc= sr01= pel= pas= start= offset= cr17=
    dac_nonzero= dark=`. The `dark` bits are: 1 = SR01h bit 5 screen off,
    2 = pel mask 00h, 4 = attribute PAS clear, 8 = CR17h bit 7 clear,
    16 = all-black DAC.
- A native provider (filtered profile) restores its own register list and
  is not touched. Other chipsets get no S3 cycle.

## 5. Trial steps

1. Boot: `[display] panel_power phase=boot ... action=on` on a lit panel.
   `action=enabled` means the boot found the panel dark and switched it
   on; the panel must then be lit.
2. Start Quake (DOS) full screen. Expect `fullscreen_panel phase=grant ...
   action=on|enabled`, `fullscreen_scanout phase=grant ... dark=0`, and
   then `phase=mode` records for mode 19. The panel must show the game.
3. Alt+Enter back to the desktop. Expect `fullscreen_sr_restore ...
   lock=00->06` (rows nonzero only if the game unlocked SR08h),
   `fullscreen_scanout phase=revoke`, and `fullscreen_panel phase=revoke`
   and `phase=return` with `action=on|enabled`. The panel must show the
   desktop.
4. If the panel is dark although a record says `sr31=..->1x`/`action=on`,
   SR31h bit 4 is not what holds it dark. Report the records: the next
   candidates are the EC/backlight path and undocumented panel
   power-sequencing state.
5. `ciuki-reboot` after a DOS session: the boot record and a lit panel.
