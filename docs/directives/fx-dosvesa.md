# fx-dosvesa — DOS full-screen VESA games: speed and no flicker (Duke Nukem 3D 800x600)

Owner 2026-11-16 23:45 on the trial machine (S3 SuperSavage/IX, 1024x768 panel, 14.8 MiB usable VRAM):
"duke3d in modalità vesa a 800x600 lagga e flickera tutto". Evidence: the trial log of that session.

- `[display] mtrr wc base=e8000000 size=15532032 result=unsafe-range ranges=0` when the DOS VM takes the VBE LFB:
  the guest's linear framebuffer is not write-combined.
- `[dosvm] perf_port vm=1 port=03da exits=302 us=216393` and `port=03c9 exits=137 us=102103` per 5 s window.
- `vm_perf_video ... frames=0 flips=0` while the game runs.

Required (research first: VBE 2.0/3.0 4F07, Intel SDM MTRR rules, Windows 98 VMM/VDD, DOSBox/DOSEMU):
1. WC for the leased LFB covering the mapped VBE window (aligned power-of-two MTRRs), never overlapping UC MMIO; log ranges.
2. Full-screen DOS owner: no trap per 3DAh/DAC access (direct ports as Windows 98 does for a full-screen VM), restore
   trapping on return; any remaining trap on the fast in-kernel path. Measure with the perf records.
3. 4F07 (00h/80h/02h/82h) honoured with retrace-synchronised programming; count flips in vm_perf_video.
4. Do not touch the Savage DDX glue or display.c lease logic (fx-q3lease2 owns them tonight).
5. Host tests; no QEMU, no image builds, no commits. Report build/codex/fx-dosvesa-report.md.
