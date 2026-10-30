# fx-cp437: the DOS VM has a complete code page 437 VGA font

- **Written:** 2026-10-30 04:02 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-cp437`, branch `wt/fx-cp437` from `wt/integ11b` (`73a44a6f2`).

## Finding

fx-deice proved this (report `../CiukiOS-wt-fx-deice/build/codex/fx-deice-report.md`, outcome item 1). The De-ICE installers (DOOM, Heretic, Quake) draw their input marker with character 10h (►). The DOS Box shows it as `?`.

The DOS VM's text-mode font is synthesized in `src/kernel/vm/dosvm_vga.c` `glyph_row()`:
- ASCII 32–126 come from the desktop's CFN regular font;
- the box-drawing glyphs B3h–DAh and the shades and blocks (B0h–B2h, DBh–DFh, FEh, F9h/FAh) are drawn;
- the accented letters 80h–A5h are reduced to their base letter (`cp437_base`), so they lose their accents;
- every other code renders as `?`: the control symbols 01h–1Fh (☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼), 7Fh (⌂), A6h–AFh (ª º ¿ ⌐ ¬ ½ ¼ ¡ « ») and E0h–FDh (α ß Γ π Σ σ µ τ Φ Θ Ω δ ∞ φ ε ∩ ≡ ± ≥ ≤ ⌠ ⌡ ÷ ≈ ° ∙ · √ ⁿ ² ■).

A real VGA BIOS has all 256 code-page-437 glyphs in its 8×16, 8×14 and 8×8 fonts. The DOS Box of Windows 98 shows them all, in a window and full screen. DOS programs use them everywhere: arrows, markers, card suits, ½, accents, Greek letters, the ° sign.

## Scope

1. **A complete CP437 bitmap font.** Use one whose licence allows redistribution; all licences are accepted, but keep the notice. Candidates:
   - the FreeDOS CPI display fonts (GPL);
   - a public-domain or CC-licensed recreation of the VGA ROM fonts.

   Never extract the font from IBM or Microsoft ROMs or binaries.
   - Deliver 8×16, 8×14 and 8×8 for 400-, 350- and 200-line modes.
   - Generate the tables deterministically into the source tree, with the provenance and licence in `assets/fonts/` (`LICENSES.TXT`, `manifest.json`) and in the unified licence table if it applies.
2. **Use it everywhere the VM shows text:**
   - the windowed DOS Box presenter;
   - the full-screen text path;
   - the VGA BIOS font services that DOS programs read, INT 10h AX=1130h (font pointers for 8×8, 8×14, 8×16 and the 8×8 high half at INT 1Fh) and AX=11xxh (load or select ROM fonts). Check what the virtual VGA BIOS (`src/kernel/vm/virtual_vga_bios.c` and related) returns today, and make it return the ROM font at the documented addresses.

   Keep the glyph cache and the Fit filter (fx-dosfit) working. Box drawing and the 9-dot column duplication for C0h–DFh stay as on VGA.
3. **Host tests:**
   - every one of the 256 codes renders the font's bitmap: no `?` fallback remains, except for code 3Fh itself;
   - a golden for a screen with control symbols, accents, Greek letters and boxes;
   - the INT 10h 1130h pointers return the tables;
   - the existing DOS window goldens, re-pinned only after viewing them.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - the DOS window properties tests;
  - the window replay;
  - the dosvm section of `scripts/test/host_kernel_tests.sh`;
  - the VGA presenter and VBE tests in it.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-cp437-report.md`.
