# fx-acc19: DOS input and idle-clock regression

This investigation uses the supplied img19 captures and host replays. It
does not qualify a new image or establish that all six games now pass.

## Sources and implementation decision

### Round 3: a live press must not acquire a catch-up hold

The img20 Duke II run `35f0aa8e` uses image
`e75442ac9e482bfd4492499b90efaf495041ee3731acf3ff7ea6aa87ca59d73a`.
Its first Q is reflected before release (serial line 2057); both bytes are
read without loss and `TEXT.MNI` is requested at line 2060. The second Q
also requests `TEXT.MNI` (2244). The screenshots after both Q presses show
gameplay. Native VME is disabled in this profile. This points to the
confirmation consuming its triggering key, rather than an undelivered Q.

Inspection of the pinned, locally installed `NUKEM2.EXE` (SHA-256
`e31bfb7f1cf0cb9df0bd89bdeb3e9b3efd6541fe847f32366a403ed739596f1c`)
after scratch-only LZEXE decoding establishes the relevant input protocol.
Offsets below are in the decoded load module, before relocations:

- `52A3h` IRQ1 reads 60h, stores every raw byte at DS:D9BDh, updates
  DS:6514h's key-state table, acknowledges 61h/20h and IRETs at `5317h`.
- `138F9h` tests Esc/Q's table entries; `13907h` invokes `2Quit_Select`
  from `TEXT.MNI`. The archive script draws the confirmation and executes
  `//WAIT`, accepting Y and N. It does not reset the last raw scan.
- `40AEh`'s wait returns the last make with bit 7 cleared; an already
  visible Q make returns immediately. `12DFCh` compares the returned scan
  against the allowed keys; an unmatched Q proceeds to the script end
  without confirming. This explains how a recognized Q can leave gameplay
  visible. The [upstream reconstruction](https://github.com/lethal-guitar/Duke2Reconstructed)
  documents byte-identical reconstruction of this same shareware binary;
  individual input/UI source fetches were unavailable, so the behavior
  above is attributed to the inspected original binary, not inferred from
  the modern RigelEngine input path.

The [HP keyboard reference](https://h10032.www1.hp.com/ctg/Manual/c00236571.pdf),
appendix C, distinguishes physical make/break and typematic. The
[DOSBox keyboard transport](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/input/keyboard.cpp)
queues those transitions separately. Neither requires extending every
already observed live press to an application-independent 200 ms of
guest time. CiukiOS currently does that: even when the make was consumed
while the host key was still down, a later release can be deferred beyond
the dialog's drawing interval. Increasing 120 to 200 ms widens that overlap.

Decision before production changes: apply the existing bounded 200 ms
catch-up adaptation only when the release was already queued when guest
code first consumed the make. These are the collapsed presses the policy
was introduced for. A make consumed while its physical key is still down
keeps its subsequent release timing. Do not shorten the catch-up constant,
invent a repeat, reorder a release, inspect a title, or change scripts.
BIOS-only translation, repeated reads, typematic, focus/reset/reply
cancellation and FIFO bounds retain their existing rules. Host regressions
must demonstrate the pre-fix dialog cancellation, ordinary 50/100/200/300
ms typing, all six IRQ routes, and continued catch-up sampler coverage.

The [Intel 8259A specification](https://www.cs.umb.edu/cs341/Intel8259/I8259APIC.pdf)
requires normal priority/EOI handling; no IRQ1 priority exception or forced
IF is justified. The local read-only Resource Kit `wrkc25_3.htm` describes
automatic DOS priority and video-port monitoring. Keep those policies and
the EGA rendering paths intact. These sources and host reproduction do
not substitute for the lead's unchanged gameplay replay on a new image.

- [HP Technical Reference 361834-001, appendix C](https://h10032.www1.hp.com/ctg/Manual/c00236571.pdf):
  make and break describe press and release; typematic is separate. Keep
  the existing FIFO, extended sequences and bounded 200 ms catch-up hold.
  Do not add repeats or change input ordering to fit a calibration.
- [SeaBIOS keyboard service](https://github.com/coreboot/seabios/blob/master/src/kbd.c),
  `dequeue_key`, and [its wait implementation](https://github.com/coreboot/seabios/blob/master/src/stacks.c),
  `yield_toirq`: an empty blocking BIOS read yields to interrupts rather
  than stopping the machine's devices. [DOSBox Staging INT16](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/ints/bios_keyboard.cpp)
  similarly permits HLT while waiting for a key.
  CiukiOS instead freezes calibrated PIT time during `idle_wait`: only an
  architectural HLT sets `pit.halted`. An empty INT16 read can therefore
  prevent a paced break from expiring and strand every following key.
  Treat the actual monitor wait as a device-clock wait using the existing
  HLT clock transport, restoring the prior state immediately after the
  wait. Runnable time off CPU remains excluded, parked time remains
  frozen, and old PIT debt does not earn foreground execution credit.
- [Creative Sound Blaster programming guide](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/SoundBlaster.pdf):
  playback starts through DSP/DMA commands. The Blake Stone capture has
  no `play_dma` record at all; ADPCM decoding and playback IRQ recovery
  cannot explain the absence of a playback command. Its lone fire key is
  sent across the loading-to-level transition. Retain the digital-audio
  gate and require runtime replay before assigning an audio-device cause.
- [id Software input manager](https://github.com/id-Software/wolf3d/blob/master/WOLFSRC/ID_IN.C):
  IRQ1 updates a key table and make latch; event delivery alone does not
  prove that the foreground sampled a press. Keep the existing last-scan
  and key-table tests alongside the new calibrated idle replay.
- [QEMU 9.2 VGA source](https://github.com/qemu/qemu/blob/v9.2.0/hw/display/vga.c),
  `vga_ioport_read`/`vga_ioport_write`: DAC component cursors and the
  attribute-controller status-read reset are per-access side effects.
  fx-dosvga changed the owner I/O bitmap from direct VGA access to trapped
  shadowed accesses, but retained the `!fullscreen || vbe_mode` eligibility
  guard for lean exits and palette/status batching. VGA owners consequently
  pay the ordinary exit cost for every newly trapped palette component.
  Permit the existing bounded decoder/lean route for a live, unparked owner
  too; every committed access still goes through `dosvm_vga_port` and its
  ownership-checked hardware/shadow callback. Preserve all IRQ, tick,
  debugger, reschedule and display-transition stopping conditions. Keep
  aperture memory accesses outside this port-only change.
- Windows 98 Resource Kit, local read-only
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc25_3.htm`:
  Windows manages DOS foreground/background priorities and video port
  monitoring. No memory policy, priority or VM architecture change is
  needed for the idle-clock correction.

## Return/revocation review follow-up

The lead's `fx-acc19-review-2053.md` identifies a gap between a return
request and the later hold: `dosvm_fullscreen_active` checks identity only.
The VGA replay eligibility must instead query the complete live VGA lease,
including pending return, revocation, power inhibition, owner identity,
transition/park/suspend state and stopping. Recheck it at component
boundaries and before committing decoder lookahead or a counted iteration.
Keep a completed port instruction retired, but do not retire speculative
register work after the lease is withdrawn.

This follows the per-access DAC cursor and Input Status 1 flip-flop effects
in the [QEMU 9.2 VGA implementation](https://github.com/qemu/qemu/blob/v9.2.0/hw/display/vga.c)
(`vga_ioport_read`, `vga_ioport_write`); each extra access changes state.
The local Windows 98 Resource Kit `wrkc25_3.htm` describes ALT+ENTER as the
full-screen switch and automatic video-port monitoring. That supports
retaining the existing return transaction and stopping its optional replay
immediately, without changing input cadence or guest-visible device policy.
The replay invocation remembers that it began with a physical lease: a
later switch to windowed state cannot reauthorize its old continuation.
The preceding straight-line/REP I/O replay also observes the lease, and
cannot hand a withdrawn lease to a fresh decoder invocation. The bounded
DAC/straight-line port commit and its final guard run with interrupts disabled.
Host regressions compare interrupted replay with scalar instruction
prefixes in V86/PM; the counted shortcut is restricted to PM32 by design.

The later `fx-acc19-review-2134.md` finds a remaining REP OUTS gap: the
scalar emulator can yield while fetching its source after replay's lease
check. The [QEMU DAC implementation](https://github.com/qemu/qemu/blob/v9.2.0/hw/display/vga.c)
still requires every component to be accounted for. Preflight each physical
REP element's segment/range and source with interrupts enabled, then
disable interrupts, recheck all replay stopping conditions, and commit
the port effect together with ESI/ECX/EIP retirement. Leave preflight
faults to the next scalar trap; do not page or reflect exceptions inside
the IRQ-excluded commit. Keep windowed scalar emulation unchanged.
Exercise real pool-resolution preemption during the source read in both
V86 and PM, checking the unchanged frame, hardware/shadow DAC and cursors.
The source-read regression fails against `ecdb7597b`: Alt+Enter during
the read permits one more physical DAC component. The fixed native
fixture passes 72 source-read interruption cases, including pending
return, revocation, power, IRQ/tick, debugger, owner loss and completed
window transitions. A reschedule serviced by the pool resolver is no
longer pending; the earlier matrix retains pending-reschedule coverage.
Another 72 scalar comparisons cover V86/PM16/PM32, byte/word/dword OUTS,
address and ES overrides, REP/REPNE, both DF directions and preserved
upper register halves. Their physical replay callbacks assert IRQs are
disabled, and the fixture checks IRQ restoration after replay.
The focused VGA sanitizer run completes the existing 1,079,298 VGA checks,
333 interruption comparisons and all 144 new REP cases before the sandbox
prevents LeakSanitizer from finishing. The full DOS runner completes
174,268,149 default functional checks and 24 groups: 13 pass, 11 stop at
that same leak-check restriction. Canonical i686 compilation of the four
affected kernel units passes. Exact commands and logs are in the report;
these results do not establish leak freedom or qualify a runtime image.

## Supplied evidence

Terminal Velocity's serial lines 2191 through 2647 show a paced Esc break
with OBF clear and no IRQ1 handler active; subsequent keys build up from
one byte to eleven over 44,677 ms. The accompanying perf interval at line
2193 has 77 INT16 idle waits and one IRQ0. The CPUID row at line 47 has
VME off and `cpuid_vme_pvi=0`, excluding native VME instruction execution
as the cause in this run. This is a clock/input dependency, not a full
keyboard FIFO or lost host events.

The input screenshots also show earlier calibration divergence: Hocus is
still on its main menu after the final enter-game wait, Raptor is at pilot
creation, Wacky is at its main menu, and Duke II is still fading its skill
menu. The supplied "gameplay" step names alone do not prove gameplay.
Blake Stone's final wait shows loading; the following Ctrl capture first
shows the level. Its digital gate subsequently times out. These observations
need comparison with the img18 captures and a replay on the integrated fix.

The img18 comparison was read from the retained calibration directories
named by `build/lead-scratch/chain-beta-img18/cal-<title>.log` in the main
tree. In img18, Hocus's fourth Enter already shows episode selection and
its fifth shows difficulty; img19's fourth only reaches the main menu.
Raptor and Wacky similarly reach pilot creation and the main menu late.
Blake Stone's img18 last six-second wait already shows a fully lit level;
img19 still shows loading. Duke II reaches gameplay in both runs but only
img18's first Q produces the quit confirmation. Terminal's img19 menu
return dialog remains visible while the serial FIFO accumulates keys.

All six supplied logs have zero reported drops and flushes. Hocus uses
only the synthetic INT9 path (`in60=0`, `paced=0`), so its startup drift
cannot be caused by the changed raw-key hold floor. The fullscreen VGA
exclusion is a concrete img19 code regression, introduced by fx-dosvga's
new trapping policy; the idle-clock dependency is older and the longer
hold makes its exposure larger. A runtime bisect was not performed. The
remaining attribution of individual game outcomes is an inference from
the captures and these host-reproduced mechanisms.

Host verification, the complete calibration audit and exact lead replay
commands are recorded in `build/codex/fx-acc19-report.md`.

## Calibration class audit

All suite JSON files were parsed recursively. The DOS calibrations are in
`tests/suites/acc-t23.json`: 20 single-player recipes, 20 IPX endpoint
recipes and 20 original-installer recipes. Installer actions are nested
under `dos_install.steps`; auditing only the outer bootstrap would miss
their fast typing. The expanded recipes contain 5,428 key/chord or text
character actions, including 4,731 holds below 200 ms and 3,887 following
pauses below 200 ms. Counts include desktop/bootstrap input as well as DOS
input, and are an exposure inventory, not failure counts.

Every game-input action uses the common 200 ms hold and one-second pause;
its explicit multi-second waits add to that pause. Original installers
also use the acceptance defaults (60 ms hold, 120 ms per text character)
and deliberate 50 ms pauses for edit/backspace runs. They must keep working
at those speeds. Do not extend all waits, insert padding keys, loosen
natural-return/audio checks or promote captures of a menu as gameplay.

The affected title set is the full twenty-title catalogue: DOOM, Quake,
Wolf3D, ROTT, Keen 4, Duke3D, Heretic, Hexen, Descent, Descent II, Shadow
Warrior, Wacky, Cosmo, Duke II, Raptor, Hocus, Bio Menace, Blake Stone,
Terminal Velocity and Jazz. Both paired-IPX roles share the same transport
and timing exposure. The per-case inventory is saved under
`build/codex/fx-acc19-calibration-audit.json`.

## Host evidence

The calibrated idle regression fails on unchanged img19 when the scheduler
stops CPU accounting at the wait. After the fix, all 72 cases pass, along
with six 64-press bursts crossing FIFO and sequence-number wrap. The
VGA-owner regression fails at 769 exits before the VGA correction; after
it, both V86 and PM need one exit for 768 components, matching the scalar
hardware/shadow palette and cursor. Retrace polling also matches its
scalar result and resets the attribute flip-flop correctly.

The default DOS host harness completes 174,268,149 functional assertions.
Existing VGA checks, keyboard/last-scan/CLI tests, PM fast controls,
scheduling/PIT, paging, audio and return-path checks complete their
functional assertions. LeakSanitizer cannot finish in this sandbox; its
ptrace/process restriction also affects the unchanged baseline. The new
regressions additionally exit 0 on the repository's existing native cost
fixture. A missing owner-query stub in the CPU-only guest runner was
corrected; its guest-exec, DPMI16 and EMS quit groups then all pass.

After the P2 correction, 333 interrupted scalar comparisons pass on the
native fixture and the canonical sanitizer fixture, covering counted and
decoded palettes, status, straight-line output and REP OUTSB in V86/PM.
The full DOS runner completes 24 groups: 13 pass and 11 stop at the same
LeakSanitizer sandbox restriction, with no functional assertion failure.
The CPU-only guest-exec, DPMI16 and EMS quit groups now pass in that runner.
Exact commands and logs are in the implementation report. Exact idle-clock
fractional accounting and repeated real INT16/application sampling remain
separate coverage gaps identified by the review.

The four changed kernel C units compile with the canonical i686 flags,
warnings as errors and the 4 KiB frame bound. All 63 calibration-tool host
tests pass; schema validation covers 20 installer files/585 steps and 20
gameplay files. The broader acceptance-tool module has 112 passes, one
skip and three environment failures (two prohibited local sockets and one
LeakSanitizer failure). Sanitizer settings were not changed.

These are host results. The lead still needs the canonical build and the
six unchanged gameplay explorations followed by actual acceptance, with
the full `acc-t23` gate before a hardware image. No new image or runtime
game pass is claimed here.
