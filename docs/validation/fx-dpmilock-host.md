# DPMI linear-region locking: host investigation

Research date: 2026-10-30 (`date -Is` checked before writing).

Primary references checked before implementation:

- [DPMI 0.9 specification, sections 4 and 14](https://www.phatcode.net/res/262/files/dpmi09.html):
  BX:CX and SI:DI are split 16-bit address/length pairs even for 32-bit
  clients. Partial pages count, locks nest, and failed operations change no
  lock counts. Section 4 leaves AX unchanged for general 0.9 failures.
- [DPMI 0600h](https://www.delorie.com/djgpp/doc/dpmi/api/310600.html) and
  [0601h](https://www.delorie.com/djgpp/doc/dpmi/api/310601.html): later error
  codes distinguish unavailable physical memory (8013h), count saturation
  (8017h), invalid linear addresses (8025h), and unlocked pages (8002h).
- Microsoft Windows 98 Resource Kit (1998), local read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_4.htm`, **Memory
  Paging**, and `wrkc26_9.htm`, **Memory Manager** counters: VMM demand
  paging, resident/locked memory and non-cache locked pages. These are
  Windows 98 DOS VMs, not Windows NT NTVDM.
- The existing [Win98 resource contract](../design/win98-class-resource-management.md#M1-accounting-pressure-and-pins-m01m05d01)
  distinguishes commitment, residency and pins, and requires measurements
  before changing caps. Neither that section nor the checked Resource Kit
  text specifies a numeric DPMI lockable-memory fraction.

Initial implementation inspection: the pool starts at 00110000h, exactly
after the 272 low pages. `page_valid()` checks handle occupancy; the pool
itself commits its entire quota at VM creation. `dosvm_pool_pin()` has no
separate small page-count budget: it resolves pages and maintains counted
pins, with allocation/backing failures propagated. Attribution must precede
any conclusion about the Wacky Wheels refusal or a memory-limit change.

Decision: add bounded ordinary-boot failure attribution first, then replay
SETUP through the production host VM. Keep page ownership checks and
transactional locking; never grant kernel addresses just because a selector
can describe them. Record the observed cause and final verification here
and in `build/codex/fx-dpmilock-report.md`.

## Observed refusal and implementation

SETUP could not reach music initialization on the host. The current unified
fork build stops when the sandbox rejects Open Watcom 1.9 `wmake` with
`Bad system call`; the available cached fork builds do not match the current
185 pinned sources (eight files differ). The pinned FreeDOS 1.3 reference
guest does start SETUP on the production VM/DPMI path, but with x87 disabled
it exits with DOS/4GW exception 0Dh at 01EF:001E6289 (unrelocated
1:00020289). With x87 detection enabled, the instruction emulator stops at
FLDZ (`D9 EE`) at 01EF:001E5A78. Neither attempt captures the game's music
lock refusal. These are reproduction frontiers, not sanitizer failures.

The fallback is an independent Open Watcom DOS/4GW 1.97 LE client,
`src/probes/vm/dpmi_lock_dos4gw.c`, run by
`tests/host/dos/dpmilock.py`. It locks its relocated code (132 bytes), data
crossing page boundaries, conventional memory, and untouched 0501h memory
with both high and low size words populated. It also balances 260 nested
locks. No game bytes occur in either source.

Before the counter fix, the 256th lock of the allocated page fails:

```text
AX=0600 BX:CX=0024:8620 SI:DI=0000:0084 CF=1 AX(returned)=0600
linear=00248620 length=00000084 check=lock_saturated page=00248000
pool_state=resident pinned=70 limit=6144
```

The baseline `src/kernel/vm/dpmi.c:587` refuses a count of 255; the baseline
`dpmi_internal.h:206` stores it in a byte. The counter and its resize copy
are now 16-bit, matching the underlying pool pin-counter width, with an
atomic saturation check at 65535. The LE probe now reports `DPMILOCK PASS`;
code/data/conventional-memory locks already succeeded before the fix.
**The nested-counter defect is not established as Wacky Wheels' cause.**

Ordinary `klog` failure records cover immediate INT 31h refusals and delayed
0100h–0102h DOS completions. They preserve the returned 0.9 AX value; an
error field with bit 15 clear is a generic failure, as specified by section
4. Records include original BX/CX/DX/SI/DI, function, check, first failing
page, pool state, pinned pages, quota pages and pool error. Each published
function gets its first record independently, with at most three repeats
at least 1000 ticks apart. The VM-lifetime maximum is 312 records (77 rows
and one unknown-function bucket), unaffected by client teardown/reentry.

## Memory limit measurement and unresolved policy

The production default VM, measured by the focused host trap-path test,
has 6144 pool pages (25165824 bytes, 24 MiB). A single 0600h call pins the
entire available allocation: 6140 client pages plus the four already pinned
host-stack pages reach 6144 pinned pages. Unlock and teardown return the
pins/resources to baseline. There is no lower pool pin-count budget.

The [qemu-t23 profile](../design/hardware-baseline.md) specifies 512 MiB,
so the existing fixed pool equals 3/64 (4.6875%) of its configured RAM. This
is a host measurement of the default VM limit plus a profile comparison;
**no QEMU available/reserved-memory ledger was collected**. The fixed limit
is `VM_POOL_CAP` in `dosvm_memory.h:7`, applied in `dosvm_xms.c:132–133`.
It is separate from each page's nested lock count.

No physical-memory fraction or VM quota was changed. The directive's
claim that f0-42 supplies a numeric lockable-memory fraction could not be
confirmed in the checked contract or Resource Kit topics. The lead must
resolve that value/source and the associated address-quota policy before
this part of scope 3 can be closed. The instrumentation is ready for the
lead's original-title replay.

## Verification boundary

The focused test completes 64689 checks, including 16/32-bit selector bases,
260 nested locks surviving 0503h relocation, range/first-invalid-page/count
refusals, injected partial pin failure with rollback, and independent
function log budgets. The complete DOS VM run reports 66155670 checks
passed; the six disk-trace scenarios also complete. The independent LE
client completes all five regions and returns to an idle shell without an
unexpected CPU event. Those sanitized processes then exit with LSan's
fatal final thread-scan error under the sandbox; leak checking stays enabled,
and these runs are not green sanitizer exits.

The requested audio, H57 and latency commands, their exact statuses,
supplemental checks, and remaining lead work are recorded in
`build/codex/fx-dpmilock-report.md`. H57 has no completed functional
assertions in this environment and is not classified as a sanitizer issue.

Audio completes 58756603 production checks; supplemental execution of the
remaining unchanged recipe completes recovery/late/PCM/arithmetic/cost/MIDI
assertions and i686 guards, retaining leak detection and the four nonzero
LSan exits. The latency suite exits 0: 16 tests in 108.498 seconds, with
one repository-reported ASan/LSan skip after its UBSan policy checks.
The changed production units and DOSVM unit also compile for i686 with
kernel flags, `-Werror` and the 4 KiB stack-frame warning bound.
