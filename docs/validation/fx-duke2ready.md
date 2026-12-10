# fx-duke2ready: Duke Nukem II checkpoint on "GET READY" (beta-img9)

Directive: fx-duke2ready (`docs/directives/fx-duke2ready.md`, in git history). Host evidence and
serial logs only; no QEMU, no image.

**Verdict: no emulation defect.** On beta-img9 the loading screen ends sooner
than on the promoted ee36794b reference, in both kernel time and host time.
The promoted step file never waited long enough for the level. The reference
reached the level only because the `digital` sound step waited for the first
SB DMA playback, which on ee36794b came at level start. On beta-img9 the
intro movie's digitized sample plays first, so that step returns immediately.
The proposed step-file change is below.

## Sources

- Duke Nukem II reconstructed source,
  [lethal-guitar/Duke2Reconstructed](https://github.com/lethal-guitar/Duke2Reconstructed)
  (the same author's [RigelEngine](https://github.com/lethal-guitar/RigelEngine)
  carries the classic game logic):
  - `SRC/MAIN.C` `LoadLevel`: `PlayLoadingScreenMusic`, then
    `DrawLoadingScreenBg` (the "GET READY" image), then
    `uiProgressBarState = 1` with step delay 8. The delay drops to 7, 6, 5
    and 4 between the tile, backdrop and sprite loads
    (`LoadSpritesForLevel`). `AwaitProgressBarEnd()`, a palette fade-out,
    `LoadMapData(filename)`, `WriteSavedGame('T')` and `StartLevel()`
    (fade-in) follow.
  - `SRC/UI1.C` `AwaitProgressBarEnd`: spins with
    `uiProgressBarStepDelay = 0` until `uiProgressBarState == 284`. It reads
    no keys, so a key cannot shorten the screen.
  - `SRC/MUSIC.C` `TimerInterruptHandler` runs at 280 Hz. Every second
    interrupt is a 140 Hz `sysTicksElapsed`; on that tick the progress bar
    advances one quarter pixel once `uiProgressBarTicksElapsed >=
    uiProgressBarStepDelay`. The game programs counter 0 with mode 3
    (`0x36`) and the count `1192030L / 280`.
  - So the screen lasts the loading time L, plus at most
    283 × 2 / 280.29 Hz = 2.02 s for the bar. With L under 1 s, as on real
    hardware, that is about 2–3 s, which matches the 1–3 s the directive
    gives. The wait uses neither 61h bit 4, the 8254 counter 1 nor INT 21h
    AH=2Ch. Only the fades poll 3DAh.
- Intel 8254 datasheet (mode 3 square wave, one OUT period per count):
  https://www.scs.stanford.edu/10wi-cs140/pintos/specs/8254.pdf. For counter 1
  and 61h, see the sources in [fx-port61](fx-port61.md).

## Evidence (serial logs)

Two runs are compared: the reference run `a0723457` on image ee36794b
(`CiukiOS-wt-dos-cal/build/calibration/gameplay/duke2/checkpoint.log`,
`run.json`) and run `addfd39d` on image 02395c2c (`CiukiOS-wt-beta-img9/build/test-runs/dos-calibration/addfd39d`).
Run `2cb097f0` is no longer on disk. Kernel times come from the nearest
`[storage] barrier start_ms`. Host times are runner `t` values.

| Event | ee36794b | 02395c2c |
| --- | --- | --- |
| Intro movie music `RANGEA.IMF` (kernel) | ~114.2 s | ~84.9 s |
| Intro digitized sample `play_dma hz=7042` | never played | line 990, kernel ~95.6 s, host 180.3 |
| First `x` reaches the VM (skips intro) | ~120.5 s, 6 s into the intro | ~103.9 s, 19 s into the intro |
| Second `ret` consumed (host) | 288.15 | 234.66 |
| `HESBACKA.IMF` (loading music, `LoadLevel` start) | ~149.5 s | ~134.9 s |
| `ACTORS.MNI` sprite loads | 149.6–157.8 s | 136.0–140.1 s |
| `L1.MNI` (`LoadMapData`, after the bar) | ~161.5 s | ~142.8 s |
| Loading screen, kernel time | ~12 s | ~7.9 s |
| `digital` step matched | line 1606 `hz=5000`, the level-start sample, host 336.4 | line 990, the intro sample, so the step returns at once |
| Checkpoint screenshot (host) | 346.3, 58 s after the ret, in the level | ~255.6, ~21 s after the ret, in the bar's final spin (bar 36 px of 71) |
| IRQ 0 per kernel second, fullscreen to `L1.MNI` | 7816 / 70.6 s = 111 Hz | 11441 / 71.4 s = 160 Hz |
| VM `busy_pm` while loading | ~490 | ~700 |
| INT FEh (DOS file API) cost per call while loading | 430–460 us | ~330 us |

The `up` key arrived at kernel ~140.6 s, while `AwaitProgressBarEnd` was
spinning; that function reads no keys. `L1.MNI` followed 2.2 kernel-s later,
as expected for at most 2.02 s of bar time at the VM's CPU share. Nothing
waited on input.

Per window, IRQ 0 counts divided by the VM's CPU share give 240–280 Hz of
guest time, so the game's 280 Hz clock is intact. The DOS VM PIT advances
with the VM's own execution time (`dosvm_pit_sync`). That is why the VM's
CPU share, raised by fx-fsload from about 0.49 to 0.70, sets how fast the
guest runs per host second. Under QEMU `-icount shift=1,sleep=on`, kernel
time also falls behind host time while the guest is busy.

What caused the failure:

1. fx-fsload made the full-screen VM faster: more guest time and work per
   host second, and cheaper DOS file calls.
2. During the fixed 60 s host wait, the intro therefore got 19 s instead of
   6 s and reached its first digitized sample.
3. The `digital` step searches `since: boot` (`scripts/test/dos_games.py`).
   It matched that intro sample and no longer waited for the level-start
   sample.
4. The fixed `wait 10` plus the 10 s gameplay settle left about 21 host-s
   after the second `ret`. That is about 3 host-s short of the level here.
   The reference needed about 48 host-s to reach the level.

fx-port61, the fx-fsload AH=2Ch fast path and the fx-raptorkbd and fx-war2ret
CLI and 3DAh changes are not involved. The loading screen waits on neither
counter 1, AH=2Ch nor 3DAh. Its only 61h accesses are read-modify-writes:
bit 7 for the keyboard acknowledgement (`UNIT1.C`) and bits 0–1 for the
speaker gate (`BASICSND.C`, `MAIN.C`). It never waits on bit 4. The 16 port-61h exits in the
window of the `up`/`ctrl` keys are those acknowledgements.

## Host test

`tests/host/dosvm_devices_test.inc` (`test_device_pit`, run by
`scripts/test/host_kernel_tests.sh --dosvm`) runs the game's progress-bar
logic on the production DOS VM PIT. It programs counter 0 as `0x36` with
count 4257, reads 61h every ms, and models the step delays 8→4 during a
loading time L, then delay 0. It runs once with fx-port61's counter 1 POST
state ("after") and once with the old 65536 count ("before"):

| L (guest) | After fx-port61 | Before fx-port61 | Bound |
| --- | --- | --- | --- |
| 0 ms | 2016 ms | 2016 ms | 2015–2025 ms |
| 500 ms | 2437 ms | 2437 ms | L < t ≤ L + 2025 ms |
| 1000 ms | 2858 ms | 2858 ms | L < t ≤ L + 2025 ms |

The screen lasts the real-hardware 2–3 s in guest time, with or without
fx-port61.

## Proposed step-file change (lead)

In `tests/dos-titles/gameplay/duke2.json`, change `enter`'s final
`{"wait": 10}` to `{"wait": 50}`. The checkpoint then falls 60 host-s after
the second `ret`, the same distance as in the reference (58 s), which covered
the slower ee36794b loading (level at about 48 s). On beta-img9 the level is
up after about 24 s. The steps identity changes, so the lead must recalibrate
and re-promote. A runner-side alternative is a `digital` step anchored after
`enter-game` instead of `since: boot`. It would change the case for every
digital title, so this note does not propose it.

## Tests run (nice)

- `scripts/test/host_kernel_tests.sh --dosvm`: 20 groups, 0 failed.
- `tests/host/v86_test.c`: PASS (7251298 checks).
- H57 `tests/host/dos/run_unified_file.sh --deice`: 17 groups, 0 failed.
- `python3 -m unittest discover -s tests/host/dos`: 98 tests, OK (4 skipped).
