# Generic ACPI events and power (f1-110)

This extends the approved power ownership decision in
`peripheral-driver-coverage.md`. Discovery still has a read-only entry point.
The kernel power worker retains its interpreter only after thermal and route
preflight, claims the exact FADT SystemIO extents, and admits writes through
generation-checked registry grants. Unsupported routes, addresses, AML regions,
thermal controls or resource conflicts refuse takeover. Uncertain rollback
retains claims in quarantine. ACPI never connects APM and offers no suspend;
APM 1.2 (f1-121) is the exclusive alternative behind the same provider
interface (see "One power-source interface" below).

On loss of ownership, current AC/lid/battery/temperature values become unknown.
An incoming SCI_EN=1 is not evidence of a firmware thermal owner: failed
activation or later loss of the native backend retains uncertain claims in
quarantine instead of advertising a safe legacy hand-back. Enable masks are
saved and restored with readback on a proved return to the incoming policy.

Call-73 QUERY additionally reports STOPPED=4 after all native stop proofs,
or UNCERTAIN=8 once flushing/stopping has become irreversible without those
proofs. The desktop retains a terminal diagnostic in either case. Only
STOPPED permits the safe-to-turn-off message; UNCERTAIN requires reset.
EBUSY before irreversible progress keeps the existing close/retry/cancel flow.

Research and implementation decisions:

- [ACPI 6.5](https://uefi.org/sites/default/files/resources/ACPI_Spec_6_5_Aug29.pdf),
  sections 4.1/4.7 and 5: SCI_EN handshake is bounded. Fixed events and GPE
  methods use ACPICA's dispatcher, with queued AML on the power worker, never
  in the hard IRQ. The PIC SCI route must already be level in ELCR.
- [Chapter 9](https://uefi.org/specs/ACPI/6.5/09_ACPI_Defined_Devices_and_Device_Specific_Objects.html):
  button Notify(0x80) requests the desktop's existing application closure
  sequence. Lid changes refresh `_LID`; they never imply suspend.
- [Chapter 10](https://uefi.org/specs/ACPI/6.5/10_Power_Source_and_Power_Meter_Devices.html):
  `_PSR`, `_STA`, `_BIX`/`_BIF` and `_BST` are evaluated on the worker. Validate
  DWORD types, revision, package extents, units and conflicting state bits.
  Capacities/rates are not combined across batteries with different units.
- ACPI 6.5 chapter 11: thermal values are absolute tenths Kelvin. Validate
  `_CRT`, `_HOT`, `_PSV`, `_ACx`/`_ALx` and passive coefficients. Active cooling
  uses firmware power methods. Passive control requires an actual processor
  cooling provider; its absence refuses takeover even below the trip. `_HOT`
  requiring unsupported S4, relative sensors and newer policy tables are
  unsupported, preserving firmware ownership. Re-evaluate trips on notification.
- ACPI 6.5 chapter 12: one EC command engine owns the discovered data/command
  ports (including 62h/66h), serializes transactions, polls progress directly
  with an independent deadline, and dispatches bounded `_Qxx` queries. Global
  lock dependent ECs are refused until FACS arbitration exists. ThinkPad
  amplifier operations use this broker; no independent native port engine.
- ACPI 6.5 sections 7.4 and 16: application closure precedes native storage
  flush and device quiescence, then `_PTS(5)`/`_S5` preparation and S5 entry.
  Failure returns diagnostics; it never forcibly reboots from a failed S5.
  The native barrier observes NIC stop errors and bounds callback/worker
  retirement, then stops the ThinkPad quirk, audio DMA and USB schedules.
  A failed device proof returns EBUSY to keep S5 and the desktop's safe-off
  result unreachable. The underlying failure is logged and claims stay pinned.
- **fx-5, from the T23 trial of image `9a60215f` (2026-10-23).** The first
  call-73 flush met the storage task's boot-log drain turn.
  `bootlog_shutdown` refused it with EBUSY at once, and `storage_sync` then
  latched `stopped` and ended the writer. The desktop retried after 250 ms,
  hence the second `power off requested by pid 2`. That retry flushed C: and
  the read-only removable E:, then panicked `mutex: lock order` in the audio
  quiesce (see `execution-abi.md`). The decisions are below.
  - Transient internal holders are waited for, each within a finite bound:
    the drain turn (≤ `BOOTLOG_SYNC_TIMEOUT_MS`, like `blackbox_checkpoint`),
    the writer's writeback turn and in-flight page I/O.
  - EBUSY is returned only before any irreversible step, for a holder that
    outlives its bound: an open file of a live program, a published POSIX
    or identity reference, or a concurrent request. Such a refusal changes
    nothing: no `stopped` latch, the writer keeps serving, and the pager
    resumes. `[storage] shutdown refused stage=…` and `[storage] shutdown
    busy drive=… holder=…` record the cause.
  - **fx-reboot-busy (2026-11-09, QEMU fx-ota end-to-end, image
    `acaf5993`).** A REBOOT from the remote SSH shell met `holder=identity`
    (an open C: file of a still-running program) and was refused for good.
    Since then the orderly sequence ends the programs itself, as Windows 98's
    ExitWindowsEx does: before every flush attempt (at most three)
    `proc/power_end.c` ends every program, then the SYSTEM services, then the
    SSH service, never the requester's own process chain or the console's
    LOGON screen, and waits at most 5 s for their descriptors to close; new
    processes are refused meanwhile. A kept process that a refusal names is
    ended on the retry (the SSH service last); the requester's own open
    file stays a refusal. Every refusal names `pid`, `process`, `owner` and
    `file`. Details and the holder audit: `docs/validation/fx-reboot-busy.md`.
  - Call 73 is one serialized sequence. A request arriving while one runs is
    refused with EBUSY and touches no stage. A repeated request resumes after
    the latched stages: durable storage is not flushed again, and a stopped
    machine goes straight to reset or soft-off.
  - The order remains that of
    [ACPI 6.5 §7.4.2 and §16.1](https://uefi.org/specs/ACPI/6.5/16_Waking_and_Sleeping.html):
    native drivers are prepared before `_PTS(5)`, then SLP_TYP|SLP_EN.
    Durability precedes power removal, which [reboot(2)](https://man7.org/linux/man-pages/man2/reboot.2.html)
    states for `LINUX_REBOOT_CMD_POWER_OFF`: "If not preceded by a sync(2),
    data will be lost."
  - The other paths named by the directive were traced and contain no
    kmutex on this path. They are the w32srv shutdown flush (desktop, before
    call 73), the f3-64 persistent DOS overlays (sealed at VM session end; a
    live VM is an open-file holder), the APM platform quiesce worker (same
    `power_devices_quiesce`), and ACPI soft-off (worker handoff,
    `fw_os` IRQ lock and kwait semaphores).
- ACPICA **20260930**, already vendored: reference paths
  `source/components/utilities/utxfinit.c`, `events/evsci.c`, `evgpe.c`,
  `evgpeutil.c`, `evxfevnt.c`, `hardware/hwacpi.c`, `hwxfsleep.c`, `hwsleep.c`
  under [the upstream tag](https://github.com/open-acpica/acpica/tree/20260930).
  No new donor files are imported. Existing notices and origin manifest remain.
- Local Windows 98 Resource Kit `wrkc30_4.htm:54–129` and `wrkc05_3.htm:42`:
  firmware discovery precedes ownership, with one OS power surface. No Microsoft
  implementation or book text is copied.

## Status interface

Call 73 adds B=`CIUKI_POWER_STATUS` (4), C=buffer, D=exact size. Other actions
and their desktop authorization remain unchanged. Native read-only status is
available to Control Panel. Version=1 and size must match; reserved must be
zero. Invalid input is EINVAL; inaccessible memory is EFAULT. Query copies a
cached snapshot and performs no AML or I/O. There are at most four batteries
and eight thermal zones; overflow refuses ownership and is reported as an
ACPICA error. Existing registry, heap, firmware allocation and table limits
do not grow.

All records are fixed-width pack(4) compatible, one field per source line in
`abi.h`: battery=40 bytes; zone=68 bytes; status=756 bytes. Status has
thirteen 32-bit header fields, four battery records and eight zone records.
Unknown unsigned values are `0xffffffff`; unknown passive trend is `INT32_MIN`.
Ownership is FIRMWARE=0, OWNED=1, QUARANTINED=2, PENDING=3. `error` is ACPICA's
status (APM: a positive errno). `shutdown_requests` is a coalesced sequence observed by the desktop,
which begins its existing orderly shutdown. Repeated events coalesce within
one second; a later press remains usable after a cancelled shutdown. No VM can invoke host power-off.
Lid and AC summaries stay unknown if multiple reports disagree or fail.

## One power-source interface (staging integration with f1-121, 2026-10-23)

ACPI (this record) and APM 1.2 (f1-121) are two providers of the kernel-only
`ciuki/power_source.h`; exactly one can hold its reservation. ACPI reserves
in `fw_power_takeover` after the static FADT checks and before any SCI route,
SMI_CMD/ACPI_ENABLE or other ownership write (EC port leases taken during
collection are released on refusal), activates once owned and releases on
`fw_power_stop`; an uncertain rollback keeps the reservation, so APM can never
take over after a partial ACPI ownership. APM is additionally excluded by any
RSDP and connects only on pre-ACPI machines once the global DMA/time owner
installs `power_source_set_platform` (see "APM suspend-service owner" below).

The kernel ACPI backend (`acpi/platform.c`) wires the reservation and
publication through four optional `fw_ops` hooks; read-only inventory and
host fixtures leave them NULL. Every `fw_power_publish` and every coalesced
shutdown request hands the record to `power_source_publish_record`. Call 73
STATUS, the tray and the Power page read `power_source_status` only: the
ACPI record (any ownership state) unless APM holds the reservation, in which
case the record is synthesized from APM's cached Get Power Status facts.
`provider` (header offset 44) is NONE=0, ACPI=1 or APM=2: the reservation
holder, NONE while firmware keeps power management. APM adds
`ac_online`=BACKUP (2) and one system battery with `unit`=PERCENT (2),
`full`=100, `remaining`=percentage and `seconds`=remaining life. Its `state`
uses the `_BST` bits: charging and critical come from the APM battery flag,
discharging only from a known off-line or backup AC state, otherwise
UNKNOWN; "no system battery" reports no battery. Lid and thermal stay unknown.

There is one soft-off path: call 73 OFF (and REBOOT) flushes storage and
quiesces native devices, then latches `power_source_mark_stopped`.
`power_source_soft_off` refuses with EBUSY before that latch and dispatches
to the active provider: ACPI's S5 worker or APM's worker, whose 5307h/CX=3
still requires the orderly proof, now `power_source_orderly_shutdown`
reading the same latch. `power_source_platform` therefore keeps only the
suspend services (`quiesce_dma`, `resume`). QUERY's CAN_OFF is
`power_source_can_off`: an active provider whose cached qualification (for
ACPI, an evaluated `\_S5`) allows Off. The Control Panel Power page reads the
cached record once per second while it is open (no firmware call).

## pwst P2 amendment: reversible critical APM suspend

The owner's P2 round authorizes completing emergency resume. This supersedes
the terminal critical-suspend limitation in the historical section below.
The private platform table now has separate suspend_dma and quiesce_dma
callbacks. Only forced Off uses the latter; its terminal fence is unchanged.
Critical suspend runs the existing DOS-display hold, VBE state, input and
reversible device stages on the native device worker.

The APM worker retains its firmware polling and five-second acknowledgement
budget. Preparation that outlives the deadline is still owned: after firmware
returns, the same worker unwinds it. APM's RESUME stage retries EAGAIN without
reissuing Set Power State. PIC/PIT/RTC restore once before native restoration;
all completed stages resume even if another one fails. ATA context is marked
lost before restoring its saved settings. An unproved restoration fails the
provider and removes further sleep readiness. A refused reversible
preparation (a device owner that cannot suspend, a DOS display that cannot
be held) is not restoration: once its unwind is proved, the worker falls
back to the terminal fence, as before this amendment, because firmware
powers down after a critical notification whatever the OS answers (APM 1.2
§4.3.9), and no network, audio or USB DMA may cross that transition. The
refusal stays diagnostic (the emergency error), the provider stays
connected, and later critical suspends and forced Off reuse the terminal
result. Only a failed unwind or restoration retires the provider. Provider faults during pending
preparation request owned cleanup rather than abandon the worker. A proved
cleanup releases its sleep slot; failed cleanup retains the unavailable state.

Primary sources: [Intel/Microsoft APM 1.2 §4.3.9 and §4.6.8](https://intel-vintage-developer.eu5.org/IAL/POWERMGM/APMV12.PDF),
Windows 98 Resource Kit wrkc30_4.htm, and
[Microsoft critical resume](https://learn.microsoft.com/en-us/windows/win32/power/pbt-apmresumecritical).
The production owner/provider host fixture covers repeated cycles, late
preparation, active polling during restore, terminal-fence separation,
device failure and provider failure with cleanup still pending.
Actual firmware suspend/resume remains lead qualification.

## APM suspend-service owner (lead decision, 2026-10-23)

`core/power_platform.c` installs `power_source_set_platform` during boot,
after the firmware inventory and floppy and before `apm_start`, only when
the loader found no RSDP and the boot is neither safe mode nor a hardware
check. ACPI never uses these services, so an ACPI machine keeps them absent
and APM excluded; once APM holds the reservation a second installation is
refused (EBUSY). APM therefore connects on pre-ACPI machines.

- `quiesce_dma` runs call 73's native stop path (`power_devices_quiesce`:
  network including NDIS external netifs, audio, USB) on the owner's
  `power-quiesce` worker, so the APM worker keeps servicing firmware every
  10 ms. It answers EAGAIN while the stop runs, the stop's result once done,
  and ETIMEDOUT after the deadline. An expired request still starts the stop;
  its own failure path keeps uncertain claims in quarantine and nothing
  retires another caller's I/O. The stop is the S5 barrier, terminal for the
  boot: a later critical suspend gets the first result.
- `resume` restores the time base before workloads continue. After a resume
  notification (APM events 3, 4 and 11) it repeats the 8259A ICW sequence
  with the current masks and reprograms PIT channel 0 to 1000 Hz, as Linux
  v6.12 `apm_32.c` (`reinit_timer`) and `i8259A_resume` do; for every
  notification, including 7 (update time), it reseeds the realtime clock
  from the RTC when boot qualified the RTC as the clock source.
- Native devices stopped by `quiesce_dma` stay stopped, proved idle or
  quarantined, until the next boot: no driver restart path exists yet.
  Restarting network, audio and USB after a critical suspend is open work.

Ordinary suspend requests stay rejected; soft-off remains call 73's.
Evidence: `tests/host/power_platform_test.c` (production APM provider,
worker and arbiter with the owner).

## Legacy EC binding for kernel quirks (fx-3, 2026-10-23)

The T23 trial of 9a60215f logged `[ec] thinkpad gate=ec_handshake_failed
stage=probe error=-19`, then `[acpi] inventory status=17 ... power_owner=0`
(AE_TIME, firmware ownership). Two defects made the f1-110 EC service
unreachable for the ThinkPad volume quirk: the quirk probed at audio init,
before the inventory had bound any EC (`acpi_ec_quirk_transfer_counted`
refuses while the ports are not 62h/66h, so -19), and the engine admitted
transactions only on an ACPI-owned platform, so a firmware-owned machine
never got a transport and `audio_ec_attach` was called only when
`fw_owned`. The volume poll of f2-96 therefore never started.

- The inventory marks the engine settled (`fw_ec_settle`) once ownership is
  decided, in every outcome, and ends the collection-time AML preflight when
  the takeover was refused. `acpi_ec_quirk_attach` answers -EAGAIN before
  that; the quirk logs `[ec] thinkpad deferred until=acpi_inventory` and the
  acpi-power task calls `audio_ec_attach` after the inventory whether or not
  ACPI is owned (and on the no-task fallback).
- ACPI-owned: the quirk uses the ACPI-bound engine (62h/66h only).
- Clean firmware ownership (`CIUKI_POWER_FIRMWARE`: SCI_EN clear, SMM owns
  EC events, no interpreter left): the same engine is bound to 62h/66h
  through the owner's port claims for the quirk alone (`[ec] thinkpad
  transport=legacy`). It issues RD_EC/WR_EC only, never QR_EC, installs no
  GPE and runs no AML. This is the transport the quirk used on the T23 from
  f4-18 to f2-96, now without a second engine.
- Quarantined or uncertain ownership, no ACPI tables (an APM machine: the
  APM provider may call the BIOS concurrently), a faulted engine, or an
  ACPI EC described at other ports: refused without I/O.
- A legacy timeout does not latch the engine: the next transaction waits for
  IBF to clear and drops a late reply to its own read (the pre-f1-110
  recovery); the quirk keeps its own bound (eight failures, 10 s re-probes).
- Every EC port access is again marked for the f1-94 SMI coincidence record
  (`smi_mark(SMI_EC_IO)`), lost in f1-110.

Sources: [ACPI 6.5 chapter 12](https://uefi.org/specs/ACPI/6.5/12_ACPI_Embedded_Controller_Interface_Specification.html)
(EC_SC bits, RD_EC/WR_EC/QR_EC); [Linux v6.12 thinkpad_acpi.c](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/platform/x86/thinkpad_acpi.c?h=v6.12)
(volume subdriver: EC register 30h, level bits 0–3 up to 14, mute bit 6;
`issue_volchange`). Host evidence: `tests/host/acpi/events_test.c` scenario
`t23-legacy` (and `no-crt`, `rollback`), `tests/host/audio/thinkpad_ec_test.inc`
`test_thinkpad_ec_t23_attach`.

## Scan budget counts execution time (fx-3 follow-up, 2026-10-23)

Lead decision after the T23 trial of 9a60215f (`[acpi] inventory status=17
devices=1`, `[sched] device_overrun task=acpi-power count=49` while the
desktop started). Every budgeted firmware operation (`fw_budget_begin(steps,
ms)`) had `ms` of wall clock, so time the P_DEVICE scan task spent waiting
for the CPU counted as firmware work.

- `ms` is now the scan task's own execution time: `fw_ops.run_clock` reads
  cpustat's `run_cycles` of the current task (`cpu_path_clock`, IRQ time
  excluded, SMM time included) in 100 ns units. Without a calibrated TSC it
  is the wall clock, the previous behaviour.
- Hard wall caps stay: `max(ms, FW_WALL_CAP_MS = 2000)` per operation and
  `FW_SCAN_WALL_MS = 10000` for the whole scan (tables, load, walk,
  collection, takeover). 2 s is ACPICA's `ACPI_MAX_SLEEP` (acconfig.h), the
  longest single AML wait upstream admits; ACPICA bounds a `While` loop by
  30 s of timer (`ACPI_MAX_LOOP_TIMEOUT`, dscontrol.c), and Linux adds no
  namespace-load timeout of its own. The 10 s scan cap (five operation
  caps) bounds how long the EC quirk and the serial PnP owner wait for the
  ownership decision. The step bound (100000 per operation) is unchanged.
- One honest record per scan: `[acpi] scan run_us= wall_us= run_clock=task|wall
  first_error= first_stage= first_node= semaphore_timeouts=` and, when a
  budget expired, `[acpi] budget expired reason=run|wall|scan_wall|steps|cancel
  stage= node= run_us= wall_us= steps= run_limit_ms= wall_cap_ms= scan_cap_ms=`.
  Stages: tables, load, walk (with the device's name), the evaluated method
  (`_HID`, `_CID`, `_STA`, `_CRS`), collect, takeover. A timed-out OSL
  semaphore wait (it returns AE_TIME without a sticky failure) is counted.
  On the T23 the whole scan lasted about 180 ms of wall time
  (ticks 1786–1970), shorter than one 250 ms budget, so the AE_TIME there may
  also come from a step bound or a semaphore wait; the new record names it.

### The load stage has its own run budget (fx-7, lead decision 2026-10-23)

The next T23 trial (preview image 423b803a, serial) showed that the record
named the cause: `[acpi] budget expired reason=run stage=load node=-
run_us=250006 wall_us=497584 steps=12322 run_limit_ms=250 wall_cap_ms=2000
scan_cap_ms=10000` and `[acpi] scan run_us=271905 wall_us=519736
run_clock=task first_error=17 first_stage=load`. The scan was not starved
any more (run_us is the task's own time); the load stage itself, which
parses the whole DSDT/SSDT set once (`AcpiInitializeSubsystem`,
`AcpiInitializeTables`, `AcpiLoadTables` in `inventory.c`), needs about
270 ms of run time on that ThinkPad DSDT, and the generic 250 ms operation
budget cut it off at 12322 steps.

- `FW_LOAD_RUN_MS = 4000` (`internal.h`) is the load stage's run-time
  budget, `fw_budget_begin(100000, FW_LOAD_RUN_MS)`. By the existing
  `max(ms, FW_WALL_CAP_MS)` rule its wall cap is 4000 ms too. The margin is
  about 15 times the T23 figure because the baseline CPUs
  (`hardware-baseline.md`, i686 desktops of 1998-2004, down to the slower
  Pentium II/Celeron class) run the same parse several times slower; 4 s is
  still inside `FW_SCAN_WALL_MS` (10 s) and the 100000-step bound, which
  stay unchanged and keep a runaway load bounded.
- Every other stage (tables, walk, the evaluated methods, collect,
  takeover, the event and EC paths) keeps 250 ms of run time and the 2000 ms
  wall cap: the load is a one-shot parse, the others are per-device work
  that must stay short.
- Host tests (`tests/host/acpi`): `t23-load` (a load of ~290-370 ms of
  modelled run time completes without expiry; the pre-fx-7 250 ms budget
  expires it, checked while writing the test) and `t23-load-over` (a load of
  5-6 s expires with `reason=run stage=load run_limit_ms=4000`).
  `preempted-wall` starves the wall-clock budget by 10 ms per clock read and
  expires the load stage at its 4000 ms cap; `starved` expects the load
  stage's 4000 ms cap (the 2000 ms cap stays asserted for any other stage).

Windows 98 decides ACPI vs APM at Setup: ACPI is installed only on systems
on the retail CD's good-ACPI list unless `HKLM\Software\Microsoft\Windows\
CurrentVersion\Detect\ACPIOption` is 1 (any ACPI BIOS) or 2 (never)
(Windows 98 Resource Kit, OnNow/ACPI section, "To install ACPI", owner's
media in `build/rskt/` page wrkc30_4; also quoted on
[Tek-Tips](https://www.tek-tips.com/threads/acpi-in-win-98.19799)).
Secondary sources report that Windows 98 SE also accepts an ACPI BIOS by
date, from late 1999 onwards
([a 2006 linux-kernel post quoting a BIOS readme: 12/02/99](https://lkml.rescloud.iu.edu/0602.1/1559.html);
[LKML 2003 on Microsoft's good-list/date logic](https://lkml.iu.edu/0310.1/0799.html));
no Microsoft primary text for the date rule was found.
The T23 (2001, BIOS 1AET52WW) is in that range, so the scan must be able
to complete there; it now can unless its AML really exceeds the bounds.

What changes on the T23 if the takeover succeeds (analysis, not measured):

- SCI: ACPI_ENABLE through SMI_CMD (B2h), SCI_INT from the FADT on a
  level-triggered PIC line (ELCR checked), GPEs dispatched by ACPICA.
- EC events: f1-100 measured GPI[12] (EC event line, GPE 1Ch) routed to
  SMI# (`gpi_rout=01000000`). ICH3-M GPI_ROUT 01b is SMI#, 10b SCI; whether
  the firmware reroutes it on ACPI_ENABLE is unknown. The OS never rewrites
  it. The EC engine polls EC_SC every 20 ms for SCI_EVT and issues QR_EC
  itself, so `_Qxx` events (Fn keys, thermal, battery) are served either way.
- Power button (fixed event), lid (`_LID`), AC (`_PSR`), batteries
  (`_BIF`/`_BST`, every 10 s) and S5 through `_PTS`/SLP_TYP: f1-110 paths.
- Thermal: f1-110 refuses takeover for passive (`_PSV`/`_TC1`/`_TC2`/`_TSP`)
  and `_HOT` zones, which ThinkPad DSDTs usually have; the T23 may stay
  firmware-owned for that reason alone (status AE_SUPPORT in the record).
  If a zone is admitted, `_TMP` was evaluated every 100 ms; on ThinkPads
  `_TMP` reads EC registers, i.e. one EC transaction (two 2.1 ms SMIs on the
  T23, f1-100) every 100 ms. Superseded by "Thermal reads follow _TZP and
  Notify" below.
- Volume quirk: ACPI-owned uses the same engine (62h/66h); a busy engine
  (QR_EC or an AML field access in flight) is waited for within the
  quirk's deadline instead of failing (`acpi_ec_quirk_transfer_counted`).
  Firmware-owned uses the legacy binding above. Both are tested
  (`tests/host/acpi/events_test.c` ec-events and t23-legacy,
  `tests/host/audio/thinkpad_ec_test.inc` one-volume legacy/acpi).
- Shutdown: the quirk stops in `audio_power_quiesce` before S5 and does not
  touch the EC afterwards; the generic engine stays available for `_PTS`.
  The shutdown lock order itself is fx-5's.

Evidence: `tests/host/acpi/test.c` scenarios `preempted` (1 ms of other
tasks between two clock reads: the scan completes, wall about 1 s, run
about 0.1 ms), `preempted-wall` (same without run_clock: AE_TIME, the T23
shape) and `starved` (wall caps expire with an honest record).

## Lead decision 2026-10-23: passive-cooling zones keep firmware ownership

The f1-110 refusal stays: a thermal zone with passive cooling (`_PSV`,
`_TC1`, `_TC2`, `_TSP`, `_PSL`) or `_HOT` makes `fw_power_takeover` fail
(AE_SUPPORT) and the platform stays firmware-owned, as before f1-110.
ThinkPad DSDTs, the T23's included, usually describe such zones, so the T23
keeps legacy ACPI ownership: SMM handles thermal, battery and button events,
the volume quirk uses the legacy EC binding, soft-off uses the
power_source provider path. No passive cooling or processor throttling is
implemented now. Condition to lift it: an OSPM passive-cooling
implementation that samples `_TMP` every `_TSP`, applies ACPI 6.5 section
11.1.5.1 Equation #1 (ΔP[%] = _TC1 × (Tn − Tn−1) + _TC2 × (Tn − Tt), Tt =
`_PSV`, clamped by `_MTL`) to the processors of `_PSL` through a qualified
processor clock-throttling provider (FADT `P_BLK`/`P_CNT` or `_PTC`), with
host tests and a hardware qualification on the T23.

## Thermal reads follow _TZP and Notify (fx-3 follow-up 2, lead decision 2026-10-23)

On a platform the OS owns, the fixed 100 ms `_TMP` read is gone.

- ACPI 6.5 section 11.1.3 (Detecting Temperature Changes) and 11.1.3.1:
  the platform reports a meaningful change with `Notify(zone, 0x80)`;
  11.1.3.2 (Polling): "A thermal zone advertises the need to be polled by
  OSPM via the _TZP object"; 11.4.26 (`_TZP`): recommended polling period
  in tenths of seconds, 1 s granularity, zero = polling not needed, polling
  "allowed but strongly discouraged". The specification defines no default
  period for an absent `_TZP`.
- Policy (`src/kernel/acpi/thermal.c`): `_TZP` > 0 → poll that zone every
  `_TZP` (at least 1 s, at most 1 h); `_TZP` = 0 or absent → no polling,
  the zone is read only on `Notify(zone, 0x80/0x81/0x82)`, at the next
  20 ms event-worker turn (several notifications coalesce into one read).
  Linux v6.12 `drivers/acpi/thermal.c` behaves the same: `polling_frequency`
  is `_TZP`, 0 when absent, and only a DMI quirk forces 30 s on one board
  (https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/acpi/thermal.c?h=v6.12).
- EC bound: a zone whose `_TMP` issued EC transactions (counted by the EC
  engine) is never polled faster than every 10 s (`THERMAL_EC_MIN_MS`).
  The f1-100/f2-96 EC budget is one RD_EC per 2 s for the volume keys
  (about two 2.1 ms SMIs each on the T23); a thermal poll adds at most one
  `_TMP` per 10 s, a fifth of it. Notifications are not limited: they are
  firmware events, not polls.
- Zones that are not due keep their last temperature, trip facts and
  cooling demand; the takeover admission still evaluates every zone once.
- A notification on any other object refreshes the power sources (AC,
  batteries) at once instead of the thermal zones; the 10 s source refresh
  is unchanged.

Evidence: `tests/host/acpi/events_test.c` scenarios `tzp-poll` (`_TZP`=50:
no read at 1 s, read at 5 s), `tzp-zero` and `thermal-change` (`_TZP` 0 and
absent: 60 s without a read, the zone's Notify reads it at once),
`tzp-ec` (`_TMP` reads the EC, `_TZP`=10 asks 1 s: 3 RD_EC in 30 s, a
Notify reads at once).


## APM when the OS does not own ACPI (fx-18, 2026-10-23)

T23 trial of preview e831e685 (private serial and `LOGS/BOOT.LOG`): no
provider ever reported AC or battery data.

- `[power] platform owner=none reason=acpi_present`: the suspend-service
  owner was refused on any RSDP, so APM could never be admitted.
- `[v86] step=io error=-1 port=1004 width=1 write=0 ... reason=policy`,
  then `[biosvm] step=execute error=-1 vector=13 cs=f000 ip=4ccf` with the
  faulting bytes `ec a8 01 5a` (`IN AL,DX; TEST AL,1; POP DX`, DX=1004h):
  the ThinkPad APM BIOS reads PM1_CNT (PMBASE 1000h + 4, `smi_config
  pmbase=1000`) and tests SCI_EN during the installation check. The APM
  broker denied every chipset port, the V86 call faulted, and the fault
  quarantined the BIOS VM (`state=4`) for the rest of the boot.
- `[apm] state=1 ... error=-1 connected=0 reason=firmware`: the probe ran
  before the ACPI inventory (line 166 against `[acpi] inventory` at 321)
  and would have been excluded by the RSDP anyway.
- `[acpi] inventory status=16 ... power_owner=0`: firmware ownership
  (AE_LIMIT here; the passive-cooling refusal above applies as well).

Why the earlier work did not hold: f1-121 and the lead decision above
("APM suspend-service owner") defined APM as the alternative for *pre-ACPI*
machines only, i.e. no RSDP at all. Every machine of the 1998-2004 baseline
has ACPI tables, and the T23 keeps firmware ownership by lead decision, so
the case "ACPI tables present, not owned by the OS" had no power provider.
The f1-121 V86 broker was host-tested against a register model that never
touches I/O ports, so the port policy was never exercised.

### Reference behaviour

- Windows 98 installs ACPI only on qualified BIOSes; otherwise the machine
  runs under APM, where "the BIOS controls system power management" and
  "the APM BIOS is also responsible for monitoring the battery status"
  (Windows 98 Resource Kit, chapter 30, "Understanding Advanced Power
  Management", owner's media `build/rskt/wrkc30_4.htm`; ACPIOption 0/1/2
  in the same page). The battery meter, alarms and the Power Management
  control panel work in both modes (same page, "Using Power Management for
  Portable Computers").
- [APM 1.2](https://intel-vintage-developer.eu5.org/IAL/POWERMGM/APMV12.PDF)
  section 4.3: "An APM 1.2 Operating System Driver must poll the system
  BIOS at a minimum rate of once per second, with a grace period of one
  second"; 4.3.6 Battery Low (0005h) is a warning sent "with at least 10
  minutes of battery power remaining", not a suspend request; 4.3.7 Power
  Status Change (0006h): "the APM Driver must issue the Get Power Status
  call"; 4.3.9 Critical System Suspend (0008h) must be answered with Set
  Power State Suspend (BX=0001h, CX=0002h), the BIOS waits at least 5 s;
  4.3.13 Capabilities Change (000Ch): call Get Capabilities and Get Power
  Status. 4.6.11 Get Power Status: BX=0001h is the aggregate of all
  batteries; BX=80nnh is battery unit nn (1-based); CH bit 4 "selected
  battery not present", bit 7 "no system battery"; AH=09h for a unit with
  no socket; DX bit 15 selects minutes. 4.6.17 Get Capabilities (5310h,
  BX=0000h): BL = number of battery units, CX bit 0/1 global standby or
  suspend supported.
- [Linux v6.12 `arch/x86/kernel/apm_32.c`](https://github.com/torvalds/linux/blob/v6.12/arch/x86/kernel/apm_32.c)
  (reference only): `APM_CHECK_TIMEOUT (HZ)` (one poll per second);
  `APM_LOW_BATTERY` and `APM_POWER_STATUS_CHANGE` are queued to user space,
  no suspend; `APM_CRITICAL_SUSPEND` cannot be rejected; APM is not used
  when the kernel runs ACPI ("overridden by ACPI").
- Intel 82801CAM ICH3-M datasheet 290716-001 section 9.8.2: B2h APM_CNT
  (a write raises an SMI when APMC_EN is set; the T23's `smi_config
  en=0000402b` has APMC_EN) and B3h APM_STS, the APM BIOS's software SMI
  interface; section 9.8.3: the PMBASE block (128 bytes) with PM1_STS/EN
  (+0), PM1_CNT (+4, SCI_EN bit 0, SLP_TYP 10-12, SLP_EN bit 13), PM1_TMR
  (+8), GPE0/GPE1 and the SMI/TCO registers.

### Expected behaviour (binding for the implementation)

1. **Admission.** APM is admitted when no RSDP exists, or when the ACPI
   inventory has settled with clean firmware ownership
   (`CIUKI_POWER_FIRMWARE`). OWNED, QUARANTINED or a pending inventory
   exclude it; an uncertain ACPI rollback keeps ACPI's reservation as
   before. The ACPI worker reports its decision once
   (`power_source_acpi_settled`); the APM worker waits for it (bounded,
   60 s) before its first firmware call, so the installation check never
   races the inventory. The suspend-service owner (`power_platform_start`)
   is installed on every machine (not on safe/hardware-check boots): only
   APM uses it, and installation no longer depends on the RSDP.
2. **BIOS port window.** During an APM call (and only then) the BIOS VM
   admits a bounded, logged window built once before the probe:
   - B2h/B3h (APM_CNT/APM_STS) and the FADT SMI_CMD port: byte read/write;
   - the FADT PM1a/PM1b event and control blocks, PM2_CNT and the GPE0/GPE1
     blocks (SystemIO only, exact FADT lengths): read and write, except a
     PM1_CNT write with SCI_EN set (never: the BIOS must not switch the
     machine to ACPI mode under the OS) or with SLP_EN set outside Set
     Power State (5307h);
   - the FADT PM timer: read only;
   - on a qualified chipset (ICH3-M, `registry_smi_snapshot` decoded) the
     rest of the 128-byte PMBASE block: read only (status bits there are
     write-one-to-clear; no read side effect is documented);
   - port 80h (POST/delay): absorbed, never forwarded.
   Everything else stays denied; a denial is logged once per port
   (`[apm] io denied port=… fn=… reason=…`) and makes APM unavailable as
   before. Every distinct admitted port is logged once
   (`[apm] io port=… kind=… fn=…`), so a trial shows exactly what the BIOS
   touched. i8042 and PIC/PIT/RTC keep their existing virtual rules.
3. **EC exclusion.** On a firmware-owned ACPI machine the ThinkPad volume
   quirk uses the legacy EC binding (fx-3), and the APM BIOS's SMM handler
   reads the EC for battery data. Each APM call therefore holds the one EC
   engine (`acpi_ec_firmware_hold`, bounded by the call's deadline) so an
   SMI raised by the call never lands between two bytes of a quirk
   transaction; a quirk transfer waits for the hold within its own
   deadline. If the engine stays busy, that poll is skipped (EAGAIN), never
   failed.
4. **Data.** After connect and 1.2 negotiation the battery units are found
   with Get Power Status BX=8001h, 8002h, ... up to four: section 4.6.11
   requires AH=09h for a unit with no socket, so the first 09h ends the
   count. Get Capabilities (5310h) is not used: the f1-121 broker admits
   only 5300h-530Fh and 5380h, and the unit probe needs nothing more
   (standby and suspend capabilities are moot while both stay rejected).
   Get PM Event (530Bh) is polled once per second (spec minimum). Get Power
   Status runs at connect, every 10 s, and at once after events 0003h,
   0004h, 0005h, 0006h, 000Bh and 000Ch (000Ch also repeats the unit
   probe): first BX=0001h (AC line and the aggregate), then BX=80nnh for
   each unit. The call-73
   record shows one battery per unit (`id`=nn, `present`=0 for CH bit 4),
   or one aggregate battery when the BIOS reports no units; percent,
   remaining seconds, charging/critical/discharging as before. If CH is
   unknown (FFh), the battery status BL (00h high, 01h low, 02h critical,
   03h charging) supplies the flag. Lid and thermal fields come from the
   ACPI description record when one exists.
5. **Events.** 0001h/0002h/0009h/000Ah (standby/suspend requests) are
   rejected (5307h CX=0005h): no driver restart path exists, so standby and
   suspend are not qualified (gap, listed in the report). 0005h Battery Low
   flushes storage within the 2 s budget and is published (the tray shows
   the caution icon); it never calls Set Power State. 0008h Critical
   Suspend keeps the f1-121 flush, DMA stop and acknowledgement (a battery
   low already flushing is upgraded and its budget restarts at the critical
   event). Resume and update-time notifications restore the time base as
   before.
6. **Cost (f1-100).** Each call's wall time, including any SMI it raises,
   is measured; a 60 s window record `[apm] window calls=… events=…
   status=… max_us=… total_us=… skipped=…` reports it. Steady state is one
   530Bh per second plus (1 + units) 530Ah per 10 s: 1.2 calls/s for the
   aggregate and one unit, 1.3 with a second (UltraBay) unit. If every call raised one
   SMI of the 2.1 ms measured for EC transactions in f1-100, that is
   about 2.7 ms per second (0.27 %) and one blackout per second; the window
   record measures the real figure. The 1 Hz event poll is the APM 1.2
   minimum and is not lowered.
7. **Soft-off.** Unchanged: call 73's orderly path, then 5307h CX=0003h
   from the APM worker.
8. **ACPI replaces APM cleanly.** A later ACPI reservation while APM is
   active returns EAGAIN and asks APM to yield: the APM worker disconnects
   (5304h) and releases the reservation, then ACPI reserves (ACPI's reserve
   waits up to 3 s). A disconnect that fails leaves APM's reservation
   uncertain and ACPI stays refused, the mirror of the ACPI rule.

### Superseded statements and open points (fx-18)

- "APM is additionally excluded by any RSDP" (section "One power-source
  interface"), "installs ... only when the loader found no RSDP" (section
  "APM suspend-service owner") and `peripheral-driver-coverage.md`
  ("Any ACPI RSDP excludes APM") are replaced by item 1 above. Partial or
  uncertain ACPI ownership still never falls back to APM.
- Lead decision 3 of `peripheral-driver-coverage.md` groups "a critical
  suspend or low-battery event" for the flush/quiesce/acknowledge policy.
  fx-18 keeps the full policy for Critical Suspend only; Battery Low gets
  the bounded flush and a notification, because APM 1.2 4.3.6 defines it
  as a warning and acknowledging it with Set Power State Suspend would
  suspend a running machine with about ten minutes of charge left, while
  the stop path is terminal for the boot. The lead confirms or reverses
  this at merge.
- Evidence: `tests/host/apm_t23_test.c` (production provider, arbiter and
  window against the T23-shaped BIOS: the trial fault reproduced without
  the window, connection with it, two battery units with an empty bay,
  status change, battery low, rejection, the 60 s cost record, soft-off,
  ACPI handoff, OS-owned exclusion), `tests/host/apm_test.c` (unit probe,
  BL fallback, EC-busy skip, rejection retry, handoff), `tests/host/v86_test.c`
  `test_apm_t23_window` (the trial's `IN AL,DX` at 1004h through the real
  BIOS VM monitor), `tests/host/acpi/events_test.c` `t23-legacy` (EC hold,
  FADT blocks).

  Lead confirmation 2026-10-23 (fx-18 merge): Battery Low flushes storage and
  notifies without suspending; only Critical Suspend keeps the f1-121 policy.

## The APM BIOS returns with RETF 2 (fx-25, 2026-10-23)

T23 trial of preview f441c5bd (private serial and `LOGS/BOOT.LOG`): the
fx-18 window admitted the BIOS's PM1_CNT read (`[apm] io port=1004 width=1
write=0 fn=5300 kind=pm1_cnt`), and the installation check **completed**:
the registers saved after the call are `eax=00000102 ebx=0000504d
ecx=00000003 flags=0202` (APM 1.2, "PM", 16- and 32-bit interfaces, CF
clear). Yet the call ended with `error=-110 vector=13 cs=1000 ip=0001
elapsed=87 deadline_ms=87` and `state=4`, which quarantined the whole BIOS VM
again.

Cause: the BIOS VM starts every call with CS:IP = 1000:0000 (the sentinel,
a `HLT` byte at BIOSVM_SCRATCH) pushed as the return address, and it
recognised the end of a call only when the monitor emulated an `IRET` that
popped exactly that frame. An `IRET` traps in V86 mode at IOPL 0, but a far
return does not: RETF is not IOPL-sensitive and runs natively (Intel SDM
Vol. 3B, chapter 20, "Virtual-8086 Mode": only CLI, STI, PUSHF, POPF, INT n
and IRET are IOPL-sensitive; HLT is privileged and raises #GP). BIOS
interrupt handlers that must return a result in CF commonly end with
`RETF 2`, which discards the caller's saved FLAGS and keeps the live ones.
SeaBIOS (QEMU) returns with IRET, so every earlier test and QEMU run took
the IRET path. On the T23 the handler's far return landed on 1000:0000, the
CPU executed the sentinel `HLT`, the monitor treated it as a guest waiting
for an interrupt (`V86_HALTED`, IP now 0001), and nothing woke it until the
deadline. The reported vector 13 was the HLT's #GP, not a fault.

Required behaviour:

1. **Sentinel by any far return.** A `HLT` executed at the sentinel CS:IP
   with SS = sentinel SS and SP = the sentinel SP (`RETF 2`, or `IRET`
   emulated elsewhere) or the sentinel SP − 2 (`RETF` that left the saved
   FLAGS on the stack) completes the call (`V86_DONE`). The result flags are
   the live flags, which is what `RETF 2` returns. A `HLT` at the sentinel
   with any other stack still halts; the failure record names it.
2. **Exact failure records.** Every failed BIOS VM call logs one
   `[biosvm] step=failure` record: `reason` (`port_denied`, `halted`,
   `halted_at_sentinel`, `timeout`, `page_fault`, `emulation`, `cpu_fault`,
   `error`), the
   CS:IP and SS:SP at the end, the vector for a CPU fault, the denied port
   with width and direction, `elapsed_ms`, the deadline actually used and
   the caller's budget (`budget_ms`, the difference being queue time).
   `biosvm_last_failure` returns the same facts, and the APM record names
   the failing function with them (`[apm] call fn=… error=… reason=… cs:ip=…
   port=… elapsed_ms=… budget_ms=…`).
3. Firmware that never returns, halts outside the sentinel or touches a
   denied port still aborts and quarantines the VM as before; only a
   completed call is no longer mistaken for a hang.

Host evidence: `tests/host/v86_test.c` `test_apm_t23_retf` (the T23 handler
shape: PM1_CNT read, then `RETF 2` with the 5300h results: completes, flags
from the handler, no quarantine; `RETF` without discarding also completes;
a HLT elsewhere times out with `reason=halted` and the CS:IP) and
`tests/host/apm_t23_test.c` (the failure detail in the APM record).

## Power policy above the providers (G11, 2026-10-24)

`docs/design/power-policy.md` adds call 73 STANDBY (5), POLICY (6) and
EVENTS (7) and QUERY's CAN_STANDBY (16). The APM events of this section are
now also counted for the desktop (sleep requests, battery low, critical,
resumes, status changes); the kernel's answers to them are unchanged:
standby and suspend requests are still rejected (5307h CX=0005h) because no
standby is qualified. Standby needs a provider sleep capability and a resume
path for every native DMA driver; `power_devices_resume_ready` reports none.

## ACPI S5 register fallback (fx-acpioff, 2026-10-26)

T23 trial of image 5bb73dba: Shut Down ended with `[power] no qualified
soft-off provider=apm; devices stopped, safe to turn off` and the desktop
showed "Power-off returned error 95" (EOPNOTSUPP); the owner switched the
machine off by hand. APM was not qualified because the BIOS VM quarantined
at boot (INT 15h AX=5301 wrote port 0EDh, which the BIOS VM denied; fixed
separately in wt/fx-biosvm). The machine has ACPI tables (`[power] platform
owner=installed services=quiesce_dma,resume acpi_tables=1`) which the OS
leaves to the firmware by lead decision (passive-cooling zones), so neither
provider could turn it off.

### Sources

- ACPI 1.0b (1999): 4.7.2.5 "Legacy/ACPI Select and the SCI Interrupt"
  (SMI_CMD, ACPI_ENABLE, SCI_EN), 4.7.3.1.1 "PM1 Status Registers"
  (WAK_STS bit 15), 4.7.3.2.1 "PM1 Control Registers" (SCI_EN bit 0,
  SLP_TYPx bits 10-12, SLP_EN bit 13 write-only: "Setting this bit causes
  the system to sequence into the sleeping state associated with the
  SLP_TYPx fields"), 5.2.5 "Fixed ACPI Description Table (FACP)", 7.3.1
  `_PTS` and 7.3.4 `\_S5`. ACPI 2.0 (2000): the same material at 4.7.2.5,
  4.7.3.1.1, 4.7.3.2.1, 5.2.8 (FADT, with the X_ generic address blocks),
  5.2.11.2 (SSDT: definition blocks loaded after the DSDT add objects to the
  namespace), 7.3.2 `_PTS`, 7.3.3 `_GTS`, 7.3.9 `\_S5`. ACPI 6.4 (HTML at
  uefi.org/htmlspecs, which refuses automated fetches: section numbers from
  its table of contents): 4.8.2.5, 4.8.3.1.1, 4.8.3.2.1, 5.2.9, 7.4.1
  `_PTS`, 7.4.2.6 `\_S5` ("OSPM must write the PM1a_CNT.SLP_TYP register
  before the PM1b_CNT.SLP_TYP register"), 16.1 (the `\_Sx` package: "the
  first is the SLP_TYPa value and the second is the SLP_TYPb value").
  `_GTS` was deprecated in ACPI 5.0 and ACPICA removed its evaluation.
- FADT byte offsets (ACPI 2.0 5.2.8 as Linux encodes it),
  [`include/acpi/actbl.h`](https://raw.githubusercontent.com/torvalds/linux/master/include/acpi/actbl.h)
  `struct acpi_table_fadt`: SCI_INT 46, SMI_CMD 48, ACPI_ENABLE 52,
  ACPI_DISABLE 53, PM1a_EVT_BLK 56, PM1b_EVT_BLK 60, PM1a_CNT_BLK 64,
  PM1b_CNT_BLK 68, GPE0_BLK 80, GPE1_BLK 84, PM1_EVT_LEN 88, PM1_CNT_LEN 89,
  GPE0_BLK_LEN 92, GPE1_BLK_LEN 93, flags 112 (HW_REDUCED bit 20), X_DSDT
  140, X_PM1a_EVT_BLK 148, X_PM1b_EVT_BLK 160, X_PM1a_CNT_BLK 172,
  X_PM1b_CNT_BLK 184, X_GPE0_BLK 220, X_GPE1_BLK 232.
- Register bits,
  [`drivers/acpi/acpica/aclocal.h`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/acpi/acpica/aclocal.h):
  SCI_ENABLE 0x0001, SLEEP_TYPE 0x1C00, SLEEP_ENABLE 0x2000,
  ALL_FIXED_STATUS = TMR 0x0001 | BM 0x0010 | GBL 0x0020 | PWRBTN 0x0100 |
  SLPBTN 0x0200 | RTC 0x0400 | PCIEXP_WAKE 0x4000 | WAK 0x8000 = 0xC731.
- Sleep sequence,
  [`drivers/acpi/acpica/hwsleep.c`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/acpi/acpica/hwsleep.c)
  `acpi_hw_legacy_sleep`: clear WAKE_STATUS, disable all GPEs, clear the
  ACPI status registers, read PM1a control, clear SLP_TYP and SLP_EN, copy
  the value to PM1b, insert the two sleep types, write #1 (SLP_TYP only,
  "to work around poorly implemented hardware"), OR in SLP_EN, write #2,
  and for states above S3 "Wait ten seconds, then try again. This is to get
  S4/S5 to work on all machines". `_GTS` is not called there.
  [`hwxfsleep.c`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/acpi/acpica/hwxfsleep.c)
  `acpi_enter_sleep_state_prep` evaluates `_PTS` (NOT_FOUND ignored) and
  `_SST`; `acpi_enter_sleep_state` "MUST BE CALLED WITH INTERRUPTS
  DISABLED" and refuses sleep types above 7.
  [`hwxface.c`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/acpi/acpica/hwxface.c)
  `acpi_get_sleep_type_data`: one element gives SLP_TYPa in byte 0 and
  SLP_TYPb in byte 1; two or more integer elements give SLP_TYPa and
  SLP_TYPb ("existing practice by many BIOS vendors is to return a package
  with 2 or more integer elements").
- ACPI mode,
  [`hwacpi.c`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/acpi/acpica/hwacpi.c):
  `acpi_hw_set_mode` writes ACPI_ENABLE to SMI_CMD (AE_NO_HARDWARE_RESPONSE
  when SMI_CMD is zero, AE_OK without a write when both enable values are
  zero); `acpi_hw_get_mode` reads SCI_EN and reports ACPI mode when SMI_CMD
  is zero or the platform is hardware-reduced; `acpi_enable` polls the mode
  for 3 s in 1 ms steps.
- Linux power-off and provider precedence:
  [`drivers/acpi/sleep.c`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/acpi/sleep.c)
  registers `acpi_power_off_prepare` (`acpi_sleep_prepare(S5)`,
  `acpi_disable_all_gpes`) and `acpi_power_off` (`local_irq_disable`, then
  `acpi_enter_sleep_state(S5)`) when S5 is supported;
  [`arch/x86/kernel/apm_32.c`](https://raw.githubusercontent.com/torvalds/linux/master/arch/x86/kernel/apm_32.c)
  refuses to load when ACPI is active ("overridden by ACPI") and otherwise
  installs `apm_power_off` (Set Power State Off). Linux therefore prefers
  ACPI and never runs both.
- Windows 98 (Resource Kit chapter 30, owner's media `build/rskt/wrkc30_4.htm`):
  "During Windows 98 Setup, ACPI is installed only on systems that are
  listed on the retail compact disc as good ACPI systems"; `ACPIOption` 0
  (good list only), 1 (any ACPI BIOS), 2 (never); otherwise the machine
  runs under APM, where the BIOS controls power management. Windows uses
  one of the two, never both; nothing in Windows corresponds to "ACPI
  tables present, left to the firmware, APM broken".
- QEMU [`hw/acpi/core.c`](https://raw.githubusercontent.com/qemu/qemu/master/hw/acpi/core.c)
  `acpi_pm_cnt_write`: SLP_EN with the S5 SLP_TYP requests a guest
  shutdown without testing SCI_EN; PIIX4 answers ACPI_ENABLE on port B2h
  by setting SCI_EN. iPXE
  [`acpipwr.c`](https://raw.githubusercontent.com/ipxe/ipxe/master/src/arch/x86/interface/pcbios/acpipwr.c)
  extracts `\_S5` "from DSDT or any SSDT" and writes SLP_TYP|SLP_EN to
  PM1a and PM1b without any AML. osdev.org "Shutdown": hobby operating
  systems take the same path and note that `_PTS` is skipped; on some
  hardware the shutdown then fails or freezes half-way.

### Provider order (binding)

1. ACPI owned by the OS (`acpi/events.c`: `_PTS(5)`, evaluated `\_S5`,
   wake status and GPEs handled by ACPICA) when `fw_power_takeover`
   succeeded: Windows 98 in ACPI mode and Linux both prefer it.
2. APM 1.2 Set Power State Off (`core/apm_platform.c`) when APM is
   connected and admitted (no RSDP, or firmware-owned ACPI): Windows 98
   under APM and the Linux apm driver.
3. The ACPI S5 register fallback (`core/power_acpi_s5.c`), consulted only
   when neither provider is qualified for Off (`power_source_can_off`
   false: no reservation, a quarantined or unconnected provider, ACPI
   without an evaluated `\_S5`) or after the active provider's Off
   returned. A machine whose APM Off works today never sees it before APM:
   the only change there is a second attempt after a returned APM error.

`CIUKI_POWER_CAN_OFF` is the OR of the active provider's qualification and
the fallback's. `REBOOT` never uses the fallback.

### The fallback

Review round 1 (2026-10-26):

- [ACPI 1.0b §§4.7, 4.7.2.5, 5.2.5](https://stuff.mit.edu/afs/sipb/contrib/doc/specs/protocol/acpi/acpi10b.pdf)
  defines A-or-B control reads (except SLP_TYP) and ACPI_DISABLE hand-back.
  Save incoming mode and PM1/GPE enable masks before ACPI_ENABLE. Require
  ACPI_DISABLE before requesting ownership. If S5 returns, mask events,
  restore non-sleep control bits, issue ACPI_DISABLE after any enable
  attempt (including timeout), and poll for at most 3000 ms. Restore incoming
  masks only after confirmed hand-back. If incoming mode was ACPI, restore
  masks without disabling it. Failed hand-back retains an explicit
  `ownership_uncertain` state, masks events, refuses further attempts and
  reports EIO. Status bits already cleared cannot be reconstructed.
- [ACPI 2.0c §§5.2.3.1, 5.2.8](https://uefi.org/sites/default/files/resources/ACPI_2_Errata_C.pdf)
  defines independent GAS blocks. Distinguish absent, valid and unsupported
  registers. A nonzero extended address takes precedence. Admit only complete
  SystemIO extents with zero bit offset, matching block width and unspecified
  or compatible access size: word accesses for 2-byte PM1 control / 4-byte
  events, byte accesses for even GPE blocks up to 32 bytes. Refuse unsupported
  present blocks and out-of-range SMI_CMD, rather than silently omitting them.
- Provider order and the registry guard remain binding. When the fallback
  refuses with ENOTSUP, retain the active provider's original error on both
  orderly and forced paths. Insert SLP_TYPa/b separately into the shared
  non-sleep bits read from A OR B.

- Qualification (once per boot, read-only, cache-only afterwards; skipped
  on safe and hardware-check boots and when the power class is skipped):
  `core/power.c acpi_soft_off_parse` through the ACPI backend's firmware
  windows (`acpi_firmware_table_map`: BIOS window or E820 ACPI/NVS,
  reserved pages, every table at most 256 KiB, at most 96 windows): RSDP,
  RSDT (or XSDT), FADT (116 bytes or more, not hardware-reduced,
  PM1a_CNT_BLK present, PM1_CNT_LEN exactly 2), the DSDT, then every SSDT
  the root table names. `\_S5` is accepted only as `Name(_S5, Package)`
  at the root or inside `Scope(\)`, with the first two elements ZeroOp,
  OneOp or Byte/Word/DWord constants of at most 7 (two- and four-element
  packages); the walker refuses discovery on any term it cannot size.
  When the walker finds no `\_S5`, the inventory's evaluated value
  (`acpi/events.c fw_s5_hint_capture`: `AcpiGetSleepTypeData(S5)` right
  after the load, in every inventory mode) is used once the inventory
  decided ownership; until then the fallback is pending. Everything is
  logged once: `[power] acpi s5 fallback available source=dsdt|ssdt|acpica
  ...` with every register block, or `... unavailable step=<why>`.
- Entry: only `power_sequence` after the STOPPED latch, or `power_force`
  after the proved fence and the emergency latch, both after the active
  provider's attempt. No write when another registry owner holds a PM1
  control port range in state claimed, active, quiescing or quarantined
  (`[power] acpi s5 fallback refused: PM1 control ports held by <owner>`):
  the quarantine rule of the providers applies to the fallback as well.
- Sequence (interrupts disabled from the mode check to the last wait, as
  ACPICA and Linux require; nothing needs service after the fence):
  SCI_EN from A OR B set, or SMI_CMD zero, is ACPI mode; otherwise ACPI_ENABLE
  is written to SMI_CMD once if ACPI_DISABLE is also available, and SCI_EN
  polled for 3000 ms in 1 ms steps; a platform that does not answer, or has
  no ACPI_ENABLE or ACPI_DISABLE value, is written
  in legacy mode anyway (logged `mode=legacy_*`) because the alternative
  is the power button. In ACPI mode only, the fixed status bits (0xC731)
  are cleared in PM1a/PM1b_STS and every admitted GPE block (even length,
  at most 32 bytes) has its enables zeroed and its status cleared, so no
  pending wake event turns the machine back on. Then A OR B's non-sleep bits
  with SLP_TYPa (PM1b takes the same bits with SLP_TYPb), PM1a before PM1b,
  then the same with SLP_EN; a 2 s wait, ACPICA's one SLP_EN rewrite, a
  1 s wait, bounded ownership/mask rollback as above, interrupts restored,
  `-EIO` ("machine still running"). No AML method runs.
- Risk accepted: `_PTS(5)` and `_GTS` are not evaluated. The ACPI
  specification requires `_PTS` before any sleep state; some firmware
  needs it (an EC or GPIO step) and may stay on or freeze. The fallback
  is reached only where the alternative is the owner's power button, and
  the ACPICA-owned provider, which runs `_PTS`, stays first wherever it
  exists. A failure is reported with the register values in the log and
  the desktop's safe-to-turn-off ending.
- Desktop: ENOTSUP after STOPPED (no method on this computer) is a normal
  ending, "It is now safe to turn off your computer" without an error code;
  a method that left the machine on (EIO) still names its error.

Host tests: `tests/host/power_test.c` (parser: SSDT packages, two- and
four-element packages, BytePrefix and Zero/One, hardware-reduced, event
blocks, truncated and bad-checksum SSDTs), `tests/host/power_s5_test.c`
(the sequence against a scripted port space: SCI_EN already set, SMI_CMD
zero, no enable value, enable timeout, PM1b, GPE bounds, registry owner,
pending/hint states), `tests/host/power_runtime_test.c` (provider order,
CAN_OFF, latch-only entry, forced path), the desktop shutdown sequence
test (no error code on ENOTSUP). QEMU: the i440fx FADT has SMI_CMD B2h /
ACPI_ENABLE F1h and `\_S5` = Package(4){0,0,0,0} at PM1a_CNT 604h; with the
ACPI provider unqualified the fallback's SLP_EN write ends the guest.

## SeaBIOS tables in E820 reserved RAM (sec-wire, 2026-10-27)

QEMU run of the canonical image ae977fbe (SeaBIOS 1.17, i440fx, 512 MiB;
lead's private serial capture): `[acpi] inventory status=4105 ... tables=1`
(AE_BAD_ADDRESS), `[apm] window ranges=2 source=none pm1_cnt=0000`, then at
power-off `[power] acpi s5 fallback unavailable step=rsdt` and SeaBIOS's
APM Set Power State Off (`INT 15h AX=5307h CX=3`) writing `2000h` to port
`604h`, refused by the BIOS VM (`reason=port_denied`, APM family
quarantined). The RSDP was found and checksummed (F segment); the RSDT was
refused by the firmware-table window, which admitted only the BIOS/EBDA
areas and E820 types 3/4.

Research:

- ACPI 1.0b 5.2.5 (RSDP search: first KiB of the EBDA, E0000h-FFFFFh, the
  20-byte checksum; 2.0 adds the 36-byte extended checksum): the loader's
  scan (`src/boot/ciukldr/platform.inc rsdp_scan`) already follows it.
- SeaBIOS [`src/fw/romfile_loader.c`](https://raw.githubusercontent.com/coreboot/seabios/master/src/fw/romfile_loader.c)
  allocates every table-loader file in `ZoneHigh` or `ZoneFSeg`; QEMU
  `hw/i386/acpi-build.c` allocates only the RSDP in the F segment.
  [`src/malloc.c`](https://raw.githubusercontent.com/coreboot/seabios/master/src/malloc.c)
  `malloc_preinit` carves `ZoneHigh` from the top of the highest RAM range
  below 4 GiB and adds it as `E820_RESERVED`; `malloc_prepboot` gives the
  unused part back as RAM, so the reserved tail starts where a usable range
  ends. [`src/config.h`](https://raw.githubusercontent.com/coreboot/seabios/master/src/config.h):
  `BUILD_MAX_HIGHTABLE` is 16 MiB.
- SeaBIOS [`src/apm.c`](https://raw.githubusercontent.com/coreboot/seabios/master/src/apm.c)
  `apm_shutdown` writes `outw(0x2000, acpi_pm1a_cnt)` (SLP_TYP 0, SLP_EN),
  the PM1a_CNT that [`src/fw/biostables.c`](https://raw.githubusercontent.com/coreboot/seabios/master/src/fw/biostables.c)
  `find_acpi_features` reads from the FADT; QEMU `hw/acpi/core.c`
  `acpi_pm1_cnt_write` powers off on SLP_EN with SLP_TYP 0. Windows 98
  under APM lets the BIOS perform this write itself (Resource Kit chapter
  30, "the BIOS controls system power management"); the fx-18 window is
  CiukiOS's bounded equivalent.
- Linux maps ACPI tables wherever the root table points
  (`drivers/acpi/osl.c`), without an E820 type rule.

Decisions:

1. **Power windows admit the firmware RAM tail.** `acpi_firmware_table_map`
   (the S5 fallback's and the new FADT reader's window, `acpi/platform.c`)
   uses `acpi_firmware_extent` (`core/power.c`) with the reserved tail: an
   E820 type 2 range of at most 16 MiB, ending at or below 4 GiB, that
   starts exactly where a type 1 range ends. Device windows (I/O APIC,
   LAPIC, BIOS flash, PCI holes), oversize, non-adjacent and straddling
   ranges stay refused; pages must still be PMM-reserved. Types 3/4 and the
   BIOS/EBDA areas are unchanged (T23 trial 6c3b7800:
   `tables=8`, `source=fadt+chipset pm1_cnt=1004`, S5 fallback available).
2. **The ACPICA inventory keeps the narrower rule.** Admitting the tail
   there would let QEMU load its DSDT and attempt `fw_power_takeover`,
   i.e. OS-owned ACPI with SCI on QEMU, diverging from the T23 that the
   `qemu-t23` acceptance twin models (firmware-owned) and changing every
   QEMU suite at once. Whether QEMU should load its tables in the inventory
   is left to a lead decision.
3. **APM window FADT source.** `install_window` (`core/apm_platform.c`)
   uses the inventory's blocks when they exist (T23 unchanged) and
   otherwise `power_firmware_pm_blocks` (`core/power_acpi_s5.c`): the same
   RSDP/RSDT/XSDT/FACP checks as the S5 parse, the fixed-hardware blocks of
   ACPI 2.0c 5.2.8 (a present SystemIO X_ block of matching width
   supersedes the legacy field; an unsupported block is left out), its own
   window table, nothing read without an RSDP, a failure logged as
   `[power] firmware fadt blocks unavailable step=...`. The fx-18 rule is
   unchanged: PM1_CNT writes with SLP_EN only under 5307h, never SCI_EN,
   the PM timer read-only. Expected QEMU record:
   `[apm] window ranges=6 source=fadt pm1_cnt=0604 chipset=0000`, and
   power-off by APM 5307h; should APM fail, the S5 fallback is now
   available (`source=dsdt pm1a_cnt=0604 typ=0/0`).

Host evidence: `tests/host/power_test.c` `test_seabios` (QEMU-shaped tables
behind the exact QEMU E820 map: the old rule fails at `rsdt` as the run
did; the power rule parses S5 and the blocks; the window admits 604h for
5307h only; bounds of the tail rule), `tests/host/power_s5_test.c`
`test_firmware_pm_blocks`, `tests/host/apm_t23_test.c` case 7.

## Amendment fx-powerdisp (2026-11-17): SMI_EN write-back during APM calls

The fx-18 window (rule 2 above) kept the PMBASE block outside the FADT
blocks read only. On every trial since fx-18 the trial laptop's APM BIOS
wrote SMI_EN's low byte during Connect (5301h: port 1030h, value 23h, the
enables already set); the write was denied, the call faulted, the BIOS VM
was quarantined and APM never connected, so no battery or AC data reached
the tray or the Power Meter. The host fixture's Connect touched no port, so
the gap was never exercised. SMI_EN (PMBASE+30h, 4 bytes) now admits a
write that sets no enable which was not already set when the window was
built (after the f1-94 mitigation, so LEGACY_USB_EN stays cleared; BIOS_RLS
never) and clears neither GBL_SMI_EN nor APMC_EN; the rest of the block
stays read only. The window record adds `smi_en=` and `smi_en_allowed=`.
Details and sources: `docs/design/power-display.md`; evidence:
`tests/host/apm_t23_test.c` (the fixture's Connect now performs the write;
the old rule fails the connection checks).

## Amendment fx-apm2 (2026-11-18): the software SMI runs in the BIOS's context

With the SMI_EN write-back admitted, the trial laptop's Connect (5301h)
reached the next step and failed there: it wrote APM_CNT (B2h), then spun
at f000:677b on `JP $` (bytes `7a fe`, FLAGS 0046h: PF set) until the 2 s
deadline, and the APM family was quarantined. The loop waits for the SMI
handler to clear PF in the **saved state of the context that executed the
OUT**: the handler reads the request from, and writes the result into, the
SMRAM state save (Intel SDM vol. 3C, "System Management Mode", SMRAM state
save map; coreboot `southbridge/intel/common/smihandler.c`
`smi_apmc_find_state_save`: synchronous I/O write to APM_CNT with AL = the
command, result stored into the saved RAX). The BIOS VM trapped that OUT
and repeated it with `outb` in ring 0, so the SMI saved the monitor's
registers, the result went into the kernel, and the BIOS never saw it.

Rule (amends item 2 of the fx-18 window): during an APM call, and only
then, the software-SMI command bytes (APM_CNT B2h, and the FADT SMI_CMD
when it differs and is not adjacent to a granted byte) are admitted in the
TSS I/O permission bitmap, so the BIOS's own OUT reaches the chipset and
the SMI saves and resumes the V86 context, as on bare metal, under DOS with
EMM386 and in Linux's protected-mode APM calls (`arch/x86/kernel/apm_32.c`).
APM_STS (B3h) stays trapped and emulated (a data register), and any word or
dword access to the command port still traps (its neighbour is not
granted) and is refused by the width rule. A byte write to a command port
that still reaches the monitor is refused (`reason=apmc_monitor`), never
replayed from ring 0. Records: `[apm] native count=… port0=… port1=…
reason=smi_caller_context` when the window is installed; on a failed APM
call `[biosvm] step=fault_window` (48 code bytes around CS:IP) and
`[apm] trace …` (the last eight trapped accesses with values and repeat
counts, then the guest FLAGS and EAX). The 2 s deadline and the family
quarantine remain the safety net. Details: `docs/validation/fx-apm2.md`.
