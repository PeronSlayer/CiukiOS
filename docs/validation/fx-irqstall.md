# fx-irqstall: device-work stall on the AC97 interrupt chain

Directive: `docs/directives/fx-irqstall.md`. Failing image cf258810 (build
9372c8d2f); last good image e1452a33 (build c4ceefb9b). Worktree head
0aa299384. Host evidence only; the QEMU checks for the lead are listed at the
end.


> **Reading note (fx-irqchain, rounds 1-3, 2026-11-28).** This record describes the image before fx-irqchain: its 1000-unclaimed-pass rule and the `quarantined irq=11 ... unclaimed=1000` record (no `window=`/`mode=`) are superseded, and a full work ring no longer quarantines a line. The current records and their reading are in
> `docs/design/irq-continuations.md` section 9 and `scripts/test/irq_records.py`: `[irq] quarantined ... mode=poll`
> is a line the stuck-line detector disabled as Linux v6.12 `note_interrupt` does, its devices polled every 100 ms
> and working; only `mode=masked` (a corrupt member record) or a record without `mode=` (an image before
> round 2) means the devices on the line are lost.

## Cause

The AC'97 member of the shared level-triggered line 11 answered "handled" for
every period interrupt without clearing the interrupt source, so the line
stayed asserted.

- fx-audioroute (b886ae7f9, 2026-11-25, merged by 284db8235) moved the ICH
  AC'97 off the historical `ac97.c` transport onto the native provider
  `src/kernel/drivers/audioroute/native.c` with the complete Linux v6.12
  `intel8x0` unit (`audio_backend_init` in `src/kernel/audio/backend.c`).
  The commit is in 9372c8d2f and not in c4ceefb9b.
- Its stop path (`stop_stream`) halts an engine with
  `SNDRV_PCM_TRIGGER_SUSPEND` before its stop proof and the following
  `TRIGGER_STOP`. In upstream `intel8x0.c` SUSPEND sets
  `ichdev->suspended = 1` (lines 800 and, for ALi, 851). Only
  `TRIGGER_RESUME` clears it (lines 792, 834); CiukiOS restarts with
  `TRIGGER_START`, so the flag stayed set.
- While it is set, `snd_intel8x0_update()` returns at its first test
  (line 697). It neither writes FIFOE|BCIS|LVBCI back to the bus master's SR
  (line 743) nor advances LVI and the descriptor ring (line 721).
  `snd_intel8x0_interrupt()` still writes GLOB_STA and returns `IRQ_HANDLED`
  (lines 774-776).
- The first halt is the silent-DMA proof in `backend_dma_init`
  (`audio_dma_prove` → `audio_dma_stop`), so every playback after boot ran
  with the flag set.
- Intel 82801DB ICH4 datasheet (290744), 14.2.4 x_SR, p. 484: BCIS "remains
  active until cleared by software"; LVBCI: "The interrupt is cleared when the
  software clears this bit"; both R/WC. 14.2.9 GLOB_STA, p. 488: PCM Out
  Interrupt (POINT) is RO, "0 = When the specific status bit is cleared, this
  bit will be cleared". QEMU v9.2.0 `hw/audio/ac97.c` behaves the same:
  `update_sr()` deasserts INTx only when FIFOE, BCIS and LVBCI are all clear,
  or on `reset_bm_regs()`. The `GLOB_STA` case of `nabm_writel()` clears only
  `GS_WCLEAR_MASK` (RCS/S1R1/S0R1/GSCI); `GS_POINT` is in `GS_RO_MASK`. The
  GLOB_STA write therefore never deasserts the line.
- With LVI never advanced, the engine stops at the LVI written by prepare
  (31). In QEMU `transfer_audio()` sets LVBCI|DCH|CELV at CIV == LVI. This is
  the transport's `error-halt ... retired=31` (also `retired=26` and
  `retired=28` after starts at other indices) in `serial-ac97.log`.
- Linux issues SUSPEND only from `snd_pcm_suspend_all()`
  (`sound/core/pcm_native.c`, `snd_pcm_do_suspend`), and `intel8x0_suspend()`
  frees the IRQ (line 2571). The driver therefore never meets an
  interrupt while suspended; RESUME (`snd_pcm_do_resume`) leaves the state.
  The v6.12 *Writing an ALSA Driver* guide, "trigger callback": SUSPEND and
  RESUME "are issued when the power-management status is changed". CiukiOS
  kept its shared IRQ member attached through the whole SUSPEND state.

The upstream handler was used unmodified; its precondition was broken.

## Why device-work spins in `chain_resume`

The IRQ chain contract (`src/kernel/include/ciuki/registry.h`): a member
tests and acknowledges its own source and returns handled or not-mine. The
latched member returned handled with BCIS still set, so line 11 was taken
again as soon as it was unmasked:

- A pass under `CRIT_BUDGET_US` (100 us) completes in the hard IRQ, and the
  line re-enters immediately after EOI.
- A pass over it (most often crossed inside the e1000 peer: `[irq] budget
  exceeded irq=11 owner=net-601`) is masked and deferred to `chain_resume`.
  That function services the rest of the pass on device-work and unmasks the
  line at its end (`registry.c:980-986`). The still-asserted line re-enters
  at once, defers again, and requeues `chain_resume`. device-work runs at
  `P_DEVICE`, the highest base level, and never goes idle.
- The timer tick that becomes pending during each IRQ 11 pass is taken right
  after its IRET. The watchdog therefore always sampled the instruction after
  the unmask: `eip=c049647d`, `registry.c:987`. The log's
  `[cpu] deferred ... coalesced=78830` counts the requeues. 20-24 waiters
  (desktop, storage writer) starve: reveal frame 75 s, storage writer stalled
  9.6 s.
- Nothing in the chain breaks this loop. A handled pass never advances
  `consecutive_unclaimed`. The per-member budget strikes need the member's
  own time above 100 us, and the ac97 member's own time stayed below it
  (`irq_budget_fault`). After the engine halted at LVI, the cursor read
  retried on PICB = 0 (8 x 4 port reads). The member then crossed 100 us by
  itself (`us=301..332`, `852`), was struck three times and was detached
  (`[irq] member_detached irq=11 owner=ac97`). Its source was still asserted,
  so the e1000 alone reached 1000 unclaimed passes and the line was
  quarantined (`quarantined irq=11 owner=net-601 unclaimed=1000`), taking the
  network with it.

Without an audio device (`serial-noaudio.log`) the e1000 owns line 11 alone:
no budget line, no stall. In e1452a33 (`serial-e1452a33-good.log`) the ICH
used `ac97.c`, whose `ac97_irq` writes SR back on every interrupt. That log
has no budget line and no stall.

## Fix

- `src/kernel/drivers/audioroute/intel8x0.c`: `audioroute_intel_halt()` halts
  one engine before its stop proof with the same register writes as upstream
  SUSPEND: `CR = 0`, and for ALi the DMACR pause bit first. It does not set
  `ichdev->suspended`, and does not do ALi's in-trigger reset (upstream STOP
  resets after the proof). The unmodified upstream unit therefore keeps
  acknowledging, as `snd_intel8x0_interrupt` does: SR write-back in
  `snd_intel8x0_update`, then GLOB_STA, plus the LVI and descriptor refill.
- `src/kernel/drivers/audioroute/native.c` `stop_stream`: the intel8x0 family
  uses that halt. VIA keeps `TRIGGER_SUSPEND`, which in `via82xx.c` is
  TERMINATE without channel reset (lines 737-738). VIA's
  `snd_via686_interrupt` / `snd_via8233_interrupt` write the channel status
  back whatever `viadev->running` is (lines 653, 706), so no VIA state gates
  the acknowledgement.
- Unchanged: the proof order (halt, stable status/counter proof, upstream
  STOP with its bounded DCH wait, then reset), the generated upstream units
  (`build.py`'s six bounded adaptations), the IRQ chain, the budget values and
  the transport. `docs/design/fx-audioroute.md` carries a dated amendment for
  the changed STOP sentence.

## Host evidence

The ICH register model `tests/host/audio/ich_irq_model.inc` is independent of
both implementations. It models x_SR (R/WC FIFOE/BCIS/LVBCI, RO DCH/CELV),
x_CR (RPBM, RR), LVI, PICB/CIV/PIV and the descriptor fetch, GLOB_STA bits
5-7 (RO, derived from SR) and the INTx level, which is asserted and
deasserted as QEMU's `update_sr()` does.

- Audio suite (`tests/host/audio/audioroute_backend_test.inc`, production
  `backend.c` + `native.c` + `intel8x0`):
  - The existing ICH fixture let a GLOB_STA write clear POINT, which hid the
    missing SR write-back. GLOB_STA bits 5-7 are now RO and follow SR.
  - New `test_audioroute_ich_irq`: after the silent-DMA proof and after a
    restart, every one of 40 period interrupts must deassert INTx in one
    `backend_irq` pass, refill LVI and never halt at LVI. A completion
    pending as a stop begins must be taken and cleared once during the stop
    proof.
  - Before the fix: `fx-irqstall cycle=0: 32 periods left INTx asserted after a
    pass, 31 without LVI refill, 1 halts at LVI`. The corrected existing test
    fails at `audioroute_backend_test.inc:126` (`!backend_irq(11,"ac97")`).
    After the fix: PASS. A period interrupt costs 15 port accesses (ack and
    cursor); the `ac97.c` path's `ac97_irq` makes 6.
- Shared IRQ chain (`tests/host/audio/audioroute_irqchain_test.c` and
  `audioroute_irqchain_device.c`):
  - The production `registry.c` chain, `work.c` and `irq_budget.c` drive a
    level-triggered line 11 shared by two members, in boot order: the
    production native AC'97 member (ack and cursor, as `backend_irq` runs
    them) and an idle `net-601` peer. Each port access is charged to a model
    TSC.
  - Two scenarios: hard passes, and passes that cross the 100 us budget in
    the peer and are finished by device-work.
  - Before the fix, each scenario reports `32 periods kept INTx asserted (2016
    extra passes, ...)`, `31 without LVI refill`, and `64 passes on the
    asserted line during the stop proof`. The budget scenario also reports
    `1984 extra device-work continuations`, the `chain_resume` cycle of the
    log.
  - After the fix: one pass per period interrupt (one device-work
    continuation each in the budget scenario), LVI refilled, the stop-proof
    interrupt acknowledged, no strike, no quarantine.

## Same class: audio interrupt acknowledgement

Every `audio_dma_ops.ack` and the upstream handler it calls was reviewed (cmipci,
maestro, ali5451, sb16, es1370/1371 and trident through audiotrident, solo1
and vortex through audiomore, ymfpci, VIA native and legacy, emu10k1 family,
cs4281, cs46xx, maestro3, legacy ICH). No other backend returns handled while
leaving an asserted source, and no other glue issues SUSPEND or PAUSE_PUSH.
Three of them leave a source unacknowledged in some other way; none is the
cause of this stall:

1. `backend_irq` (`backend.c:296-297`) acknowledges after READY is revoked
   only for the kinds in its `stopping_ymf` list. CMIPCI, ESS Maestro
   1/2/2E, ALi5451 and the EMU10K1 family are missing. These members stay
   attached while `backend_dma_shutdown` (READY cleared at line 388, before
   the halt), `audio_backend_suspend` and `audio_backend_resume` run. In
   those windows a pending source is answered "not mine" and left set. On a
   level line, 1000 unclaimed passes then quarantine the line and every
   device sharing it. The gap predates this regression: c4ceefb9b's list held
   YMF only, and the merged lanes added their own kinds. Their ack functions
   only touch device registers (or EMU's live context) and claim only on
   their own status bits. Not changed here: lead decision.
2. CS46xx: `crystal_ack` (`src/kernel/drivers/crystal/native.c:177`) reads
   HISR before calling `snd_cs46xx_interrupt`, which reads it again
   (`cs46xx_lib.c:1338`). Linux comments "Read the Interrupt Status Register
   to clear the interrupt"; FreeBSD `sys/dev/sound/pci/csa.c`: "Certain
   information of the device can be read only once(eg the value of HISR)". If
   the read consumes the status, upstream sees 0, writes EOI and returns
   `IRQ_NONE` for the card's own interrupts, which become unclaimed passes. A
   card alone on its line would be quarantined after 1000 periods. Not
   verified: no datasheet text was found, and the host Crystal model clears
   HISR only on EOI, so it cannot show this. CS4281 is guarded differently
   (bit 31 required, DMA status read from HDSR). Introduced by fx-audiocrystal
   (0eee94333); QEMU has no CS46xx model, so it played no part here.
3. EMU10K1: `port.c` returns 0 for the 65th IPR/IPR2 read inside one
   interrupt. A source that keeps re-asserting ends that pass handled with IPR
   still set. This is a deliberate bound, and the budget strikes apply.

Also noted: for nForce, upstream `intel8x0` deliberately returns
`IRQ_HANDLED` for any non-zero GLOB_STA (`buggy_irq`, "Needs to return
IRQ_HANDLED for unknown irqs"). On a shared line such a member claims every
pass, so that line's unclaimed counting never quarantines it.

## Same class: buffers moved by fx-bootmap2

`registry_buffers_reserve` moved the resource table, the PCI inventory and the
16 IRQ chains into one `kpages_alloc` run. The run is NORMAL, MM_KERNEL,
zero-filled and permanent. It is reserved in kmain's resident loop, before
`registry_init` and before the first `sti`. All chain fields start as the BSS
copy did (`executing_slot` 0, `next` 0, nothing masked). The only behaviour
difference is the `if (!chains) return` guard, which applies only when the
reservation fails; that logs `[bootmap] registry_buffers unavailable`, and
no such line is in the failing log. The registry probe's isolated twin
(`registry_fixture_buffers_reserve`) compiles the same file with private
state for probes only.

The other moved buffers that IRQ or device-work paths touch were checked the
same way: the UART ring (`serial.c`, evidence reserve 8 KiB < 16 KiB early
ring), the boot log, the ATA channels, the input lease ring, the netlog ring,
the audio VM buffers and the MIDI queue. Each is a storage relocation with a
copy of any early records and NULL guards. `init_slots()` is idempotent, so
queued boot-log records keep their slots. None is a device DMA target. None
changes the IRQ 11 path.

## Host verification (2026-11-26)

Commands, trees and exit codes are in `build/codex/irqstall-report.md`.

- `tests/host/audio/audioroute_port.sh`: exit 0 with the fix. Run with
  `native.c` from 0aa299384, the chain scenarios fail as described above
  (exit 1).
- The audio suite with `CIUKI_AUDIOROUTE_ONLY`: exit 0 with the fix, and both
  ICH tests fail without it.
- The full `tests/host/audio/run.sh`: 25 of 26 groups pass. The one failure,
  `audiotrident-target` `test_pci_tables_match_ledger`, is about video
  driver IDs missing from the hardware ledger. Those tables were last changed
  in 076cf8700, and this lane changes neither them nor the ledger.
- `kernel_sync_test` (registry/IRQ chain): PASS.
- `native.c` and `intel8x0.c` compile with `scripts/build_kernel.py` CFLAGS.

## QEMU checks for the lead

Run on the next canonical image, one QEMU at a time under the usual caps:

1. Repeat the KVM probe with `-device AC97` against the same profile
   (`serial-ac97.log` conditions). Required: no `[sched] watchdog stall
   task=device-work`; no `[irq] member_detached irq=11` and no `quarantined
   irq=11`; transport `idle-stop`/`source-stop` instead of `error-halt`, and
   no `late-grow` without a host cause. `[irq] budget exceeded irq=11` may
   appear rarely, but must not repeat back to back. Record
   `[cpu] irqwork max_us owner=ac97` and `[kernel] irqoff_section=irq11`.
2. `acc-t23` (TCG): DOS VM creation, optical medium mount and installer
   starts, the items that timed out on cf258810.
3. Under TCG, read the ac97 member's own time from the same lines. Three
   periods over 100 us within 100 ms detach the member by design; the native
   path makes 15 port accesses per period interrupt against 6 in `ac97.c`. If
   it is detached, the AC'97 interrupt cost needs its own directive.
4. With network and audio together, the e1000 must keep its lease: no
   `quarantined irq=11`, and DHCP proceeds.
