# DOS window Fit filtering

## Sources and decision

- Microsoft's [Windows 95/98 Auto font explanation](https://devblogs.microsoft.com/oldnewthing/20241022-00/?p=110401)
  describes choosing the largest font that fits the fixed DOS text grid.
  This concerns Windows 9x DOS sessions, rather than NTVDM.
- The Windows 98 Resource Kit, chapter 11, “Font Support in Windows 98”
  (`build/rskt/wrkc11_3.htm`, paragraphs “Understanding Fonts”), distinguishes
  scalable TrueType outlines from resolution-dependent raster fonts.
- Microsoft's [SetStretchBltMode reference](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setstretchbltmode)
  distinguishes row deletion (COLORONCOLOR) from averaging (HALFTONE).
  Its current minimum-client listing does not establish which filters every
  Windows 98 display driver supported.
- Intel's [Architecture Optimization Reference Manual](https://download.intel.com/design/PentiumII/manuals/24512701.pdf),
  table 1-1, gives Pentium II/III integer multiplier latency and throughput
  for the instruction-based cost check. Host timings do not establish
  physical Pentium III performance.

The existing DOS Box receives a 640×480 XRGB surface, including VGA text,
custom guest fonts and graphics. Fit preserves all 640 columns but maps the
480 rows into 452 rows below its toolbar. `db_paint_rows` previously selected
one source row for each output row, dropping punctuation strokes.

Use the directive's permitted area-filter design for this surface. Average
each destination row's exact source coverage independently in R, G and B.
Reduce the ratio to 120/113 so all sums fit in 32 bits (maximum channel
sum 30,600); round to nearest. Geometry is fixed and cached once, with no
heap allocation. Preserve the existing 100% and 125% coordinate rules.
Two-row footprints have a separate fast path; only 24 of the 452 output
rows need a third contributor. Identical source colours bypass blending.
Source damage must include every contributing row, including a third row
when a footprint crosses two source boundaries. Existing sparse scanline
updates retain the already filtered pixels for unchanged text, avoiding
re-filtering settled text cells and avoiding a second framebuffer cache.

Host verification and cost evidence are recorded in
`build/codex/fx-dosfit-report.md`. Physical Pentium III timing and integrated
image validation belong to the lead.
