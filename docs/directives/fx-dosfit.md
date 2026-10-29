# fx-dosfit: a DOS window scaled to fit keeps every text stroke

- **Written:** 2026-10-29 23:03 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosfit`, branch `wt/fx-dosfit` from `wt/integ12`.

## Evidence

The calibration captures on QEMU (image `89c2f278…`) show a DOS Box at its default size, with the zoom box set to "Fit" (`apps/dosbox/window.h` `db_zoom`). At 640×400, a text mode drawn into the smaller window loses whole pixel rows:
- `SET BLASTER=A220` reads as `SET BLASTER-A220`, because one bar of `=` is gone;
- `INSTALL.EXE` reads as `INSTALL EXE`, because the dot is gone;
- `C:\>` reads as `C.\>`, because one dot of the colon is gone.

This is plain nearest-neighbour row dropping. The calibration tool and every user see wrong characters.

On Windows 98, a windowed MS-DOS program's text is drawn with a chosen font size ("Auto" picks a size that fits). The text is never decimated by dropping rows. Graphics modes are stretched by the display driver.

## Scope

1. **Text modes in a scaled window** keep every glyph stroke. Two acceptable designs:
   - render text from the font at the cell size the window allows, like Windows 98's "Auto" font sizes;
   - downscale with an area filter (box or coverage) that preserves thin strokes, with integer arithmetic only (see fx-shotfix1's i686 division rule).

   Pick the one that fits the existing DOS window presenter. Check its cost per frame on a Pentium III-class CPU. Cache what can be cached: text cells change rarely.
2. **Graphics modes in Fit** use a filter that does not drop single-pixel lines. Keep the existing integer scales (100 % and 125 %) exact.
3. **Host frame tests:**
   - a text screen with `=`, `.`, `:` and `;` in Fit at the default window size, asserting each glyph's strokes survive (no blank row where the 1:1 glyph has ink);
   - a graphics-mode one-pixel-line test;
   - the existing DOS window goldens, re-pinned only after viewing.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially, with `nice -n 19`: the DOS window and DOS properties host tests (`tests.host.desktop.test_dosbox_properties`, the DOS window presenter tests you find) and the desktop module.
- Write the report to `build/codex/fx-dosfit-report.md`.

## Amendment 1 (2026-10-29 23:42, lead): from the Codex review of `d12e6169b`

Implementer: Codex `gpt-6.1-sol`, effort `high`, in the same worktree. The review is `build/lead-scratch/fx-dosfit-review-2338.md` on the lead's tree.

The 480→452 filter is correct: its coverage, bounds, damage handling and i686 arithmetic all check out. One P1 remains.

**P1: VESA 800×600 is decimated before the filter.**
- **Where:** `src/kernel/vm/dosvm_vga_vbe.c:520` picks `floor(y*600/480)` rows, and the column loop at `:543` likewise drops 800→640.
- **Effect:** a one-pixel line at guest y=4 or x=4 never reaches the window filter. This affects VESA modes 0x103 and 0x114.
- **Required:**
  - preserve coverage in both axes during VESA normalization, using integer arithmetic only, with no division per pixel;
  - update damage dependencies for every contributing source row and column;
  - keep the cost bounded on a Pentium III-class CPU (measure it in the existing bench).
- **Tests:**
  - native 800×600 horizontal and vertical line sweeps through the production presenter;
  - 80×50 and 40×25 text fixtures, besides 80×25.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the DOS window properties tests, the window replay, the VGA/VBE presenter tests (the dosvm section) and the bench, sequentially with `nice -n 19`.
- Append to `build/codex/fx-dosfit-report.md`.
