# fx-dos26 dpmichain: bounded DPMI real-mode timer chains

Research checked with `date -Is`: `2026-11-05T23:39:36+01:00`.
Scope: host implementation and tests; hardware evidence belongs to the lead.

## Primary sources and implementation decision

- [DPMI 0.9, sections 2.3, 3 and 11.3](https://www.phatcode.net/res/262/files/dpmi09.html):
  hardware interrupts enter the protected-mode chain first. A handler may
  return without chaining; real-mode reflection belongs to the default final
  handler. 0302h is a procedure call with an IRET frame, not a 0303h callback.
  Its register structure supplies the target, stack and flags; returned
  registers must be copied back. IF/TF are clear on entry. The V86 host ignores
  the hardware PIC/A20 reset request. Arbitrary guest handlers cannot be
  replaced by a BIOS tick merely because IRQ 0 initiated the call.
- [Microsoft Virtual Device Adaptation Guide, chapters 21, 22 and 37](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/):
  VPICD uses mode-sensitive simulated interrupts. DOSMGR uses nested V86
  execution for translated DOS calls, saving the previous execution mode;
  return breakpoints restore the continuation. V86 interrupt hooks avoid
  unnecessary mode crossings. IRQ delivery and virtual EOI/IRET notification
  remain separate obligations. The manual gives no universal callback cost.
- Microsoft Windows 98 Resource Kit, chapter 28, local read-only
  `build/rskt/wrkc28_4.htm` and `wrkc28_8.htm` in the lead's checkout:
  DOS applications run in separate VMs and virtualization drivers replace
  many real-mode device services. This is the Windows 98 VMM model, not NT's
  NTVDM. The chapter does not specify DPMI timer chaining internals.

The detailed Microsoft VMM reference above predates Windows 95/98. It
establishes the documented nested-execution interface, not a measured claim
about the closed-source Windows 98 implementation or its callback latency.

Repository audit: `dpmi_deliver()` already selects a hooked PM vector before
any real-mode reflection. Preserve that behavior and add explicit regression
coverage. Optimize only verified host-owned continuations; guest code, hooked
INT 1Ch, debugging and invalid stacks retain the ordinary execution path.
Cache selector translation metadata, never a borrowed physical pointer, and
recheck descriptor identity and current page permissions at each use. Keep
the call structure's reserved dword and CS:IP/SS:SP fields unchanged.

### Review fix: stack writes can change the chain target

The review's `0302h` call uses RM AX=`5000h`, SS:SP=`0000:007Ah`
and the default INT 1Ch vector. After the IRET frame is pushed, BIOS
`PUSH AX` writes `5000h` to the vector's segment at `0072h`. The initial
vector check therefore cannot authorize later emulation of the target.
[DPMI 0.9 section 11.3](https://www.phatcode.net/res/262/files/dpmi09.html)
requires honoring the supplied stack and the procedure's IRET result.
The [Microsoft nested execution services, chapter 22](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/)
likewise preserve a VM continuation through V86 execution. The local
Windows 98 Resource Kit chapter 28 was rechecked; it gives no exception
allowing guest code to be replaced by a fixed host continuation.

Decision: check the expected CS:IP before each instruction in the fixed
loop. If execution leaves the immutable BIOS sequence, retain the partially
executed call and resume ordinary guest execution at its actual target.
Do not roll back stack writes or report a completed BIOS chain. Cover the
review's `NOP; IRET` target at `5000:01C0` in PM16/PM32, VME on/off.

## Cost evidence and validation

The benchmark `tests/host/dosvm_exit_bench.c` exercises complete 0302h calls
through production traps, including the real-mode IRET and private INT FEh
return. It reports exits, thread CPU nanoseconds and retired host instructions
(or `-1` when the host PMU is unavailable). No guest ring-transition latency
is included. Exact commands, before/after results, limits and the img25 model
are recorded in `build/codex/fx-26-dpmichain-report.md`.

## Implemented boundary

`dpmi_deliver()` continues to enter a hooked PM interrupt directly. The new
regression exercises both an unchained PM IRQ 0 and a PM ISR that explicitly
calls 0302h, preserving the enclosing IRQ record until its own return.

For 0302h with no copied arguments, `real_timer_chain()` recognizes exactly
the immutable host BIOS entry F000:0080, the default real and protected
INT 1Ch vectors, and the private DPMI return stub. It retires a fixed body
using the ordinary PIC, BIOS clock and V86 instruction services. Its bound is
five emulated instructions plus the final return stub, with no guest-code
loop. It retains PUSH/POP and nested INT stack writes. Guest hooks, TF,
debug/return tracking, observed real-mode IRQs, attached network sessions, writable or replaced ROM
and insufficient stack memory decline this shortcut. An enabled pending
interrupt or ready mouse callback still wins before the return stub. The
mouse regression uses a PM caller with IF clear and an RM return with IF
set: the callback must run on the real-mode side before restoring the PM IF.
Before folding, the ordinary delivery service settles the 8042 and releases
owed PIC/PIT requests at that logical IRET boundary. Folding continues only
if record depth, CS:IP, SS:SP and debug obligations still permit it. A raw
IRR check alone would restore the PM IF too early for an owed interrupt;
the regression checks both a visible IRR and an owed request.

Guest routines continue to run normally. When a trapped 0302h IRET reaches
the private stub without an intervening obligation, `dpmi_chain_return()`
retires that stub in the same exit. Native VME IRETs already avoid that
exit; they still benefit from the leaner `dpmi_v86_return()` writeback.
REALCALL returns copy only the continuation they need and write the 42-byte
result prefix of the 50-byte structure in one dirtying transaction per page.
The reserved dword is read afresh before that write; control fields are not
written. Both retain changes made during the real-mode call. The benchmark
covers low memory and a pinned pool stack, so two disjoint result writes
cannot hide an extra pool dirtying transaction.

The per-host RMCS cache compares the exact LDT descriptor, selector and
offset, checks that the selector still exists, and checks current page
permissions. Both reads and writes still use the ordinary VM memory
transport. It caches no physical pointer and bypasses no pool dirtying,
paging or A20 mapping behavior. Callback/IRQ/hostcall records keep their
ordinary completion paths. Public ABI and SDK headers are unchanged.

## Required next hardware evidence

- `vm_perf_chain ... cumulative=1 bios=B iret=I cache=H/M`: counters are
  cumulative within the DPMI host lifetime. `bios` counts retired built-in
  timer bodies; `iret` counts folded private return stubs, including BIOS
  bodies whose return had no pending obligation. Compare deltas within the
  same running client. A guest-owned timer target can correctly leave
  `bios=0`; a native VME IRET does not increment the trapped-return counter.
- Compare the aggregate `vm_perf_cost` time and exits for `rm_int`,
  `rm_iret` and `dpmi`, together with `vm_perf_share`, in matching gameplay
  windows. Folding moves costs between categories. `switch` (the enclosing
  PM IRQ return) is retained. `vm_perf_vector ... fe ax=1046` still counts
  the logical return service even when it shares another exit; its count
  need not fall, while its measured service cost should improve.
- Keep the timer/DSP delivery rate, virtual EOI and IRQ completion behavior,
  BIOS tick progression without lost PIT edges, and clean program exit. Test both the
  default VME policy and its per-program opt-out. No hardware speedup or
  Windows 98 latency equivalence is established by the host benchmark.

## Original implementation host evidence

`nice -n 19 bash scripts/test/host_kernel_tests.sh --dosvm`: all
183,351,204 main-suite assertions pass (maximum record 237 bytes). The runner
exits 1 with 24 groups / 11 failures because LeakSanitizer cannot inspect
threads under the sandbox's ptrace restriction. No ASan/UBSan memory or
undefined-behavior error is reported before shutdown. Leak detection remains
enabled. The separate plain harness exits 0 after all 183,351,203 assertions;
the focused regression passes with both harnesses, with the same LSan exit
limitation for the sanitized binary. The original transition/dispatch bodies
fail the new bounded-chain regression at line 23.

All six affected production units compile with the canonical i686 flags,
`-Werror` and the 4096-byte stack-frame limit. Public ABI/SDK headers are
unchanged. `git diff --check` passes.

Three sequential `CIUKI_VM_DPMICHAIN_BENCH=1` runs, 20,000 calls per case,
give identical retired host instruction counts across repetitions. For a
pool-stack RMCS:

| Case | Exits/call before → after | Host instructions/call before → after |
| --- | --- | --- |
| guest IRET round trip | 3 → 2 | 15,005 → 12,691 (15.4% fewer) |
| built-in BIOS IRQ 0 round trip | 8 → 1 | 37,879 → 17,418 (54.0% fewer) |
| isolated 1046h return | 1 → 1 | 5,459 → 5,392 (1.2% fewer) |

The isolated low-memory return is 5,255 → 5,023 instructions (4.4% fewer).
Applying only these isolated-return ratios to img25 generation 5602 window
n=5's 640,008 us gives 632,153 us for a pool RMCS, or 611,753 us for a low
RMCS. These proportional-cost estimates save 0.157 / 0.565 CPU percentage
points in a 5 s window. The much larger whole-BIOS-chain gain depends on
target eligibility; the old log does not establish its fraction. Native VME
IRETs already avoid the IRET exit. The next trial must measure coverage and
CPU time; host ring transitions and TLB invalidation latency are not measured.

## Review-fix host evidence

The regression for AX=`5000h`, SS:SP=`0000:007Ah` and the changed
`5000:01C0` target fails at line 79 against pre-fix HEAD
`102009b09d1d31fcad6665e0cfad31c7663c8222`. It passes with the guarded loop
in PM16/PM32, VME on/off. The guest NOP executes normally, its IRET returns
to the BIOS IRET, and 0302h completes with the expected registers, flags and
caller stack fields. A partially retired chain does not count as a completed
BIOS body.

The official `nice -n 19 bash scripts/test/host_kernel_tests.sh --dosvm`
main harness passes 183,351,292 assertions. The runner exits 1 (24 groups /
11 failures) because LeakSanitizer cannot finish under the sandbox's ptrace
restriction. No ASan/UBSan memory or undefined-behavior error is reported;
leak detection stays enabled. The focused sanitized regression also prints
PASS before that shutdown failure. The full plain harness exits 0 with
183,351,291 assertions. All six production units compile with canonical
i686 CFLAGS and `git diff --check` passes.

Three sequential focused benchmark runs per source, 20,000 calls per case,
show identical instruction counts across repetitions. The checks add exactly
24 host instructions to each eligible BIOS chain: low RMCS 16,795 → 16,819;
pool RMCS 17,418 → 17,442. The one-exit BIOS path remains. Guest IRET and
isolated 1046h instruction counts and exits are unchanged, so the isolated
img25 window model above still applies. Whole-chain models must include the
extra checks and still require measured target coverage. Exact commands,
results and lead-only remaining work are in
`build/codex/fx-26-dpmichain-report.md`.
