# fx-modex: Jazz Jackrabbit's Mode X smooth scrolling is shown as scrambled planar data

- **Written:** 2026-10-31 10:14 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-modex`, branch `wt/fx-modex` from `wt/integ-beta`. It contains fx-hocusvga and fx-egablank.

## Evidence

Jazz Jackrabbit gameplay ran on Beta image `847d5a3b`, calibration run `5626a244`. The run directory is under `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`.

fx-dpmi21 made the game start: full screen 13h, digital sound at 10,050 Hz. The picture is wrong, though:
- for about 60 s the screen is a dark purple field with a black rectangle;
- it then turns near-black with fragments of the Jazz sprite;
- in game, the level shows as scrambled planar data with colour fringes.

Jazz uses unchained 256-colour mode (Mode X) with hardware smooth scrolling:
- CRTC start address 0Ch/0Dh;
- Attribute Controller pel panning, index 13h;
- the CRTC offset register, 13h, for a wide virtual screen;
- probably line compare and page flips during retrace.

## Scope

1. **Reproduce** the game's sequence on the host through the production full-screen and window presentation paths: the VGA virtualisation, the presenter, and the full-screen pass-through and transfer. Set mode 13h, then unchain:
   - Sequencer 04h Chain-4 off;
   - CRTC 14h/17h byte or word mode;
   - CRTC 13h offset for a 320+ pixel virtual width;
   - planar writes with the map mask;
   - start-address changes and pel panning per frame.

   A scratch copy of the shareware archive (`build/downloads/dos-titles/`, read-only) may be used to trace the exact register writes. Delete it afterwards.
2. **Fix** the presentation so the visible window comes from the right planes and offset.
   - Honour the CRTC offset (virtual width), the start address in unchained mode (in units of 4 pixels), and pel panning.
   - Do the same in the full-screen path. In real full screen the hardware scans out directly, so check what the VM's register state and planes look like after our transfers.
   - Cite the IBM VGA technical reference, Michael Abrash's Mode X articles, and DOSBox or QEMU's VGA code in `docs/validation/fx-modex.md`.
3. **Tests.** Write a host test that renders a known Mode X scrolling sequence and compares the visible frame with an expected one. It must fail before the fix and pass after. Run with `nice -n 19`:
   - `bash scripts/test/host_kernel_tests.sh --dosvm`;
   - `tests/host/test_dos_fullscreen.py`;
   - `tests/host/test_presenter_display.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Never copy game bytes into tracked files.
- Write the report to `build/codex/fx-modex-report.md`.
