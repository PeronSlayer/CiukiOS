# fx-war2lag: Warcraft II monitor latency

Research started on 2026-11-13. Scope: host implementation and tests for
`docs/directives/fx-war2lag.md` (in git history); runtime acceptance belongs to the lead.

## Sources and constraints

- Microsoft, *Windows 98 Resource Kit*, chapter 25, local read-only
  `build/rskt/wrkc25_3.htm` (Running Games) and `wrkc25_5.htm` (MS-DOS
  applications): game priorities and video port monitoring are managed by
  Windows; DOS applications run preemptively in separate VMs. Full-screen
  presentation is distinct from restarting in exclusive MS-DOS mode.
  Chapter 27, `wrkc27_3.htm`, documents idle sensitivity.
- Microsoft, [Virtual Device Adaptation Guide, chapters 24–25](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/):
  foreground/background time-slice weights differ from execution priority
  and interrupt-driven execution boosts. This older DDK explains the VMM
  distinction; it does not establish numerical Windows 98 time budgets.
- [Open Watcom 1.9 Programmer's Guide](https://open-watcom.github.io/open-watcom-1.9/pguide.html),
  DOS/4GW interrupt and DPMI sections: under an external DPMI host that host
  supplies DPMI services and virtual memory. Preserve installed interrupt
  handlers, register translation and virtual interrupt state when reducing
  monitor overhead.
- DPMI Committee, [DPMI 0.9 and MS-DOS API Extensions](https://www.pcjs.org/documents/specs/dpmi/):
  DOS API reflection and protected-mode interrupt hooks remain compatibility
  boundaries. These are Win9x/V86 DOS sessions, not Windows NT NTVDM.

The current scheduler already gives a full-screen foreground DOS VM base
priority 9 and a bounded foreground reservation (see
[fx-dossched](fx-dossched.md)). The supplied sample confirms base/effective 9
for its worker. Do not raise priorities or bypass device deadlines based on
this capture alone. No memory limits or hardware register sequences need
to change.

## Hardware observations

The private trial log was read in place. Only derived measurements and line
references are recorded here. The session is generation 49903, pid 25,
lines 13682–15456 of the supplied trial.

| Sample | Log lines (CPU/share) | Guest us | Monitor us | Off CPU us |
| --- | --- | ---: | ---: | ---: |
| 1 | 13857–13858 | 290947 | 1730500 | 2978553 |
| 2 | 14330–14331 | 215451 | 1558573 | 3225976 |
| 3 | 14511–14512 | 798786 | 3210124 | 993090 |
| 4 | 14735–14736 | 663562 | 1563027 | 2777411 |
| 5 | 14901–14902 | 1293924 | 2714250 | 991826 |
| 6 | 15044–15045 | 881899 | 3447315 | 670786 |
| 7 | 15182–15183 | 1464547 | 2551488 | 983965 |
| 8 | 15317–15318 | 1566559 | 2538141 | 895300 |

Samples are approximately five seconds, including loading and changes
between a window and full screen; they are not individual frame timings.

- VGA I/O costs peak at 858018 us for 1287 exits in sample 6 (line 15062),
  including port 3DAh at 522043 us/673 exits and DAC data at
  235517 us/404 exits (15075–15083). The handler batches retrace polling and
  palette loops; these are costs per burst, not costs of a single physical
  byte access. Samples 7/8 use 7332/5061 us of VGA I/O. Bank changes remain
  a much smaller part of the recorded vector costs.
- Samples 7/8 have 34407/34110 PM interrupt exits costing
  1059128/1049085 us; the leading PM vector is 21h and its last function
  is AH=2Ch. The vector ranking aggregates all functions of the vector;
  it is not an AH=2Ch-only counter. The fast-control summaries show zero
  fast time calls despite many fast flag instructions.
- At 14269–14293, the one CPU diagnostic window shows substantial BIOS
  input activity: 192470 us of device work, 105 budget overruns and
  4665 us maximum consumed work. This is loading/transition evidence;
  there is no equivalent scheduler window covering samples 7/8.
- At 14837, a DSP interrupt took 201185 us to enter, with 192 observations
  while virtual IF was clear and 20 while descheduled; another interval at
  15231 reached 13040 us. Those counters aggregate all pending blocks in the interval;
  they do not apportion this particular maximum. Physical transport counters remain at zero halts/underruns;
  guest source underruns occur during startup (715 at 14380).
- PIT service stays near 1000 periods per five-second steady sample, with
  divisor 5966; lost IRQ0 edges remain zero and owed requests stay bounded
  at two. Clock inline/signalled totals are cumulative, not spike durations.
- Repeated `record_overflow length=260` errors replace the live virtual IF
  snapshot immediately after the tracker row. These lose evidence needed
  to distinguish disabled guest interrupts from service/preemption delays.
  `output.c` retains disk-only routing for the overflow record, so an
  overflow is not by itself proof of blocking UART output.

## Implementation decision

The counted DAC loader already recognizes a resident, store-free byte loop.
Its inner loop nevertheless invokes the full x86 instruction decoder for
one known `INC` per palette component. Remove that repeated decode while
retaining the same source validation, scalar port callback, six-instruction
budget, per-component interrupt/lease checks and final native DEC/JNZ.
This reduces avoidable monitor work during palette-heavy intervals; it does
not change VGA transport, guest timing, interrupt policy or scheduler shares.
Unsupported loops keep the existing decoder.

The flags are those of 32-bit INC: preserve CF, set OF/SF/ZF/AF/PF from the
incremented pointer, and preserve other flags. Reference: Intel
[SDM Volume 2A, INC](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366621.pdf).
The host regression compares against native host INC, including signed
wrap, and bounds full decoder invocations for a palette.

Split the overflowing live IF record into bounded records preserving every
counter. Test maximum-width counter values against the actual 240-byte
wire limit. This repairs missing evidence; it is not itself a latency fix.

The time-query shortcut mismatch and the isolated 201 ms guest IRQ delay
remain separate observations pending evidence from the next hardware run.
A supplemental attempt to inspect the real demo using existing read-only
DOS fixtures could not boot: those fixtures lack the query DPB bank required
by the current native IFS. No fixture image was built or altered.

## Verification boundary

The unchanged DOS host suite was attempted with default leak detection.
LeakSanitizer fails under this sandbox's ptrace restrictions; those exits
are not successful sanitizer runs. Supplemental plain runs must be reported
separately. No QEMU, systemd scope, canonical image build, commit or diary
edit is part of this implementation.

## Host result and hardware follow-up

A plain host replay of a 768-component palette enters the general decoder
3 times, against 771 with the old source. The loop still performs every
component write. The new test checks EBX/ESI/EDI, both carry states, nibble
and byte carries, signed pointer wrap, unchanged upper EAX and the native
CPU's INC flags. Existing scalar-reference palette, source-page and all
15 interruption guards also pass. Maximum-width IF counters now survive
in three records of at most 240 bytes; the old format fails that regression.

The ASan/UBSan IRQ accounting work test passes with a worst phase of 251
instrumented blocks, below its existing 256-block limit. All added IF
formatting runs after physical interrupts have been restored. The publication adds two bounded disk
records per sample (eight per five-second interval with four active VMs).
The production stalled-drain regression retains all records in 255 of its
256 existing slots; no recorder capacity changes.

Hardware pause reduction remains unmeasured. The lead should compare a
palette fade/intro and active gameplay on the new image, retain its SHA-256,
and check the same generation's VGA costs, counted DAC components, guest
share and DSP boundary-to-entry delays. Confirm that `vm_perf_if` clock/depth,
enable/retired and expired/IRQ rows are present without overflow. If the 201 ms
virtual-IF delay or the zero fast time-query count persists, collect a
matching guest replay/trace before changing interrupt or scheduling policy.
