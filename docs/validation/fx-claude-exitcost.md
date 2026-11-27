# fx-claude-exitcost: the cost of one monitor exit on the img25 trial

Worktree `wt/fx-claude-exitcost` from `wt/beta-img25` (`c6d37f38a`). Host
evidence only: no QEMU, no image, no kernel build. The figures from the
reference laptop are read in place from `build/codex/t23-img2{3,4,5}-BOOT.LOG`
(gen 57754 / 86412 / 5602, the Duke Nukem 3D sessions); only aggregates are
recorded here.

## 1. Trial figures: the route changed, not the price of a route

Per-exit cost on the three images (`vm_perf_cost`, `vm_perf_port`,
`vm_perf_phase`; phase rows are `exits=entry/lean/ordinary
ns=entry/dispatch/handler/tail/return`, one exit in eight sampled):

| Image, window | Figure | Value |
| --- | --- | --- |
| img23 n=4 | port 3C4h | 66,207 exits, 651 ms: 9.8 us |
| img23 n=4 | `vga_io` phases | `0/8158/187`: lean 2280/6597/2198/929/3230 ns (15.2 us incl. handler) |
| img23 n=2 | `pm_flags` phases | `12671/16/14`: entry route 787/2439/0/22/2657 ns = 5.9 us |
| img23 n=4 | lean / fast counters | `vm_perf_remap lean=74069`, `vm_perf_checkpoint fast=7204` |
| img24 n=3 | lean / fast / OPL polls | `lean=71218`, `fast=8168`, `oplpoll=1350/20925/104625` |
| img25 n=4 | port 3C4h | 21,545 exits, 669 ms: 31.1 us |
| img25 n=4 | `vga_io` phases | `0/0/2811`: ordinary 2507/37205/3310/16799/2846 ns |
| img25 n=4 | `io` phases (220h/222h) | `0/0/2880`: ordinary 2519/4654/1641/13891/2702 ns = 25.4 us |
| img25 n=5 | `pm_flags` phases | `0/0/2436`: ordinary 2441/5467/0/15242/1626 ns = 24.8 us |
| img25 n=2 | `rm_cli`/`rm_sti`/`rm_pushf`/`rm_popf` | 17.3 / 16.7 / 17.6 / 17.5 us each, all ordinary |
| img25 all windows | lean / fast / OPL polls | `lean=0`, `fast=0`, `oplpoll=0/0/0` in every window |

Two separate facts:

1. **The ordinary route costs the same on img23 and img25**: its tail
   (`DOSVM_PH_TAIL`, the code after the instruction: pool settle,
   checkpoints, IRQ delivery, preemption point, reports, the IF-clear
   return) is 10-16 us on both images (img23 `rm_int` 10.9 us, `pm_int`
   15.2 us, `dpmi` 14.9 us; img25 11-17 us). The entry route on img23
   (`pm_flags` 5.9 us) and the lean route (`vga_io` tail 0.9 us) are
   3-5x cheaper.
2. **On img25 no exit took the lean or trap-entry route** (`lean=0`,
   `fast=0`, `oplpoll=0/0/0`, every `vm_perf_phase` row `0/0/N`), while
   img24, built from the same tree minus fx-claude-vme, fx-26-3d,
   fx-fl-ipcdonate and fx-lowmem, still retired 70-130k lean exits per
   window. That alone turns 9.8 us (3C4h, img23) into 31 us: the ordinary
   tail plus, for 3C4h, a dispatch phase of 37 us on the sampled exits
   (the full-screen owner's trapped word write goes through
   `dosvm_fullscreen_port` and the extension-filter route instead of the
   fx-25-duke3c4 entry route, which `dosvm_vga_select_ok` now refuses when
   `lean_before` or the lease refuses).

The refusing predicate is not recorded on img25: `lean_before`,
`lean_quiet`, `fast_retire` and `fast_finish` return `false` without a
count. The candidates, in the order the code tests them: VM state,
full-screen hold/suspension, an open idle poll record, an attached
network, a pending Sound Blaster IRQ entry, `g_need_resched`,
`dpmi_lean_eligible` (shadow, IF recovery, return tracker, CLI seed
demand), a pending mouse callback, an STI/MOV SS shadow or TF; after the
instruction, a pending virtual IRQ, DMA pins, an interrupted context's
return point, an EXEC/launch frame. None of the four commits between img24
and img25 writes any of these; the host harness retires the same
instructions on the lean and entry routes with the merged sources
(`exit_bench`: `pm_vga_byte_exit_settled_hot_fast` 514 cycles,
`rm_opl_status_222_entry` 2,228 instructions). So the cause is a runtime
condition of the trial session that the harness does not reproduce, and
the fix for the class is to make the monitor say which one: the
`vm_perf_lean` ledger below (the same method that located PVI's `if_on`
refusals on this trial).

## 2. Cost model of the ordinary route (host instructions, scaled)

`tests/host/dosvm_exit_bench.c` (`CIUKI_VM_EXIT_PROBE=1`) marks the
ordinary route step by step (`DOSVM_EXIT_PROBE` in `dosvm.c`, compiled to
nothing in the kernel) and counts retired user instructions per step
through the host PMU. Each mark costs about 90 instructions of its own
(subtracted below). Steps with no work show 0. Values for the merged
sources before the cuts of this directive (`CIUKI_VM_EXIT_PROBE=old`,
VME on as on the T23):

| Step (rm `CLI`, ordinary) | Instructions | What runs |
| --- | --- | --- |
| trap entry outside `dosvm_trap` | ~900 | `dosvm_vme_enter`, `dosvm_trap_fast` attempt, `cpu_trap_enter`, `dosvm_perf_enter`: four `owner()` scans |
| frame | 75 | `perf_io_begin`, frame copy, `crit_end`, STI |
| lean decision | 30 | `lean_io` refusal |
| pre-dispatch checks | 55 | pool fault, file deadline, `dpmi_irq_resync`, full-screen checkpoint/progress, PIC stall, heartbeat |
| emulate | 560 | `v86_emulate` CLI (PUSHF 1,020; OPL status IN 630; 3C4h word 1,520; PM CLI 1,095; PM INT 31h 1,340) |
| delivery: periodic services | 245 | `dosvm_uart_service`, `dosvm_print_service`, `dosvm_network_service` |
| delivery: stack prefault, flags boundary, kbd/mouse | ~100 (PM) | no pool pages in the fixture; the T23 session has 1,039 resident pool pages, so `dosvm_pool_prefault` walks a page per call, three calls per exit |
| delivery: PIC/DPMI delivery | 290-690 | `dpmi_deliver`/`dosvm_rm_irq_deliver` with nothing pending |
| settle, checkpoints, preemption point | 130 | `dosvm_pool_settle`, present/clipboard checkpoints, `kpreempt_point`, `dosvm_audio_log` |
| PM frame check | 440 (PM) | `dpmi_frame_check` |
| scheduler, reports | 185 | `dosvm_startup_report`, `dosvm_perf_report`, `dosvm_kbd_report` (an IRQ-off snapshot before its interval test) |
| IF-clear sync | 120-170 | `dosvm_pit_sync`, `dosvm_pic_pending` |
| prepare return, VME return | 700 (V86) / 450 (PM, IF clear) / 150 (PM, IF set) | `v86_prepare_return`, `vme_return`: `pvi_eligible`, `observe_active`, `vme_bitmap` (32-byte clear + 34 bit sets at every return), `arch_vme_install` |
| exit end | 100-140 | `perf_exit_end`: boundary stamp, cost arrays, two port hash tables |
| whole ordinary exit (marks disabled) | 3,300 (rm CLI) to 6,700 (PM 3C4h word) | the per-step rows above carry about 90 mark instructions each |
| whole entry-route exit (marks disabled) | 2,000 (rm 3C4h word), 2,700 (rm OPL status), 3,100-3,700 (PM) | |

Scaling: the T23 (Pentium III-M 1.13 GHz, 512 KiB L2, PC133 SDRAM) ran
the entry route at 5.9 us for 2,000-3,700 instructions (IPC 0.4: the game
evicts the monitor's lines between exits; fx-exitcost measured the same
cache effect) and the ordinary route at 17-25 us for 3,300-6,700
instructions plus 13-17 distinct 4 KiB pages of the 800 KiB `struct dosvm`
(64 data TLB entries, no global pages). Both are consistent with the host
counts at 2.5-3 ns per instruction on that machine. The directive's targets
(5 us for a port exit, 3 us for a flags exit) are the entry route's
figures, not the ordinary route's: the ordinary tail cannot be brought
under 5 us by trimming (its obligations are the exit's correctness: IRQ
delivery, settle points, frame checks), only avoided.

## 3. Sources

- Intel SDM Vol. 3B ch. 23 (Virtual-8086 mode), 23.3.2 (VIF/VIP and the
  interrupt redirection bitmap in the TSS: the bitmap is read by the CPU
  only when a software INT executes in V86 mode with CR4.VME=1, so it
  needs rebuilding only when the vectors it allows change), 23.4
  (protected-mode virtual interrupts: CLI/STI act on VIF, POPF/IRET do not
  restore it); Vol. 2A CPUID leaf 2 (P6 family: 64 data TLB entries for
  4 KiB pages).
- Agner Fog, *Instruction tables*, Pentium III/M: RDTSC 42 clocks
  throughput, CPUID about 130, PUSHF/POPF/CLI/STI 3-17 uops, `rep movs`
  32 bytes about 25 clocks.
- Microsoft, *Windows 98 Resource Kit* ch. 28 and the VMM `Install_IO_Handler`
  model (VPICD/VTD/VSBD answer trapped ports in the #GP callback without a
  VM switch): the entry route is CiukiOS's equivalent; the ordinary tail
  corresponds to the VMM's event/return-to-VM processing, which Windows
  runs only when an event is pending.
- `docs/validation/fx-exitcost.md`, `fx-claude-dosperf.md`,
  `fx-25-duke3c4.md`, `fx-claude-vme.md` for the earlier cuts this
  directive builds on.

## 4. Decisions and changes

1. **Route ledger** (`vm_perf_lean`, `dosvm.c`, `dosvm_internal.h`,
   `dosvm_perf.inc`, `dosvm_opl_poll.inc`), exact semantics: `checks`
   counts an exit once when it is a route candidate (`route_candidate`: a
   decoded hot port access, a PM CLI/STI, an offered register-only PM INT
   service, or a decode failure of one: segment not code/present, client
   code page not resident or not user-mapped); a refusal records its
   reason (`lean_refuse`, 15 reasons: `state`, `hold`, `idle`, `network`,
   `sb_irq`, `resched`, `dpmi`, `mouse`, `shadow`, `pending`, `dma`,
   `return`, `frame`, `decode`, `error`) and the exit's final route
   commits it: a candidate ending on the ordinary tail counts exactly one
   reason, the last refusal (`route_commit` in `dosvm_trap`); a candidate
   retired on the lean or entry route counts none, including an entry
   refusal the lean route then retires (`route_reset`); burst-boundary
   checks inside one exit (`opl_poll_quiet`, up to 64) count nothing;
   other #GPs (INT reflections, IRET, flags images, PM INT services) are no
   candidates. The row prints `lean` as the lean route only and `fast` as
   the trap-entry route (disjoint; `perf.lean_exits` keeps including the
   entry route, as `vm_perf_remap` reports), so `checks == lean + fast +
   sum(refused)` in every window. The counters sit in
   `struct dosvm_pm_flags_count` beside the PVI ledger (same
   capture/delta/print path); the rows are written in every 5 s window in
   which any of them is nonzero (bootlog and `klog_periodic`). Per-exit
   cost: one flag test and at most two byte stores.
2. **Redirection bitmap built on change** (`dosvm_vme.inc` `vme_bitmap`):
   the map depends on the two PIC bases only; `vme_return` rebuilt it at
   every V86 return (about 300 host instructions: `old` vs new
   `vme_return` column 793 vs 491). Now rebuilt when a base differs from
   the one the map was built for (direct writes to `pic[].base`, restore
   paths and the host tests included, since the comparison is by value).
   `arch_vme_install` still copies the 32 bytes into the TSS: the TSS is
   shared by every task and the copy is cheap.
3. **Periodic services once per host tick** (`dosvm_deliver_irq`): the
   UART, printer and network services take the host tick and lean exits
   never run them; on the ordinary tail they ran at every exit (250
   instructions). The UART runs once per tick on its own stamp
   (`uart_tick`, with IF on or off); the printer and network services,
   which need physical IF on, claim `service_tick` only when it is, so an
   IRQ-off final delivery cannot consume the tick's opportunity (Codex
   review P2): the next IF-on delivery of the same tick runs them. The
   same functions run from the VM clock worker and the HLT loop as before.
4. **Keyboard report interval first** (`dosvm_kbd_report`): the interval
   test moves before the IRQ-off snapshot it used to follow (about 100
   instructions per ordinary exit).
5. **Owner map in one cache line** (`dosvm.c` `owner_cache`): the
   worker-to-VM lookup scanned the four 800 KiB slots (four pages, four
   data TLB entries) three to five times per exit; it now reads a 32-byte
   table maintained where `v->task` is published and reaped.
6. **INT 1Ah trap-entry route reachable** (`arch/trap.c`): `trap_dispatch`
   offered `dosvm_trap_fast` only for `#GP` error codes 0, 21h and 33h;
   fx-claude-dosperf's INT 1Ah AH=00h entry service (`dosvm_bios_time`)
   was never reached from the real trap. The precondition now matches
   `dosvm_trap_fast`'s own list.
7. **Boot line** (`core/main.c`): `[cpu] ... pvi=off` was a literal string
   that read as a measurement (the trial reports quoted it as "PVI still
   off"). It now says `pvi=per-return`; the live outcome is `vm_perf_pvi`.

Kept unchanged, with the reason: `dpmi_frame_check` on every ordinary PM
exit (440 instructions; it guards the kernel's IRET, a failed check is a
panic on hardware); the three `stack_prefault` calls (they resolve the
guest stack page while blocking is allowed, before an IF-clear delivery
may push on it); the two `dosvm_deliver_irq` calls (fx-exitcost already
skips the second unless the VM left the CPU); the OPL/FM emulation itself
(an OPL status read or data write retires on the entry route in about
2,400 instructions with no device work beyond the register store and the
ISA delay: there is no cheaper "fast path" to add for the FM ports, the
cost on img25 is the refused route).

## 4b. The three candidate commits, checked

(a) fx-lowmem (`de5387966`, 44 lines in `src/kernel`): the slot array
became a page-aligned NORMAL-zone run published by `dosvm_init` before
scheduling; no lean/entry/fast predicate reads the slot address, a
pointer-derived index other than `v - slots`, a static-image window or a
per-CPU pointer, and the host harness has allocated the slots through the
same `dosvm_init` since that commit while retiring lean and entry exits.
(b) fx-fl-ipcdonate: `g_need_resched` is cleared unconditionally in
`schedule()` (`task.c`), reached by every ordinary exit, so a flag set by a
tick or a wakeup refuses at most one exit per event; the per-exit stamps
(`cpu_user_return`) do not charge the share; a DOS VM worker is never a
channel receive owner (`channel_handler`), so the new channel donation
cannot lend it into the desktop share; `pending` is the virtual PIC.
(c) fx-claude-vme: `state` is not written by it; `return` is one frame
(`dpmi_lean_quiet`); the session-wide candidate is `idle` (the img25
loader window reflects 37,936 INT 16h AH=01h polls, each pushing an idle
record that must pop at the client's return): the host case
`test_exitcost2_vme_int16_poll_keeps_lean` runs that poll/return with
CR4.VME armed (16- and 32-bit clients); the record pops and the next OPL
read retires on the entry route with no refusal. None of the three is
proven. The ledger is therefore made complete: the early-outs of `lean_io`
and `dosvm_trap_fast` after `lean_before` (segment not code/present,
client code page not resident or not user-mapped by `as_lookup`, opcode or
port not hot) count as `decode`; a session whose client code the lean
fetch cannot read would otherwise refuse every exit in silence.

## 5. PVI

`[cpu] vme=on pvi=off` is the static boot string (change 7). The measured
state is in the `vm_perf_pvi` rows of the same log: 31k-89k checks per
window, 0 enabled; refusals `if_on` 26k-67k (PVI is only offered inside a
guest IF-clear region by design, SDM 23.4: with PVI, PUSHF pushes the
physical IF and POPF does not restore VIF, so a CLI must trap first to
repair the saved flags image), `no_sti` 0.6k-18k (the CLI run contains an
instruction other than NOP before its STI: Duke's DOS/4GW critical
sections do real work with IF clear), `recovery` 3k-26k, `prefix`,
`ownership`. That is the `guarded-cli-nop-run` policy working as written,
not a gating bug. Engaging PVI for whole CLI regions needs a different
contract (VIF-based repair of the PUSHF image at the first trapped
PUSHF/POPF inside the region) and is outside this directive.

## 6. Host evidence

Commands (host only, `nice -n 19`):

```
CIUKI_VM_EXIT_PROBE=old build/host/dosvm_exit_bench   # before the cuts
CIUKI_VM_EXIT_PROBE=1   build/host/dosvm_exit_bench   # after
CIUKI_VM_EXITCOST2=1    build/host/dosvm_test          # regression tests
bash scripts/test/host_kernel_tests.sh --dosvm         # full DOS VM suite
```

Per-exit host instructions, before / after (ordinary route unless named;
VME on; same fixture, 20,000 exits each, the step marks disabled during
the measurement):

| Case | Before | After | Cut |
| --- | --- | --- | --- |
| rm CLI, ordinary | 3,342 | 3,036 | bitmap rebuild |
| rm CLI, lean | 2,100 | 1,794 | bitmap rebuild |
| rm PUSHF, ordinary | 3,766 | 3,460 | |
| rm OPL status 222h, ordinary | 3,918 | 3,612 | |
| rm OPL status 222h, entry route | 2,692 | 2,386 | |
| rm 3C4h word, entry route | 1,996 | 1,690 | |
| PM CLI, ordinary | 5,158 | 4,599 | services, bitmap, kbd report |
| PM CLI, entry route | 3,081 | 2,775 | |
| PM OPL status 220h, ordinary | 5,415 | 4,856 | |
| PM 3C4h word, ordinary / entry | 6,681 / 3,005 | 6,122 / 2,699 | |
| PM INT 31h, ordinary | 4,946 | 4,387 | |

(The rm "before" rows understate the services cut: the V86 fixture runs
at host tick 0, where the stale-stamp emulation of the old behaviour
coincides with the gate.) The `owner()` change is outside the probed
region; it removes three to five four-slot scans per exit, visible on the
T23 as pages, not on the host.

Regression tests (`tests/host/dosvm_exitcost2_test.inc`, in the default
`dosvm_test` run): each refusal reason counted once under its own name on
both routes (fails on the old sources: no ledger); the bitmap reused when
the bases are unchanged and rebuilt bit-exactly after a master or slave
base write; the services' tick gate; the owner map across create, destroy
and slot reuse; the VME-armed DPMI INT 16h poll/return followed by an
entry-route OPL read with no refusal (§4b).

## 7. What the next trial must show

- `group=vm_perf_lean vm=1 gen=G n=N checks=C lean=L fast=F` with
  `C == L + F + sum(refused)` in every window (the ledger's invariant),
  `L+F` close to `C` in the gameplay windows, or the `reason=` rows naming
  the predicate that refuses; that row is the img25 root cause.
- `vm_perf_phase` rows for `vga_io`, `io`, `pm_flags` with the first two
  route counts nonzero again and `ns` of the entry route (about
  800/2400/0/20/2600 as on img23/img24).
- `vm_perf_port port=03c4` back near 10 us per exit, 0220h/0222h near
  8 us, `oplpoll` nonzero.
- `vm_perf_pvi` unchanged in kind (`if_on`, `no_sti`): expected, see §5.
- `[cpu] vme=on pvi=per-return`.
