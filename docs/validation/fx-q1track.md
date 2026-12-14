# fx-q1track: DOS Quake kept the DPMI return tracker armed

Directive: fx-q1track (`docs/directives/fx-q1track.md`, in git history). Worktree
`wt/fx-q1track` from `wt/beta-img10` (`676a7b47d`). Host evidence only; no
QEMU, no image. Report: `build/codex/fx-q1track-report.md`.

## Trial figures (T23, beta-img9, BOOT.LOG of `93d20d3f`)

Read in place; only these aggregates are recorded. DOS Quake, `gen=58564`,
tracker selection `breakpoint` (`vm_start`), 5 s banks:

| Bank | `vm_perf_tracker` armed / hits / expired | `db` exits | `pit_pic` exits | `vm_perf_remap lean` | guest / monitor share |
| --- | --- | --- | --- | --- | --- |
| n=1 (loading) | 297 / 271 / 0 | 292 | - | 896 | 6.0 % / 16.1 % |
| n=2 | 25,284 / 16,876 / 0 | 16,878 | - | 0 | 15.6 % / 59.7 % |
| n=3 | 40,293 / 26,904 / 0 | 26,904 | - | 0 | 20.0 % / 57.0 % |
| n=4 | 41,700 / 27,793 / 0 | 27,795 | 38,759 (25,782 at port 40h) | 0 | 20.6 % / 59.3 % |

Every `db` exit is a tracker checkpoint (`vm_perf_checkpoint` hits =
segmented = `db`), at 39 us each (`vm_perf_cost cause=db` 1,090,743 us in
n=4). `expired=0`: no prediction waits out its 100 ms / 64-IRQ lifetime.
The `[vm-audio] cadence_clock` rows of this VM report `cli_hits=0
cli_learned=0 cli_missed=0 seeds_skipped=0` in every bank, and no
`vm_perf_cost cause=pm_flags` row appears: Quake never executed a
protected-mode CLI or STI.

## Cause

The tracker does not wait for one return that never comes. A reflected
interrupt, a nested raw switch and the timer hook were the directive's
hypotheses; none holds:

- **Each chain ends normally.** A seed arms an execute breakpoint at a
  decoded return (`return_boundary_seed`), each hit re-plans to the next
  transfer (`return_checkpoint`) for at most 32 hops, and a mode switch,
  IRQ delivery or barrier cancels it (`dpmi_set_pm`, `return_resume`).
  `expired=0` and hits close to `reacquired` show chains that end by their
  own rules.
- **The demand that re-seeds them never ends.** `dpmi_seed_wanted` (fx-16)
  was `!cli_settled || g_ticks - cli_miss_tick < DPMI_SEED_IDLE_MS`.
  `cli_settled` is set only when a CLI site is cached. A client that never
  executes a flags-saving PM CLI never settles, so every PM trap with
  virtual IF set (25,782 PIT reads per 5 s) seeded a new chain, and
  `dpmi_lean_eligible` refused every lean and trap-entry exit
  (`dpmi_seed_wanted` is one of its conditions): `lean=0`.

Why Quake has no CLI site: `QUAKE.EXE` is a DJGPP v2 COFF program. Its
disable/enable helpers (scratch disassembly, no bytes recorded) are
`push ebp; mov ebp,esp; mov ax,0900h; int 31h; movzx eax,al; ...; ret` and
the same with `0901h`: DJGPP's `__dpmi_get_and_disable_virtual_interrupt_state`
and `__dpmi_get_and_enable_virtual_interrupt_state`. A byte scan of the
executable finds no `PUSHF [POP r] CLI` sequence in code. DPMI 0.9 section
17 defines 0900h/0901h as the host's own change of the virtual interrupt
flag ("This function will disable the virtual interrupt flag and return
the previous state"), and section 2.3 says POPF/IRET "may not modify the
state of the interrupt flag", so the host sees every change Quake makes
and there is no flags image to arm. Seeds serve only CLI proofs (fx-16
amendment); for this client they prove nothing.

CWSDPMI is not involved. The DJGPP stub loads CWSDPMI only when no DPMI
host is present (DJGPP v2 FAQ 6.2); in this VM the client entered the
CiukiOS host (the trial's `[dpmi] fail fn=0507/0e01/0800` rows are our
host's refusals). CWSDPMI's own notes describe hardware-interrupt
reflection from real mode to protected mode, which our host also does
(DPMI 0.9 section 2.4), and say nothing that a host must seed or step.

## Decision and fix

The fx-16 clause "before any site was proven since the client started" now
lasts `DPMI_SEED_IDLE_MS` (1 s) after `dpmi_cli_sites_reset` (client
entry, termination, TSR); a missed CLI still restarts the demand at once.

```c
return (!d->cli_settled && g_ticks - d->cli_reset_tick < DPMI_SEED_IDLE_MS) ||
       g_ticks - d->cli_miss_tick < DPMI_SEED_IDLE_MS;
```

Rationale: every flags-saving candidate CLI either caches a site
(settled) or records a miss that restarts the demand (fx-doomwin rule 1),
so a client still unsettled a second after entry has run no candidate
CLI. A later first candidate is armed by the Windows 95 pattern rule
(`PUSHF [POP r] | CLI`) or misses once and restarts the demand, as any
rewritten site already does. Nothing else changes: the tracker, its
fallback steps, `return_unstep` at IRQs and deliveries, and every fx-tfleak
ownership rule are untouched, so the trap-flag guarantees stand (the
fx-tfleak host cases pass unchanged). The breakpoint-at-return and
monitor-stub alternatives were not needed: the tracker was armed for a
demand with nothing to serve, not because a step was expensive.

Files: `src/kernel/vm/dpmi_dispatch.c` (`dpmi_seed_wanted`,
`dpmi_cli_sites_reset`), `src/kernel/vm/dpmi_internal.h`
(`cli_reset_tick`). Contract: `design/dos-dpmi-contract.md`, "fx-q1track
amendment" (proposed).

## Host replay

`tests/host/dosvm_q1track_test.inc` (`CIUKI_VM_Q1TRACK=1
build/host/dosvm_test`, and in the default run). Independent model, no
game bytes: Sys_FloatTime's PIT latch read through `dos_outportb`/
`dos_inportb` (Quake's GPL `sys_dos.c` and `dos_v2.c`), the 0900h/0901h wrappers and
a busy loop, run by libx86emu under the production monitor; one physical
timer exit per simulated millisecond; #GP(0) in `trap_dispatch`'s order
(`dosvm_trap_fast`, then `dosvm_trap`). Three simulated seconds; counts
for the first second and for the two after it.

| Case, tracker | Monitor | 0-1 s: #DB (tracker) | 1-3 s: #DB (tracker) | 1-3 s: PIT accesses / lean (trap entry) | 1-3 s: armed / fallback steps |
| --- | --- | --- | --- | --- | --- |
| Quake model, breakpoint | before | 3,000 (3,000) | 6,000 (6,000) | 3,000 / 0 (0) | 9,000 / 0 |
| | after | 3,000 (3,000) | **0** | 4,365 / 4,365 (4,365) | 0 / 0 |
| Quake model, TF (QEMU) | before | 5,500 (5,500) | 11,000 (11,000) | 1,500 / 0 (0) | 0 / 11,000 |
| | after | 5,500 (5,500) | **0** | 4,365 / 4,365 (4,365) | 0 / 0 |
| Late CLI site at 1.5 s, breakpoint | before | 3,000 (3,000) | 2,505 (1,506) | 3,750 / 3,995 (2,997) | 2,259 / 0 |
| | after | 3,000 (3,000) | 999 (0) | 4,092 / 5,091 (4,092) | 0 / 0 |
| Late CLI site at 1.5 s, TF | before | 5,500 (5,500) | 3,770 (2,772) | 3,371 / 3,990 (2,993) | 0 / 2,772 |
| | after | 5,500 (5,500) | 999 (0) | 4,092 / 5,091 (4,092) | 0 / 0 |

The PIT column is guest progress at a fixed instruction budget per
simulated millisecond: with the tracker gone the same budget completes
45 % (breakpoint) to 191 % (TF) more loop iterations. In the late-site
case the 999 #DB exits are the site's own planted TF retiring after its
POPFD, one per region (fx-16), in both monitors; the site is armed at its
first execution (pattern rule) and wants no seed afterwards (`seed_ms=0`
after the fix, 501-503 ms of seeds before it settled the old way).
Before the fix the Quake model fails both cases; after it all 4 pass.

## Class audit

Trial logs (all `legacy/local/physical/*/disk/LOGS/BOOT.LOG` with
`vm_perf_tracker`, read in place) and the QEMU DOS calibrations
(`CiukiOS-wt-dos-cal/build/calibration/`, 20 titles):

| Title (extender) | CLI sites (`cli_learned`) | Tracker / `db` | Class |
| --- | --- | --- | --- |
| Quake (DJGPP v2) | 0 in every run | T23 `423b803a` gen=6304: 46 of 48 banks above 1,000 hits; `f441c5bd` gen=6959: 49 of 51; `93d20d3f`: 3 of 4; QEMU calibration `db` up to 10,803 per window | **affected for the whole game** |
| DOOM, Heretic, Hexen (DOS/4GW, DMX) | 6-10 | T23 (after fx-doomwin, `c42f556e`, `5bb73dba`): 2,900-11,700 hits in banks n=2-4 only, then 0 for the rest of the run; QEMU `db` 250-514 | settles; the early banks are outside this class (sites already learned, `cli_missed=0`) and are not changed here |
| Duke Nukem 3D, Shadow Warrior, ROTT, Raptor (DOS/4GW, Apogee/Build) | 9-12 | T23 Duke: 0 hits; QEMU `db` 2-246 (Raptor's 9,246 is the pre-fx-raptorkbd recovery stepping, not the tracker) | settles |
| Warcraft II demo (DOS/4GW Pro) | 4-5 | T23: at most 185 hits in one bank | settles |
| Terminal Velocity, Descent, Descent II, Wacky Wheels | 1-8 or no audio row | QEMU `db` 1-602 | settles or not tracker-bound |
| Jazz Jackrabbit (Borland RTM, 16-bit) | - | QEMU `db` 0 | not affected |
| Real-mode titles (Wolf3D, Keen, Cosmo, Duke II, Hocus, Bio Menace, Blake Stone) | - | no PM traps, no seeds | not affected |

Quake is the only catalog title in the class. Any other DJGPP v2 program
(its libc uses 0900h/0901h) or client that never runs a flags-saving PM
CLI was in it as well; with the fix each pays at most the first second.

## Tests (all `nice -n 19`, H57 `nice -n 10`, worktree, final sources)

- `scripts/test/host_kernel_tests.sh --dosvm`: SUMMARY dosvm groups=20
  failed=0; `dosvm_test` default sequence PASS (168,315,702 checks, largest
  record 237 bytes), including fx-tfleak (0 of 44 cases leak or fail),
  fx-raptorkbd (0 of 10) and fx-q1track (0 of 4).
- `tests/host/dos/run_dos_extenders.sh`: DOSX PASS (DOS/4GW 1.97 client,
  Warcraft II demo with and without EMS, Duke Nukem 3D v1.3d DOS/4GW
  startup); return tracker `armed=0 hits=0` in all five runs, as before.
- `tests/host/dos/run_dos_memory.sh`: DOSMEM PASS.
- `tests/host/dos/run_unified_file.sh --deice` (nice 10): SUMMARY H57
  groups=17 failed=0; dos-unified-file 1/0.
- `python3 -m unittest discover -s tests/host/dos`: 98 tests OK (4 skipped).
- The changed VM units (`dpmi_dispatch.c`, `dpmi.c`, `dpmi_switch.c`,
  `dosvm.c`, `dosvm_vga.c`, `dosvm_sb16.c`) compile with
  `build_kernel.py`'s i686 flags.
- Changed tests: `dosvm_fx27_test.inc` (its "seed demand" ineligible case
  now models an unsettled client in its first second) and
  `dosvm_guest.c` (`GUEST_PLAY_PERF seed_wanted` calls `dpmi_seed_wanted`
  instead of repeating the old formula).

QEMU and hardware evidence is the lead's. On a DOS Quake run the
`vm_perf_tracker` and `vm_perf_checkpoint` rows should drop to 0 after the
first bank, `vm_perf_exits db` to near 0, and `vm_perf_remap lean` (and
`vm_perf_checkpoint fast`) should carry the PIT reads.

## References

- DPMI 0.9 specification, sections 2.3, 2.4 and 17
  ([dpmi09](https://www.phatcode.net/res/262/files/dpmi09.html)); the
  function pages for 0900h and 0901h
  ([310900](https://cvs.gedasymbols.org/djgpp/doc/dpmi/api/310900.html),
  [310901](https://cvs.gedasymbols.org/djgpp/doc/dpmi/api/310901.html)).
- DJGPP v2 FAQ 6.2, "No DPMI": the stub loads CWSDPMI only when no other
  host is present ([faq6_2](https://djgpp.mirror.garr.it/v2faq/faq6_2.html)).
- CWSDPMI documentation (r7 `cwsdpmi.doc`/`cwsdpmi.txt`): hardware
  interrupt reflection from real mode to protected mode
  ([cwsdpmi.doc](https://git.applefritter.com/Macintosh-Tools/executor/src/branch/master/docs/cwsdpmi.doc),
  [cwsdpmi.txt](https://git.osdyson.ru/pkg-pascal/fpc/plain/install/doc/cwsdpmi.txt)).
- Quake DOS source (id Software, GPL): `sys_dos.c` `Sys_FloatTime`
  (`dos_outportb(0x43, 0)`, two `dos_inportb(0x40)`), `dos_v2.c`
  `dos_inportb`/`dos_outportb` and `dos_irqdisable`/`dos_irqenable`
  (DJGPP `disable()`/`enable()`)
  ([id-Software/Quake](https://github.com/id-Software/Quake/tree/master/WinQuake)).
- Earlier records: `fx-16-doom-stutter-crackle.md`, `fx-doomwin.md`,
  `fx-tfleak.md`, `fx-raptorkbd.md`, `fx-exitcost.md` ("Open").
