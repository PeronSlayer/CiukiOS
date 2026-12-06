# fx-bciwc — write-combining mapping of the Savage BCI window, qualified by a word-order test on the hardware

Directive `docs/directives/fx-bciwc.md` (2026-12-06). Worktree `wt/bciwc` from `ddc9337bd` (the integrated upd13m
tree). Owner decision 2026-12-06 11:25: map the BCI command window write-combining, a deliberate deviation from
upstream (listed in `docs/validation/fx-mesasavage.md`, "Deviations from upstream driver behaviour").

Nothing here was run in QEMU or on hardware. Every figure about the hardware is an expectation taken from
`docs/validation/fx-q3cpu3.md` (55 ns a word uncached in front of an empty queue, an estimated 15-25 ns
write-combined); the trial machine has to give the real ones (section 9).

## 1. What upstream does, and what changes

- Linux v6.1.100 `drivers/gpu/drm/savage/savage_bci.c` (pinned copy `third_party/linux-savage-drm/savage_bci.c`,
  <https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_bci.c?h=v6.1.100>):
  - `savage_driver_firstopen` 586-657 maps the MMIO range, which holds the BCI window, with
    `drm_legacy_addmap(..., _DRM_REGISTERS, _DRM_READ_ONLY, ...)` (641-643): uncached. Only the frame buffer and
    the aperture are `_DRM_WRITE_COMBINING` (647-655).
  - The comment "Don't make MMIO write-cobining! We need 3 MTRRs." (600-601) is about the Savage3D series, whose
    BAR0 holds frame buffer, MMIO and aperture: the three `arch_phys_wc_add` ranges leave the 16 MiB with the
    registers out. It states the intent for every chip: the registers are not write-combined.
  - `savage_fake_dma_flush` 523-558: `BEGIN_BCI(used)` then one `BCI_WRITE` a word (549-551), `*bci_ptr++`
    ascending from the window start (`savage_drv.h` 520-527).
- xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/src`,
  <https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/tree/xf86-video-savage-2.3.9/src>):
  `savage_driver.c` 3039-3052 maps the MMIO region `VIDMEM_MMIO` and sets `BciMem = MapBase + 0x10000`; ChangeLog
  1121 "Make sure MMIO region is mapped VIDMEM_MMIO, not VIDMEM_FRAMEBUFFER". `savage_bci.h` 48 `BCI_RESET`
  rewinds the write pointer to the window start: the chip does not decode the offset, the window is a FIFO port.
- No vendor documentation of the BCI window's bus behaviour is public (the Savage databooks are not), and no
  Windows-driver evidence of write combining on the BCI was found: the S3 display driver binary this repository
  cites for other sequences was not examined for its mapping types in this lane. The deviation therefore rests on
  the processor's documented rules and on a functional test on each machine, not on a vendor statement.

**The deviation.** On a machine that passes the qualification of section 5, the words of the faked-DMA feed are
written through a second mapping of the first 64 KiB of the BCI window that is write-combining. The words, their
order and their offsets are upstream's. The register mapping stays uncached and is still used for every register,
for the 2D driver's BCI words and for the part of a burst that does not fill a buffer line. Everywhere else
(qualification failed, no write-combining mapping, the switch) the store is the loop of before.

## 2. Sources on write combining

- **Intel SDM Vol. 3A**, chapter "Memory Cache Control" (chapter 12 in the edition the repository's comments
  cite, 11 in earlier ones; the text checked for this lane is the copy at
  <https://xem.github.io/minix86/manual/intel-x86-and-64-manual-vol3/o_fe12b1e2a880e0ce-419.html> and the two pages
  after it, labelled Vol. 3A 11-7 to 11-8; current edition: <https://www.intel.com/sdm>):
  - the WC type (11.3): "If the WC buffer is partially filled, the writes may be delayed until the next occurrence
    of a serializing event; such as, an SFENCE or MFENCE instruction, CPUID execution, a read or write to uncached
    memory, an interrupt occurrence, or a LOCK instruction execution."
  - 11.3.1 "Buffering of Write Combining Memory Locations": a full buffer leaves in one burst transaction (32
    bytes on the P6 family); a buffer with invalid bytes leaves as partial writes "one chunk at a time, where a
    'chunk' is 8 bytes"; "The WC memory type is weakly ordered by definition"; "Ordering is not maintained between
    the successive allocation/deallocation of WC buffers"; "there is no guaranteed ordering between successive
    partial writes"; the eviction protocol is implementation dependent.
  - Table 11-7 (page 11-15), PAT processors: MTRR UC with PAT WC is WC; MTRR WC with PAT UC is UC; MTRR WC with
    PAT UC- is WC. Table 11-6 gives the Pentium II the same result from the page bits (PCD and PWT both set: UC).
  - 11.12.4 "Programming the PAT" (page 11-35): mapping "a single physical page ... to two or more different
    linear addresses, each with different memory types" is not recommended; the stated hazard is that "a WC page
    must never be aliased to a cacheable page because WC writes may not check the processor caches".
- **Intel SDM Vol. 2B, SFENCE** (<https://www.felixcloutier.com/x86/sfence>): "Orders processor execution relative
  to all memory stores prior to the SFENCE instruction. The processor ensures that every store prior to SFENCE is
  globally visible before any store after SFENCE becomes globally visible."
- **AMD Athlon Processor x86 Code Optimization Guide**, 22007J, August 2001, Appendix C "Implementation of Write
  Combining", pages 231-235 (<https://kib.kiev.ua/x86docs/AMD/Optimization/22007J-Athlon_code_optimization_guide.pdf>):
  the processor "combines multiple memory-write cycles to a 64-byte buffer"; "Only one line-sized buffer can be
  open for write combining at a time"; Table 9, completion events: a non-WB write outside the buffer, I/O,
  serialising instructions, flushes, "Any instruction or processor operation that requires a cache or bus lock
  closes write combining before starting the lock", a UC read; Table 10: a full buffer is one Write-Quadword
  command.
- **Linux v6.1 `arch/x86/include/asm/barrier.h`**
  (<https://github.com/torvalds/linux/blob/v6.1/arch/x86/include/asm/barrier.h>): "Force strict CPU ordering. And
  yes, this might be required on UP too when we're talking to devices."; 32-bit `wmb()` is
  `ALTERNATIVE("lock; addl $0,-4(%%esp)", "sfence", X86_FEATURE_XMM2)`: SFENCE only with SSE2, a locked add on
  every older CPU, the Pentium III included.
- **How other drivers use write combining on command paths** (pinned copies in `third_party/`):
  - Matrox, Linux `mga_dma.c` 154, 193, 210 with `mga_drv.h` 219 (`#define mga_flush_write_combine() wmb()`): the
    primary DMA buffer is write-combined memory the chip reads by address; the fence comes before the register
    write that tells the chip how far to read. An addressed buffer, not a FIFO port: order inside it is free.
  - Intel i810/i830/i915, Linux `drivers/char/agp/intel-gtt.c` 230, 894, 957, 1109 and
    `i915/gem/i915_gem_domain.c` 71: write-combined GTT and ring memory, `wmb()` before the chip is told. Again
    addressed memory.
  - 3dfx Glide (`third_party/glide3x`): `P6FENCE` is `xchg eax, p6FenceVar`, a locked operation
    (`glide3x/cvg/init/sst1init.h` 116-145: "P6 Fencing ... required for the certain things on the P6"). The
    Voodoo2 FIFO writers fence inside a packet (`cvg/glide3/src/fxglide.h` 445 `P6FENCE_CHECK if (i & 2)
    P6FENCE`); the Banshee/Voodoo3 command FIFO is addressed memory whose hardware counts the holes that
    out-of-order writes leave, and Glide fences every 64 KiB for it (`h5/glide3/src/fxcmd.h` 286-299, "Due to a
    feature in the hole-counting hardware, we must fence every 64K writes").
  - xf86-video-mga 2.0.1 `mga_driver.c` 1259 `usleep(4);  /* twart write combination */`.
  - Conclusion: write combining with fences on a command path is established practice, but every case above
    either addresses a buffer (the chip tolerates any arrival order between fences) or fences inside the packet
    on the P6. The Savage BCI is the second kind: a port. So the fence here follows every buffer line.

## 3. Design

| Part | Where |
| --- | --- |
| The store rules and the line store | `src/kernel/drivers/video/s3savage/bci_wc.h` (`bci_wc_line` 140, `bci_wc_lines` 155, `bci_wc_line_words` 96, `bci_wc_fence` 114) |
| The second mapping | `src/kernel/core/vmm.c` `vmm_alias_device_wc` 482 (`include/ciuki/mm.h` 113-117): PAT index 1 (PTE PWT) where `mtrr_pat_write_combining()` holds; otherwise a WC variable MTRR over exactly the 64 KiB (`mtrr_device_write_combining`, a power of two, aligned) with a UC- PTE; otherwise nothing. Device memory only; the uncached register mapping (PCD and PWT) is untouched and stays UC under either method (section 2, the tables) |
| Hardware side of the owner | `owner.c` `hw_bciwc_map` 2876 (the CPU's buffer line from CPUID, the fence kind, the 64 KiB window at BAR0 + 0x10000), `hw_bciwc_unmap` 2869, `hw_write_bci_wc` 2905; the alias goes with the register mapping (`register_idle` 3176, the sweep's revoke 4408), comes back at the next activation of a qualified machine (`bciwc_registers` 1478, called at 2620) and its window is returned at module exit (4464) |
| The feed | `owner.c` `fifo_send_budget` 1179: `bciwc_use` 1174 selects the store at 1199; every other writer (the DDX through `write32`, the packets of `send_bci_domain`) is unchanged and uncached |
| The qualification | `owner.c` `savage2d_bciwc_qualify` 1407, `savage2d_bciwc_switch` 1394; `render3d_stream` 1264 gained `span` (the burst handed to the FIFO as one span, as the deferred queue's spans are) |
| The 3D owner's step | `savage3d_owner.c` `bciwc_step` 1622 with its durable attempt `bciwc_marker` 1607; called from the SuperSavage qualification at 1942 and from the family admission at 2130, in both after 3D is admitted and before the claims go back |
| Records | `[3d] bciwc ...` (`savage3d_owner.c` 1655), `[3d] store-path ...` (2631); `apps/hwreport/log_schema.inc` regenerated |
| State | `savage2d.h` `struct savage_bciwc` 169, `struct savage_bciwc_target` 59 |

The buffer line (`bci_wc_line_words`): CPUID.1:EDX[19] (CLFLUSH) gives it (EBX[15:8] x 8 bytes: Pentium 4,
Pentium M, Athlon 64 and later, 64 bytes); without it the Intel P6 family (Pentium Pro, II, III) has 32 bytes
(SDM 11.3.1) and the AMD Athlon and Duron 64 (22007J Appendix C). Any other CPU: unknown, no write-combining
path (`reason=wc_line`).

## 4. The ordering argument

The chip takes BCI words in bus order. Write-combining memory promises no order between buffers and none between
the chunks of a part buffer. The store therefore never has more than one buffer in use and never lets a part
buffer leave:

1. **Whole lines only.** Only groups of `line_words` words at a line-aligned offset go through the alias (the
   window is page aligned and every burst starts at the window, as upstream's). A burst shorter than a line, and
   the tail of a longer one, are written through the uncached mapping, after the last line's fence.
2. **A fence after every line**, before the next store: Linux's `wmb()` (SFENCE with SSE since fx-q3fps4,
   SSE2 before it; a locked add otherwise; see "fx-q3fps4: SFENCE keyed on SSE" below; both are in the SDM's and AMD's lists of events that write the buffers out). With one buffer in use
   and all its bytes valid, what leaves is one burst transaction (SDM 11.3.1; AMD Table 10 rule 1).
3. **Nothing between the stores of a line.** The line's words are loaded into locals before the first store, so
   no cache miss or page walk of the source falls inside the line. Interrupts are off from the first store to the
   fence, because an interrupt is one of the events that write a part buffer out (as unordered chunks). The
   window is 8 or 16 stores and one bus burst; the kernel's safe point (`hw_poll_bulk_point`) is offered between
   lines only. The feed writes only into proven FIFO room (fx-q3cpu3), so the chip does not hold the bus inside
   the window.
4. **Hence at every wait and hand-over nothing is pending.** When `hw_write_bci_wc` returns, no word is in a WC
   buffer. Every point the directive names comes after such a return, with all words on the bus in order: the
   MM48C60 credit read and the shadow-page read of `fifo_space`, the WAIT and event tag of a fence (themselves
   words of the same feed), the event and idle waits, the DDX's 2D words and registers, and a hand-over to another
   task (preemption happens between calls or at the safe point between lines). The flush is not left to each
   wait site: there is no site that could forget it.
5. **Between the mappings.** A UC store after the fence is behind every combined word; a later combined store
   enters a buffer only after the earlier UC store left the store buffer for the bus (stores retire in program
   order; UC accesses "are executed in program order without reordering", SDM 11.3).

What this does not prove is that the bridge and the chip keep the word order inside one burst transaction, and
that the chip accepts burst writes on its FIFO port at all. No document says so. That is what the qualification
measures on each machine.

## 5. The qualification

`savage2d_bciwc_qualify`, once a boot, as the last step of the 3D qualification (both admissions), with the
probe's claims and its linear mapping of the 3D heap, inside the presenter's 3D section, before any client exists.

- **Functional test.** A burst is n copies of Mesa's clear (Linux `savage_state.c` `savage_dispatch_clear`:
  `0x4bcc8c00`, offset, descriptor, colour, X_Y, W_H; six words) into one 32-bit linear row of the heap (its first
  page, descriptor `0x10200400`, the heap's own fill descriptor). Command i fills the pixels [i, n) with colour
  i, so pixel x reads colour(x) only if every command ran complete and after all the commands before it. Two
  commands exchanged leave the earlier colour; mixed words draw something else or stop the engine. Six-word
  commands in 8- or 16-word lines put a line boundary at every position inside a command.
- **Through the production path.** Each burst is one span handed to `fifo_send_budget` (so `hw_write_bci_wc`
  writes it, in chunks of FIFO room, up to a faked-DMA page), fenced with WAIT and an event tag and proven
  complete like any stream, then read back by the CPU.
- **Sizes:** 4, 12, 20, 44, 84, 170, 171 and 255 commands (24 to 1530 words: three lines to more than a page, the
  171- and 255-command bursts ending in a second chunk and an uncached tail). A different colour set per burst.
- **Control first.** Round 0 sends the bursts uncached. A wrong row there means the test does not hold on this
  chip: `reason=control`, nothing was combined.
- **Then six rounds through the alias**, smallest bursts first, stopped at the first burst with a wrong pixel
  (`reason=word_order`) or at an engine that did not complete (`reason=timeout`; the stream's hang path, CR66
  reset included, contains it and the 3D owner withdraws 3D for the boot as for any hang of its qualification).
- **Pass:** 48 bursts, 27360 words, no wrong pixel. `[3d] bciwc result=on`.
- **The engine as it was found.** The write mask and the PBD/SBD descriptors (MM8128, MM8170-817C, halfword
  readback) are read before the first burst and given back after the last with the packet every 3D job uses
  (`savage2d_drm_restore`), whatever the result; an engine that does not take the give-back has faulted
  (`reason=restore`).
- No pixel oracle gates anything else: the test compares what the engine drew with what the same engine must
  draw from those commands in order.
- **Damage bound of a failing machine.** A machine that reorders receives wrong commands until the first bad
  burst is read back. The colours are 16-bit values: read as a size they have no rows, read as a position they
  are row 0. Wrong pixels outside the row cannot be excluded; they happen once, at one boot (next paragraph).

**Remembered.** For the boot in the engine (`bciwc.state`: later modes, cached admissions and every client use
the result without a new test; the alias is re-mapped with the registers). Across boots by a durable attempt,
key `bciwc`, file `accel-bciwc-<vendor>-<device>.cfg` in the SETTINGS folder (the mechanism of the shadow page's
attempt, `attempt.c`): begun before the first word, ended after a pass or a refusal that combined no word. A
machine that froze in the test, whose engine did not complete a combined burst, or that showed a wrong pixel keeps
the file; later boots then run uncached without testing (`reason=previous_attempt`). The file is not among the
driver's declared attempt files: it never blocks 2D or 3D.

**Switch.** Boot option `bciwc=0`: uncached, no test, no attempt file. `bciwc=1`: test again although an earlier
attempt's file is retained (it is ended by a pass). Default: test unless a file is retained.

## 6. Records

- `[3d] bciwc result=on|off|deferred reason=... method=pat|mtrr|none line=8|16 bursts=N mismatches=N control=N
  words=N us=N switch=auto|0|1 marker=clear|retained|none|error|end_error error=E`, once a boot. Reasons: `pass`,
  `word_order`, `timeout`, `control`, `control_engine`, `restore`, `no_wc_mapping`, `map_failed`, `wc_line`, `switch_off`,
  `previous_attempt`, `marker_store`; with `result=deferred` (nothing decided, uncached until a later full
  admission): `enter`, `busy`, `refused`. `error` is nonzero with `timeout`, `control_engine` and `restore` (a burst
  or the give-back that did not complete; 3D is withdrawn for the boot, report reason `bciwc_hang`).
- `[3d] store` is unchanged (it is at the length limit of a record: `mesa_perf_records_test.c` bounds every
  record at 255 characters). On a machine with `result=on` it is followed every second by
  `[3d] store-path pid=N path=wc|uc method=pat|mtrr line=N wc_words=N uc_words=N`: `path=wc` while the alias is
  mapped; `wc_words` the words of whole lines, `uc_words` the rest (short packets, tails, fences). The ns per word
  of `[3d] store` (`direct_us`/`direct_words`, `queue_us`/`queue_words`) then measures the write-combined store.
  A machine without the record writes uncached.
- Core records already present: `[mm] pat write-combining result=...` (boot) and, for the MTRR method,
  `[mm] mtrr device wc base=... size=65536 ...`.

## 7. Host tests

| Test | What it shows |
| --- | --- |
| `tests/host/test_savage_bciwc.py` -> `savage_bciwc_test.c` | The production `hw_write_bci_wc` (cut out of `owner.c`) and `bci_wc.h` on a bus model with four WC buffers that evicts buffers in any order and part buffers as reversed 8-byte chunks, with interrupts and safe points that drain: 1024 ordered runs (32 burst sizes x 16 seeds x 32- and 64-byte lines), nothing in a buffer at any access, only bursts on the bus. The same code **without the fence** is reordered in every multi-line burst and leaves words pending at the following access; **without the interrupt masking** an interrupt inside a line reorders it; **without the whole-line rule** (a WC copy with one final fence) lines and tails are reordered. `bci_wc_line_words` for nine CPU classes |
| `test_savage_bciwc.py` -> `savage_bciwc_owner_test.c` (ASan/UBSan, production `owner.c`) | Mapping choice as the owner sees it (PAT, MTRR, none, failed, unknown line); pass with 8- and 16-word lines, with and without COB pages; a narrow row; two lines exchanged in a combined burst -> `word_order`, stopped at that burst, alias revoked, engine still active; control that does not hold -> `control`, nothing combined; a combined burst that never completes -> error, `timeout`, hang path taken; the same in the control round -> `control_engine`; `bciwc=0`; work in flight -> `-EBUSY`, nothing decided; client words combined only after a pass and while the alias is mapped; stop and re-activation |
| `test_savage_bciwc.py` -> `mtrr_test.c` `device_alias_tests` (also `scripts/test/host_kernel_tests.sh`) | `vmm_alias_device_wc` on the production `vmm.c`/`mtrr.c`: PAT -> PWT pages, no MTRR pair; no PAT -> one WC pair over exactly the 64 KiB and PCD pages; neither, or the device pair taken -> nothing mapped; refused shapes; the register mapping keeps PCD and PWT in every case |
| `test_render3d.py` `RenderTests.test_owner` variants 93-99 (production `savage3d_owner.c`, family admission) | The step: the row it lends, the presenter section, the attempt begun before and ended after a pass, kept after a wrong pixel; an earlier boot's attempt (no test); `bciwc=1` over it; a hung burst withdraws 3D (`reason=bciwc_hang`) and keeps the attempt; `bciwc=0` (no test, no file); work in flight (`result=deferred`, attempt ended, 3D admitted); the record's text |
| `test_q3perf3.py` `test_driver_records` | `[3d] store-path` after `[3d] store` on a qualified machine only, counters per second, every record within 255 characters |

Regression property: on the base tree the store has no fence because it has no write-combining path; the three
"taken away" runs of `savage_bciwc_test.c` are the failing counterparts of each rule.

Suite results: `build/codex/bciwc-report.md`.

## 8. Found on the way

- `tests/host/render3d_cds_bridge.c` defined `u32_gdi_resident_surface` and `u32_free` twice on the base (two
  lanes' stubs met in the upd13m merge), so `RenderTests.test_owner` did not compile. The first pair is removed
  (the fx-savprobe pair is kept).
- `[3d] store` with realistic counters is longer than 255 characters (229 with every counter at zero). The record
  test only sees it with zeros. Not changed here.
- `tests/host/test_display_driver_names.py` `test_generic_sources` fails on the base for
  `src/kernel/core/pci_irq.c` (vendor names in a generic source). Not touched here.

## 9. What the trial machine has to show

1. Boot log (round 2, section 11): the trial machine's Pentium III-M (family 6, model 0xB) is a PAT-erratum part,
   so the alias takes the WC MTRR: `[mm] mtrr device wc base=c0110000 size=65536 uc=0 result=ok programmed=1`, then,
   after the 3D probe, `[3d] bciwc result=on reason=pass method=mtrr line=8 bursts=48 mismatches=0 control=8
   words=27360 ... marker=open cpu=6b<stepping> error=0`. `result=off reason=no_wc_mapping` after
   `[mm] mtrr device wc ... result=range-in-use` means the BIOS covers the window with its own MTRR: no WC, safe.
   Any `result=off` names why; `word_order`, `timeout`, `control_engine`, `restore` and a freeze leave
   `accel-bciwc-5333-<device>.cfg` in the SETTINGS folder and the machine on the uncached path.
   `result=deferred` fails the trial item (the step must run on the SuperSavage path).
2. Quake III and Half-Life: `[3d] store-path ... path=wc` every second, `wc_words` far above `uc_words`.
3. `[3d] store`: `direct_us * 1000 / direct_words` and `queue_us * 1000 / queue_words` against upd13k/upd13m
   (about 55 and 99 ns a word). The expectation is 15-25 ns; the number decides whether the deviation stays.
4. `[3d] second` of both games against the previous package (frame time, `display_us`).
5. No `3d-hang`, no `[3d] engine_hang`, `rejected=0`, no wrong pixels in a long session of each game, Alt-Tab and
   a mode change included (the alias is revoked and mapped again with the registers).
6. Control: one boot with `bciwc=0` must give `[3d] bciwc result=off reason=switch_off` and the old figures.

## 10. Open risks

- **SMI and NMI inside a line.** They cannot be masked. One between the first store of a line and its fence
  writes the part line out as up to four (P6) or eight chunks, whose order the SDM does not guarantee. The window
  is a few tens of nanoseconds per line and the loads are done before it; whether the chunks of such an eviction
  do leave in order on a given CPU is not known and is not tested (it cannot be provoked from software). If the
  trial shows rare, unexplained engine hangs or wrong primitives only with `path=wc`, this is the first suspect.
  Round 2: NMIs are counted (`nmi_in_line=`) and a runtime fault on a qualified machine is contained (section 11).
- **The qualification is a sample.** 48 bursts prove that this bridge and chip took these bursts in order at
  boot, not every future burst under every bus condition (AGP traffic, a busy engine). The runtime evidence is
  item 5 of section 9.
- **The mixed alias** (UC and WC of the same device frames) is "not recommended" by the SDM; its stated hazard
  (a cacheable alias) does not apply, and the two views are ordered by the fence. `vmm_ioremap`'s rule against
  mixed aliases is deliberately not applied by `vmm_alias_device_wc`.
- **Without PAT, or on a PAT-erratum CPU** (round 2: Intel family 6 model < 15, the trial machine included) the
  method needs the single device MTRR pair (`mtrr_device_write_combining`: one device at a time). While the Savage
  path is on, a Voodoo board fitted in the same machine runs its FIFO uncached. A refused or faulted Savage path
  gives the pair back (section 11), so a Voodoo that asks later can still have it. A Voodoo that asked earlier
  keeps it, and the Savage then runs uncached.
- **The SuperSavage call site** of the step: covered since round 2 by `owner 65 bciwc` (section 11).
- **Suspend/resume:** the PAT is restored by the suspend path; a device MTRR pair lost over a resume would leave
  the UC- alias uncached, which is slower and still ordered.

## 11. Round 2 (2026-12-06): the independent review's findings

Review: `build/lead-scratch/bciwc-review.md` (SHIP WITH FIXES, commit `3b7d71fdf`). Each finding, the change and
its host test (every new test fails on the round-1 code; the two containment ones were checked by mutation).

- **F1 (build).** SAVAGE.CKM's FPU/SIMD audit (`scripts/build_kernel.py` `module_audit`) rejected the SFENCE of
  `hw_write_bci_wc`. `FPU_ALLOWED_PER_FUNCTION` now allows `sfence` in `hw_write_bci_wc` only (it runs only with
  CPUID.1:EDX[26], as Linux v6.1 `wmb()`), and `bci_wc_fence`, `bci_wc_line`, `bci_wc_lines` are
  `always_inline`, so the instruction stays in that function at every optimisation level. Test:
  `test_savage_bciwc.py` `audit_module` compiles `owner.c` with the kernel `CFLAGS` at `-O2` and `-O0`, runs
  `module_audit` (clean), and the audit without the new allowance reports exactly `hw_write_bci_wc: ... sfence`.
- **F2 (PAT erratum).** Linux v6.1 `arch/x86/kernel/cpu/intel.c` `early_init_intel` 309-319 clears
  `X86_FEATURE_PAT` on Intel family 6, model < 15 ("Page with PAT set to WC while associated MTRR is UC may
  consolidate to UC ... it is better to stick with setting WC in MTRR rather than using PAT on these CPUs";
  <https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/arch/x86/kernel/cpu/intel.c?h=v6.1>,
  fetched 2026-12-06). `mtrr_pat_wc_erratum` (`src/kernel/core/mtrr.c`) gives the same answer (the model with the
  extended-model bits), and `vmm_alias_device_wc` uses the WC MTRR, never PAT, on those CPUs. A BIOS MTRR over the
  window (`range-in-use`) leaves the machine without WC, which is safe. `[3d] bciwc` now carries `cpu=` (CPUID.1:EAX)
  and the method that was really used. The other PAT-WC users (`vmm.c` `VMM_CACHE_WC`, `linuxdrm/kernel.c`,
  `radeon2d/kms_host.c`, the framebuffer's PAT path) have the same exposure on P6 machines and are not changed
  here (a class audit for the lead). Test: `mtrr_test.c` `pat_erratum_tests` (Pentium Pro, II, III-M, Pentium M,
  Core Duo -> MTRR with the PAT MSR untouched; Core 2 Merom and Penryn, Pentium 4, Athlon XP, VIA C3 -> PAT; the
  BIOS UC pair over the PCI hole -> nothing).
- **F3 (runtime containment).** A pass keeps the durable attempt open (`marker=open`). On a qualified machine
  with write-combined words this boot, `render3d_hang` (before its reset and state replay) and `fault()` switch
  the feed to uncached for the boot (`owner.c` `bciwc_contain`: alias revoked, `state=-1`, `fault=runtime_hang|
  runtime_fault`). Outside the presenter, `[3d] bciwc fault reason=... method=... wc_words=N nmi_in_line=N
  path=uc next=uncached marker=retained` is recorded once (`bciwc_fault_record`), and the 3D owner's
  `bciwc_owed` (from `savage3d_attempt_owed`: the next 2D activation or the shutdown settle) gives the device
  MTRR pair back and writes `accel=attempt` + `bciwc=<reason>` into the attempt, which the registry's recovery
  never retries (`attempt.c` `marker_resettable`); the record's `fault` and `marker=retained` words make
  `attempt_recovery.h` refuse the retry even if the file write failed. Next boots: `reason=previous_attempt`,
  uncached, 3D kept, until `bciwc=1`. Without a fault, a clean shutdown ends the attempt
  (`[3d] bciwc attempt end why=shutdown ... marker=clear`); a boot that ends otherwise leaves it plain, and
  the registry retries it only after a previous boot without a display fault. Every hang or fault on a
  qualified machine counts, whether or not the WC words caused it (it cannot be told apart). Tests:
  `savage_bciwc_owner_test.c` (a client burst that hangs after a pass; a 2D fault after a pass; no change on a
  machine that never qualified or before any combined word); `test_render3d.py` `owner 93 fault` (annotation
  once, pair released, never ended) and variants 93/96 (open after the pass, not ended at an activation, ended at
  the shutdown settle).
- **F4 (NMI inside a line).** `hangdiag_nmi_counter()` (`core/hangdiag.c`, exported) gives the kernel's NMI count;
  `bci_wc_line` reads it after CLI and before the first store, and again after the fence (two cacheable loads, not
  serialising events), and `hw_write_bci_wc` counts the lines in which it moved into `bciwc.nmi_in_line`, shown
  as `nmi_in_line=` in `[3d] store-path` (now also printed for the rest of a boot contained under F3), the fault
  record and the shutdown END. The trial evidence must also say whether `[hangdiag] nmi watchdog checking` or
  `... off reason=` was logged. SMIs cannot be counted on the P6 (no MSR_SMI_COUNT). Test: the bus model gets an
  NMI that masking does not stop; each interrupted line is counted once, and the order can break (the residual
  risk the count measures).
- **F5 (regression).** The attempt is kept for every reason that returns an engine error (`timeout`,
  `control_engine`, `restore`) and for `word_order`, so a Savage whose control round or give-back hangs keeps 3D
  on the next boots (`previous_attempt`, no test). Test: `owner 97 control_engine`, `owner 97 restore`.
- **F6 (device pair).** `hw_bciwc_map` computes the line first and maps nothing (no MTRR pair) when it is unknown
  (`reason=wc_line`). `mtrr_device_release` (`core/mtrr.c`, exported) disables the pair this module programmed
  (the SDM 12.11.8 sequence; a pair already present is left alone) and makes the device untried, so a Voodoo
  board can take it. It is called by every refusal of the qualification (`bciwc_refuse`, through the new
  `bciwc.release` hook), after a runtime fault (outside the hang path, `bciwc_owed`) and at module exit. The pair
  stays while the path is on (also across stops: the alias is mapped again over it). Tests: `mtrr_test.c`
  (release by the holder, the Voodoo's request granted afterwards, a reused BIOS pair untouched, a non-holder and a
  Glide-style holder refused); `savage_bciwc_owner_test.c` (one release on every refusal, none on a pass or at a
  runtime containment).
- **F7 (SuperSavage call site).** `owner 65 bciwc`: the SuperSavage's raster-probe admission (variant 65's
  default, oracles off) with the transport set; the step runs after the probe's qualification and marker CLEAR,
  in the presenter's 3D section, and records `result=on ... marker=open`, not `deferred`; 3D admitted, claims
  given back.

Records changed: `[3d] bciwc ... marker=clear|retained|open|none|error|end_error cpu=%x error=E`;
`[3d] store-path ... nmi_in_line=N`; new `[3d] bciwc fault ...`, `[3d] bciwc attempt fault|kept|end ...`,
`[mm] mtrr device wc release base=... size=... result=ok|changed|readback-failed released=0|1`.
`apps/hwreport/log_schema.inc` regenerated (`--check` clean). Suite results: `build/codex/bciwc-report.md`.

## fx-q3fps4: SFENCE keyed on SSE (2026-12-06)

The fence of rule 2 is now SFENCE on every CPU with SSE (CPUID.1:EDX bit 25), the locked add only without SSE
(`bci_wc.h` `bci_wc_use_sfence`, `owner.c` `hw_bciwc_map`). The Pentium III (trial T23, `cpu=6b1`: SSE, no
SSE2) changes from the locked add to SFENCE.

Sources (verbatim, fetched 2026-12-06):

- Linux v2.6.24 `include/asm-x86/system_32.h`
  (<https://github.com/torvalds/linux/blob/v2.6.24/include/asm-x86/system_32.h>), v2.6.32
  `arch/x86/include/asm/system.h` and v3.4 `arch/x86/include/asm/barrier.h`:
  `#define wmb() alternative("lock; addl $0,0(%%esp)", "sfence", X86_FEATURE_XMM)`; v2.6.12
  `include/asm-i386/system.h` the same line under `CONFIG_X86_OOSTORE`.
- Commit bd922477d9350a3006d73dabb241400e6c4181b0, "locking/x86: Add cc clobber for ADDL" (2016): the rewrite
  of the macros into `asm volatile(ALTERNATIVE(...) ::: "memory", "cc")` changed `wmb()`'s key to
  `X86_FEATURE_XMM2`; its message does not mention that change. This is the v6.1 text the section above cites.
- Commit d824ed1307680dd482f607b0e707c575f70668c4, "x86/locking: Use sfence for wmb() if SSE is available"
  (2026, `Fixes: bd922477d935`, `Cc: stable@vger.kernel.org`): "When adding cc clobber to wmb()'s definition,
  the alternative() condition to use sfence was incorrectly raised from X86_FEATURE_XMM to X86_FEATURE_XMM2.
  Restore the correct constraint for potential better performance on machines without SSE2."
- v6.1 `arch/x86/include/asm/cpufeatures.h`: `X86_FEATURE_XMM ( 0*32+25) /* "sse" */`,
  `X86_FEATURE_XMM2 ( 0*32+26) /* "sse2" */`. SFENCE is an SSE instruction (Intel SDM Vol. 2B SFENCE, CPUID
  feature flag SSE).

What does not change: the ordering argument (SFENCE and a locked operation are both in the SDM's list of
events that write the WC buffers out, 12.3); one buffer in use, whole lines only, interrupts off from the first
store to the fence. The interrupt masking stays because it still buys what nothing else gives: an interrupt
between two stores of a line writes the part line out as chunks the SDM leaves unordered (the bus model's
"no interrupt masking" runs catch it), and the qualification only proves lines written with interrupts off.
NMIs cannot be masked; they remain counted (`nmi_in_line`, 0 throughout boot 141's 225 play seconds).

The qualification still exercises the production sequence: it streams through `render3d_stream`, whose
transport is `hw_write_bci_wc`, which passes the fence `hw_bciwc_map` chose to every line. A T23 boot with this
change therefore re-qualifies the SFENCE sequence (`[3d] bciwc result=on ... fence=sfence`).

Records changed: `[3d] bciwc ... error=E fence=sfence|lock`, `[3d] store-path ... nmi_in_line=N fence=sfence|lock`.
Tests: `savage_bciwc_fence_test.c` (choice by CPUID.1:EDX for Pentium Pro, II, III, 4, M, Athlon, Athlon XP,
K6-2; both real fences store every word; host timing printed), `savage_bciwc_test.c` (every line ends with the
chosen fence), `test_savage_bciwc.py` (map(on) takes the fence from `bci_wc_use_sfence`), `savage3d_owner_test.c`
variants 93-99 and `mesa_perf_records_test.c` (the `fence=` fields).

