# Kernel graphics wait audit (fx-kstall)

Research and implementation record, 2026-12-02. Host evidence and the exact
integration commands are in `build/codex/kstall-report.md`.

The Windows 98 Resource Kit, chapter 28, “Process Scheduling and
Multitasking” (`wrkc28_4.htm`, lines 38–49 in the supplied extraction),
describes preemptive scheduling of Win32 threads, including background work.
It does not specify that every VxD instruction is preemptible. CiukiOS must
provide its own explicit safe points in its non-preemptible kernel.

Primary sources checked:

* [Linux Savage BCI waits](https://git.ti.com/cgit/processor-sdk/processor-sdk-linux/tree/drivers/gpu/drm/savage/savage_bci.c?h=PLSDK-INT-05.00.00.15&id=0e4ae0e0dec634b2ae53ac57d14141b140467dbe):
  FIFO credit and event-tag predicates, bounded polls with microsecond delays.
  The pinned repository source is `third_party/linux-savage-drm/savage_bci.c`.
* [X.Org Savage 2.3.9](https://xorg.freedesktop.org/releases/individual/driver/):
  the pinned pristine `upstream/src/savage_driver.c` supplies WaitQueue,
  WaitIdle, SavageGEReset and LeaveVT. Reset uses `usleep(10000)`; register
  polls and vertical retrace loops read through the checked platform boundary.
* [Linux delay/sleep guidance](https://docs.kernel.org/timers/delay_sleep_functions.html):
  long non-atomic waits should sleep; busy delays are for short atomic waits.
* [Microsoft scheduling priorities](https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities):
  runnable higher priority threads need CPU access; waiting work should block.
* [Microsoft KeStallExecutionProcessor](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kestallexecutionprocessor):
  keep stalls typically below 50 microseconds. This current WDM documentation
  is supporting guidance, not evidence about the Windows 98 VMM internals.

The root defect in the earlier delay fix is the presenter mutex's preemption
hold: `hw_delay_us` and the owner's 500 us delays offered `kpreempt_point`,
which did nothing while that mutex was held. Releasing the mutex during every
mode register program would expose partially programmed hardware. The wait
boundary instead retains the mutex and all drawing/generation/lease claims,
temporarily lifts only its own preemption hold, and invokes the scheduler.
Other holds and IF-clear sections remain excluded. Other tasks can run but
must acquire the same mutex before observing the display state.

Audit scope and decisions:

| Path | Boundary / decision |
| --- | --- |
| Display service, fbdev accel requests and batches | Keep request claims and presenter serialization; the explicit hardware wait point permits scheduler service under the presenter alone. |
| Savage owner reset/idle/FIFO/event waits | Delay steps use the hardware wait point; runtime stream yields start after 1 ms, without the previous 20 ms grace. |
| X.Org DDX mode/VT/retrace/queue/idle polls | Checked platform accesses offer a bounded polling checkpoint, including loops without `usleep`. Preserve register order, error latching and transaction deadline. |
| Mesa/DRM fence and final idle | Briefly poll, then sleep one tick when the runtime callback exists, independent of FIFO feed estimates. Keep completion predicates, deadlines and final observation. FIFO refill still admits credit immediately. |
| Context release / cache return | Existing idle proof, claim revocation and mapping transfer remain serialized. They reach the same owner/DDX wait boundaries. |
| MTRR/WC | No busy waits. Preserve the Intel SDM cache-disable/WBINVD/MSR/TLB sequence as one IRQ-excluded transaction; never schedule with caches disabled. |
| Scanout restore | Register programming and existing bounded copy bands; DDX retrace polling reaches the checked platform boundary. |

Host clocks and modeled port costs establish scheduler-policy bounds, not a
physical bound on SMI, WBINVD or a faulty PCI read. The lead must repeat the
graphics/audio trial and inspect the new wait caller in any long stretch.

The production scheduler/timer/mutex replay holds the actual presenter mutex
across the owner/platform delay adapters and raw DDX poll checkpoints. Its
uncooperative control reproduces an 89 ms stretch, an 89.17 ms refill gap and
an underrun. With the wait boundary, modeled stretches are 1 ms (release),
0.5 ms (DDX polling) and about 0.506 ms (MMIO/shadow fences). A device peer's
worst service gap is 4.29 ms on a 4 ms requested cadence; the audio service
misses no slots and has no underruns. IF-clear and nested-hold exclusions are
checked separately. A refused sleep also exercises the yielding fallback.

The timed bus/GPU regression keeps its original throughput check: upload-sync
batches take 90,616 us with sleeping versus 89,896 us with polling (under 2 %),
with CPU polling below half. A fence completing during its one-tick sleep is
now expected: the conservative `starved_sleeps` diagnostic can count that final
sleep. FIFO feeding/credit policy and fault containment remain checked.

## Integrated review correction

[fx-u13savage](fx-u13savage.md) closes the direct-shadow and bulk-store holes
in the earlier audit. Its scheduler replay executes the actual DDX shadow
waits and production bulk loop, and introduces a competing presenter user.
Its active-delay caller test checks the actual captured return PC as well as
restoration. The earlier post-transaction mutex assertion and restoration-only
caller test were insufficient evidence for those properties.
