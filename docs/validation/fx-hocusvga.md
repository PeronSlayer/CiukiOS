# fx-hocusvga: planar reads and latch-dependent stores

Research started on 2026-10-30 (worktree `wt/fx-hocusvga`). Host evidence
does not qualify the game on an image; the lead owns that rerun.

## Primary sources and decision

- [IBM VGA/XGA Technical Reference, May 1992](https://bitsavers.trailing-edge.com/pdf/ibm/pc/cards/IBM_VGA_XGA_Technical_Reference_Manual_May92.pdf),
  VGA Function 2-38–2-40, 2-54, 2-67, 2-71–2-77, 2-79–2-88,
  2-95, 2-102–2-105: CPU reads load the plane latches; read-map select
  selects the returned byte, not which latches load. Write modes 0, 2
  and 3 merge masked bits with those latches; mode 1 copies the latches.
  Mode 0 with bit mask zero is consequently also a four-plane latch copy.
  The CRTC start, offset and line compare select scanout independently of
  CPU memory addressing. DAC transfers use RGB six-bit components with
  address advancement after each triple and reset on a new address write.
- [DOSBox Staging v0.82.2, vga_memory.cpp](https://github.com/dosbox-staging/dosbox-staging/blob/v0.82.2/src/hardware/vga_memory.cpp),
  `ModeOperation`, `RasterOp`, `VGA_UnchainedRead_Handler`:
  the same four write operations and read-latch loading.
- [DOSBox-X vga_memory.cpp](https://dosbox-x.com/doxygen/html/vga__memory_8cpp_source.html),
  `VGA_Generic_Read_Handler` and `VGA_Generic_Write_Handler`:
  physical chain-4 offsets and odd/even plane selection. Ciuki's existing
  physical plane representation is retained.
- [DOSBox-X vga_draw.cpp](https://dosbox-x.com/doxygen/html/vga__draw_8cpp_source.html)
  and [vga_dac.cpp](https://dosbox-x.com/doxygen/html/vga__dac_8cpp_source.html):
  scanout addressing, split/panning and DAC component/address sequencing.

Repository comparison: `virtual_vga.c:read_vram` loads all four latches and
`cvga_write_vram` stores through the damage-marking helper for every write
mode. `dosvm_vga.c:video_direct`, however, can install a read-only native
plane window using `cvga_direct_read_plane`. That predicate checks write
mode 0 but does not exclude bit-mask merging or a logical operation.
Such native reads bypass the latches while subsequent trapped writes still
consume them. The decision is to close this optimization whenever the
current write pipeline uses latches, retaining the ordinary identity
read/write windows and all existing scanout/addressing behavior.

## Limited examination of the local shareware executable

The archive `1hp11.zip` contains a ZIP self-extractor `HPSW11.SHR`; its
`HOCUS.EXE` is an ordinary MZ executable with a 0x1c00-byte header. Only
the graphics setup, page-copy, plane-selection and DAC routines were
examined. Offsets below are executable file offsets; no executable bytes
or game resources are stored in tracked files.

- Setup at 0x15ecc (load-module 142c:000c): BIOS mode 13h; SR04 chain-4
  cleared and odd/even disabled; GR05 odd/even cleared; GR06 chain odd/even
  cleared; SR02=0f through word OUT; clear A000's 64 KiB with STOSW;
  CR09=01, CR14 doubleword cleared, CR17 byte addressing enabled.
  With the BIOS presets this gives SR04=06, GR05=40, GR06=05,
  CR14=00, CR17=e3, CR13=28 and a 320x200 raster. CR09=01 clears line
  compare's bit 9, leaving 0x1ff; setup does not introduce a visible split.
- Page initialization at 0x7be8 allocates four offsets spaced by 0x3f00.
  Page flips at 0x7ab3 and 0x7b0a program CR0c/CR0d; the first also
  waits on retrace. The examined code uses page flipping rather than a
  special BIOS mode or an unsupported scanout layout.
- GR04 selection is at 0x7b86; SR02 selection at 0x7bbb uses byte OUTs.
  Setup also uses the indexed word OUT. The helper at 0x7bcd sets GR08
  to either zero or 0xff. Page-copy code at 0x7c53 selects zero and all
  four planes, then calls a video MOVSB routine. This is a mode-0 latch
  copy, not evidence of write modes 1–3 in this game. Those modes still
  require class regression coverage.
- Palette upload at 0x7dff uses 3c8/3c9 RGB triples; readback at 0x7e3d
  uses 3c7/3c9 triples. Fade code consumes these routines. The device
  model must retain six-bit values and component/index wrap correctly.

The static sequence establishes a relevant latch-dependent access class.
It does not establish that the native-read defect alone explains the
recorded game run: a faulted MOVSB is replayed through the model, which
does load the latches. The independent probe must exercise native reads
as well as the emulated MOVSB path; the title rerun remains necessary.

## Host probe and observed behavior

`tests/host/dosvm_hocusvga_test.inc` runs inside the production DOS VM host
harness, automatically in the default `--dosvm` group or separately with
`CIUKI_VM_HOCUSVGA=1`. Its CPU seam resolves the actual native aperture
PTEs, including accessed/dirty bits; trapped cycles use the production
VGA bus. The picture is an independent arithmetic four-plane pattern.
Its palette, page spacing and mode setup use the register behavior above.

Before the predicate fix, the probe reported:

```text
fx-hocusvga picture: window=00000000 retained=00000000 dirty-bytes=0 presented=0
```

After the fix:

```text
fx-hocusvga picture: window=00040000 retained=00040000 dirty-bytes=1000 presented=1
```

All 320x200 indexed source pixels and all four corresponding scaled RGB
pixels in both production presenters are checked against arithmetic byte
oracles. Further vectors check modes 0–3, all sixteen map masks, all four
read maps, masked/logical/rotated/set-reset writes, unchanged latches on
stores, exact dirty granules, native-window reopening, CRTC wrap/pitch,
PEL panning, line-compare pan reset, DAC partial writes, fades, readback
and index wrap. Existing host vectors cover the planar bulk/string paths.
An additional independent REP MOVSB vector exercises the production V86
aperture-fault decoder with write mode 0 and a zero bit mask; it checks
all four destination planes rather than the CPU's selected read plane.

The full-screen probe checks the production ownership/entry/capture paths
and first-frame detector against a VGA hardware seam in each write mode.
The seam supplies the native CPU aperture PTE D bit; pixel-byte oracles
also verify the card's scanout and its capture back into the model. The
detector records an aperture write independently of the resulting RGB
value. This change does not alter its policy or close `fx-fsframe`.

The default DOS VM host group reaches `PASS (68803817 checks)` with the
fix and all probe vectors. ASan/UBSan report no memory/undefined-behavior
diagnostic before LeakSanitizer terminates at exit because ptrace blocks
its thread inspection in this sandbox. Leak detection remains enabled;
this is not a green sanitizer-suite exit. The final supplemental default
run with non-recovering UBSan, including the added REP MOVSB vector,
passes 68,807,727 checks. The latency suite passes 16 tests with one skip
for ASan/LSan unavailability under ptrace. Exact commands and statuses
are in `build/codex/fx-hocusvga-report.md`.
