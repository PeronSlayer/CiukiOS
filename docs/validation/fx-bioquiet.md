# fx-bioquiet: a blinking text screen never read as quiet

Directive: [fx-bioquiet](../directives/fx-bioquiet.md). Worktree
`wt/fx-bioquiet` from `wt/beta-img14` (`4e90ffac8`). Host evidence only; no
QEMU, no image. Result: a **harness defect** in the calibration settle
(`scripts/test/dos_calibrate.py` `quiet()`), not a present or repaint defect.

## Evidence

acc-t23 run `f89dc35c` on beta-img14 (std `967da7d1`), case
`acc-install-biomenace`, step `sound-setup-20` (Y confirms Bio Menace's quit;
settle `idle`, 3 s, timeout 300 s, `changed`): `unmatched` after 300.267 s.

1. **What the screen shows.** The game's exit leaves its order screen in text
   mode 640x400 with the DOS prompt below it. The capture of step 29 shows
   "Order Now:" and the "N>" of the first prompt line; the capture of step 30,
   about 300 s later and with only `C:` typed in between, shows the same
   cells blank. These cells have attribute bit 7 set (blink), and the DOS
   prompt's teletype output kept the attributes of the cells it overwrote.
   The calibration captures of run `d7540e23` (bfb587cd) show the same screen.
2. **Two phase clocks.** The DOS window renders the cursor and the attribute
   blink from guest time: `dosvm_vga_present` takes
   `tick / DOSVM_BLINK_TICKS` (500 ms) and `tick / DOSVM_CURSOR_TICKS`
   (250 ms), `src/kernel/vm/dosvm_internal.h`. A screen whose content never
   changes shows 2 x 2 = 4 states, one cycle per guest second.
3. **The guest clock is not the host's.** The runner starts QEMU with
   `-icount shift=1,sleep=on`. Between the quit and the next command, the guest
   `start_ms` stamps of the `[storage] barrier` records cover 197.9 s in
   300.3 host s: the guest clock ran at **0.659** of the host's. In the earlier
   passing runs of the same step it ran at 0.43 (img12, `440d7382`, settled in
   12.4 s) and 0.60 to 0.62 (img5, img9 and img10, settled in 60.2, 18.5 and
   37.8 s).
4. **The harness samples in host time.** `Session.tick` takes one screendump
   per `SAMPLE_PERIOD` (1 s) of host time, on run.py's 25 ms tick, which is a
   cadence of about 1.025 s. At a ratio of 0.659 each sample moves the guest
   phase by about 0.675 s, or 2.7 quarters of the 4-state cycle. The samples
   then read the states in an order such as 0, 2, 1, 0, 2, 1, 3, and every
   3 s window holds three or four states.
5. **The old rule.** `quiet()` accepted one state, or two states with at
   least two transitions. A sampled 4-state cycle passes only when the
   aliasing happens to leave one or two states in the window. A replay of
   the rule against the modelled screen (`tests/host/test_dos_settle.py`
   model, 1.025 s cadence, 20 phase offsets per ratio) shows where it passes:

   | Guest/host ratio | Old rule |
   | --- | --- |
   | 0.30-0.39 | never quiet |
   | 0.41-0.56 | quiet |
   | 0.57-0.87 | never quiet |
   | 0.88-1.04 | quiet |
   | 1.06-1.19 | never quiet |

   The passing runs had average ratios at the edge of a passing band. Their
   settle times varied from 12 to 60 s, waiting until the load moved the
   ratio into the band. f89dc35c stayed at 0.659 for 300 s.
6. **No runaway repaint.** After the quit, the desktop's 2 s records read
   `frames=13-14 presents=14 scene_px=9400 direct_px=66560`. The prompt
   before the game, with a cursor and no blink cells, read `frames=20
   presents=20 direct_px=66560`. The presented pixels per window are the
   same, so a stable prompt costs only its phase repaints. The perf records
   show the guest waiting at the prompt (`idle_28` 38-145 per record), and
   the `idle` half of the settle was satisfied throughout.
7. **No torn present.** fx-swpresent changed the lease copy path
   (`display_present.c frame()`, used by leased full-screen programs), not the
   desktop's present of a DOS window (`direct_px`). A capture that caught a
   partial present of a phase change would see a state that is a combination
   of cursor and blink phases, or a rare state that does not recur. Neither
   explains three or more states in every window for 300 s. The aliasing in
   point 5 reproduces both the failure and the earlier passes.

History: `fx-games20-calibration.md` (run `bad32bdb`) already recorded two
post-exit settles of Bio Menace as unmatched, "blinking order-screen text
keeps the screen from reading quiet". Its step file then used fixed 20 s
waits for `installed-return-1..3`. That worked around the defect for those
steps, but `sound-setup-20` was left exposed.

## Sources

- FreeVGA, *VGA Text Mode Cursor* (mirror:
  <https://www.scs.stanford.edu/10wi-cs140/pintos/specs/freevga/vga/textcur.htm>):
  "The on/off state of the cursor changes every 16 vertical frames … The
  cursor blink rate is thus fixed and cannot be software controlled on the
  standard VGA."
- FreeVGA, *Attribute Controller Registers*, Attribute Mode Control Register
  bit 3 *Blink Enable*
  (<http://www.osdever.net/FreeVGA/vga/attrreg.htm>): with the bit set,
  attribute bit 7 blinks the character instead of selecting the background
  intensity. The character blink is clocked from the same vertical frame
  counter (*VGA Text Mode Operation*, same mirror, `vgatext.htm`). The cursor
  blink and the attribute blink are therefore two independent visible phases
  of a static text screen on real hardware too. CiukiOS renders both; this
  directive does not change them.
- QEMU System Emulation, *Invocation*, `-icount`
  (<https://www.qemu.org/docs/master/system/invocation.html>): "The virtual
  cpu will execute one instruction every 2^N ns of virtual time"; with
  `sleep=on`, while the virtual CPU sleeps, virtual time advances at real
  time. While the guest executes, `shift=1` advances 2 ns of virtual time per
  instruction, so the virtual clock trails the host's whenever TCG executes
  fewer than 500 M guest instructions per host second. This is why the ratio
  in point 3 is below 1 and moves with the load. The documentation's
  `sleep=on/off` text was corrected upstream in 2025
  (<https://mail-archive.com/qemu-devel@nongnu.org/msg1119814.html>).
- Windows 95/98 V86 DOS sessions versus NTVDM: not relevant here. The
  question is how a test harness samples a VGA text screen, not how a DOS
  window should look. The windowed text renderer
  (`src/kernel/vm/virtual_vga.c`, attribute blink, cursor) is unchanged.

## Decision

The harness rule is wrong for VGA text. A static text screen has up to
`TEXT_PHASES` = 4 states (cursor x attribute blink), clocked in guest time.
The harness samples it in host time and cannot know the phase. No sampling
period avoids the aliasing while the guest/host ratio is free.

New rule in `quiet(samples, now, seconds, phases)`:

- Unchanged: one state in the window, or two states with at least two
  transitions. A single change A..A B..B is still not quiet until A leaves
  the window.
- Added, only when `phases` is true: the window may hold up to four states
  if **every one of them was already seen** in the `phase_lookback(seconds)`
  before the window, which is `TEXT_PHASES * (seconds + SAMPLE_PERIOD)`
  (16 s for a 3 s settle). Quiet then means that no new state appeared for
  `seconds` and the screen only revisits states it already showed.
- Why that lookback: if the aliased samples walk the four states one after
  another, each state lasts less than a window (otherwise one state fills a
  window and the old rule applies), so one walk takes less than four windows
  plus a sample each.
- `phases` comes from `VideoWatch.text_phases()`. It is true while the last
  `[dosvm-window] video` record of this VM says `text=1`, and only while the
  VM has emitted fewer than 32 of them (`DOSVM_WINDOW_VIDEO_RECORDS`). After
  the 32nd record a later mode change would not be seen, so the mode is
  unknown and the strict rule applies. Graphics modes have no hardware cursor
  or attribute blink, so they keep the strict rule.
- `Settle.poll` keeps the samples of the lookback (hashes only). The
  `changed` baseline (`final_states`) is unchanged: widening it to the
  lookback would hide a step whose key returns the screen to one shown a few
  seconds earlier (Esc out of a menu).

What the rule still refuses: a screen showing a new state (a progress counter,
a copy, a new menu) is never quiet until that state recurs or leaves the
window. A cycle of more than four states is never quiet. A busy guest never
passes an `idle` settle, because its perf records show no input waits.

What it now accepts: a text screen that loops through four or fewer frames
with no other change, for example a spinner animation, reads as quiet. VGA text
screendumps cannot tell such a loop from a blink. For `idle` settles the
perf records still require the guest to be waiting for input. No promoted
step waits on such a spinner.

A replay of the new rule over guest/host ratios 0.20-2.00, cadences of
1.0-1.05 s, jitter and 15 phase offsets each always returns quiet. For a 3 s
settle the worst case is 13 s and the median 6.4 s; for a 5 s settle 21.6 s
and 9.3 s. The new rule only adds accepted cases, so a settle that the old
rule matched still matches at the same time.

## Audit: other titles returning from graphics to a text prompt

Every promoted calibration step that settles `idle` or `quiet` on a text
screen right after a graphics screen, across the acc-t23 runs of beta-img12,
img13 and img14 and the calibration runs (`build/calibration/*`). Times are
the settle's elapsed seconds; the settle is 3 s.

| Title | img12 | img14 | Calibration | Blink cells after the exit |
| --- | --- | --- | --- | --- |
| biomenace | 12.4 | 300 (unmatched) | 72.2 | yes ("Order Now:", prompt "N>") |
| blakestone | 21.0 | 8.9 | 38.3 | yes ("1-800-APOGEE1" cells differ between captures) |
| cosmo | 11.3 | 38.6, then `installed-return-1/2` 92.5 and 93.6 | 10.3 | probable (order screen; small row differences between captures) |
| rott | 20.2 | 18.5 | 30.6 | inconclusive (the prompt scrolls between captures) |
| doom | 12.4 | 12.8 | 14.8 | inconclusive (ENDOOM scrolls between captures) |
| keen4, duke2, heretic, quake, wolf3d | 5.3-8.3 | 6.1-8.0 | 5.8-6.8 | none seen |

Bio Menace, Blake Stone and Cosmo are in the same class: Apogee order screens
with attribute blink. Their long settles came from the same aliasing.
`biomenace.json` works around it with fixed 20 s waits for
`installed-return-1..3`. Changing those steps would change the promoted
`steps_identity` and need a new promotion, so they are left as they are. The
new rule makes such waits unnecessary for any future step file.

Other screen samplers in the harness were checked:

- `acceptance.py` `_settled` and `_still` pace the acceptance cases'
  `screen_settle` and wizard steps. A bound there ends in a recorded
  `screen_settle=timeout` and the case continues; the case never fails on it.
- `dos_gameplay.py` does not use `quiet()`.

## Tests

`tests/host/test_dos_settle.py` (14 tests, host only, no runner lock):

- the phase model is read from `dosvm_internal.h` and `dosvm_vga.c`;
- a replay of f89dc35c: ratio 0.659, cadence 1.025 s, `changed` from the
  game's graphics screen. It ends `idle` in under 30 s, and `unmatched`
  under the strict rule (the defect);
- a sweep of ratios 0.20-2.00 for 3 s and 5 s settles: always quiet, within
  twice the lookback plus the window;
- negative cases: a progressing text screen, a five-state cycle, a new screen
  before its states recur, states seen only before the lookback, a busy guest
  on a cycling screen, and graphics or unknown modes;
- `VideoWatch.text_phases()`: text, graphics, another VM's record, and the
  32-record cap;
- a session test: `dos_calibrate.Session` over acceptance's FakeQMP, with
  screendumps cycling three states. In a text window the step ends `quiet`;
  in a graphics window it ends `unmatched`. On the old harness the text case
  fails (`unmatched`) and every other test errors on the missing API.

## QEMU evidence still needed (the lead)

Rerun `acc-install-biomenace` on an image with this harness (the harness is
host-side, so the image can stay `967da7d1`). In `result.json`
`dos_installation.steps`:

- `sound-setup-20`: `"result": "idle"` with `elapsed` well under 300 s
  (expected under about 20 s);
- every other step's result unchanged.

`acc-install-blakestone` and `acc-install-cosmo` should show shorter
`sound-setup-14`, `sound-setup-8` and `installed-return-*` settles than the
figures in the audit table.
