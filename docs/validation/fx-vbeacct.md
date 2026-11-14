# Direct VBE full-screen memory accounting

Directive: `docs/directives/fx-vbeacct.md`. Implementation and exact host
verification commands: `build/codex/fx-vbeacct-report.md`.

## Research and accounting decision

- [VESA VBE/Core 2.0, revision 1.1](https://www.phatcode.net/res/221/files/vbe20.pdf),
  functions 00h and 01h, and [VBE/Core 3.0](https://pdos.csail.mit.edu/6.828/2012/readings/hardware/vbe3.pdf),
  functions 00h/01h (printed pages 28 and 38): controller memory capacity,
  mode pitch/height and the physical framebuffer address are distinct.
  Mapping a framebuffer does not imply allocating the implementation's
  maximum supported capacity in RAM.
- [DPMI 0.9/1.0, function 0800h](https://www.delorie.com/djgpp/doc/dpmi/api/310800.html):
  device mapping may return an existing virtualized mapping; it need not
  allocate another RAM buffer. CiukiOS continues to expose its VM-local
  video token and validated temporary LFB mapping.
- Microsoft *Windows 98 Resource Kit*, chapter 28, “Memory Paging”
  (`build/rskt/wrkc28_4.htm`, owner's local text): pages acquire physical
  residency on demand. This supports distinguishing commitment from
  resident frames; it supplies no requirement to keep residency constant
  across a first write to a different, ordinary pool page.
- [DOS/DPMI accounting contract](../design/dos-dpmi-contract.md), “F3-46
  pageable pool” and “101-d direct VBE amendment”: retained VBE RAM stays
  pinned and charged during direct full screen. Entry, frame transfers and
  revocation must preserve its pages, mappings, resident/pinned counts and
  commitment. Ordinary pool first touch may allocate a frame.

Repository comparison: `dosvm_vbe_init()` computes the per-VM capacity from
its offered modes, with a 1 MiB legacy minimum. `dosvm_vbe_backing()` allocates
and pins that capacity. `DOS_VBE_BYTES` is now the 16 MiB upper bound, not
the allocation size. The native full-screen test still writes at
`vbe_buffer.base + DOS_VBE_BYTES - 1`: with a legacy-only inventory this is
15 MiB beyond its allocated video buffer, inside the VM's ordinary pool.
`transfer()` resolves that pool page on demand and correctly charges a frame
and mapping. The strict no-change assertion remains the correct expectation
for accesses confined to the allocated video buffer.

The test should address the allocated buffer's end, retain the strict
accounting assertion, and distinguish that ordinary first-touch case from
direct-LFB activity. No production accounting policy change follows.

## Regression boundary

Read-only Git source snapshots exercise the real native test with its original
assertion, selecting only `test_101_native()` in the scratch harness's main.
The snapshot probe adds counter diagnostics, with AddressSanitizer and
UndefinedBehaviorSanitizer enabled. The original native test completes on
`57ed2c6df` (`wt/beta-img44`, also the parent of `991ba7dc6`). On img45b,
`dd6a10f74`, the first 101h frame changes:

| Counter | Before | After |
| --- | ---: | ---: |
| Used physical pages | 5515 | 5516 |
| User mappings | 528 | 529 |
| Pool resident pages | 256 | 257 |
| Pool pinned pages | 256 | 256 |
| VM commitment, bytes | 50331648 | 50331648 |

The first-parent boundary is `b3c39f6aa` (before the EDID merge, native
assertions complete) to `ec179432f` (EDID merge, assertion fails). The
introducing implementation commit is **`991ba7dc6` (`fx-edid`)**, which also
fails in isolation on its own parent `57ed2c6df`. Its header change expands
`DOS_VBE_BYTES` to 16 MiB, and its VBE backing code keeps per-inventory
allocation. Img45b already contains the failure: the subsequent img46 merges,
including `fx-regrelease`, did not introduce it. `fx-war2b` is already merged
at the passing `b3c39f6aa` boundary.

The extra frame is ordinary demand-zero pool RAM touched by the test's
out-of-buffer write. It is not a second scanout buffer or lost retained RAM.
All probe process exits are additionally blocked by LeakSanitizer's inability
to inspect threads under this sandbox's ptrace restrictions. A completed
native-test marker establishes assertion coverage, not a clean sanitizer exit.

## Corrected coverage

The native test covers all four legacy modes at both cache settings with
1 MiB legacy backing and with 3 MiB backing selected from a 1024x768x32
EDID inventory. The tail store/read and offscreen dirty-bit probe use the
allocated buffer size. Entry rollback checks only the borrowed visible
aperture, then verifies every retained PTE. Strict accounting checks remain
after a frame and also run after return and entry rollback; destruction checks
the global empty-VM ledger and resource counters. The race tests still run.

The focused current-tree probe completes all 16 combinations and the
revocation races (`NATIVE CHECKS PASS checks=522606`). Every checked counter
stays equal at each frame, return and rollback boundary; both backing sizes
finish with an empty VM ledger. LeakSanitizer still prevents a successful
process exit in this sandbox. Full DOS-group results are in the implementer
report; integration requires a sanitizer-capable host run.

The canonical `host_kernel_tests.sh --dosvm` run completes all 24 groups:
13 pass and 11 fail. The original VBE assertion is gone. `dosvm-default`
then stops in the following `fx-22` Alt+Enter coroutine assertion (line 63);
that assertion also reproduces with `CIUKI_VM_FX22=1`, without running the
native VBE test. Standalone `dosvm-dosvga` retains its baseline bitmap failure
(line 5), and nine other groups report LeakSanitizer restrictions. Selecting
`CIUKI_VM_101_NATIVE=1` from the canonical compiled binary completes all 16
cases and the race checks before the LeakSanitizer exit error. No green full
suite or hardware result is claimed.
