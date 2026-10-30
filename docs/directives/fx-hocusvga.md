# fx-hocusvga: Hocus Pocus runs but never shows a frame

- **Written:** 2026-10-30 16:49 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks acc-dos-hocus (Beta acceptance).**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-hocusvga`, branch `wt/fx-hocusvga` from `wt/integ11b`.

## Evidence

Hocus Pocus shareware's gameplay calibration ran on the Beta image `3a7c03d8…`, run `c14fd7fc`. Its archive is in `build/downloads/dos-titles/` (read-only; never copy its bytes into tracked files). `build/codex/evidence/` holds the serial excerpt, the video records and black screenshots.
- **The game runs.** `fullscreen_request mode=19`, `fullscreen=1`; digital sound (`play_dma=5 hz=10000`) and OPL music (1,332 writes) play. Menus, music and effects all work.
- **Full screen drops.** Five seconds later `fullscreen_watchdog reason=first-frame-timeout` returns to the window. That is the fx-fsframe class, handled separately.
- **The window stays black.** Every screenshot over five minutes is black. Duke II in the same situation did show its frames in the window.
- **Ports after the mode set** (summed top-3): 03DA 1,754,451 · 03CF 460,561 · 03C5 308,327 · 03C9 223,370, plus 0220/0222 (OPL), with `perf_cost cause=vga_io` at 50–140k exits per window. The game drives the graphics controller, the sequencer and the DAC heavily and polls retrace.
- **The likely mode.** Unchained 256-colour (Mode X style) with planar writes, latches or write modes, smooth scrolling (CRTC start address) and palette fades. Wolfenstein 3-D, also unchained, displays correctly.

**Real hardware, DOSBox and Windows 98:** the game displays.

## Scope

1. **Find the video sequence.** From the archive, identify how the game sets its mode: BIOS 13h, then sequencer memory mode, CRTC underline/mode control, offset and start address, line compare. Identify how it writes pixels: map mask via 3C4/3C5 word OUTs, write modes 0–3, latches through 3CE/3CF, read map select. Identify how it fades the palette: 3C8/3C9, and whether it reads the DAC back. Disassemble only what you need.
2. **Reproduce.** Write an independent probe (no game bytes) that programs the VGA the same way and writes a known picture. Check two things with byte oracles:
   - what the window presenter and the full-screen first-frame detector see, through the production `virtual_vga` and `vga_presenter` paths;
   - that the A000 aperture dirty tracking marks the frame.

   It must show black before the fix.
3. **Fix the class.** Every planar access path must update both the presenter and the dirty tracking: all four write modes, latches, map mask, read map, chain-4 off, odd/even off, and CRTC start-address panning and line compare. The DAC must reflect every write, including 6-bit values, auto-increment and read-back. Compare with DOSBox's `vga_*.cpp` and the IBM VGA technical reference, and record the sources.
4. **Tests.**
   - The probe from scope 2.
   - The existing VGA, presenter and fullscreen tests, through `bash scripts/test/host_kernel_tests.sh --dosvm`.
   - `test_kernel_latency.py`.

   Run them sequentially with `nice -n 19` and leak detection.

## Rules

- Never commit or stage; never copy game bytes into tracked files. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-hocusvga-report.md`. The lead reruns Hocus Pocus on QEMU.
