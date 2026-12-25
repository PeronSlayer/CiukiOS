# fx-hangdiag: hang evidence, lockup detectors and the TCO reset of last resort

Written 2026-11-21 (directive `docs/directives/fx-hangdiag.md`). Host-tested only:
no QEMU run, no image, nothing tried on the trial machine yet.

## Problem

On upd12j (identity dc333585, boot 40) Quake III ran at 3-8 fps and the whole
machine froze. The trial machine's netlog stream of that boot simply stops at
uptime 1224.8 s (the last record is a storage barrier at 1224807 ms, the
receiver closed with `missing=0`): no panic, no `[sched] watchdog`, no GPU
record. Two classes of hang leave exactly this trace with the kernel before
this change:

- **interrupts off for good** (hard lockup): the PIT stops, so the scheduler
  stall watchdog (`core/sched_watchdog.c`, fx-sessionr2) never runs;
- **a soft lockup**: the PIT runs and the stall watchdog writes its records,
  but only into RAM queues. Its emergency path was deliberately memory-only
  (fx-sessionr3) and the TCP/IP core thread that empties the netlog queue is
  one of the starved tasks, so nothing reaches the collector either.

Neither case ends: without a hardware reset the owner powers the machine off
by hand and the RAM evidence is lost.

## Sources (primary)

Linux (torvalds/linux, read 2026-11-20/21):

- `kernel/watchdog.c` v6.12: `watchdog_thresh = 10`, `is_hardlockup()` (the
  hrtimer interrupt count did not move between two NMIs), soft lockup report
  text. <https://github.com/torvalds/linux/blob/v6.12/kernel/watchdog.c>
- `kernel/watchdog_perf.c` v6.12: the hard-lockup detector on a perf counter
  NMI. <https://github.com/torvalds/linux/blob/v6.12/kernel/watchdog_perf.c>
- `arch/i386/kernel/nmi.c` v2.6.18 and v2.6.19 (the last i386 trees with the
  P6 code in one place): `setup_p6_watchdog()` (EVNTSEL0 = INT|OS|USR|
  event 79h CPU_CLK_UNHALTED, PERFCTR0 = -(cpu_khz*1000/nmi_hz), LVTPC =
  APIC_DM_NMI, then EN), `check_nmi_watchdog()` (a counter that never fires
  is disabled; then `nmi_hz = 1`), the 31-bit write limit, `check_bit =
  1ULL<<39`, "P6 based Pentium M need to re-unmask the apic vector" in
  `nmi_watchdog_tick()`, `alert_counter` / `touch_nmi_watchdog()`.
  <https://github.com/torvalds/linux/blob/v2.6.19/arch/i386/kernel/nmi.c>
- `arch/i386/kernel/apic.c` v2.6.12: `detect_init_APIC()` ("Local APIC
  disabled by BIOS -- you can enable it with "lapic""; P6 re-enabled through
  IA32_APIC_BASE only with that option), `init_bsp_APIC()` (virtual wire:
  SPIV enable + focus disabled + spurious vector, LVT0 ExtINT, LVT1 NMI),
  `clear_local_APIC()`, `lapic_suspend()/lapic_resume()`.
  <https://github.com/torvalds/linux/blob/v2.6.12/arch/i386/kernel/apic.c>
- `arch/x86/kernel/nmi.c` and `arch/x86/include/asm/mach_traps.h` v6.12:
  `default_do_nmi()` order (CPU-specific first), port 61h reasons
  (`pci_serr_error`: "Dazed and confused, but trying to continue", clear and
  disable SERR; `io_check_error`: re-enable IOCK after about 2 s;
  `unknown_nmi_error`: "Uhhuh. NMI received for unknown reason").
- `drivers/watchdog/iTCO_wdt.c` v6.12: v1 register map, `update_no_reboot_bit_pci`
  (D31:F0 D4h bit 1, written then read back), `iTCO_wdt_start/stop/ping/
  set_timeout` (0.6 s ticks, "For TCO v1 the timer counts down twice before
  rebooting", 4..3Fh), probe order (NO_REBOOT check, `turn_SMI_watchdog_clear_off`
  clears SMI_EN.TCO_EN, clear TIMEOUT/SECOND_TO_STS/BOOT_STS, NO_REBOOT set
  again when the timer is not running), `watchdog_stop_on_reboot`.
  <https://github.com/torvalds/linux/blob/v6.12/drivers/watchdog/iTCO_wdt.c>
- `drivers/mfd/lpc_ich.c` v6.12: ICH3-M (8086:248Ch) is iTCO version 1;
  TCOBASE = ACPIBASE (D31:F0 40h & FF80h) + 60h, SMI_EN = ACPIBASE + 30h; the
  other version-1 bridges (ICH, ICH0, ICH2, ICH2-M, C-ICH, ICH3-S, ICH4,
  ICH4-M, ICH5, 6300ESB). <https://github.com/torvalds/linux/blob/v6.12/drivers/mfd/lpc_ich.c>
- netconsole/netpoll: already the model of `netlog_panic_flush` (fx-ota).

Intel:

- 82801CAM ICH3-M datasheet 290716-001 (the copy cited by
  `docs/validation/f1-94-irqoff-blackout.md`,
  <https://edbatalha.info/compaq-n610c/Intel%2082801%20ICH3-M%2029071601.pdf>):
  5.13.1.1 "Detecting a System Lockup" (the TCO timer runs from reset and
  reboots after two timeouts), 5.13.2 (after a reboot the timer does not
  reboot again while SECOND_TO_STS stays set), 9.1.23 GEN_STA (NO_REBOOT,
  SPKR strap), 9.9.1-9.9.11 (TCO_RLD, TCO_TMR 2.4-38 s, TCO1_STS TIMEOUT and
  HUB NMI/SERR, TCO2_STS SECOND_TO_STS/BOOT_STS in the **resume well**,
  TCO1_CNT TCO_TMR_HLT/NMI2SMI_EN/NMI_NOW, TCO_WDSTATUS: R/W, resume well,
  "reset to the default of 00h based on RSMRST# (but not PCI reset)").
- Intel SDM vol. 3, chapter 10 (local APIC: IA32_APIC_BASE enable, SPIV,
  LVT, spurious vector bits 3:0 hardwired to 1 on P6, the spurious handler
  returns without EOI) and chapter 18 (P6 PerfEvtSel0/PerfCtr0, the EN bit
  of PerfEvtSel0 enables both counters, 40-bit counters loaded from 32 bits
  sign-extended).

Windows 98 Resource Kit (`build/rskt`):

- Windows 98 has no NMI or chipset watchdog. Hangs are the user's to end:
  CTRL+ALT+DEL opens Close Program / the task list (wrkappg_2.htm), "If the
  system does not respond, restart the computer by pressing CTRL+ALT+DEL. If
  this fails, turn off the computer" (wrkc05_8.htm). The next start learns
  only that the previous one did not end properly: the FAT dirty bit set by
  VFAT and cleared by an orderly exit runs ScanDisk (wrkc10_6.htm), and the
  Automatic Skip Driver agent blames devices that stopped a start
  (wrkc27_2.htm, wrkc27_3.htm). CiukiOS already has both (G14, bootstat).
  This change goes past Windows 98 the way Linux does: detection while the
  machine is stuck, evidence that leaves the machine, an automatic reset.

## What the trial machine has (and what is still unknown)

- CPU: Pentium III-M (P6, family 6), `GenuineIntel`: P6 PerfCtr0 and the
  Pentium-M LVTPC re-unmask rule apply.
- Chipset: ICH3-M 8086:248Ch, PMBASE 1000h, SMI_EN 0000402Bh (TCO_EN clear,
  read by f1-94 on the T23), so TCOBASE is 1060h and the BIOS SMI handler
  does not service the TCO timer.
- **Unknown: whether the BIOS leaves the local APIC enabled.** The kernel never
  logged CPUID.1:EDX[9] or IA32_APIC_BASE. The new boot records name it
  (`nmi watchdog off reason=apic_disabled_by_bios` or `... checking`).
- The kernel runs the 8259 PIC and the PIT only; it had no NMI handler (an NMI
  in kernel mode was `panic_frame(..., "kernel_exception")`, in user mode it
  killed the task).

## Decisions

1. **NMI path.** Vector 2 now goes to `hangdiag_nmi()` before anything else
   (`proc_trap_dispatch`), never to a fault path; Linux order: the counter
   first, then port 61h (SERR: clear and disable; IOCK: re-enable after
   about 2 s), then the TCO sources (NMI_NOW, HUBNMI/HUBSERR), else "Uhhuh.
   NMI received for unknown reason ..." and continue (first 8 logged). The
   handler takes no lock, never touches CF8h, and is not re-entered.
2. **Hard-lockup detector** = Linux's P6 perf NMI watchdog: PerfCtr0 counts
   CPU_CLK_UNHALTED, overflow -> LVTPC NMI, one per second of busy CPU
   (31-bit limit respected); a lockup is HD_HARD_THRESH_MS = 10 s of watchdog
   NMIs during which the PIT tick count did not move (Linux 10 s). A first
   3 s at a 1 ms period proves the counter fires (Linux `check_nmi_watchdog`);
   otherwise it is turned off (QEMU TCG ignores the MSRs: off, recorded).
   `hangdiag_touch()` excuses one period (Linux `touch_nmi_watchdog`).
3. **Local APIC use, conservative by default.** Without options the detector
   runs only when the firmware already runs the PIC through the local APIC
   (APIC enabled, SPIV enabled, LVT0 ExtINT unmasked): only LVTPC and the
   counter MSRs are written, the interrupt path is untouched. A BIOS-disabled
   or software-disabled APIC needs the BOOT.CFG token `lapic` (Linux's own
   option): IA32_APIC_BASE enabled, Linux `init_bsp_APIC` virtual wire, the
   spurious vector FFh with an IRET-only gate (`isr_apic_spurious`).
   `hangdiag=nonmi` turns the detector and the NMI self-test off.
4. **NMI self-test.** At start, TCO1_CNT NMI_NOW raises one NMI (290716-001
   9.9.8): `nmi selftest ... result=delivered` proves the vector-2 path on the
   machine itself, APIC or not; an undelivered NMI_NOW is cleared again.
5. **Soft lockup push (supersedes part of fx-sessionr3).** At the stall
   watchdog's emergency record (10 s) and at each still-stalled record, the
   stuck context is dumped and the netlog queue is sent by the panic path's
   polled transmit (`netlog_emergency_drain`: oldest first, consumed like
   `netlog_commit`, nothing older dropped, a refused frame stays queued, a
   producer interrupted inside the ring leaves it alone), and each dump line
   goes to a raw black-box sector by `blackbox_panic` (interrupts off, idle
   ATA channel only). Past a restart's point of no return
   (`power_watchdog_armed`) both stay off: RAM and serial only, as
   fx-sessionr3 requires. This is the directive's "push it through the
   network log path synchronously"; fx-sessionr3's rule (no device I/O from
   the timer interrupt) still holds for every other record. Lead decision
   requested.
6. **Dump content** (NMI and stall alike): EIP, CS, mode, EFLAGS, task, id,
   preempt holds, the open interrupt-off section (label, owner, site and its
   age: `crit_snapshot`), registers, CR2/CR3, the task's last system call
   (number, EBX operation, age, still inside: new `task.sys_last_*`), wait
   and dependency, lock-order levels, an EBP walk inside the task's kernel
   stack, the Savage engine's retained state, then — after the push — one
   live read of MM48C60/MM48C64 the way Linux savage reads them, pushed
   again (a hung bus that stalls that read has already let the rest out).
7. **TCO reset of last resort** = Linux iTCO_wdt v1 sequences on the ICH3-M:
   heartbeat 30 s (TMR 25 ticks, two countdowns), SMI_EN.TCO_EN cleared if
   set, old status cleared, NO_REBOOT cleared with read-back (a strapped
   NO_REBOOT refuses the TCO), kicked from the PIT tick once per second
   (v1 ping: clear TIMEOUT, write RLD). Kicks stop when the stall watchdog
   has seen waiters starved for HD_SOFT_RESET_MS = 30 s (record pushed), so a
   soft lockup resets after about 60 s and a hard lockup about 30 s after the
   last tick. Stopped (halt + NO_REBOOT) before `kernel_reboot`, before a
   soft-off, at the fatal screen (it waits for a key with interrupts off by
   design) and across sleep (re-armed on resume). Armed by default only on
   the ICH3-M (datasheet checked, values read on the trial machine); the
   other version-1 bridges are probed and recorded, armed with
   `hangdiag=tco`; `hangdiag=notco` disarms.
8. **Breadcrumb that survives the reset.** TCO_WDSTATUS (resume well, cleared
   only by RSMRST#) holds 10b + event (3 bits) + phase (3 bits): phases boot,
   startup, desktop, 3d (a Render3D call in the last 2 s; program in the
   record), dos (a full-screen DOS VM), sleep, shutdown, restart; events
   stall, lockup, gpu (a Savage engine fault), fatal. One port write per
   change; every change is also a `[hangdiag] phase=` record (black box).
9. **Next boot.** Before arming, the kernel reads TCO2_STS and WDSTATUS and
   the black-box replay: SECOND_TO_STS -> "hardware watchdog reset after
   <phase> (<program>), <event>"; a running phase without it -> "ended without
   an orderly shutdown during <phase>"; shutdown/restart -> orderly; no
   breadcrumb -> no record. The record goes to the boot log and netlog; call
   99 operation 15 (`CIUKI_RECOVERY_HANG`, `struct ciuki_hang_report`, 160
   bytes) returns it, and the desktop shows "Previous boot: <text>. The
   details are in the boot log." for a watchdog reset or an unclean end with
   an event.

## GPU hang containment audit (directive item 2)

| Wait | Bound | On expiry |
| --- | --- | --- |
| `owner.c wait_idle_budget` (2D idle/event) | poll count (`WAIT_POLLS`, `INITIAL_POLLS`, `RENDER3D_POLLS`) and time (`WAIT_US` 20 ms, window deadline) — the count also bounds a frozen clock | `reason` idle_timeout / event_timeout / dead_event_mmio / delay_failed, `fault()` -> quarantine, cursor quiesce, runtime record; 3D: `render3d_hang` + CR66 reset (fx-savagereset, fx-t29/t30) |
| `owner.c fifo_space` (BCI FIFO) | `wait_bound_polls`, `wait_bound_us`, window deadline | fifo_timeout / dead_mmio -> `fault()` |
| `owner.c savage2d_drm_wait` (Mesa ticket) | `RENDER3D_POLLS`, the ring's `RENDER3D_WAIT_US` (500 ms) deadline | render3d_poll_limit -> `render3d_hang` |
| `savage3d_mesa_wait` | through `savage2d_drm_wait` | as above, `mesa_release` |
| `ddx.c` cursor service | 65536 reads | `d->error` |
| `ddx.c savage_ddx_wait_vblank` / flip | upstream `VerticalRetraceWait`, 0x10000 reads per loop | returns |
| upstream DDX waits (xf86-video-savage 2.3.9 `savage_driver.c` WaitQueue/WaitIdle) | MAXLOOP = 0xFFFFFF status reads (about 8-16 s of spinning) | `ResetBCI2K` on the 2K path; elsewhere returns |
| `savage3d_owner.c` probe/client/revalidation waits | `SAVAGE3D_PROBE_*_US`, sleeps of 1 ms | recorded timeouts |

Every engine wait has a bound and a reason; a fault quarantines and the 3D
path resets the engine with the upstream sequence. Added: the fault also sets
the breadcrumb's `gpu` event (store + port write; the record follows from the
PIT tick), and the lockup dumps carry the engine state. Residual risk: an MMIO
read that never completes (a target that keeps retrying) stalls the CPU inside
one instruction; no software bound helps there, the TCO reset and the
breadcrumb do. The upstream DDX loops can spin for seconds with interrupts on:
the stall watchdog sees them (5 s) and, past 10 s, they are dumped and pushed.

## Records the trial machine must show

Every boot (ICH3-M):

```
[hangdiag] tco chip=ICH3-M qualified=1 tcobase=1060 tco1_sts=.... tco2_sts=.... tco1_cnt=.... wdstatus=.. gen_sts=........ smi_en=0000402b
[hangdiag] previous boot: <text> end=<0-3> phase=<p> event=<e> second_to=<0|1> boot_sts=<0|1> wdstatus=<xx> log_phase=<p> log_armed=<0|1>
[hangdiag] tco armed chip=ICH3-M tcobase=1060 heartbeat_s=30 tmr=25 reset_after_s=30 kick_ms=1000 soft_reset_ms=30000 smi_tco_cleared=0 firmware_running=<0|1>
[hangdiag] nmi selftest source=tco_nmi_now result=delivered
[hangdiag] nmi watchdog off reason=apic_disabled_by_bios          (or: checking ... / active ...)
[hangdiag] phase=startup detail=- event=none ms=...
[hangdiag] phase=desktop ... / phase=3d detail=quake3.e ... / phase=dos ...
```

A hard lockup (NMI detector active), then the reset about 30 s after the last tick:

```
[hangdiag] hard-lockup ms=10000 eip=c0123456 cs=0008 mode=kernel eflags=00000046 task=quake3.e id=440 holds=0 crit=irq_save crit_owner=savage3d_fence crit_site=c0155555 crit_ms=12 phase=3d detail=quake3.e episode=1
[hangdiag] regs eax=... ebx=... ecx=... edx=... esi=... edi=... ebp=... esp=... cr2=... cr3=...
[hangdiag] task id=440 sys_nr=74 sys_op=00000202 sys_inside=1 sys_age_ms=8100 waiting_on=00000000 depends_on=none order=00 state=1
[hangdiag] stack c0123456,c0111111,c0222222
[hangdiag] display driver=savage active=1 quarantined=0 cpu_safe=0 event_pending=1 tag=beef status=07e00012 raw=07e00012 event=0000beee reason=- fifo_used=18 drm=1/40/41 r3d_hang=0 timeouts=0
[hangdiag] display-live driver=savage status_reg=48c60 status=07e00012 fifo_used=18 event=0000beef idle=0 pushed=14
[hangdiag] hard-lockup still ms=20000 eip=c0123456 task=quake3.e episode=1
```

(values from the host simulation). A soft lockup:

```
[sched] watchdog stall-emergency task=... (unchanged fx-sessionr2 record)
[hangdiag] soft-lockup ms=10000 eip=... task=... (same dump lines)
[hangdiag] tco kicks withheld reason=sched-stall stall_ms=30000 reset_within_s=30 task=...
```

The next boot, and the desktop notification:

```
[hangdiag] previous boot: hardware watchdog reset after 3D (quake3.e), hard lockup (interrupts off) end=2 phase=3d event=lockup second_to=1 boot_sts=0 wdstatus=93 log_phase=3d log_armed=1
Previous boot: hardware watchdog reset after 3D (quake3.e), hard lockup (interrupts off). The details are in the boot log.
```

Without the NMI detector (APIC disabled by the BIOS and no `lapic`), a hard
lockup leaves no dump; the TCO still resets after about 30 s and the next
boot says "hardware watchdog reset after 3D (quake3.e)" (no event). Whether
that machine accepts `lapic` is the first thing to try there.

## Host evidence

`tests/host/hangdiag_test.c` (in `scripts/test/host_kernel_tests.sh`) runs the
module on a simulated T23: ICH3-M configuration space, PM/TCO ports with a
TCO timer that counts 0.6 s ticks, TIMEOUT, SECOND_TO_STS, NO_REBOOT, the
resume-well WDSTATUS and the "no second reboot" rule; P6 counter MSRs with
40-bit sign extension; a local APIC page; the real netlog queue with a
capturing polled transmit. Cases: the model; a stuck CPU (dump at 10-11 s,
16 frames pushed oldest first, 7 raw sectors, TCO reset 29-30 s after the
last tick, next boot's record and `ciuki_hang_report`); a stalled scheduler
(dump at 10 s, kicks withheld at 30 s, reset about 60 s into the stall, no
hard-lockup report); ten healthy minutes (no reset), a recovered 20 s stall,
a contained GPU fault; a dead counter (off after 3 s); BIOS-disabled APIC
with and without `lapic`; `hangdiag=nonmi`; NMI_NOW delivered and not; SERR
and unknown NMIs; sleep; orderly restart; fatal screen (no reset while it
waits); NO_REBOOT strap; ICH4-M disarmed unless `hangdiag=tco`; a non-ICH
bridge. `tests/host/netlog_test.c` adds the drain's own cases.

Not covered on the host: the real P6 counter and LVTPC delivery, the real
TCO reset, the IBM BIOS's handling of SECOND_TO_STS and WDSTATUS across
POST, the Savage owner's `hang_report` (registered through `hangdiag_display_reporter`) against the real engine.

## fx-hangdiag2: integration on the beta line and watchdog safety (2026-11-22)

Directive `docs/directives/fx-hangdiag2.md` (in git history). `wt/hangdiag` (863375fe7) merged
onto `wt/beta-img53L` (dc66d4e46) in `wt/hangdiag2`. Host-tested only; no
QEMU run, no image.

### Integration

- Conflicts: `src/kernel/core/render3d_transport.c` keeps fx-q3cpu's
  `t_entry` timing and puts the `hangdiag_note_3d()` stamp on the line
  before it, outside the timed section; `config/native-layout-classes.json`
  keeps both sides' `abi.h` fingerprints.
- Numbers: call 99 operation 15 (`CIUKI_RECOVERY_HANG`) was free on the
  integration tree, on `main` and on every recent branch, so it keeps 15.
  New here: operation 16 (`CIUKI_RECOVERY_HANG_PROVOKE`) and SYSTEM SETTING
  12 (`CIUKI_SYSTEM_SETTING_WATCHDOG`), the next free values on the
  integration tree and on every branch. `tests/host/abi_layout_test.c` has
  rows for each; `scripts/gen_api_reference.py` was re-run.
- The security census (`tests/host/security/policy_census.py`) derives every
  `op == CIUKI_RECOVERY_*` from `syscalls_recovery.c`. Operation 15 had no
  mapping, so the census failed on the merged tree. Operations 15 and 16
  and setting 12 are now mapped, with checks in `devices_test.c` and
  `system_services_test.c`. The census also caught the harness's
  "unassigned selector" probe of call 99, which used 15. 15 is served now,
  so the probe uses 17, the first unassigned operation, as earlier lanes
  did when 13 became `UPDATE`.
- Hook points re-read against the integration side's changes since the
  merge base 2a2d31d16: the scheduler and stall watchdog (unchanged), the
  storage writer and the fx-q3stab VFS slot change (no hangdiag hook, no
  interrupt-off path added), netlog (unchanged except hangdiag's drain),
  recovery records (operation 14 `SCAN_PROGRESS` added before 15, no
  overlap), display and 3D (fx-q3cpu submit timing; the Savage owner's
  register window, see decision 16), power (fx-sshfix `power_system.c`
  sleeps go through `power_sleep_now`, the same standby and hibernate
  paths), and `struct task` (no assembly or static offsets into it).

### Watchdog safety audit (directive item 2)

The hard-lockup NMI needs 10 s of busy CPU with interrupts off. The TCO kicks
stop only after 30 s without a context switch while ready tasks starve.

| Operation | What runs | Longest interrupts-off / no-switch stretch | Result |
| --- | --- | --- | --- |
| Boot-time resize (about 80 s, C: to 59 GB) | `storage_init` → `storage_add_disks` → `storage_resize_boot` (init.c:275), before `hangdiag_start` (init.c:352) | nothing is armed yet; every ATA request sleeps (`ata.c` `kwait`, `task_sleep_ms`) | safe; the host test checks the order in the sources |
| Online resize (DISKPART, Disk Management) | `fatresize` through the GNU parted shim on the raw device | one context switch per ATA request | safe |
| ScanDisk, 59 GB FAT32 | `scandisk_run`; `fs_service()` every 64 to 1024 clusters (scandisk.c) plus ATA waits | below 1 s | safe |
| DOS image verify | background task, `kpreempt_point()` per chunk, `task_sleep_ms` pauses (dosvm_image.c:371, :433) | one chunk | safe |
| Quake III 3D jobs | display worker runs the job; the game thread waits on `kwait` (2 s deadline); no `irq_save` anywhere in `drivers/video/s3savage` | engine waits bounded by 20 ms / 500 ms | safe |
| Firmware SMIs | 2.1 ms each, 4 to 8 per second (f1-94); the PIT tick resumes after each one | a single SMI would have to last 10 s | safe |
| Every interrupt-off section recorded on the trial machine | `irqoff_max_us` 4230 (f1-94); longest no-switch stretch recorded 160 ms | 2000x below 10 s | safe |
| DOS and DPMI guests | physical IOPL 0 always (v86.c:302, dpmi_dispatch.c) | cannot hold interrupts | safe |
| SpeedStep (TSC calibrated at 733 MHz, CPU at 1.13 GHz) | counter period 0.65 s, threshold still 10 NMIs | report after 6.4 s at the earliest | safe |
| Panic path before the fatal screen | records and polled flushes, interrupts off | NMI detector stopped at panic entry (decision 12) | safe |
| Soft-lockup dump in the PIT interrupt | polled transmit and raw sectors | excused (decision 14) | safe |

Planned ends:

| Path | Before | After |
| --- | --- | --- |
| Every restart: call 73, the fatal screen's restart, the update apply, probes, the restart watchdog | `kernel_reboot` → `hangdiag_stop("reboot")` | unchanged |
| `kernel_reboot_pci_only` | stopped before the write, never re-armed when it returned | re-armed when it returns (decision 11) |
| Orderly power off and restart (call 73) | breadcrumb at the point of no return; TCO kept armed through the remaining stages, stopped only at the soft-off or the reset | both detectors stop at the point of no return (decision 10) |
| "Safe to turn off" ends (no provider; device stop failed after the point of no return) | TCO still armed | stopped (decision 10) |
| Forced power off | TCO armed through the forced soft-off | stopped before it; also at "no soft-off provider" (decision 10) |
| Forced power off refused (devices not quiescent) | armed | armed: the machine runs on |
| Fatal screen | stopped | unchanged |
| Standby (APM, ACPI S3), APM critical suspend, ACPI hibernate (S4), `SHUTDOWN /H /F` and `/STANDBY /F` | `power_devices_suspend` → `hangdiag_suspend`; resume → `hangdiag_resume` | unchanged, re-checked |

### Decisions (continuing the numbering above)

10. **The TCO stops before every planned end** (the directive's item 2,
    superseding "the TCO keeps guarding the stages" in decision 7). Both
    detectors stop in `hangdiag_shutdown`, at call 73's point of no return,
    before the remaining stages (device quiesce, display stop). Linux does the
    same: it stops watchdogs in `kernel_restart_prepare`, before
    `device_shutdown`. A restart's stages stay bounded by call 73's own
    restart watchdog (`POWER_RESTART_WATCHDOG_MS`, 20 s, from the PIT). A
    power off that hangs in a stage now stays on screen, where before it was
    reset (a restart instead of the requested off). The stop is also added at
    the two "safe to turn off" ends and at both forced power-off ends. Linux's watchdog
    core stops the hardware on `SYS_DOWN`, `SYS_HALT` and `SYS_POWER_OFF`
    (`watchdog_reboot_notifier`, drivers/watchdog/watchdog_core.c v6.12,
    <https://github.com/torvalds/linux/blob/v6.12/drivers/watchdog/watchdog_core.c>).
    A forced end keeps its phase, so the next start does not call it orderly.
    `hangdiag_stop` saves the flags itself, because power.c calls it as a
    task.
11. **A reset that returns re-arms.** `kernel_reboot_pci_only` can return
    (no qualified hard reset, or the write did not take), and power.c's forced
    restart then answers EBUSY with the reset-button message. The machine
    used to run on with neither detector; `hangdiag_reboot_returned()` now
    arms them again and restores the phase.
12. **Panic entry.** `panic`, `panic_frame` and `df_handler` call
    `hangdiag_panic()`. It stops the NMI source and records the event
    `fatal`, so no lockup dump re-enters `netlog_panic_flush` or
    `blackbox_panic` while they run with interrupts off. Linux `panic()`
    likewise disables interrupts at entry and touches the watchdogs in its
    wait loops (kernel/panic.c v6.12). The TCO stays armed: a panic path that
    hangs before the fatal screen, or a nested panic that halts, is reset
    about 30 s after the last kick.
13. **Raw black-box sectors only once the reset is scheduled** (refines
    decision 5). A raw sector is an ATA command issued behind the driver
    with a 0.2 s port-poll budget (`ata.c emergency_poll`). A drive spun down
    by its standby timer cannot answer in time, the command stays uncertain,
    and the driver's next command quarantines the whole controller
    (`ata.c failure()`). A stall that ends would leave the system disk
    quarantined. So the dump at the 10 s emergency goes to RAM, serial and
    the polled network push only. When the kicks are withheld at 30 s, the
    stuck context is dumped again, this time to the raw sectors as well.
    The hard-lockup NMI dump keeps its raw sectors.
14. **No hard-lockup report for the timer interrupt's own dump.** While a
    soft-lockup dump or push runs in the PIT interrupt, the NMI detector
    excuses the period. This is Linux `touch_nmi_watchdog`: "for code which
    intentionally disables interrupts for a long time" (include/linux/nmi.h
    v6.12). The two dumps never share the sinks.
15. **One guard for both polled netlog senders.** `netlog_panic_flush` and
    `netlog_emergency_drain` had separate `running` flags. They now share
    one, so neither re-enters the queue or the NIC's polled transmit while
    the other runs.
16. **Savage register window.** `register_idle` and the hardware sweep
    revoked the MMIO mapping before clearing `registers`. A live
    `hang_report` read in that window would fault inside the NMI or timer
    interrupt. The pointer is now cleared first, then the mapping revoked.
17. **CPUID before IA32_APIC_BASE.** The MSR is read only when CPUID.1:EDX[9]
    reports an APIC, or when the lapic switch asks to re-enable one. This is
    Linux `detect_init_APIC` (v2.6.12), already cited above.
18. **Switches the terminal can set.** The loader accepts only its listed
    BOOT.CFG tokens (`src/boot/ciukldr/menu.inc` `option_tokens`) and stops
    at `selection_error` on any other. `lapic`, `hangdiag=notco`,
    `hangdiag=nonmi` and `hangdiag=tco` therefore could not be set: writing
    one stopped the start. The switches are now the machine setting
    `C:\SYSTEM\SETTINGS\watchdog.cfg` (`tco=0|1`, `nmi=0|1`, `lapic=0|1`; a
    missing key keeps the default; an invalid file means all defaults). It is
    read by `system_settings_load` before `hangdiag_start` and written by the
    terminal's `WATCHDOG` command through SYSTEM SETTING 12 (administrators).
    "Off" wins over "on". The kernel still reads the tokens, should the loader
    ever list them (superseded in round 2 by decision 21: it reads none).
19. **A deliberate lockup for the qualification.** `WATCHDOG /PROVOKE
    SOFT|HARD` (call 99 operation 16, administrators) is refused with ENODEV
    unless the TCO is armed, so a provoked hang always ends in the reset. It
    first writes all dirty data with the standby flush
    (`storage_sync_bounded`, 10 s budget). That flush is durable and keeps
    the mounts. The shutdown flush is not used: it refuses while any file is
    open, and only after it has already closed the boot log. Any flush result
    other than success refuses the request (EBUSY, ENOTSUP, ETIMEDOUT, EIO)
    and the machine runs on. The network log is then flushed. SOFT spins in
    the kernel with interrupts on and no scheduling point. HARD spins with
    interrupts off. The next start sees an improper shutdown, as after any
    hang.

### Detectors on the supported machines (`docs/design/hardware-baseline.md`)

| Machine | TCO reset | NMI hard-lockup detector |
| --- | --- | --- |
| Trial machine (Pentium III-M, ICH3-M 248Ch) | armed by default | only if the firmware runs the local APIC in virtual wire; otherwise `watchdog.cfg lapic=1` |
| Second laptop (Pentium III, 440ZX/PIIX4) | absent (no D31:F0 bridge) | as above |
| 1998 desktop (Pentium II, i440BX/PIIX4) | absent | as above |
| 2000 desktop (Pentium III/Celeron, i815/ICH or ICH2) | probed, disarmed unless `tco=1` | as above |
| 2002 desktop, Pentium 4 + i845/ICH2/ICH4 | probed, disarmed unless `tco=1` | off: `not_p6`, checked before any MSR access |
| 2002/2003 desktop, Athlon XP + VIA KT266 or nForce2 | absent | off: `not_p6` |
| VIA C3 Nehemiah | absent | off: `not_p6` |

Without a TCO there is no reset of last resort and no breadcrumb. The
soft-lockup dump and push still work, and the next start reads the
black-box replay.

### Hardware qualification procedure (trial machine)

All commands run from the SSH terminal as CiukiAdministrator. The netlog
collector is running on the development PC.

1. **Arming.** After a normal start, `WATCHDOG` must print `tco=default`,
   `nmi=default`, `lapic=default` and `This start: hardware watchdog armed,
   NMI lockup detector active|inactive, lockups 0, stalls 0`. The boot log
   (or netlog) must show `[hangdiag] tco chip=ICH3-M qualified=1
   tcobase=1060 ... smi_en=0000402b`, `[hangdiag] tco armed ...
   reset_after_s=30`, `[hangdiag] nmi selftest source=tco_nmi_now
   result=delivered`, and either `[hangdiag] nmi watchdog off
   reason=apic_disabled_by_bios` or `checking` followed by `active` 3 s
   later.
2. **Healthy load, no false alarm.** Run Quake III for 10 minutes and a full
   ScanDisk of C:. Then run DOS full screen with the image verify. No
   `[hangdiag] hard-lockup`, no `soft-lockup`, no `withheld` record may
   appear, and `WATCHDOG` must report `lockups 0`.
3. **Planned ends.** Restart, power off (the machine must stay off), stand
   by and resume. After the resume, `[hangdiag] tco resume result=0` must
   appear. The next start must log `[hangdiag] previous boot: orderly
   restart` (or `orderly shutdown`), and no reset may occur while the
   machine is in standby.
4. **Soft lockup.** Copy a file to C: first. Then run
   `WATCHDOG /PROVOKE SOFT`; the SSH session stops answering. A refusal
   prints the reason: ENODEV means no armed TCO; EBUSY, ETIMEDOUT or EIO
   mean the storage flush did not complete. Netlog must show, in order:
   `[hangdiag] provoke kind=soft
   tco=armed ... reset_expected_s=60`, `provoke start kind=soft storage=0`,
   `[sched] watchdog stall` (5 s), `stall-emergency` and `[hangdiag]
   soft-lockup ms=10000 ...` (10 s), then `[hangdiag] tco kicks withheld
   ... stall_ms=30...` and a second `soft-lockup ms=30...` (30 s). The
   machine must reset by itself 55 to 62 s after the command. On the next
   start, `WATCHDOG` must print `Previous start: hardware watchdog reset
   after the desktop, scheduler stall.` and the desktop must show
   "Previous boot: ... The details are in the boot log.". The volumes were
   left mounted, so the start treats them as after any improper shutdown
   (ScanDisk according to `BOOTCFG /SCAN`). Nothing written before the
   command may be missing.
5. **Hard lockup.** Run `WATCHDOG /PROVOKE HARD`. If the NMI detector is
   active, netlog must show `[hangdiag] hard-lockup ms=10000 ... mode=kernel
   ... task=<the terminal>` with `regs`, `task` and `stack` lines. The
   machine must reset 28 to 32 s after the command. The next start must
   report `hardware watchdog reset after the desktop, hard lockup
   (interrupts off)`, or without the detector `hardware watchdog reset
   after the desktop`.
6. **Local APIC.** If step 1 said `apic_disabled_by_bios`, run
   `WATCHDOG LAPIC=1`, restart, and repeat steps 1, 2 and 5. Watch the boot
   for any interrupt problem (keyboard, PIT, audio): `lapic` changes the
   interrupt path (virtual wire). If anything misbehaves, run
   `WATCHDOG LAPIC=DEFAULT`.
7. **Turning it off.** `WATCHDOG TCO=0` (no reset of last resort) and/or
   `WATCHDOG NMI=0` (no NMI detector and no self-test), then restart. The
   boot log must show `[settings] watchdog tco=0 ...` and `[hangdiag] tco
   disarmed chip=ICH3-M reason=option`. `WATCHDOG TCO=DEFAULT NMI=DEFAULT`
   restores the defaults. If the terminal cannot be reached, the
   `[hangdiag]` records still identify the episode, and pulling power ends
   it.

### Host evidence (fx-hangdiag2)

`tests/host/hangdiag_test.c` adds the following cases, built on the real
`sched_wd` state machine of `core/sched_watchdog.c`:

- Long operations: the boot-resize order is checked in `init.c`/`mount.c`;
  15 min of I/O-bound work yields every 160 ms; 10 min of 3D has a 5 ms
  blackout every 125 ms; a 2 s SMI and a 9 s interrupt-off section give no
  report and no reset.
- The stall disk policy: a 20 s stall writes RAM and network only; a 45 s
  stall writes raw sectors at the withhold and then recovers without a
  reset; a 12 s raw write inside the timer interrupt is not reported as a
  hard lockup.
- Stops from task context; the point of no return (both detectors stopped;
  a stage that stalls for 150 s is not reset); the panic entry; the fatal
  screen; a returned PCI reset re-arms.
- `watchdog.cfg` grammar and each switch.
- Provoked SOFT (reset 58 to 61 s) and HARD (28 to 31 s), the refusals,
  and each next start's report.

The other tests:

- `tests/host/power_runtime_test.c`: the power paths (the stop after the
  quiesce and before every soft-off; none on refusals).
- `tests/host/reboot_serial_test.c`: the stop precedes every reset write;
  a PCI-only reset that returns re-arms.
- `tests/host/netlog_test.c`: neither polled sender re-enters the other.
- `tests/host/security/devices_test.c` and `system_services_test.c`: the
  authority of operations 15 and 16 and of setting 12.
- `tests/host/desktop/terminal_system_test.c`: `WATCHDOG`.
- `tests/host/desktop/g30b_runtime_test.c`: its strict VFS fake for
  `system_settings_load` accepts `watchdog.cfg` as the fifth machine setting
  read (one more `NATIVE.LAY` probe). The kernel suite's
  `test_g30b_runtime.py` aborted on the merged tree before this.

Still not covered on the host: everything listed above as hardware-only,
the IBM BIOS's handling of a TCO reset during POST, and `lapic` on the
trial machine.

## fx-hangdiag2 round 2: merge onto the current integration line (2026-11-22)

`git merge wt/beta-img53L` (c159308e5, 49 commits after dc66d4e46: fx-q3cpu
rounds 3-7, fx-sshchk, fx-suitereds, fx-redswin32, fx-usbstick, fx-t23logs,
fx-winerecord, fx-animfluid round 5, fx-gamesquit and others) into
`wt/hangdiag2` (c3c16c3e5). Host-tested only; no QEMU run, no image.

### Conflicts and the merged tree

| File | Resolution |
| --- | --- |
| `src/kernel/include/ciuki/abi.h` | fx-q3cpu round 6's `DISPLAY3D` comment (`shadow=auto\|0\|1`) and this lane's `CIUKI_SYSTEM_SETTING_WATCHDOG 12u` below it |
| `src/kernel/include/ciuki/system_settings.h` | the integration side's `system_display3d_format` and `system_settings_path`, then the `watchdog.cfg` block (its comment now names the SETTINGS folder and the lead decision on tokens) |
| `src/kernel/core/system_settings.c` | `system_shadow_setting` and the `display3d` defaults/log with `shadow=`; the watchdog reader after them |
| `src/kernel/core/render3d_transport.c` | fx-q3cpu's `user_read`/`user_write`/`direct_control`, then this lane's weak `hangdiag_note_3d` declaration; the stamp stays the first line of `w32_render3d_call`, before `t_entry`, so it also covers `direct_control` (CONTROL and CONTROL_REF in the calling thread), which that function calls |
| `src/kernel/drivers/video/s3savage/owner.c` | both includes (`system_settings.h`, `hangdiag.h`); the round-1 pointer-before-mapping order of `register_idle` and the sweep is unchanged, no new `registers` revocation on the integration side |
| `apps/terminal/admin_system.c` | the `DISPLAY3D` usage with `SHADOW=AUTO\|0\|1`, then the `WATCHDOG` row |
| `docs/design/ssh-admin.md` | the Display 3D row with `shadow`, then the Hang detection row |
| `tests/host/security/system_services_test.c` | the `shadow=` checks, then the watchdog checks, then `test_system_edit()` |
| `config/native-layout-classes.json` | the integration side's file, plus this lane's own hits (below) |

Semantic break found outside the conflicts: fx-q3cpu round 6 (item 3) names
the machine settings files through the SETTINGS folder ID
(`system_settings_path`: `/CiukiOS/System/Settings` on a native layout) in
`fs/sysvc_jobs.c`, where the auto-merged `CIUKI_SYSTEM_SETTING_WATCHDOG` case
still wrote the literal `/System/Settings/watchdog.cfg`. It now uses
`system_settings_path(settings, sizeof(settings), "", SYSTEM_WATCHDOG_FILE)`
like `display3d.cfg` and `ipx.cfg`. The reader (`read_machine_setting`)
already chose the folder by `NATIVE.LAY`; the terminal reads the logical
`/System/Settings/watchdog.cfg` as it reads `display3d.cfg`.

Numbers: call 99 operations 15 (`HANG`) and 16 (`HANG_PROVOKE`) and SYSTEM
SETTING 12 (`WATCHDOG`) stay. The integration line ends at operation 14
(`SCAN_PROGRESS`) and setting 11 (`DISPLAY3D`); `main` (e1ca5458a) at
operation 10 and setting 6; none of the 80 most recent branches and no
worktree in `~/Desktop/CiukiDEV` defines operation 15-29 or setting 12-19
other than this lane. No new record or constant in round 2:
`tests/host/abi_layout_test.c` unchanged, `docs/developer-api.md`
regenerated (byte-identical).

Native-layout classes: the integration side's snapshot, plus this lane's 16
hits with round 1's decisions (`hangdiag.c` 5, `hangdiag_model.c` 2, `abi.h`
2, `grants.c` 1, the terminal 5, the desktop catalog 1). The integration
side's classified `admin_system_native.c` display3d line was replaced by this
lane's edited line (same decision), and round 1's `hangdiag.c` comment on
`watchdog.cfg` by its round-2 wording (same decision). The lane's files now give the same gate
result as the integration side alone (15 unclassified / 7 stale, all lines of
other lanes: fx-q3cpu, fx-sshfix).

### Watchdog safety of the integration line's new code

| Change | What runs | Longest interrupts-off / no-switch stretch | Result |
| --- | --- | --- | --- |
| fx-q3cpu rounds 3-5: DRM CONTROL and CONTROL_REF in the calling thread | the Savage BCI waits go through `hw_delay`: `udelay` in 500 us steps with `kpreempt_point` between them; one 500 ms deadline per stream window (`RENDER3D_WAIT_US`), Linux bounds 1 s / 5 s | 500 us without a safe point | safe |
| fx-q3cpu round 6: Savage shadow status platform check | `irq_save` around one CF8h/CFCh configuration read | microseconds | safe |
| fx-animfluid round 4: `mtrr_framebuffer_extend` | `irq_save` around the MTRR reads, the plan and one MTRR update | one MTRR update (cache flush) | safe |
| fx-gamesquit rounds 3-4: full-screen DOS snapshots | the park waits with `task_sleep_ms(1)` for at most `FS_SNAPSHOT_PARK_MS` (100 ms); DAC reads in 16-entry `irq_save` slices | 48 port reads | safe |
| fx-usbstick: USB mass-storage spin-up (up to 100 s) | `usb_poll_pause` sleeps 1 ms per step (`io.sleep`) | one TUR command | safe |
| fx-t23logs: boot-log segment files | task-context drain through the VFS; `bootlog_capture` (the dump's sink) unchanged | none in interrupt context | safe |

### Decisions (continuing the numbering above)

20. **Lead decisions on round 1 (2026-11-22 11:25).** Accepted: the stop at
    the point of no return (decision 10: a power off that hangs after it
    stays hung); the soft-lockup push from the timer interrupt at 10 s
    (decision 13). `WATCHDOG /PROVOKE` stays, administrators only, until
    the hardware qualification (decision 19); its future after the
    qualification is the lead's.
21. **No BOOT.CFG tokens** (lead decision: "watchdog.cfg via WATCHDOG is the
    interface"; supersedes the last sentence of decision 18). The kernel
    no longer reads `lapic`, `hangdiag=notco`, `hangdiag=nonmi` or
    `hangdiag=tco` from the boot options (`hangdiag.c` dropped its
    `setup_option_token` calls and the `setup_mode.h` include); the loader
    is unchanged and still refuses them. The switches come only from
    `watchdog.cfg`. The log values `reason=option` and `lapic=lapic_option`
    keep their spelling (the qualification procedure quotes them); they now
    mean the `watchdog.cfg` switch.
22. **The lockup dumps name the USB topology workers.** fx-usbstick round 2
    left the hook for this branch: `usb_init` registers `usb_worker_report`
    through the weak `hangdiag_usb_reporter` (`ciuki/usb.h`), and its patch
    (`usbstick-r2-hangdiag2.patch` in the usbstick worktree's
    `build/codex/`) is applied here in substance: `hangdiag.c` keeps the
    reporter beside the display one and every dump (the soft lockup at
    10 s, the withhold at 30 s, the hard-lockup NMI) prints
    `[hangdiag] usb <report>` after the display line and before the push;
    on disk only where the dump writes raw sectors. The report reads plain
    words (phase, its age, the wait site, the reservation and its taker,
    pending root ports) with no lock, wait, allocation or hardware read, so
    it is safe in the NMI and in the timer interrupt. Linux names a task
    blocked too long the same way (`kernel/hung_task.c` v6.12,
    <https://github.com/torvalds/linux/blob/v6.12/kernel/hung_task.c>); the
    USB side's `[usb] worker stuck` record (30 s, repeated every 120 s) is
    unchanged.

### Host evidence (round 2)

`tests/host/hangdiag_test.c`:

- `usb_worker_named`: with the USB reporter registered, the 10 s soft-lockup
  dump logs and pushes `[hangdiag] usb uhci0 task=usb-uhci0 ... phase=bind
  ms=31000 ...` after the display line and writes no sector; the 30 s
  withhold writes it to the raw sectors; the hard-lockup NMI dump names it
  too; without a registration no line appears.
- `watchdog_settings`: BOOT.CFG tokens (`hangdiag=notco hangdiag=nonmi
  lapic`) change nothing without the file (TCO armed, APIC left disabled),
  and with the file the file decides (`hangdiag=tco` with `tco=0`:
  disarmed). Every former token case now sets `watchdog.cfg`.

The suites on the merged tree (2026-11-22, host only). Every line of
`scripts/test/host_kernel_tests.sh` ran once, in five ranges. This lane's
harnesses all pass: `PASS hangdiag`, power runtime, reboot/serial, netlog,
sched watchdog, ABI (4845 checks), sshd, the security devices and system
services tests, lwIP `--kernel`, USB, and `test_render3d.py` (39 tests,
which cover the `render3d_transport.c` hook). The terminal tests (including
`fx-hangdiag2 WATCHDOG`) pass, and so does the fs suite apart from its
`artifacts` budget (89 groups, 1 failed). The remaining failures are
pre-existing on c159308e5 or environmental (no prepared SDK in the
worktree). Two failures came from load or from resuming the run, and both
pass when run alone: the Winsock `drain()` 4 s wait, and a storage fixture
left dirty by a stopped run. The DOS extenders' WAR2 case times out at
1800 s as in round 1. The table is in `build/codex/hangdiag2-report.md`,
"Verification". The `isr.asm` spurious-vector comment now names the
`watchdog.cfg` switch (decision 21).

### Changes to the hardware qualification procedure (round 2)

The procedure above stands, with these additions:

- Steps 4 and 5: every lockup dump now has a `[hangdiag] usb ...` line after
  the `[hangdiag] display ...` line. With no USB activity it reads
  `[hangdiag] usb idle=N/N` (N = the USB controllers the kernel serves);
  a busy or waiting topology worker is spelled out as `<controller>
  task=usb-<bus:dev.fn> id=<id> state=<state> depends_on=<task>
  phase=<phase> ms=<age> wait=<site> busy=<0|1> site=<taker> susp=<0|1>
  pend=<ports>` (`usb_core.c` `usb_worker_report`), followed by
  `idle=<idle>/<controllers>`. Step 4 shows it in the 10 s dump
  (netlog) and in the 30 s withhold dump (netlog and the black-box sectors
  replayed at the next start).
- Optional step 4b (USB): with a USB stick inserted and a copy to it running,
  repeat step 4. The `[hangdiag] usb` line must name the stick's controller
  with the phase the worker was in when the CPU was taken.
- Step 7 and every switch: BOOT.CFG tokens play no part. Writing `lapic` or
  `hangdiag=...` in BOOT.CFG is still refused by the loader; the switches
  are only `WATCHDOG TCO=… NMI=… LAPIC=…` (`watchdog.cfg`).

Commands and exit codes: `build/codex/hangdiag2-report.md`, "Round 2".
