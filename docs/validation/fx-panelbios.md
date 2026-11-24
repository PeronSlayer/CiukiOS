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

## Round 2 (2026-11-24 19:05) — design-conformance review findings

Source of the findings: the Codex review `build/codex/review-panelbios-1.md`
(line references to integration `8185e68b7`). All four are closed. Each has a
host test that fails on `8185e68b7` and passes now (evidence below). No ABI,
SDK, syscall or message change.

### Upstream semantics (rule 2)

- xf86-video-savage 2.3.9 `savage_driver.c` `SavageDPMS` (lines 4492-4552):
  for an `MT_LCD`/`MT_DFP` panel outside the `S3_MOBILE_TWISTER_SERIES &&
  UseBIOS` branch, `DPMSModeOn` sets `SR31 bit 4 - FP enable` (line 4537) and
  Standby/Suspend/Off clear it (line 4543). The SuperSavage 8c2e is not a
  Twister, so its panel is switched off by the register alone and the video
  BIOS's device set keeps naming the LCD. Only the Twister/UseBIOS branch
  (line 4533) tells the BIOS (`SavageSetPanelEnabled(psav, mode == DPMSModeOn)`,
  `savage_vbe.c` line 191).
- Linux v6.12 `drivers/video/fbdev/savage/savagefb_driver.c`
  `savagefb_blank`: for LCD/DFP it clears SR31 bit 4 for any blank level
  other than `FB_BLANK_UNBLANK` and sets it for `FB_BLANK_UNBLANK`; no BIOS
  call (source URL as in round 1).
- Consequence (finding 1): after the boot sync has put the LCD in the
  BIOS's device set, a panel blanked the upstream way is dark while the BIOS
  still has the LCD on, and the next BIOS mode set programs SR31 bit 4 from
  that state. "As before the call" therefore has to reapply the off state
  with the same register write the blanking used.

### Changes

1. Finding 1 (`ciuki/panel.h`, `vm/biosvm.c`):
   - `ciuki_panel_savage_power` takes `CIUKI_PANEL_POWER_OFF`: on an active
     lit panel it clears SR31 bit 4 only (upstream DPMS off), locks and
     indexes given back; the new action is `CIUKI_PANEL_DISABLED`
     (`action=disabled`).
   - `ciuki_panel_guard_end`, unarmed guard: when the panel was active and
     dark before the call (`before.action == OFF`) and is lit after it, it is
     switched off again by register (`method=register`). A panel CR6B did not
     name before the call, or does not name after it (Fn+F7, BIOS setup,
     upstream `CrtOnly`), is the BIOS's choice and is untouched both ways.
   - `ciuki_panel_guard_changed` decides the record: a lit panel that is not
     simply still lit, or a dark one that is not simply still dark.
     `panel_restore` records every such change, `phase=<path>`.
   - Two regression guards the new rule needs (found in self-review; host
     tests fail without them):
     - A guarded mode set whose own call fails in transport (`ddx_int10`
       returned before any guard in round 1) now gives the panel back by
       register only, before the error returns. Otherwise a 4F02h that
       darkened the lit panel and then timed out (the fx-q3vbe T23 class)
       would leave a dark panel that the next guard takes for the OS's
       choice and keeps dark.
     - The resume's desktop restore (`biosvm_video_power_state(true)`,
       `ddx_panel_resume`): a panel already dark before the restore is the
       hardware's state after the resume, not an OS choice (the monitor is
       woken before the suspend, `display_power_suspend`), so the guard does
       not hold it dark; whatever the BIOS restore programs stands, as in
       round 1. A panel lit before the restore keeps the full relight guard.
   - The DOS full screen's own client mode set (`fullscreen_set_mode`,
     outside `ddx_int10`) is unchanged: it is an "on" path, and
     `dosvm_fullscreen.c` `panel_guard` (fx-dosblack) switches the panel on
     after every guest mode set.
2. Finding 2 (`ciuki/panel.h`, `vm/biosvm.c`):
   - `struct ciuki_panel_fix` gains `transport_error`: the first 4F14h call
     of the repair that did not complete (fault, timeout, spent budget). A
     BIOS status refusal (AX other than 004Fh) is not one and stays
     non-fatal; the SR31 fallback still runs after both.
   - `panel_restore` returns it and `ddx_int10` returns it as the call's
     result (`ddx_transport_failed` is already set by `panel_s3`). The VESA
     driver therefore sees a failed request (`vesa_ddx_forget`, armed
     recovery or quarantine through `video_finish`), and the Savage DDX's
     borrowed call (`biosvm_xddx_call`) takes its executed-error quarantine
     of the family and of the driver's leases.
   - `biosvm_video_panel_sync` passes it to `video_finish`, so the boot sync
     returns it.
3. Finding 3 (`core/display.c` `display_panel_boot_sync`):
   - The success record is written only when the BIOS transaction completed
     and the same layout was committed back.
   - A broker failure is recorded as
     `[display] panel_power phase=boot-bios method=register|bios error=<e> reason=transport|broker`.
   - A failed `fbdev_change_commit` is recorded
     (`phase=boot-bios step=commit mode=<m> error=<e>`), the transaction is
     ended, and the qualified recovery ladder every other display
     transaction ends in runs at once: `recover_mode(mode, false)` (firmware
     desktop mode, hardware reset, safe modes, then the VGA text console with
     its notice). It is bounded there and recorded there
     (`[display] recovery ...`, `display_recovery_query`, the desktop's F5
     retry) and here (`phase=boot-bios step=recovery mode=<m> state=<s> result=<e>`).
4. Finding 4 (`ciuki/panel.h`, `panelprobe/panel_detect.c`):
   - `bios_ax`/`bios_error` are the get/set result only; the read-back after
     a successful set has its own `readback_ax`/`readback_error` (0000h/0:
     it did not run), and a transport failure of the read-back also sets
     `transport_error`.
   - The record gains `readback_ax=%04x readback_error=%d`.

### Tests (host, sequential, `nice -n 19`)

- `tests/host/edid_test.c` `panel_bios_round2_tests` (unit, ASan+UBSan):
  BIOS LCD on with SR31 clear, the mode set lights it, the guard switches it
  off (`disabled`, register, no BIOS call), repeated with and without a
  firmware service; dark-stays-dark without a write; a stuck bit; CR6B moved
  to the CRT during the call and CRT-only before it untouched; the off
  helper; read-back refused (014Fh) and read-back transport failure kept
  apart from the set; get/set transport failure versus status refusal; the
  boot sync's transport failure.
- `tests/host/v86_test.c` `test_video_panel_round2` (production `biosvm.c`
  on the BIOS VM): finding 1 on desktop mode sets (and the DOS full screen
  as an "on" path); finding 4 in the broker record; finding 2 on the desktop
  switch (4F14h timeout: `-V86_EIO`, recovery armed, leases kept, the next
  complete transaction recovers), the boot sync (error returned) and the
  Savage DDX's borrowed call (`ddx_firmware_failed` quarantine of family and
  leases), each against a status refusal that stays non-fatal; the two
  regression guards (a timed-out 4F02h relit by register; the resume
  restore's light stands, a lit panel the restore darkens is relit, phase
  `power`).
- `tests/host/savage_ddx_test.c`: the real upstream DDX on 8c2e with a
  dark panel and the BIOS's LCD on: ScreenInit and SwitchMode light it, the
  guard switches it off by register each time, LeaveVT keeps it dark.
- `tests/host/display_test.c` `panel_boot_sync_round2_tests`: one success
  record on success; a transport failure is a failure record
  (`reason=transport`) with the scanout given back; a failed commit runs the
  recovery ladder (firmware desktop mode 118h back, state normal), and with
  no graphics mode the VGA text console (state text), and with a failing
  text console the recovery is recorded blocked; never a success record.

### Fails before (evidence)

The new tests were run against the production files of integration
`8185e68b7` in a temporary on-disk copy (`git archive`, removed afterwards):

- `v86_test.c` with `8185e68b7`'s `biosvm.c` (and the round-2 `panel.h`, so
  it compiles): 11 failures, among them the finding-1 record, the desktop
  4F14h timeout returning 0 with no recovery armed, the boot sync returning
  0, and the borrowed call neither failing nor quarantining.
- `display_test.c` with `8185e68b7`'s `display.c`: the transport case fails
  (`reason=broker`, success record); with that case removed, the failed
  commit fails (`panel_power_successes == 1`, no commit/recovery record).
- `edid_test.c` against `8185e68b7`'s `panel.h`: does not compile (20
  errors: no `readback_ax`, `readback_error`, `transport_error`,
  `CIUKI_PANEL_DISABLED`, `CIUKI_PANEL_POWER_OFF`,
  `ciuki_panel_guard_changed`). A scratch program on that `panel.h` shows
  the finding-1 behaviour: BIOS LCD on, SR31 clear, a mode set that lights
  it, guard end returns `off` and leaves `sr31=1c` lit; with the round-2
  header it returns `disabled`, `sr31=0c`.
- The two regression guards: with them removed from the round-2
  `biosvm.c`, `v86_test.c` fails 4 checks (the timed-out 4F02h leaves the
  panel dark, and the recovery's mode set keeps it dark; the resume restore
  is switched off).
