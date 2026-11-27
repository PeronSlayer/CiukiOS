# fx-t26 DOS return observation and exit routes

## Evidence and decision

The img26 BOOT1.LOG (read in place, generation 7438) records 39,767
INT 16h/AH=01h calls in window 1 (lines 1721–1723), with no INT 16h
idle waits (1617, 1635). Window 2 reports 70,209 route candidates, all
refused as `idle`, and zero lean/entry exits (1804–1807). This reason
means `idle.depth != 0`, an unfinished keyboard-poll observation; it is
not the CPU activity estimator. The same window records 61,091 PM flags
exits costing 1,349,308 us (1833), and ports 222h, 220h, 388h, C4h and
20h with 3,094, 3,060, 408, 364 and 309 exits (1847–1855).

An INT 16h poll is intercepted, but its V86 return was not included in
the observed-frame policy. With VME enabled its 16-bit IRET can therefore
execute without a monitor exit. The exact CS:IP/SS:SP check that consumes
the poll never sees that boundary; the remaining record rejects every hot
port/PM flags route. The earlier host test always injected an IRET trap,
including when VME would have executed it natively. A second lost-boundary
case is IRQ delivery before checking the poll's returned frame.

Keep a tracked V86 keyboard poll on the existing observed-return policy
until its return is consumed. Inspect the completed instruction's returned
frame before IRQ/upcall delivery can replace it. Keep the existing lean
guards and device handlers: the recorded OPL/PIC exits already have entry
handlers, DMA has the lean handler, and PM CLI/STI have entry/lean handlers.
No memory limits, guest interrupt semantics or ABI changes are required.

The idle checker now separates consuming a result from requesting a wait:
consume before delivery, then wait only if delivery left the VM idle-safe.
This retains the existing requirement to deliver newly eligible audio and
device IRQs before any keyboard idle wait. Other observed V86 call classes
(DOS/EXEC/termination and multiplex calls) already arm the shared return
observer; PM poll reflections return through the intercepted host trampoline.

## Primary sources checked before implementation

- [Intel SDM, Volume 3A, October 2006](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366821.pdf),
  sections 15.3.2–15.3.3 (renumbered 23.3 in later editions): VME
  virtualizes IF and permits native 16-bit IRET; the INT redirection map
  governs software INT dispatch, not return observation. Preserve the
  existing software-return guard for frames whose result must be observed.
- [Microsoft Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
  section 16.5.5 and chapter 24: IOPM faults call a registered device handler;
  scheduling occurs at explicit scheduler/event boundaries. Reuse the
  existing entry handlers when their obligations permit a direct return.
  This is the predecessor VMM model, not Windows NT NTVDM.
- Microsoft *Windows 98 Resource Kit*, chapter 28, “Virtual Machine
  Manager” and chapter 27, “MS-DOS-based Programs”, read locally in
  `build/rskt/wrkc28_4.htm` and `wrkc27_3.htm` in the lead checkout:
  Windows 98 uses per-application DOS VMs and adjustable idle sensitivity.
  An open return observer is not a reason to classify an active game as
  idle. The local copyrighted book is neither copied nor redistributed.

## Host validation

The new `dosvm_t26_test.inc` uses the independent VME instruction oracle
instead of unconditionally injecting an IRET trap. It covers keyboard
polls before a busy game, nested/hooked returns and an IRQ at the poll
return. The recorded PM flags/port counts are replayed through production
entry and lean handlers: 68,326 exits retired, 67,962 on the entry route,
364 DMA accesses on the lean route, and zero idle refusals. Both the lost
VME return and IRQ1 replacement regressions fail against the original code.
The focused assertions complete under ASan/UBSan, but LeakSanitizer cannot
complete its exit scan under this sandbox's ptrace restriction; this is not
a green sanitizer result. Exact commands and results are recorded in
`build/codex/fx-t26-dos-report.md` after execution. Hardware performance
remains for the lead's integrated image trial.
