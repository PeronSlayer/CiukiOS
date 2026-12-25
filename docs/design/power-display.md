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
2. **IBM ThinkPad NVRAM level** (`drivers/thinkpad_ec.c`): on a ThinkPad
   that passed the existing SMBIOS gate and runs the fx-26 NVRAM watch,
   NVRAM byte 5Eh (RTC CMOS index 6Ch, see fx-brightset below) is read at
   the same 10 Hz (two CMOS port accesses, no EC transaction) and decoded as
   `thinkpad_acpi` does (bits 0-3, 8 levels without `_BCL`). The firmware
   changes the backlight itself on Fn+Home/Fn+End; CiukiOS reports the
   level (OSD, slider position). Setting it is the fx-brightset `\CMOS`
   method below, enabled only after a boot read-back proof; fx-bright adds
   the EC register 31h (HBRV) write that moves the panel itself, as the IBM
   driver ibm-acpi did, once the register is qualified at boot.
3. **None**: desktops and laptops without either method get no brightness
   control (the record's method is NONE; the UI hides the slider).
4. Savage registers: the upstream DDX has no backlight control, so none is
   programmed.
5. **Native** (fx-intelops round 2, lead decision 4a and addendum 2,
   2026-12-19; `CIUKI_BACKLIGHT_NATIVE` 3): the display module's own Linux
   backlight class device (i915's `intel_backlight` first), published by the
   shared Linux DRM layer when `drivers/acpi/video_detect.c` chooses native
   (no ACPI output with `_BCL`/`_BCM`). It is the third method: an ACPI
   video or ThinkPad registration replaces it, it replaces neither. Steps:
   1..`max_brightness` in at most 16 even steps, never 0; SET and the ACPI
   video bus's 0x85-0x89 notifications (without an ACPI output:
   `backlight_hotkey`, by index) go to the layer, which applies them at the
   module's next deferred-work point and reports the value read back.
   Design: `f7-family-intel-gen2-gen3.md` (round 2 section),
   `gpu-platform-complete.md`.

### ThinkPad `\CMOS` brightness without AML (fx-brightset, 2026-11-19)

Owner request: the brightness slider on the trial T23 (BIOS 1AET52WW,
firmware-owned ACPI, APM 1.2, Savage IX panel), whose log showed
`[backlight] method=thinkpad-nvram levels=8 ... set=0 hotkeys=1` and a level
that never changed (`level=0 ... source=initial ... changes=0`).

Sources:
- Linux v6.12 `drivers/platform/x86/thinkpad_acpi.c` (fetched from
  git.kernel.org, tag v6.12): `TPACPI_HANDLE(cmos, root, "\\UCMS", "\\CMOS"
  /* A3x, G4x, R32, T23, T30, X22-24, X30 */, "\\CMS")`;
  `TP_CMOS_BRIGHTNESS_UP` 4 / `_DOWN` 5; `brightness_quirk_table` has no
  `1A` (T23) row, so `brightness_init` selects `TPACPI_BRGHT_MODE_UCMS_STEP`;
  `tpacpi_brightness_set_ucmsstep` reads the NVRAM level and issues one
  `\CMOS` command per step; `tpacpi_brightness_nvram_get` masks bits 0-3
  with `bright_maxlvl` (7).
- Linux v6.12 `drivers/char/nvram.c` `__nvram_read_byte(i)` =
  `CMOS_READ(NVRAM_FIRST_BYTE + i)`, `include/uapi/linux/nvram.h`
  `NVRAM_FIRST_BYTE 14`: `thinkpad_acpi`'s NVRAM offsets 5Eh (brightness)
  and 60h (mixer) are RTC CMOS indexes **6Ch and 6Eh**. Until fx-brightset
  CiukiOS read CMOS 5Eh and 60h, bytes the firmware never changes, which
  is why the brightness level stayed 0 and the fx-26 mixer watch reported
  `nvram_changes=0 ... nvram=04` on every trial. Both reads are corrected.
- The T23 DSDT itself: Red Hat bug 80602 attachment 89047 ("acpidmp output
  for T23", OEM `IBM`, table `TP-1A`, revision 1100h, 41162 bytes,
  checksum valid, SHA-256 of the extracted table
  `0d01f3525acc5f0929faf46c686e2466e3a5c91758e966e738afabbe5396da8a`) and
  the T30's (attachment 88962, `TP-1I`, SHA-256
  `9e41b8bc71ad56cba20abc800c02890bf3c27a31acce3a440eb76cb64c9366fc`). Both
  carry, byte for byte: `OperationRegion (SMI0, SystemIO, 0xB2, 1)` with
  `APMC`; `OperationRegion (MNVS, SystemMemory, base, 0x1000)` with the
  field `Offset (0xFC0), CMD 8, ERR 32, PAR0..PAR3 32`; `Method (SMI, 5)`
  (Acquire MSMI; store CMD, PAR0-3; `APMC = 0xF5`; `While (ERR == 1)
  { Sleep (100); APMC = 0xF5 }`; return PAR0); `Method (CMOS, 1) { Return
  (SMI (2, Arg0, 0, 0, 0)) }`; `_Q14`/`_Q15` = `\CMOS (4)` / `\CMOS (5)`
  (the Fn+Home/Fn+End EC queries). No firmware bytes are committed: the
  host fixtures are synthetic tables built from those method encodings.

Decision: CiukiOS copies that sequence without an AML interpreter
(`drivers/thinkpad_cmos.c`, pure, host-tested), as the legacy EC binding
(fx-3) copies the EC protocol. Gates, all required, each refusal logged
once as `[backlight] thinkpad-cmos unavailable reason=...`:
1. not safe mode or the hardware check boot (`safe-boot`), no
   `tpbright=0` in BOOT.CFG (`tpbright=0`, the owner's off switch);
2. ACPI ownership settled as firmware-owned (`acpi-owned` otherwise: AML
   could run `\CMOS` concurrently, ACPI video owns brightness there);
3. the machine's own DSDT carries each signature exactly once
   (`reason=dsdt step=<apmc|mailbox|smi|cmos|q14|q15|mnvs>`), which also
   yields the MNVS base;
4. the 4 KiB MNVS region lies in E820 ACPI reclaim/NVS memory
   (`mnvs-e820`) and every page is PMM-reserved (`mnvs-ram`);
5. the boot proof: one step away from the current NVRAM level (up below 7,
   down at 7), NVRAM must show exactly that step, then the reverse command
   (always issued once the first completed) must restore it
   (`[backlight] thinkpad-cmos probe ... result=proven`). Any other verdict
   (`busy`, `no-change`, `wrong-step`, `not-restored`) keeps the method
   read only.
Only then `backlight_enable_set` adds `CIUKI_BACKLIGHT_CAN_SET` and logs the
method line again with `set=1`; the desktop policy applies the stored level
of the current power source once when CAN_SET appears
(`pp_backlight_step`). Slider requests are handed to the EC worker, which
steps with `\CMOS` like Linux and reads the level back
(`[backlight] thinkpad-cmos set from= to= steps= final= ... error=`); a
read-back mismatch is reported (`-EIO`), never assumed.

Every trigger (mailbox stores, OUT B2h = F5h, ERR/PAR0 loads) runs inside
`biosvm_firmware_exclusive`: the BIOS VM request lock, under which every
V86 firmware call (the APM BIOS issues its own SMIs through B2h) runs
whole, so no firmware code is between its own port writes; before the BIOS
VM exists, interrupts are off instead. A busy SMI (`ERR == 1`) is retried
every 100 ms as the AML does, but at most 20 times (the AML loops forever).
Fn+Home/Fn+End stay with the firmware (SMM handles the EC query on a
firmware-owned machine); their NVRAM changes reach the OSD and, with
CAN_SET, are stored for the current power source as before.

Risks recorded for the trial: the SMM handler is documented for the ACPI
OS path; whether it serves function 2 with SCI_EN clear is exactly what the
boot proof measures. The proof moves the backlight one step for about
20 ms at boot.

### ThinkPad panel level: `\CMOS` plus EC register 31h (fx-bright, 2026-11-23)

Owner report (trial T23, update upd12p, boot 68): the Fn+Home/Fn+End keys
change the panel and the OSD shows the level, but moving the brightness
slider does nothing at once; the level appears only after a reboot. The log
shows the fx-brightset path working as designed and still not moving the
panel: `thinkpad-cmos probe ... before=7 step=6 restored=7 ... result=proven`,
then `thinkpad-cmos set from=7 to=5 steps=2 final=5 err=0` with `level=5
... source=set`, then 5 -> 6 -> 7, all without a visible change; the
hotkeys afterwards report `level=6/5/6/7 ... source=firmware`.

Cause. On this firmware the `\CMOS` brightness commands (SMI function 2,
commands 4/5) step only the firmware's NVRAM copy of the level (CMOS 6Ch,
read back exactly) and leave the panel alone; the BIOS loads the panel from
NVRAM at POST, hence "after a reboot". The level the panel shows lives in
the EC's HBRV byte, register 31h. Linux v6.12 does not set the T23's
backlight at all: `brightness_init` returns `-ENODEV` unless the ACPI video
layer picks the vendor interface *and* the firmware has `_BCL`
(`bright_acpimode`; the T23 DSDT has no `_BCL`, `_BCM` or `_BQC`), so the
fx-brightset copy of `TPACPI_BRGHT_MODE_UCMS_STEP` followed a mode the
v6.12 table would pick for the T23 but never registers on it. The drivers that did drive this machine wrote 31h:

- Linux v2.6.16 `drivers/acpi/ibm_acpi.c` (ibm-acpi, whose model list names
  the T23 and whose `cmos` handle names `\CMOS` "A3x, G4x, R32, T23, T30,
  X22-24, X30"): `brightness_offset = 0x31`; `brightness_write` reads the
  level from EC 31h and, for each step, calls `cmos_eval(4 or 5)` and then
  `acpi_ec_write(0x31, i + inc)`.
  <https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/acpi/ibm_acpi.c?h=v2.6.16>
- thinkpad-acpi commit 24d3b77467b6 (2007-07-18, "allow use of CMOS NVRAM
  for brightness control"): `brightness_mode` 3, "both EC and CMOS", the
  default on every IBM ThinkPad.
- thinkpad-acpi commit 0e501834f8c2 (2009-04-04, "rework brightness
  support"): models whose DSDT defines `HBRV` (T40-T43, R50-R52, X31-X41) go
  to EC+NVRAM, "all other IBM ThinkPads" to UCMS only. The T23 DSDT (TP-1A,
  SHA-256 `0d01f352...96da8a`, Red Hat bug 80602 attachment 89047) names no
  field at EC offset 31h (its `ECOR` field list has `HMUT` at 30h bit 6,
  then `HWPM`... at 32h), so this rule moved it to UCMS only; no T23 report
  backs that choice, and ThinkWiki's LCD Brightness page records that the
  same-generation T20 needed `brightness_mode=1` (EC).
  <https://www.thinkwiki.org/wiki/LCD_Brightness>
- Linux v6.12 `thinkpad_acpi.c` HBRV layout: bits 0-3 level, bit 4 "must be
  set to zero", bit 5 scale switch; `tpacpi_brightness_set_ec` writes
  `(lec & 0xE0) | level`; `Documentation/admin-guide/laptops/thinkpad-acpi.rst`:
  mode 3 is "EC mode with NVRAM backing (so that brightness changes are
  remembered across shutdown/reboot)".

Decision. CiukiOS uses the pre-2009 IBM sequence (ibm-acpi, mode 3) on this
machine: `\CMOS` keeps the firmware's own NVRAM record (the level survives
reboot, the firmware hotkeys continue from it, nothing writes CMOS
directly, so no NVRAM checksum question arises), and after each completed
command register 31h is written with that step's level (bits 5-7 kept, bit 4
cleared, Linux's form), so the panel moves at every step. After the loop the
NVRAM level is read back and is the truth: register 31h is brought to it if
it differs (also when no step was needed, which repairs a panel left
elsewhere) and read back; a `\CMOS` failure stops the loop before its
register write. Selection (`tp_bright_select`, host-tested), after the
fx-brightset proof:

1. `tpbright=ucms` in BOOT.CFG: `\CMOS` only (fx-brightset's behaviour);
2. no EC transport (`ecpoll=0`, no qualified EC) or a failed read: `\CMOS`
   only;
3. `tpbright=ec`: `\CMOS` plus 31h even when the qualification disagreed;
4. otherwise the qualification (one RD_EC, no write): the BIOS loaded the
   panel from NVRAM at POST, so register 31h must show the NVRAM level in
   bits 0-2 with bit 4 clear (`match`); `mismatch` or `bit4-set` keep
   `\CMOS` only. This stands in for Linux's `HBRV` DSDT test, which the
   T23 table cannot pass.

The boot record is `[backlight] thinkpad-hbrv reg=31 value=<hex> level=<n>
nvram=<n> verdict=<match|mismatch|bit4-set|read-error|no-ec|skipped>
error=<errno> mode=<ucms|ucms+ec> reason=<...>`; each request logs
`[backlight] thinkpad-cmos set from= to= steps= final= err= retries=
mode= hbrv=<before>-><after> writes= ec_error= error=`. Register 31h goes
through the EC broker under `ec_lock` and is counted in the `[ec] thinkpad
io=` window (each transaction costs about two 2.1 ms SMIs, f1-100): a
request costs one read, one write per step and one read-back.

Same class, fixed together:
- the `\CMOS` SMI trigger now holds the legacy EC engine
  (`acpi_ec_firmware_hold`, then the BIOS VM lock: the APM call's order) so
  the SMM handler never lands between two bytes of another task's EC
  transaction, as fx-18 already ensured for APM calls;
- the loader's exact-token table did not list `tpbright=0`, so the
  fx-brightset off switch stopped the boot as a malformed token; the table,
  its model (`scripts/test/loader_model.py`) and `docs/boot.md` now carry
  `tpbright=0`, `tpbright=ucms` and `tpbright=ec`.

Unchanged: the Fn keys stay with the firmware and the 10 Hz NVRAM watch;
the boot proof (one `\CMOS` step and its reverse, NVRAM only); ACPI-owned
machines keep ACPI video. The host twin (`tests/host/thinkpad_cmos_test.c`)
now models the T23 as measured (`\CMOS` steps NVRAM from NVRAM, the panel
shows 31h, POST copies NVRAM to 31h, the firmware hotkeys move both) and
reproduces the trial defect with the UCMS-only mode.

Hardware check (lead, T23): the boot log carries the `thinkpad-hbrv` line
with `verdict=match mode=ucms+ec`; the owner moves the slider step by step
and the panel follows each step, the OSD/hotkeys continue from the slider's
value, and after a reboot the panel comes up at the last level. If the
verdict is not `match`, the line's `value=` is the evidence for the next
step (`tpbright=ec` forces the write for a supervised check).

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
