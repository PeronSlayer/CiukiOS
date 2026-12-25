# Trapped port polling and IRQ 0

Research and implementation decision: 2026-10-30. Directive:
`docs/directives/fx-irq0poll.md` (in git history). This record covers host evidence.

Sources consulted:

- [Cosmodoc, PC Speaker and Timing Functions](https://cosmodoc.org/topics/pc-speaker-and-timing-functions/):
  `WaitSoft` polls 60h while waiting for `gameTickCount`; the music timer
  runs at 560 Hz and divides that rate to obtain 140 game ticks per second.
- [Intel 8254, order 231164-005](https://www.scs.stanford.edu/10wi-cs140/pintos/specs/8254.pdf):
  counter CLK and the processor's I/O interface are independent. Polling
  another device does not stop the timer's oscillator.
- [DOSBox Staging timer.cpp](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/timer.cpp):
  `PIT0_Event` schedules periodic IRQ 0 events; counter readback uses the
  same PIC timebase. Port selection does not select a different PIT clock.
- [Microsoft enhanced-mode DDK, timing services](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/):
  `Get_VM_Exec_Time` counts time as the currently executing VM, independently
  of system time. VTD can request a shorter host timer period.
- [Microsoft Windows 95 DDK, VPICD_IRQ_Descriptor](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S34DA.HTM):
  mask changes, EOI and IRET have separate notifications. Preserve the
  existing completion guard and bounded deferred timer queue.
- Windows 98 Resource Kit, local read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_3.htm`,
  “The Virtualization Driver”: VxDs preserve per-application device state
  across application switches. This text does not specify a timer debt
  bound or an exact VTD implementation. These are enhanced-mode/9x sources;
  no NTVDM behavior is inferred.

The defect is in clock accounting, rather than the keyboard device:
`dosvm_guest_clock` includes only phase 1 (native guest execution), while
`dosvm_trap` changes to phase 2 before emulating IN/OUT. `dosvm_pit_sync`
uses that incomplete clock. Keyboard ports 60h and 64h take the ordinary
trap path. PPI 61h synchronizes through its PIT handler; VGA 3DAh reads
display status and reaches PIT service through the monitor. Both still
omit the trap's execution time. The burst decoder does not admit
keyboard/status reads; its admitted ports share the same accounting defect.

Count scheduled execution spent servicing a trapped I/O instruction in the
shared PIT timeline, including its ordinary and lean monitor paths. Use the
task execution clock to exclude physical IRQ work and descheduling. Count
that interval toward foreground pacing only when the trapping instruction
belonged to foreground code, preserving ISR completion pacing. Keep the
native guest/monitor performance attribution separate. Synchronize before
lean-return eligibility and between burst cycles so an elapsed timer edge
can force the ordinary IRQ injection tail. Preserve the two-request bound,
fractional clocks, parking/HLT rules and independent PCM/DMA pacing.

Implementation details, exact verification commands, results and outstanding
integration work are recorded in `build/codex/fx-irq0poll-report.md`.

Host evidence: before the fix, both 60h and 3DAh polling deliver 56 IRQ 0
callbacks per modeled second. The six native controls deliver 559 both with
the base monitor and with the fix. After the fix, all 48 port/delivery-route
combinations deliver 559 (acceptance 558–562), with zero lost edges and no
pending backlog. V86 and explicit 32-bit-CS I/O bursts stop after 40 reads
to deliver IRQ 0; the base monitor retires 63 reads without advancing PIT
time and fails that regression. Existing timer/HLT/gameport/scheduler
assertions pass. The latency suite reports 16 tests, OK with one existing
ASan/LSan-unavailable skip. Required DOS VM, joystick and audio suite exit
statuses remain nonzero because LSan cannot complete under the sandbox's
ptrace restrictions; leak freedom needs validation outside this sandbox.
