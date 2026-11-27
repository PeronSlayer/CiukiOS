# DOS VM CP437 fonts

The DOS VM uses Henrique Peron's FreeDOS CPIDOS v3.0 hand-drawn bitmap
fonts, GPL-2.0-or-later, at their native 8×8, 8×14 and 8×16 sizes. Preserve
all 256 glyphs, including display symbols at 01h–1Fh and 7Fh. No character
is transliterated or replaced with a question mark. Source and notices live
in `assets/fonts/upstream/freedos/`; `scripts/build_cp437.py` extracts CP437
from the pinned EGA.CPI without scaling, then emits the internal C tables.

Research and implementation decision (2026-10-30):

- [FreeDOS CPIDOS](https://gitlab.com/FreeDOS/base/cpidos), preserved upstream
  README.TXT: Henrique Peron, copyright 2002–2011, GPL version 2 or later;
  the author describes redrawing/realigning the glyphs.
- [DOSBox Staging licence](https://github.com/dosbox-staging/dosbox-staging/blob/main/LICENSE),
  bundled binaries section: these CPI files are hand-drawn FreeDOS fonts,
  decompressed from CPX. Use its EGA.CPI blob
  `447131cce547e889a9b273e83a3d70b436aabbe4`, not firmware-extracted fonts.
- [Ralf Brown's Interrupt List](https://www.cs.cmu.edu/~ralf/files.html),
  [INT 10h/1130h entry](https://www.delorie.com/djgpp/doc/rbinter/id/63/1.html):
  BH=0/1 return INT 1Fh/43h; BH=2/3/4/6 return ROM 8×14/8×8/8×8 high
  half/8×16. CX describes the current screen font, DL the last screen row.
  Keep the existing VM ROM addresses F000:2000 (16), F000:3000 (8),
  F000:3400 (8 high half), F000:4000 (14). Initialize the missing INT 1Fh
  vector to the high half; initialize INT 43h to the current mode's font.
  ROM-load services copy these same bytes into plane 2, including 32-byte
  slots with zero padding, and preserve user font loads and block selection.
- Windows 98 Resource Kit, Appendix A, "Changing the Code Page"
  (`wrkappa_3.htm`, local read-only reference): DOS console fonts have a
  separate code page from Windows application text; US default is 437.
  This change concerns VGA glyphs, not Windows ANSI or DOS file encoding.

Repository audit: `dosvm_vga.c` previously generated ASCII from Inconsolata,
removed accents and substituted `?` outside a few hand-drawn ranges.
`virtual_vga_bios.c` already reads the per-VM ROM tables for 11xxh; the
window presenter caches plane-2 glyphs and native VGA sync uploads the same
planes. Replacing only the ROM source preserves the cache, Fit filter,
custom guest fonts and C0h–DFh ninth-column duplication. The BIOS vectors
must point inside VM-owned ROM, never host firmware. No public ABI changes.
