# Power and display: battery status, brightness and display management (fx-powerdisp)

Status: implemented on branch `wt/powerdisp` (host-tested); hardware evidence
pending. Directive: `docs/directives/fx-powerdisp.md`. Validation record:
`docs/validation/fx-powerdisp.md`.

## Sources (versions recorded, driver rule 2)

- ACPI 3.0b specification, Appendix B "Video Extensions": B.4.1 `_DOS`
  (bits 0-1 output switching, bit 2 brightness on AC/DC changes), B.5.2
  `_BCL` (first element: level on full power, second: level on battery,
  then the supported levels), B.5.3 `_BCM`, B.5.4 `_BQC`, B.6 notifications
  0x80 (cycle output), 0x81 (output change), 0x85 cycle brightness, 0x86
  increase, 0x87 decrease, 0x88 zero, 0x89 display off.
  <https://uefi.org/specs/ACPI/6.5/Apx_B_Video_Extensions.html> (same
  content as 3.0b Appendix B).
- Linux v6.12 `drivers/acpi/acpi_video.c` and `include/acpi/video.h`
  <https://github.com/torvalds/linux/blob/v6.12/drivers/acpi/acpi_video.c>:
  `acpi_video_get_levels`, `acpi_video_bqc_quirk`,
  `acpi_video_bqc_value_to_level`, `acpi_video_init_brightness`,
  `acpi_video_get_next_level`, `acpi_video_switch_brightness`,
  `acpi_video_bus_start_devices` / `_stop_devices` (`_DOS`),
  `acpi_video_resume`.
- Linux v6.12 `drivers/platform/x86/thinkpad_acpi.c`
  <https://github.com/torvalds/linux/blob/v6.12/drivers/platform/x86/thinkpad_acpi.c>:
  NVRAM map (`TP_NVRAM_ADDR_BRIGHTNESS` 5Eh, level mask 0Fh, key toggle
  20h), `tpacpi_brightness_nvram_get`, `brightness_init` (needs the ACPI
  `_BCL` "acpimode" and is skipped when standard ACPI video exists),
  `tpacpi_detect_brightness_capabilities` (8 levels without `_BCL`),
  brightness modes EC (register 31h) / UCMS step (`\UCMS`, `\CMOS`,
  `\CMS` AML) / EC+NVRAM, the hotkey NVRAM poll (`hotkey_kthread`,
  `hotkey_compare_and_issue_event`).
- X.Org xf86-video-savage 2.4.1 `src/savage_driver.c`, `src/savage_vbe.c`,
  `src/savage_vbe.h`
  <https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/tree/xf86-video-savage-2.4.1/src>:
  no backlight register programming exists; panel power is SR31 bit 4 inside
  `SavageDPMS`; output selection is the S3 BIOS `INT 10h AX=4F14h`
  (`BX=0003h` set active display, `0103h` get, `0004h` query attached)
  driven by the `CrtOnly`/`TvOn` options; `OPTION_LCD_CENTER` is declared
  but unused (no panel centering/expansion control upstream).
- Intel 82801CAM ICH3-M datasheet 290716-001, 9.8.3.14 SMI_EN (GBL_SMI_EN
  bit 0, EOS bit 1, LEGACY_USB_EN bit 3, APMC_EN bit 5, BIOS_RLS bit 7
  write-only).
- APM 1.2 (Intel/Microsoft 1996) section 4.6.11 Get Power Status and 4.3
  events, as already recorded in `docs/design/acpi-events-power.md`.
- Windows 98 behaviour: Resource Kit chapter 30 "Understanding Advanced
  Power Management" (owner's media, `build/rskt/wrkc30_4.htm`): the battery
  meter, alarms and the Power Management panel work under ACPI and APM; the
  Power Meter tab, "Always show icon on the taskbar"; the tray icon's charge
  and plug, tooltip with the remaining percentage and charging state.

## What the trial laptop exposes (read from its private boot logs, summarized)

- ACPI tables are present (FADT revision 1, PMBASE 1000h, SMI_CMD B2h). The
  ACPI inventory stops at its 64-record cap (AE_LIMIT), so ownership stays
  with the firmware (`power_owner=0`); by the earlier lead decision fx-3 the
  machine stays firmware-owned anyway (passive cooling). No AML runs after
  the inventory on this machine.
- APM 1.2 BIOS (flags 0003h). Its Connect (5301h) writes SMI_EN's low byte
  (port 1030h, value 23h = the enables already set). The fx-18 port window
  treated the whole PMBASE block except the FADT blocks as read only, so
  the call faulted, the BIOS VM was quarantined and **APM never connected on
  any trial since fx-18**: no provider reported AC or battery data, the tray
  meter never appeared and the Power Meter was empty.
- The ThinkPad EC is used through the legacy binding (fx-3) and the NVRAM
  watch (fx-26) runs at 10 Hz on CMOS byte 60h.
- No ACPI video device can be used (firmware ownership); a `_BCL` would in
  any case not be evaluated.

## Decisions

### Battery source

1. **APM Connect admitted (root cause of the missing battery).** The APM
   window gains a 4-byte SMI_EN range inside the qualified chipset window
   (`apm_port_window_smi_en`, `core/apm_ports.c`). A BIOS write is admitted
   when it sets no enable that was not already set when the window was built
   (read after the f1-94 mitigation, so the cleared LEGACY_USB_EN stays
   cleared; BIOS_RLS never) and clears neither GBL_SMI_EN nor APMC_EN. EOS
   is not policed. All other PMBASE registers stay read only. This is the
   bounded equivalent of Windows 98, where the APM BIOS runs with full I/O
   access ("the BIOS controls system power management"). The window record
   now prints `smi_en=` and `smi_en_allowed=`.
2. **Inventory cap left unchanged.** Raising the 64-record cap would make
   the trial laptop run the ACPI collection (battery `_BIF`/`_BST` and
   thermal AML through the EC) under firmware ownership before the takeover
   is refused, i.e. AML EC traffic racing SMM, which fx-18 point 3 exists to
   prevent. That is a separate lead decision (recorded in the report); the
   battery comes from APM, as Windows 98 does on a non-ACPI-mode machine.
3. Live updates: ACPI batteries are refreshed by the acpi-power worker on
   Notify 0x80/0x81 and every 10 s (unchanged); APM by its 1 s event poll
   (0006h power status change, 000Ah/000Bh) and a 10 s status read
   (unchanged); the desktop reads the cached record once per second.

### Brightness method (kernel, `ciuki/backlight.h`)

One method at a time, first registration wins; call 73 `BRIGHTNESS` (read)
and `BRIGHTNESS_SET` (queue) for any native client (every user may change
brightness, as with the Fn keys). No firmware runs in the caller.

1. **ACPI video** (`acpi/video.c`, ACPI-owned machines only): the first
   output device with `_BCL` and `_BCM` found during collection; after the
   takeover the Linux sequence: `_DOS(0)` on the adapter, `_BCL` parsed
   (`backlight_bcl_parse`, a copy of `acpi_video_get_levels`: non-integers
   skipped, duplicate neighbours skipped, missing AC/battery pair inserted,
   a list starting with its maximum sorted), `_BQC` read, the `_BQC` index
   quirk tested with `_BCM` of a level other than the first, the current
   level (or the maximum when `_BQC` is invalid or 0) restored with `_BCM`.
   Notifications 0x85-0x89 on the output are stepped with
   `acpi_video_get_next_level` and `_BCM` in the worker (Linux
   `acpi_video_switch_brightness`, `brightness_switch_enabled` default);
   they count as firmware changes (the desktop's OSD). SET requests are
   handed to the worker (20 ms poll). After an ACPI sleep state the level is
   restored (`acpi_video_resume`). 0x80/0x81 on the adapter are logged and
   left to the firmware (`_DOS` bits 0-1 = 0). On loss of ownership the
   method is withdrawn without further AML (Linux's `_DOS(4)` belongs to an
   orderly unbind; CiukiOS stops ownership only on faults).
2. **IBM ThinkPad NVRAM level** (`drivers/thinkpad_ec.c`, read only): on a
   ThinkPad that passed the existing SMBIOS gate and runs the fx-26 NVRAM
   watch, CMOS byte 5Eh is read at the same 10 Hz (two CMOS port accesses,
   no EC transaction) and decoded as `thinkpad_acpi` does (bits 0-3, 8
   levels without `_BCL`). The firmware changes the backlight itself on
   Fn+Home/Fn+End; CiukiOS reports the level (OSD, slider position) but
   cannot set it: Linux v6.12 sets IBM brightness only through `\UCMS`
   AML or the EC with ACPI video present, and CiukiOS runs no AML on a
   firmware-owned machine. No EC register 31h write is invented.
3. **None**: desktops and laptops without either method get no brightness
   control (the record's method is NONE; the UI hides the slider).
4. Savage registers: the upstream DDX has no backlight control, so none is
   programmed.

### Display management

- Display Properties keeps its Windows-style 15-second "keep these
  settings" confirmation and revert (`apps/control/display.c`,
  `CONFIRM_TIME`), host-tested.
- Output selection (LCD / external monitor / both): on ACPI-owned machines
  outputs are left to the firmware's own switching (`_DOS(0)`); on the
  Savage the upstream method is the S3 BIOS 4F14h/0003h through the ported
  DDX's `CrtOnly` option, which CiukiOS does not yet expose
  (`savage_ddx_config.crt_only` is always false). The firmware's Fn+F7
  output hotkey keeps working, and the DDX reads the BIOS's active device
  (4F14h/0103h) at each mode set. A UI choice needs the option carried
  through the display lease and modeset path: follow-up directive.
- Panel expansion/centering: not supported by xf86-video-savage 2.4.1
  (`OPTION_LCD_CENTER` unused); the BIOS's own expansion stays.
- Screen-off timer: the power scheme's monitor timer drives the desktop's
  DPMS path (see the validation record for the end-to-end check).
