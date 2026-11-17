# fx-dosvesa2 — Duke Nukem 3D VESA 800x600 still lags and its sprites flicker on img55 (hardware)

Owner 2026-11-17 11:02 on the trial machine running img55 (build 47aafe067, fx-dosvesa merged): "Duke3D vesa continua
a laggare e le sprite flickerano". Full log of that session (storage lines removed):
`build/codex/duke3d-vesa-img55-t23.log` (6918 lines). What it shows:

- fx-dosvesa is active: `mtrr wc base=e8000000 size=15532032 result=ok ranges=6`, `vbe_scanout ... 800x600 bpp=8`,
  `vbe_map ... bytes=4194303`, `fullscreen_ports ... policy=linear status=hardware dac=hardware`.
- But `vm_perf_video ... flips=0` in every window, no `fn=4f07` ever reaches the firmware path, and the only VBE calls
  logged are 4F01/4F02/4F03. So the game does NOT flip through INT 10h 4F07 as fx-dosvesa assumed.
- 03C9h and 03DAh are still trapped during play (`perf_port ... port=03c9 exits=319 us=214532`, `03da exits=174
  us=98367` per window) despite `policy=linear dac=hardware`.
- Per window `perf vm ... exits=9943 gp=8415 ... pm=9546`, peaks `exits=49042 gp=47387`; `perf_cost cause=other
  exits=6147 us=406616`; Sound Blaster ports 220h-223h ~1000 exits each per window (~80 us each).

Required (research first, cite sources):
1. Determine exactly how Build/Duke3D (vanilla_duke3D `VES2.H`, `ENGINE.C`, the DOS4GW build actually shipped) sets the
   visible page in VESA mode on this machine: VBE 2.0 protected-mode interface (4F0Ah table: set display start / set
   palette called directly in PM, writing CRTC 3D4h/3D5h incl. S3 extended start bits CR69/CR31, or DAC ports), banked
   4F05, or a copy from an offscreen buffer. Check what our 4F0Ah answer gives the game (dosvm_vga_vbe.c ~line 649) and
   whether the PM routines' CRTC/DAC writes are shadowed (`crtc=shadow`) instead of reaching the hardware — that would
   leave the display start fixed and the game drawing into the visible page (sprite flicker).
2. Make the page flip reach the hardware in step with the retrace in full screen (whatever path the game uses), count it
   in `flips=`, and keep the DOS-return restore correct (fx-q3lease2 owns display.c/Savage glue; coordinate via the
   report if a change there is needed).
3. Explain why 03C9h/03DAh are still trapped under `policy=linear` and fix it (the full-screen VESA owner must have
   them direct, Windows 98 behaviour), and break down the ~8-47k #GP exits per window (which instructions/ports) and
   remove the avoidable ones (e.g. VME/PVI refusals, CLI/STI, PUSHF/POPF, SB DSP polling fast path).
4. Host tests reproducing the game's real sequence (from the source) that fail on the old code; dosvm suites green.
   No QEMU, no image builds, no commits. Report: build/codex/fx-dosvesa2-report.md with the expected log records on the
   trial machine. The lead ships it as an SSH update and the owner retests.
