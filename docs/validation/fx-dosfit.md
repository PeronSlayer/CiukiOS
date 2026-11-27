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

## Amendment 1: native VESA coverage

The VBE presenter previously sampled 800×600 down to 640×480 before Fit,
so missing source pixels could not be recovered by the window filter.
[VESA VBE Core Functions 3.0](https://read.seas.harvard.edu/~kohler/class/04f-aos/ref/hardware/vbe3.pdf),
“VBE Mode Numbers” and Function 01h, defines 103h as indexed 800×600 and
114h as RGB565 800×600 and describes pitch and channel masks. The current
mode table agrees. Preserve those guest buffers and apply exact 5:4 area
coverage in both axes only when normalizing these modes to the DOS surface.
Each destination pixel has two contributors per axis, with weights 4:1,
3:2, 2:3 or 1:4. Combine the four RGB colours with denominator 25 and round
once; constant divisions compile to integer multiplication and shifts.

Check dirt for both complete source row spans, including all 800 columns.
The old 640-column index cache cannot represent every contributing index;
for these modes let the surface writer compare the filtered RGB rows and
reconvert all rows after palette changes. Keep the existing cache for
640×480. This avoids a second framebuffer allocation and remains bounded
at four colour contributions per output pixel. Measure native 800×600
full-frame, sparse and idle cases in the existing presenter benchmark;
host timings remain distinct from physical Pentium III evidence.

The amended host run reaches `dosvm host tests: PASS` (69,908,909 checks),
including both native line sweeps and the five unchanged VGA goldens.
The window replay passes. The properties fixture verifies 600 punctuation
ink rows at 80×50 and 325 at 40×25, in addition to the existing 80×25
fixture. No golden is re-pinned. Pentium III code generation has no divide,
floating-point, SIMD or runtime helper in the coverage loop; the complete
VBE unit also compiles with the production i686 flags and its 4 KiB frame
limit (`vbe_render`: 3,476 bytes).

The existing ASan/UBSan presenter benchmark measures 1.929 ms per full
800×600×8 frame and 2.559 ms per full RGB565 frame on this host (100 frames
each); source-row-4 updates take 24.9/26.2 µs and idle takes 1.25/1.33 µs.
Idle converts no bytes. The full-frame bounds are 768,000/1,536,000 source
bytes read per frame, with no allocation. These are host measurements,
not physical Pentium III results. Properties, DOS VM and benchmark processes
finish their assertions but exit 1 when LeakSanitizer cannot inspect threads
under this sandbox's ptrace restrictions. Leak detection was left enabled;
the lead must rerun these commands where LeakSanitizer can complete.
