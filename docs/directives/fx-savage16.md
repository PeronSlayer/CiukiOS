# fx-savage16 — Quake III on the Savage: 16-bit modes on Mesa, texture memory at high resolutions, GPU-bound frame time

Trial machine upd8 (COB active: `savage cob offset=00fe0000 entries=32768 installed=16777216`), log `build/codex/q3-upd8-1918.log`.
Owner: "dobbiamo migliorare ancora; ho provato un po' di modalità video e le cose sono peggiorate". Measured:
- 640x480x32: 6-27 fps; 800x600x32: mostly 10-20 fps (median ~14); 1024x768x32: 4-16 fps with `mesa open ... texture_bytes=2879488`
  (front/back/z of 3 MB each leave 2.8 MB of textures on a 14.8 MB heap: thrash).
- 512x384x16 (mode 339): `[gl] mesa phase=open result=refused error=-95` -> no Mesa, fallback to the old encoder (worse).
- With the COB: `fifo_wait_us` ~28-34k/s (was ~440k), but `fifo_avg` ~32263 of 32811 (COB always full), `stalls` ~4000/s,
  `fence_poll_us` ~200k/s, `present_us` ~200k/s, `control_us` ~160k/s: the GPU is now the limit (fill/bandwidth).
Required (follow upstream: Mesa 7.11.2 savage DRI + Linux savage DRM + xf86-video-savage 2.3.9; cite files):
1. 16-bit colour: support RGB565 colour with 16-bit depth on the Mesa path (upstream savage supports cpp=2 front/back/depth;
   savageCreateScreen / savage_xmesa / savageDRIScreenInit), so 16-bpp game modes open Mesa instead of -EOPNOTSUPP. Q3 with
   r_colorbits 16 / r_depthbits 16 should run on Mesa at roughly half the fill/bandwidth cost.
2. Texture memory: implement what upstream uses when local VRAM is short — AGP texture heap (Mesa savage `textureHeaps` AGP,
   Linux savage DRM agp texture region, agpgart on the T23's Intel 830MG/AGP bridge) — or, if AGP is not portable in this step,
   document why and size the local heap/LRU eviction exactly like upstream so 1024x768 does not thrash.
3. control_us ~160 ms/s: explain what it is (state emission? validation?) and remove avoidable cost on the CPU side.
4. Logs: per lease `[3d] mesa open ... cpp=` and a per-second `[3d] gpu busy_us=` estimate so we can tell GPU-bound vs CPU-bound.
Host tests (fail on old code where applicable), mesa_savage/render3d relevant cases; kernel_compile for kernel files.
No QEMU, no image builds, no commits. Report: build/codex/fx-savage16-report.md with expected hardware figures per mode.
