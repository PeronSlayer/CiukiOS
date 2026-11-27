# fx-savagecob — Savage 3D command transport as upstream (command overflow buffer / DMA), Quake III frame rate

fx-q3front (docs/validation/fx-q3front.md, report in build/lead-scratch/reports/fx-q3front-report.md) measured Quake III on
the trial machine (SuperSavage/IX 5333:8c2e, 640x480x32, Mesa savage over our DRM port): ~16 fps, the display worker spends
~640 ms/s submitting the Mesa command stream by PIO, ~440 ms/s of it waiting for space in the 32-entry on-chip BCI FIFO
(~3500 stalls/s at ~105 us), because our port requests DisableCOB (src/kernel/drivers/video/s3savage/platform.c,
"The qualified shared Mesa/DRM PIO transport requires no COB on Savage4-class parts") and the transport is PIO (fx-q3async).
Owner rule (AGENTS.md driver method 3): port complete upstream drivers, never reinvent. Upstream: xf86-video-savage 2.3.9
SavageInitMMIO/COB setup (cobIndex, cobSize, bciThresholdLo/Hi), Linux drivers/gpu/drm/savage savage_bci.c (command DMA
buffers, savage_dma_*, BCI event tags, COB on Savage4/Twister/SuperSavage), Mesa 7.x savage DRI savageioctl.c.
Required: use the command path upstream uses on this chip family (COB and/or DMA command buffers via the DRM module as
Linux does), re-qualify the transport contract accordingly (document what fx-q3async assumed and why the upstream path is
safe here), keep the fault/quarantine guarantees. Also evaluate (and implement if upstream does it on SuperSavage) the linear
front buffer at the scanout offset so the swap blit is not needed. Host tests: the transport with COB on (fails on old code
where applicable), mesa_savage/render3d/savage suites relevant cases; measure in the host model the submit/stall cost.
No QEMU, no image builds, no commits. Report: build/codex/fx-savagecob-report.md with expected hardware figures
(fifo_wait_us, stalls, frames per [gl] second, display task time).
