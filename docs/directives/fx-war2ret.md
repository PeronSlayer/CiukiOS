# fx-war2ret: after Alt+Enter back from full screen, Warcraft II's window shows text mode

- **Written:** 2026-10-31 17:40 by the lead. Implementer: the next free Claude agent, or Codex after 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-war2ret`, branch `wt/fx-war2ret` from `wt/integ-beta`.

## Evidence

The case `acc-dos-games` check `war2` fails on Beta images `847d5a3b` and `ee36794b`. Run `07899f25`, `/home/peronslayer/Desktop/CiukiOS-wt-beta-img5/build/test-runs/acc-t23/07899f25/serial.log`, VM generation 9905.

1. **Before full screen.** The demo starts in the window as `[dosvm-window] video vm=1 gen=9905 vbe=0 width=640 height=400 text=1`.
2. **Full screen.** The demo then sets mode 13h. Full screen is entered automatically (`fullscreen_request ... mode=19`, `fullscreen=1`), and it runs in protected mode (`pm=` thousands of exits).
3. **The hotkey return.** The watchdog records `[dosvm] fullscreen_watchdog ... reason=return-or-fault cause=hotkey`, then `fullscreen_return ... transfer=0 capture=complete capture_pages=0/0`.
4. **After the return.** The window reports `[dosvm-window] video vm=1 gen=9905 vbe=0 width=640 height=400 text=1` again. The step `war2-graphics` waits 900 s for a `text=0` graphics window and times out.

DOOM, Wolfenstein 3-D, Duke Nukem 3D and Quake in the same case return to a graphics window correctly.

Warcraft II uses SVGA 640x480 through VBE in protected mode after its intro: the 1.0.1 alpha added VESA in the window for it.

## Scope

1. **Find why the window's video state after the return is text mode.**
   - Check the VGA and VBE state capture at full-screen return (`capture_pages=0/0`).
   - Check the presenter's mode detection (VBE mode set through protected-mode INT 10h, now translated by fx-modex and fx-dpmi21, and VBE 4F02h through the DPMI real-mode call path).
   - Check whether the game's VBE mode set happened while in full screen and was never mirrored to the window state.
   - Find what triggered the hotkey-cause return in an unattended run.

   Compare with QEMU's and DOSBox's VBE handling, and cite them in `docs/validation/fx-war2ret.md`.
2. **Fix it** so a return from full screen always shows the VM's current mode in the window: text, VGA, or VBE linear or banked.
3. **Tests.** Write a host test of the sequence that fails before and passes after: mode 13h, full screen, a VBE mode set in protected mode while in full screen, return. Then run with `nice -n 19`:
   - `bash scripts/test/host_kernel_tests.sh --dosvm`;
   - `tests/host/test_dos_fullscreen.py`;
   - `tests/host/test_presenter_display.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Never copy game bytes into tracked files.
- Write the report to `build/codex/fx-war2ret-report.md`.
