# fx-panelbios — the LCD goes dark on a video-BIOS mode set (2026-11-24)

Directive: `docs/directives/fx-panelbios.md`. Machine: T23, S3 SuperSavage
5333:8c2e, 1024x768 LCD. Host tests only; no image, no QEMU.

## Facts from the trial logs

- Boots 70-76: `[display] panel_power phase=boot ... cr6b=02 sr31=10->10 action=on`.
  Boots 77-78: `cr6b=02 sr31=00->10 action=enabled`. The POST plus the
  loader's VBE mode set left the flat-panel output off (SR31 bit 4 clear).
  CR6B still read 02h, so the BIOS reported the LCD as an active device.
- Boot 77: Quake III entered mode 276 through the Savage DDX
  (`savage-ddx step=cob mode=276`, then `mode_path mode=276 path=native-driver
  result=0`), and the panel went dark while the game ran. The native return
  (`mode_path mode=280 path=native-return result=0`) did not relight it.
- Upstream `SavageLeaveVT` restores the saved desktop registers.
  `SavageSave` leaves `mode` 0, so `SavageWriteMode` takes its register path
  and does not set a BIOS mode. SR31 is not in that register list, so the
  restore cannot relight a panel that the ScreenInit `4F02h` turned off.
  The only video-BIOS mode set of the Quake lease was `SavageSetVESAMode`'s
  `4F02h` at ScreenInit, and after it the BIOS left SR31 bit 4 clear.
- The DOS full-screen path already relit the panel by register
  (`dosvm_fullscreen.c` `panel_guard`, fx-dosblack). The Win32/DDX path, the
  firmware desktop restore and the VESA paths did not. This is a class defect.

## Upstream sources (rule 2)

- xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/src`):
  - `savage_vbe.c` `SavageSetPanelEnabled`: `SavageGetDevice` (INT 10h
    AX=4F14h BX=0103h, CX & 0Fh), then `|= LCD_ACTIVE`, then AX=4F14h BX=0003h
    CX=devices.
  - `SavageSetVESAMode`: 0103h, 0001h refresh, 0003h only for
    `CrtOnly`/`TvOn`, then 4F02h.
  - `SavageSetTextMode`: 0003h with `iDevInfoPrim` only when it differs, then
    AX=0083h.
  - `savage_vbe.h`: `S3_EXTBIOS_INFO 4F14h`, `S3_GET_ACTIVE_DISP 0103h`,
    `S3_SET_ACTIVE_DISP 0003h`. The header cites the "S3 (Mobile and Desktop)
    PCI Video BIOS External Interface Specification, Core Revision 3.02+",
    which is not publicly available; no copy was found.
  - `savage_regs.h`: `CRT_ACTIVE 01h`, `LCD_ACTIVE 02h`, `TV_ACTIVE 04h`.
  - `savage_driver.c` `SavageDPMS`: on an `MT_LCD` panel outside the
    Twister/UseBIOS branch it sets or clears `SR31 bit 4 - FP enable`. Only
    Twister and ProSavageDDR with UseBIOS call `SavageSetPanelEnabled`.
- Linux v6.12 `drivers/video/fbdev/savage/savagefb_driver.c`:
  - `savagefb_blank` sets or clears SR31 bit 4 for LCD/DFP.
  - `savage_init_hw` reads CR6B (`ActiveLCD = 0x02`) and switches to CRT
    when it is clear.
  - The driver makes no BIOS calls.
  - Source: https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/video/fbdev/savage/savagefb_driver.c
- s3switch 0.1 (T. N. Roberts, Debian package s3switch 0.1-1, `s3switch.c`):
  - On MX/IX chips it reads the BIOS device state from CR6B: low nibble =
    active devices (CRT 01h, LCD 02h, TV 04h), high nibble = attached
    devices.
  - It sets devices with AX=4F14h BX=0003h on a running mode, with no mode
    set after the call.
  - Source: https://sources.debian.org/src/s3switch/0.1-1/s3switch.c/
- ThinkWiki S3switch page (https://www.thinkwiki.org/wiki/S3switch): T23
  users may need a patch to avoid a segfault. Nothing on persistence.

## Changes

- `ciuki/panel.h` (shared, host-tested):
  - `ciuki_panel_bios_enable` is `SavageSetPanelEnabled(TRUE)` with the
    device set read back.
  - `ciuki_panel_savage_sync` tells the BIOS first. If the call fails in
    transport, returns a status other than 004Fh, or returns 004Fh but SR31
    stays dark, it falls back to the SR31 register.
  - `ciuki_panel_mode_call` identifies a mode set: 4F02h, AH=00h, or 4F04h
    DL=02h.
  - `ciuki_panel_guard_begin/end` acts only when the panel was lit before the
    call, CR6B still names the LCD and SR31 is now dark.
- `vm/biosvm.c`:
  - `ddx_int10` is the single transport of every kernel firmware video call:
    VESA desktop, DPMS, power, DOS full screen and its return, and the Savage
    DDX's borrowed calls, including the firmware desktop restore. It now
    guards every mode set, records the path in `ddx_panel_phase`
    (`firmware-vbe`, `dpms`, `power`, `dos-fullscreen`, `dos-return`,
    `savage-ddx`), and makes the 4F14h calls through `video_call` inside the
    same transaction and budget.
  - `biosvm_video_text` guards mode 3 by register.
  - New `biosvm_video_panel_sync` is the boot synchronization, with the same
    leases and gates as the text console.
- `drivers/video/panelprobe/panel_detect.c`:
  - The early boot write stays the fallback, because no broker exists before
    `sti`. It now records `method=register|none` and remembers that the BIOS
    is stale.
  - New `display_panel_record` writes
    `[display] panel_power phase=<path> ... action=... method=bios|register|none devices=old->new bios_ax=... bios_error=...`.
- `core/display.c` `display_panel_boot_sync` and `core/init.c`:
  - Runs only when the boot had to light a Savage panel by register.
  - Runs one firmware transaction on the unchanged mode (as
    `monitor_power_run`), before the 2D activation, and records
    `phase=boot-bios`.
- No ABI or SDK header changes, and no new syscall or message numbers.

### What stays dark

- A panel that was dark before the call stays dark: DPMS off, the Savage
  DDX DPMS (`savage_display_dpms`), and screen blanking.
- A panel the BIOS moved off the LCD stays off (CR6B bit 1 clear: Fn+F7, the
  BIOS setup or upstream `CrtOnly`).
- The kernel has no lid handling, so there is no lid state to consult (gap).

## Cause of the BIOS state change (step 4): not provable

Evidence:

- Boot 76 ran with 2D acceleration retained (`[accel] attempt retained`).
  Its restart came from the logon screen, so the panel was lit. The shutdown
  `display stop result=0` had no accelerator to stop. The reset plan was
  `acpi,8042,...,cf9`.
- Boot 71 ended with the same warm-restart path, display stop included.
  The next logged boot (73; boot 72 is not in the netlog) came up lit.
- DDX DPMS/saver sessions (`step=cob mode=280` with `saver wake`) occurred in
  boots 52-76 with no effect on the next boot.
- In our code, the only 4F14h/0003h issuers on the Savage path are upstream:
  - `SavageSetVESAMode`: needs `CrtOnly`/`TvOn`. Both are unset;
    `platform.c` and `engine_ddx.c` pass neither.
  - `SavageSetTextMode`: only when `iDevInfo != iDevInfoPrim`, which never
    happens without those options. It is also reached only when CR31 & 0Ah
    is 0 during a register restore.
  - `SavageSetPanelEnabled`: Twister/ProSavageDDR only.
  - `SavageSetVESAModeCrtc1/2`: DuoView primary/secondary only, which the
    T23 does not use.
- The VESA driver issues no 4F14h.
- The DOS pass-through excludes 4F14h (`xddx_guest_vbe_request`). A guest
  in direct full screen could call it in V86, but boot 76 had no DOS full
  screen.
- The ThinkPad code issues CMOS commands 5 and 4 (brightness down/up,
  restored) and only reads NVRAM. No display-switch command exists.
- CR6B=02h in boots 77-78 means the BIOS's active set still named the LCD,
  while SR31 bit 4 was clear after the POST and after each BIOS mode set.
  The state that drives SR31 is therefore BIOS or SMI state outside CR6B.
  It may be the ThinkPad panel-power or display state kept across a warm
  reset, as fx-dosblack saw for a dark panel across the kernel's warm
  reboot.

The new `phase=boot-bios ... devices=old->new` record will show on the next
boot whether 4F14h/0103h still includes the LCD. It will also show whether
4F14h/0003h repairs the BIOS state: the next game mode set then needs no
correction record. A `phase=savage-ddx method=register` record means the
BIOS refused, and the register kept the panel lit.

## Tests (host, sequential, `nice -n 19`)

- `tests/host/edid_test.c` `panel_bios_tests`: a T23-like BIOS model covers
  - the boot sync (get/set/get, `devices 00->02`, no register write) and a
    healthy boot (no call);
  - a guarded mode set relit via BIOS (`01->03`, other devices kept);
  - refusal of the set or the get (014Fh), a transport failure, and a BIOS
    that answers 004Fh but leaves SR31 dark: each falls back to SR31;
  - no firmware service (register only);
  - dark before the call: untouched;
  - CR6B moved to CRT: respected;
  - an inactive panel: never synced;
  - which calls count as mode sets;
  - locks and indexes given back.
- `tests/host/savage_ddx_test.c` `panel_bios_cases`: the real upstream DDX
  on 8c2e, with its int10 wrapped exactly as `ddx_int10`.
  - ScreenInit relights through 4F14h/0003h. SwitchMode and LeaveVT keep the
    panel lit.
  - When 4F14h/0003h is refused, the register fallback is used at ScreenInit
    and SwitchMode.
  - A panel that was dark before (DPMS) is left dark.
- `tests/host/v86_test.c` `test_video_panel`: the production `biosvm.c` on
  the real BIOS VM with a modeled INT 10h.
  - A desktop mode set (`phase=firmware-vbe`), a DOS full screen
    (`dos-fullscreen`) and its return (`dos-return`) are relit by the BIOS.
  - Refusal falls back to the register. A dark panel and a non-Savage
    adapter are untouched.
  - `biosvm_video_panel_sync` tells the BIOS, and later mode sets need
    nothing. When it is refused, the register light stands.
- `tests/host/display_test.c` `panel_boot_sync_tests`: the real
  fbdev/display/panel code.
  - The sync runs only for a register-lit Savage panel, inside one firmware
    transaction.
  - The scanout is given back on success and on refusal.
  - A busy, unprepared or desktop-owned display is skipped.
- `tests/host/display_fallback_text_test.c`: the VGA text console keeps a lit
  panel lit, and a dark one stays dark.
- `tests/host/xddx_broker_test.c`: Savage DDX borrowed calls run with
  `ddx_panel_phase="savage-ddx"`.
- `tests/host/test_vesa_ddx.py`: the issuer audit admits the S3 4F14h call,
  which is not a VBE mode set.
