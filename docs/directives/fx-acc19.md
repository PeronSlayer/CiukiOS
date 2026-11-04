# fx-acc19: beta-img19 DOS input/exit regression (5 games do not return, Blake Stone digital audio)

- **Written:** 2026-11-04 20:25 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. Priority: the owner is trying beta-img19 on hardware now.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc19`, branch `wt/fx-acc19` from `wt/beta-img19` (HEAD `c07112950`).
- **Evidence:** the img19 gameplay exploration (chain rebind stage, image `8865c5a0…`, profile `qemu-t23`); run directories in the worktree under `build/codex/acc19/<game>/` (serial.log, input-*.png per step, screen-fail.ppm, result.json):
  - duke2, terminal, hocus, raptor, wacky: `step returned: timeout after 120 s waiting for ... dosbox: program returned` — the scripted quit sequence no longer exits the game; Hocus Pocus ends on the "not yet registered" screen, i.e. the keys landed in a different menu;
  - blakestone: `step digital: timeout ... [vm-audio] vm=… play_dma=[15] hz=… units=…` — no digital playback record.
  All six passed the same exploration on beta-img18 (`build/lead-scratch/chain-beta-img18/explore.txt` in the main tree: rc=0). img19 adds over img18: fx-acc18 (keyboard hold raised to 200 ms in `dosvm_kbd.c`, Creative ADPCM), fx-t23-perfdos (time/flags/mouse fast paths), fx-vme (VME), fx-dossched (foreground policy, SB boosts, PIT coalescing), fx-dosvga (VGA shadow, palette batching), fx-dpmi10, fx-acc18b (acceptance input ordering).

## Do

Compare each failing run step by step with the input screenshots and the serial `[dosvm] kbd`/`[vm-audio]`/`perf` records, find which img19 change causes it (keyboard hold timing versus the scripted waits, key ordering, PIT/time fast paths changing game timing, VME/IF delivery of IRQ 1, SB IRQ/DMA changes for Blake Stone), and fix the product; real users type with presses of 50-300 ms and fast typing must not lose or reorder keys. Regressions that fail on the img19 code. Audit the class: every scripted DOS calibration in `tests/suites/` with short waits after keys.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). List the exact calibration/acceptance commands the lead must rerun. Report in `build/codex/fx-acc19.md`.
