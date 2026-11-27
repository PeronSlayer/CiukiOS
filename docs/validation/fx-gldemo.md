# Graphics Demo windowed frame transfers

## Research and implementation decision

The img43 hardware trace shows GPU rasterisation, not primitive fallback:
13 hardware draws per cube frame, zero CPU draws/refusals, and 55 full
640 × 480 attachment downloads (16,896,000 pixels) before the first runtime
context closed. It reports zero GPU copies or scanouts. `caps=0` comes from
`gl_sw_record`: it is `sw.cpu`, the software CPU-feature mask. Native GL
deliberately excludes the packed MMX/SSE worker; it does not describe GPU
capabilities. Quake III's Win32 context can therefore report `caps=7` on
the same machine without having a different GPU capability set.

Primary sources consulted before implementation:

- Windows 98 Resource Kit, chapter 24, Display Driver Overview
  (`build/rskt/wrkc24_3.htm`, lines 201–211 in the lead's read-only tree):
  the DIB engine handles in-memory drawing and operations the adapter does
  not accelerate. This supports choosing a CPU path for RAM storage.
- [Khronos glFinish reference](https://raw.githubusercontent.com/KhronosGroup/OpenGL-Refpages/main/gl2.1/xhtml/glFinish.xml):
  completion blocks on outstanding work and requires server communication.
- [Khronos glReadPixels reference](https://raw.githubusercontent.com/KhronosGroup/OpenGL-Refpages/main/gl2.1/xhtml/glReadPixels.xml):
  framebuffer pixels are copied into client memory, with conversion and
  packing semantics. Merely flushing commands cannot make a RAM window
  surface current.
- [Upstream Xorg Savage manual](https://xorg.freedesktop.org/archive/X11R6.8.2/doc/savage.4.html):
  the shadow framebuffer configuration uses software rendering. This is
  precedent for choosing rendering according to the destination's storage,
  rather than assuming GPU rasterisation makes a RAM target faster.

Repository check: windowed scenes call `ciuki_gl_finish`, which calls
`gl_hw_sync`. That reads both colour and depth through the copied render3d
transport, allocates a full checkpoint, and copies it back. The desktop
then consumes RAM pixels through `DESK_GFX_FRAME`. There is no window GPU
surface import/copy operation in that protocol. The fullscreen present
lease already allows resident rendering: the provider makes one GPU copy
into its owned linear presentation buffer and the kernel delivers that
buffer through its existing scanout path. The host fixture's copy count
covers the provider copy; it is not evidence of the total number of
physical blits, including scanout delivery.

Decision within fx-gldemo's explicit software alternative: Automatic in
Graphics Demo uses software for the window's RAM target and ordinary
hardware eligibility for a fullscreen lease. Explicit Hardware and
Software remain selectable. Keep the shared GL API, renderer arithmetic,
kernel admission and device programming unchanged. This removes the
per-frame render3d queries, uploads, readbacks and waits from automatic
window animation without changing general offscreen GL semantics.

## Evidence limits

The hardware log's first presentation took 2,341 ms, including a reported
1,802 ms paint interval and 65 ms presentation interval. Later cube samples
reported roughly 0.5–2.2 FPS (positive intervals 462,000–1,932,000 us).
The CPU sample during animation attributes 597 permille to the display
worker, 184 to the desktop and 77 to gfxdemo; this is consistent with costly
display work. It does not isolate a precise per-frame readback duration.
Do not treat those aggregate samples as a measured transfer-only time.

The independent fake Savage executes rasterisation on the host CPU and
does not reproduce the real PCI/AGP readback latency. Host timings are
comparisons of that model, not a prediction of T23 FPS. Hardware fluidity
and integration of a canonical image remain lead validation.

## Host comparison

Base implementation: `c6c49fba5edea45cc79869cb4bf800527b16ded5`.
Command before and after: `nice -n 19 python3 tests/host/test_libgl.py --demo-benchmark`.
The benchmark calls the actual `gfx_update_scene` and `gfx_prepare_scene` /
`gfx_submit_scene` paths, alternating between them. Each row measures six
changing poses after a warm-up frame; context/texture creation and the fake
device qualification are excluded. Both runs use the same renderer, wire,
validator and fake device. The final fixture qualifies the device once for
the run rather than once per row; each row still gets a fresh GL context.
The percentile is the nearest-rank p95 (the maximum with six samples).

| Automatic window scene | Source | Before mean / p95 (us) | After mean / p95 (us) |
| --- | --- | ---: | ---: |
| Cube, flat | 320 × 240 | 120682 / 132444 | 1390 / 1521 |
| Cube, Gouraud | 320 × 240 | 120677 / 132200 | 1476 / 1597 |
| Tiles | 320 × 240 | 63954 / 64351 | 478 / 486 |
| Cube, flat | 640 × 480 | 497194 / 538562 | 5124 / 5556 |
| Cube, Gouraud | 640 × 480 | 487398 / 537920 | 5522 / 6002 |
| Tiles | 640 × 480 | 252062 / 253567 | 1901 / 1948 |

Each old Automatic row made 12 attachment reads and 48 render3d exchanges
over six frames. Every new Automatic row made zero reads, uploads,
exchanges, GPU draws and device writes, including its initial frame.
At 640 × 480, the removed colour/D16 wire payload is 1,843,200 bytes per
frame. Explicit Hardware still exercises the original path (12 reads and
48 exchanges per six frames); explicit Software remains transfer-free.
Automatic's scene pixels compare exactly with explicit Software.

## Regression coverage and verification

- The old application failed the new zero-transfer assertion with 12 reads
  and 48 exchanges; the final application completes all model assertions.
- Coverage includes flat/Gouraud cube and tiles, 320 × 240 and 640 × 480,
  both window preparation paths, all three backend choices, a pending lease,
  a qualified active lease, and return to the window after freeing the
  leased target. Leased hardware frames issue one provider copy and no
  attachment reads. Explicit Software remains on the CPU under a lease.
- Graphics Demo UI tests pass, retaining all seven image goldens. The
  production frame pipeline tests pass, including fullscreen grant/revoke,
  Alt+Tab, Esc, resize, frozen source, retry and completion accounting.
- Offscreen GL pixel/stride/depth/resize checks and all three scene goldens
  pass. Localization marking and catalog completeness checks pass.
- The new ASan/UBSan target replay reached both final PASS records without
  an address/undefined-behaviour diagnostic, then failed at the exit leak
  scan: `LeakSanitizer has encountered a fatal error`, with ptrace/sandbox
  restriction hints. Leak detection stays enabled (`detect_leaks=1`). This
  command is **not green**; the lead must rerun it where LSan can scan.
  See the [upstream sanitizer issue](https://github.com/google/sanitizers/issues/916).

Exact commands, exit results and local logs are in
`build/codex/fx-gldemo-report.md`. No public SDK header, ABI record, shared
GL renderer, kernel code or hardware register sequence changed. No new
vendored code or panic path was introduced. QEMU, image construction and
hardware execution are outside this implementation run.
