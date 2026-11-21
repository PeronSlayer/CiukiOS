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
