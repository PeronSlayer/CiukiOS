# fx-dossched: DOS foreground scheduling and virtual interrupt deadlines

Research checked 2026-11-04 after running `date -Iseconds`. Host-only
implementation; runtime acceptance belongs to the lead.

## Safe-point budget follow-up

The lead's `fx-dossched-review-1554.md` identifies an inconsistent budget
check: dispatch and tick handling use `focus_budget`, but virtual IRQ urgency
at `kpreempt_point()` still uses the fixed `FOCUS_BUDGET`. Use the active
budget in all three paths. This preserves the selected foreground policy;
it grants no new time and leaves physical IF, preemption holds and device
precedence intact. Regress pending IRQ0 at ticks 8 and 9 with a same-priority
peer running and no pre-existing reschedule request; retain ordinary-budget
exhaustion, IF-clear and lock-hold controls.

For this correction, the Microsoft [Time-Slice Scheduler Services chapter](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/)
distinguishes proportional time-slice policy from interrupt execution boosts.
The local Resource Kit `wrkc25_3.htm` and `wrkc27_3.htm` were rechecked for
automatically managed game priorities and idle/background settings. Intel
[SDM Volume 3A, section 5.8.1](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366821.pdf)
documents physical IF masking; the existing IF-clear safe-point guard remains.
The linked newer Intel download was unavailable during this recheck, so the
Intel-hosted 2006 manual supplies that reference. No hardware behavior or
numerical policy changes are required by this follow-up.

## Sources and implementation decisions

- Microsoft Windows 98 Resource Kit, local read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc25_3.htm` (Running Games),
  `wrkc25_5.htm` (preemptive VM execution), and `wrkc27_3.htm` (MS-DOS
  Programs): foreground/background priorities, exclusive priority and idle
  sensitivity are VM policy. Low idle sensitivity delays empty keyboard-poll
  detection; explicit idle/HLT remains a yield. Background suspension remains
  independent of foreground preference. This is Win9x VMM, not NTVDM or
  rebooting into single-application MS-DOS mode.
- Microsoft [Virtual Device Adaptation Guide, time-slice scheduler and
  Adjust_Exec_Priority](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
  chapters 24–25: execution boosts for virtual IRQs differ from proportional
  foreground/background time-slice priorities. CiukiOS preserves urgent device
  deadlines, inheritance and bounded starvation relief under its foreground
  preference. The older DDK's exclusive-VM discussion is internally inconsistent
  about high-priority background VMs; it does not establish CiukiOS's exact
  service policy or numerical shares. The foreground setting here remains a
  bounded preference rather than literal suspension of all other VMs.
- Intel [SDM Volume 3A](https://cdrdv2.intel.com/v1/dl/getContent/671190),
  section 7.8: CLI inhibits physical maskable interrupts. Virtual IF/PIC state
  still governs guest injection; raising host scheduling priority cannot
  bypass guest CLI, masking or an unfinished handler. Keep scheduler queue
  mutations and context publication atomic. [Volume 3C](https://cdrdv2.intel.com/v1/dl/getContent/671506),
  SMM: firmware execution is outside the scheduler's control; a software work
  bound is not a wall-time bound in the presence of SMI.
- Creative [Sound Blaster Series Hardware Programming Guide](https://pdos.csail.mit.edu/6.828/2008/readings/hardware/SoundBlaster.pdf),
  chapters 2–3: a block boundary asserts the selected DSP interrupt, DSP status
  reads acknowledge the line, and PIC EOI is separate. Preserve DMA cadence
  and rising-edge/merged-cause semantics; wake/prefer the VM at completion,
  without completing the handler or acknowledging on its behalf.
- Intel [8254 documentation](https://intel-vintage-developer.eu5.org/DESIGN/PERIPHRL/TECHNOTE/7203.HTM):
  periodic OUT transitions follow the programmed divisor. Coalesce requests
  while the PIC/monitor still owns IRQ0; keep oscillator phase and BIOS time
  independently. The existing `dosvm_bios_clock()` already catches up BDA
  ticks and midnight from both guest clocks and wall time. It must not replay
  one BIOS tick per coalesced ISR. The DDK VTD clock service documents clock
  maintenance, but is not proof of every Win98 internal catch-up detail.

The visible `third_party/` and driver-pack inventory contains DOS drivers and
upstream FreeDOS/CuteMouse sources, but no matching Creative/Intel scheduling
manual. Use the original vendor manuals linked above; no driver binary is
treated as a specification and no new vendor code is imported.

## img18 IRQ-off address

The preserved `CiukiOS-wt-beta-img18/build/f0/VMM.map` maps `schedule` to
`c01b0fd0`. Disassembly at `c01b1011` shows the instruction immediately after
the call to `crit_begin` at `c01b100c`: the site records section entry, not a
4.2 ms instruction. The supplied log has `phase=pick phase_us=4222` and
`phase=pick phase_us=4220` from `thinkpad-volume` to `device-work`, as well as
windows attributing 4223/4227 us to firmware. Other maxima are unclassified.
These observations do not establish an all-task scan as the cause. Regression
checks must exercise saturated scheduler queues and preserve firmware-gap
attribution; hardware must distinguish residual work from SMM.

Implementation and verification results are recorded in
`build/codex/fx-dossched-report.md`.

## Implemented policy and evidence limits

The foreground full-screen VM, or a focused VM requesting
`exclusive_foreground`, gets at least base level 9 and can use the ordinary
foreground budget throughout its period. The System/desktop reservation is
5% in that state and 25% otherwise, with the smaller reservation capped at
one millisecond of banked credit. Physical service deadlines, service-level
lock inheritance, native input and starvation relief remain effective.
These numerical values are CiukiOS policy choices for lead review, not
claimed Windows constants. Exclusive preference does not suspend kernel
services. The existing background-suspension and 0/50/100 idle-sensitivity
behavior remain separate and tested. The policy consumes one reserved ABI
word; the record remains 40 bytes, with zero retaining the previous setting.

Each rising DSP line grants one host scheduling preference, capped at one
tick, including background VMs. An aggregate sliding window permits at most
two such turns per 10 ms; fast acknowledgment of tiny blocks cannot create
unbounded host urgency. IRQ0 being pending cannot hide the DSP wake;
PIC priority, virtual IF, masking, DSP acknowledgment and EOI still control
guest delivery. A CLI loop cannot renew that preference without another DSP
edge. Cadence records now include a separate block-deadline-to-IRQ-entry
histogram and count above 2 ms; these are distinct from PCM source lateness.
New counters live after the hot VM state so the existing IRQ snapshot work
limit remains green.

PIT retains at most two pending requests including IRR, and only one following
request behind an unfinished handler. Additional edges coalesce into the
existing oscillator/BDA clock, rather than a train of guest handlers or a
`lost_edges` increment. Slow-handler, early-EOI, masking, HLT, DPMI return and
140 Hz DMX cases retain their real delivery and conservation checks. The
long-run regression covers a day plus a minute, including midnight.

The device-refresh pass skips priority recomputation for blocked tasks with
no outgoing dependency; their priority refreshes on wake. It still examines
task headers and refreshes blocked lock/request waiters, so recovery of a
service budget immediately propagates to a runnable dependency owner. Both
real `sync.c` kwait and reservation-donation paths have a regression for this
case. The new `device-refresh` IRQ-off phase
is explicitly excluded from straight-line firmware-gap attribution, because
its work depends on the runnable population. The covered host path with
1360 unrelated sleeping service tasks executes 2938 UBSan / 14003 ASan basic blocks with
IF clear against a 16384-block work bound. The old implementation executes
119889 even under UBSan and fails that bound.
This is an executed-work bound, not a measured T23 microsecond limit.

The capacity replay with 2% device demand achieves 6.9% off-CPU and about
5% desktop CPU. At img18 log lines 4419 and 10913 the device band accounts
for 157/204 permille. Those totals already include the audio refill:
`cpu_switch()` uses the task's class, or normal when demoted, for
`account_prio`. Adding the 44/107 permille refill rows would double-count it.
Rounded to the model's 10 us resolution, the 16%/21% device loads leave
20.9%/25.9% off-CPU after the desktop reservation. IRQ CPU and other native
work are omitted, so this is a service-demand illustration, not a title
instruction replay or a prediction of hardware performance. The modeled VM
split uses Duke n=3 (639 guest / 106 monitor) and Warcraft n=7 (255 / 499),
rounded down to 857/338 permille guest CPU within its share. Even 15.7%/20.4%
device work alone precludes over 90% VM CPU. Reducing that work requires a
separate measured service-cost investigation; no deadline was removed to
make the target pass.

The real scheduler/DSP/PIC replay delivers 200 interrupts with an 816 us
maximum, assuming a host safe point within 799 us and no firmware blackout.
The general latency histogram also checks explicitly injected longer waits.
A universal physical 2 ms bound and disappearance of the img18 4.2 ms
firmware-associated maximum remain hardware validation items.
