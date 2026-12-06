# fx-e500in: Armada E500 input, ACPI load error 29, touchpad buttons, RTC

Directive: `docs/directives/fx-e500in.md`. Evidence: the owner's E500 boot log of
2026-12-06 (private, read-only; only record names are quoted here) and host
tests. No QEMU or hardware run belongs to this record.

## Sources

- Linux `drivers/input/serio/i8042.c` (`i8042_controller_check`,
  `i8042_flush`, `i8042_controller_selftest`, `i8042_controller_init`,
  `i8042_controller_reset`), `i8042-acpipnpio.h` ("Probing ports directly"
  when no PnP node describes the controller), `include/linux/i8042.h`:
  https://github.com/torvalds/linux/blob/master/drivers/input/serio/i8042.c,
  https://github.com/torvalds/linux/blob/master/drivers/input/serio/i8042-acpipnpio.h
- Linux `drivers/input/mouse/psmouse-base.c` (`psmouse_process_byte`: no
  bit-3 check for bare PS/2; resync only on a HZ/2 gap), `synaptics.c`,
  `alps.c`: https://github.com/torvalds/linux/tree/master/drivers/input/mouse
- Synaptics TouchPad Interfacing Guide 511-000275-01 Rev B (relative mode:
  left = physical left OR tap; right/middle are physical switches):
  https://web.archive.org/web/2011id_/http://www.synaptics.com/sites/default/files/511-000275-01_RevB.pdf
- SeaBIOS `src/mouse.c`, `src/hw/ps2port.c` (INT 15h C2; packets forwarded
  unchecked): https://github.com/coreboot/seabios/blob/rel-1.16.3/src/mouse.c
- Ralf Brown's Interrupt List INT 15h C207 (handler stack layout):
  https://www.ctyme.com/intr/rb-1603.htm
- ACPICA `source/include/acexcep.h` (29 = `AE_ACCESS`, EXCEP_ENV 0x001D),
  and in this tree `components/dispatcher/dswexec.c:679`
  (`AcpiDsEvalRegionOperands` while a table executes as a method),
  `components/parser/psparse.c:592-612` (a failing method pops the calling
  table walk), `components/namespace/nsload.c:104`
  (`AcpiNsDeleteNamespaceByOwner` on a failed table load),
  `components/tables/tbxfload.c:69-91` (`AcpiLoadTables` overwrites the
  namespace-load status with `AcpiNsInitializeObjects`).
- Linux `arch/x86/kernel/rtc.c`, `drivers/rtc/rtc-mc146818-lib.c` (time is
  trusted when UIP-stable and calendar-valid; VRT and SET are not checked).
- Armada E500 DSDT (`COMPAQ ARMADAE7`, acpi4linux post of 2004-01-12,
  https://marc.info/?l=acpi4linux&m=107388225906301&w=2), matching the E500
  load summary in https://marc.info/?l=linux-kernel&m=106650070123396&w=2.
  Its BIOS version is not known; the match to the owner's BIOS is unproven.
- Compaq Armada E500/V300 Maintenance and Service Guide (TouchPad models: two
  buttons; pointing-stick models: three; Setup "multiple pointing devices"):
  https://h10032.www1.hp.com/ctg/Manual/c01129749.pdf
- Microsoft KB Q153381, Q97847, Q126632, Q244771 (VMOUSE/MS Mouse use the
  BIOS INT 15h C2 interface for PS/2 pointing devices).
- Windows 98 Resource Kit (owner's copy, `build/rskt`, not redistributed):
  "Overview of Hardware Devices" (legacy VxD minidrivers connect Vmd.vxd to
  the PS/2 port; Vkd.vxd carries PS/2 scan codes) and "Overview of Power
  Management" (Setup installs ACPI only on systems listed as good ACPI
  systems; otherwise APM).

## Findings and fixes

1. **Native PS/2 was never tried.** The E500 log shows `boot_flags=0000440a`
   (`CBI_F_INPUT_DETECTED`), biosvm lease transfers and `[fwinput]
   step=setup_done`: the loader's ATI/ESS/subsystem match selected
   firmware input first by design (the 2026-10 firmware-first rule). The
   ACPI result was not involved. Change (decision needed, see below): a
   platform match now probes native first, as Linux probes the 8042 directly
   without PnP nodes; FORCED and Safe mode keep firmware first. The native
   driver adds a read-only presence stage (`i8042_controller_check`: status FF
   or more than 16 undrained bytes means no controller, `-I8042_ENODEV`) and,
   on any native failure on this path, restores the CTR it read with the
   interface-disable bits cleared, re-enables keyboard scanning if it sent
   F5, and releases its claims (`[i8042] handback ...`). init.c then runs the
   firmware path (`[init] input fallback=firmware ...`); biosvm claims fresh
   port/IRQ leases only after such a handback. The T23 path (no platform
   match) is byte-for-byte unchanged.

2. **ACPI load error 29.** `[acpi] inventory status=29 ... first_stage=load`.
   The E500 DSDT computes two OperationRegion bases at load: `C0E7` from CMOS
   (extended 01h/02h behind 72h/73h, standard 30h/31h behind 70h/71h,
   `\_SB.C011`) and `C041`/`C0BE` from BIOS ROM words at F8000h/F802Ah.
   ACPICA executes the table as a method and evaluates these operands during
   the load; our OSL refused the CMOS index write and the ROM map
   (`AE_ACCESS`), the region method failed, ACPICA aborted and unloaded the
   whole DSDT, and the sticky OSL failure became status 29. Fixes: AML CMOS
   access through a read-only shim (index writes select a private shadow,
   data reads use the kernel's CMOS accessor `fs_cmos_read_bank`; data writes
   and RTC register C stay refused); read-only mapping of the BIOS ROM window
   E0000h-FFFFFh during `AcpiLoadTables` only; AE_ACCESS during the load is
   tolerated as ACPICA tolerates module-level errors, the namespace is then
   marked incomplete and power stays with the firmware; new records `[acpi]
   denied ...` and `[acpi] aml cmos_reads=... rom_maps=...`. Host fixture
   `e500-region` loads completely; `e500-region-denied` reproduces the DSDT
   abort.

3. **Touchpad physical buttons.** Cause not proven on the unit. Both our
   decoders dropped every packet whose status byte lacks bit 3; Linux bare
   PS/2 and SeaBIOS accept them, and the 0.8 native path had the same
   symptom (tap works, physical buttons do not), which fits button-only
   packets without bit 3 from the keyboard controller. Change: a packet
   whose status carries button bits only and whose motion bytes are all zero
   is published on both paths (a misframed triple always has a real status,
   non-zero, in its second or third byte, so framing safety is kept);
   anything else stays rejected. The firmware path records rejected packets
   (`[fwinput] mouse packet rejected bytes=...`, first 8 then every 256th).

4. **RTC invalid.** `fs_rtc_decode` rejected the time when VRT (register D
   bit 7) was clear or SET was set; Linux checks neither. The decoder now
   trusts a UIP-stable, calendar-valid time; the `[time] step=boot` record
   adds `rtc_result`, registers A/B/D and the raw sample.

5. **APM not connected (found on the way).** `[v86] step=io ... port=0072
   ... reason=policy` then `[biosvm] step=family_quarantine family=apm`: the
   APM BIOS installation check (5300) selects an upper-bank CMOS index. The
   monitor now treats 72h/73h like 70h/71h: a private index, the data cycle
   through the native accessor (`fs_cmos_bank2_data`).

## Remaining

- ACPI runtime: E500 sleep methods write CMOS data (checksums, 68h); those
  writes stay refused. With the DSDT now loaded, check the power owner the
  next E500 boot reports before relying on ACPI power.
- Hardware evidence on the E500 and the T23 is required for every item.

## Combined round (2026-12-06 19:26): merge with fx-e500vid and the review

The worktree merges wt/e500vid (rounds 1-2). The independent review of both
branches named VID-1..VID-4, IN-1..IN-4 and X-1.

### Merge (X-1)

Both branches fixed the same APM 72h/73h fault. Only fx-e500vid's
`fs_cmos_bios_upper` remains (`fs/fs_cmos.inc`): it selects the native 70h
index again through `rtc_end`. The e500in `fs_cmos_bank2_data` is gone. ACPI
AML reads use `fs_cmos_read_bank`, which goes through that accessor. Index
bit 7 is masked on both banks: bank 0's bit 7 is the NMI mask, and bank 1 has
128 bytes (PIIX4 extended index). Item 5 above now runs through
`fs_cmos_bios_upper`. `v86_test.c` keeps one upper-bank model, and both APM
tests run against it.

### Sources

- Linux `drivers/input/serio/i8042.c`, `i8042_check_aux()`: it writes
  `I8042_CMD_AUX_LOOP` (D3h) with a temporary IRQ12 handler, waits for the
  interrupt and logs "no IRQ" when none arrives. The same file has
  `I8042_CMD_KBD_LOOP` (D2h).
- Archived 0.8 record R17
  (`legacy/CiukiOS-docs-legacy-2026-10-09.zip:docs/design/notebook-input-boot-policy.md`):
  on this Armada E500, every command was acknowledged and then no input
  arrived (status 3Ch).
- Microsoft Windows 98 Resource Kit, chapter 30, "ACPI and APM"
  (`build/rskt/wrkc30_4.htm`): "During Windows 98 Setup, ACPI is installed
  only on systems that are listed on the retail compact disc as good ACPI
  systems". The `ACPIOption` setting has three values: 0 = good list only,
  1 = any ACPI BIOS, 2 = none. Under APM, "the BIOS controls system power
  management".
- Windows 98 Second Edition date rule: Setup enables ACPI on a BIOS dated
  12/01/1999 or later unless the BIOS is on the bad list. The sources are
  secondary: https://www.minitool.com/lib/acpi.html. A search result also
  attributes an INF line for dates "after 12/02/99" to an MSFN post
  (https://msfn.org/board/topic/177106-running-windows-98-in-2020-and-beyond/page/72/).
  The page was unreachable, so that line is unverified. No Microsoft
  primary document for 98 SE was found. Windows 2000 uses 1/1/1999
  (KB 216573, https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/216/573.HTM,
  `ACPIBiosDate` default and good/bad lists). Linux 2.6 uses ACPI only for
  a BIOS dated 2001 or later (https://en.wikipedia.org/wiki/ACPI,
  `CONFIG_ACPI_BLACKLIST_YEAR`).
- ACPICA `source/components/executer/exregion.c`,
  `AcpiExSystemMemorySpaceHandler`: it stores through the cached mapping
  (`ACPI_SET8..64`) and has no OS hook before the store.
- X.Org `hw/xfree86/int10/helper_exec.c` (`pci_device_for_cfg_address`,
  `pciCfg1in`/`pciCfg1out`): the int10 emulation reaches every existing PCI
  function.

### Decisions implemented

1. **VID-1.** `biosvm_video_fullscreen_reapply` waits for the broker for at
   most `FULLSCREEN_END_LOCK_MS`. On timeout it logs `step=mode_in_force
   state=broker-timeout` and returns `-V86_ETIMEDOUT`. When the DOS return
   itself timed out, `display.c` skips the reapply and goes straight to
   `restore()`.
2. **VID-2.** A failed entry that left the family enabled is followed by
   the return's unjournaled BIOS desktop set. That voids the entry's journal
   and its "untouched" verdict, so the replay is refused with `reason=end`
   and the display's `restore()` runs.
3. **VID-3.** The video BIOS's free-port rule also refuses the power owner's
   window, whether or not anything has claimed it. The window is the one the
   APM broker builds (`apm_port_window_build`: PM1 event/control, PM2,
   PM_TMR, GPE, FADT SMI_CMD, the chipset PMBASE block and SMI_EN). Without
   APM it is built from the same sources. ELCR 4D0h-4D1h is refused too.
   The window is snapshot at each video claim.
4. **VID-4 (lead decision).** Configuration reads reach every function in
   the PCI inventory; functions absent from the inventory read as all ones
   with no cycle. Writes reach the BIOS's own card only. The card's command
   register, BAR0-5 and ROM BAR are snapshot at the claim and restored after
   any BIOS call that wrote them; each restore is logged as
   `step=pci_config_restored`. Status (06h) is never written back.
5. **IN-1.** Native-first adds an `irq_proof` stage before the devices are
   enabled. D2h A5h must raise IRQ1 untagged, and D3h 5Ah must raise IRQ12
   tagged. Silence, a wrong line or a wrong byte hands the controller back
   to the firmware. The T23 path has no such stage.
6. **IN-2 (owner question pending; reference behaviour implemented).** The
   inventory keeps power with the firmware (APM) on a BIOS dated before
   12/01/1999 that has an APM BIOS (loader INT 15h 5300h), the Windows 98 SE
   rule. The namespace still describes the devices. An unknown date, a later
   date, or no APM BIOS leaves the behaviour unchanged. The date is the
   SMBIOS type 0 release date, else the ROM date at F000:FFF5. The boot logs
   it: `[acpi] power_rule bios_date=... verdict=...`. The good/bad BIOS
   lists of Windows 98 are not reproduced; the media were not available.
7. **IN-3.** Every SystemMemory store ACPICA would make through an OSL
   mapping is refused before the store. All those mappings are read-only
   firmware windows. A refused store is logged as `[acpi] denied ...
   first=mem:<address>/<width> write=1`, returns AE_ACCESS (tolerated at load, sticky after) and
   never page-faults. The hook is the `exregion.c` patch in
   `src/kernel/acpi/build.py`.
8. **IN-4.** The CMOS shim serves only the table load, like the ROM window.
   Runtime AML (the T23 included) sees the refusals it saw before this
   branch. RTC register C is refused on bank 1 as well.

### Host evidence

`tests/host/acpi/run.py`: 387 cases, 0 failures. The new cases are
`e500-rom-write` and `apm-rule`. A mutant without the store hook segfaults
`e500-rom-write` under ASan. The other suites are listed in
`build/codex/e500in-report.md` (Combined round).
