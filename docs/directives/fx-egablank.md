# fx-egablank: full-screen EGA programs briefly leave the VGA with no valid display

- **Written:** 2026-10-31 06:01 by the lead. Implementer: the next free Claude agent, or Codex after 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-egablank`, branch `wt/fx-egablank` from `wt/integ-beta`.

## Evidence

Cosmo's Cosmic Adventure runs full screen in mode 0Dh on Beta image `f3fbac42`. The calibration runs are under `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`:
- `bd901fb4` and `2d73fb28`: the gameplay checkpoint is QEMU's 640x480 "Guest has not initialized the display (yet)" placeholder, region hash `41dd2846…`, not the HUD (`87c46fc6…`).
- `887f7268`: the same placeholder.
- `a74a54df`: the per-key dumps show all-black 640x400 frames between normal ones, right after keys.

QEMU's emulated VGA shows that placeholder when its register state describes no valid display. So at moments the full-screen presenter, the VGA pass-through, or the guest's palette writes, page flips and register programming leave the physical (here emulated) VGA without a valid mode.

On real hardware this may be visible flicker or a blank frame. It also makes Cosmo's gameplay region unstable for acceptance.

## Scope

1. **Find what leaves the VGA in that state.**
   - Model the sequence on the host: mode 0Dh set, start-address page flips through CRTC 0Ch/0Dh, Attribute Controller and palette writes (3C0h index/flip-flop, PAS bit), vertical-retrace waits.
   - Compare the register state the presenter or pass-through writes with what a real EGA or VGA BIOS keeps valid.
   - Check in particular:
     - the attribute controller's Palette Address Source bit (screen disabled while it is clear);
     - the 3C0h flip-flop handling across a guest read of 3DAh;
     - sequencer resets;
     - CRTC protection.

   fx-hocusvga's unchained-VGA work is the closest existing code (`docs/validation/fx-hocusvga.md`).
2. **Fix it** so the display stays valid during every guest operation a real VGA allows. Use QEMU's VGA source and the IBM VGA technical reference, cited in `docs/validation/fx-egablank.md`, for when QEMU reports "not initialized".
3. **Tests.**
   - Write a host test of the sequence that fails before and passes after.
   - Run with `nice -n 19`:
     - `bash scripts/test/host_kernel_tests.sh --dosvm`;
     - `tests/host/test_dos_fullscreen.py`;
     - `tests/host/test_presenter_display.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Never copy game bytes into tracked files.
- Write the report to `build/codex/fx-egablank-report.md`.
