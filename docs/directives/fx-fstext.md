# fx-fstext: full-screen text mode on QEMU shows every character in every other cell

- **Written:** 2026-10-31 18:21 by the lead. Implementer: the next free Claude agent, or Codex after 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-fstext`, branch `wt/fx-fstext` from `wt/integ-beta`.

## Evidence

fx-war2ret found this while tracing Warcraft II. Its report is `build/lead-scratch/reports/fx-war2ret/fx-war2ret-report.md` on main after the merge.

On QEMU's standard VGA, a DOS program's text in a VGA full screen appears as `E.R.R.O.R.:.`: each character fills every other cell. Examples are the screendump `screen-36-war2-fullscreen-auto.ppm` in runs `07899f25` and `f99b6aab`, under `/home/peronslayer/Desktop/CiukiOS-wt-beta-img5/build/test-runs/acc-t23/`.

The cause given in that report: QEMU's text renderer and the VGA memory model place text characters at different offsets, because of odd/even addressing, the plane 0/1 layout of characters and attributes, and Chain/Odd-Even mode. The full-screen load of text memory into the adapter writes them where QEMU's renderer does not read them.

## Scope

1. Reproduce on the host through the production full-screen entry, transfer and return paths. A VM in text mode 03h with known characters enters full screen. Check which adapter planes and offsets the text and attributes land in, against:
   - the IBM VGA technical reference: Sequencer 04h Odd/Even, GC 05h/06h, the plane 0/1/2 layout of text and fonts;
   - QEMU's `vga.c` text rendering;
   - DOSBox's VGA memory handling.

   Cite them in `docs/validation/fx-fstext.md`.
2. Fix the load so that text, attributes and the font land where a real VGA BIOS would put them. Real hardware such as the T23's Savage must stay correct.
3. Write a host test that fails before the fix and passes after. Then run, with `nice -n 19`:
   - `bash scripts/test/host_kernel_tests.sh --dosvm`;
   - `tests/host/test_dos_fullscreen.py`;
   - `tests/host/test_presenter_display.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-fstext-report.md`.
