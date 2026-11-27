# fx-anim3d — large window animations through the 3D engine: host evidence (2026-11-22)

Directive: `docs/directives/fx-anim3d.md`. Design: `docs/design/window-animations.md` section 16
(13.4 now implemented), `docs/design/mesa-drm-port.md` (fx-anim3d amendment),
`docs/design/area-selftest.md` (`anim_3d_no_image`). Worktree `wt/anim3d` on wt/beta-img53L f941f7df6.
Host evidence only: no QEMU, no image, nothing has run on the trial machine.

## What changed

| layer | files | what |
| --- | --- | --- |
| ABI | `abi.h`, `abi_layout_test.c`, `docs/developer-api.md` | `CIUKI_DRM_PRESENT_BOXES` (DRM kind 11: round 1 took 10, which the integration gave to fx-q3cpu's `CIUKI_DRM_CONTROL_REF`, so round 2 moved it to the next free kind; main's abi.h predates the DRM kinds), `CIUKI_DRM_DESKTOP_TOKEN` (0xDE5C3D01); the record is the existing `ciuki_present_drawable` |
| kernel | `core/display_drawable.c`, `core/render3d_transport.c`, `drivers/video/drm/drm.c`/`drm.h`, `drivers/video/render3d.c`, `drivers/video/render3d_transport.h`, `drivers/video/s3savage/savage3d_owner.c`, `include/ciuki/display.h` | the desktop authority and its request routing, PRESENT_BOXES through the family's `present_window`, READ and lease/window presentations refused for it, QUERY EBUSY beside a client, yield on another OPEN or a hardware render3d context, no AGP heap and no heap zero-fill for the desktop's client, `[3d] desktop yield` and `[display] desktop-3d` records |
| SDK (static Mesa) | `sdk/mesa/compositor.c`/`.h` (new), `device.c`/`.h`, `build.py` | the GL compositor helper (strip grid textures, quads, box present, the calibration probe, the non-fatal exchange), lazily committed RAM images for a native client, `cm_device_present_boxes` |
| desktop | `anim3d.c`/`.h`, `anim3d_mesa.c` (new), `compositor.c`, `client.c`, `desktop.h`, `desktop.c`, `build_desktop.py` | the 3D path's policy behind weak hooks (the device opened before the hold is chosen: a refused OPEN keeps round 4), the session's calibration in idle turns, the production backend over `/dev/dri/card0` (Savage registry only), the record fields, rows for what a 3D-carried motion uncovers, the desktop links the native static Mesa |
| self-test | `apps/areatest/model.c`/`.h` | `anim_3d_no_image`, figures `anim_gpu`, `anim_gpu_us`; report lines up to 768 bytes |
| tests | `tests/host/mesa_anim3d_test.c` (new), `test_mesa_savage.py`, `drm_framework_test.c`, `display_drawable_test.c`, `render3d_worker_test.c`, `desktop/deskaccel_test.c`, `desktop/test_deskaccel.py`, `areatest/model_test.c` | below |

## Real Mesa savage replay of the animation stream (`tests/host/mesa_anim3d_test.c`)

`python3 tests/host/test_mesa_savage.py` builds the complete Mesa 7.11.2 library (ASan/UBSan) and runs
`sdk/mesa/compositor.c` through Mesa, `sdk/mesa/device.c`, the kernel's `drm.c` (desktop client and yield)
and the pinned Linux savage verifier (`s3savage/mesa_drm.c`) into the packet-decoding mock. Independent
assertions on the decoded packets:

- QUERY gives the layout without a client (texture heap 4,485,120 bytes for 1024x768x32/Z16 in the T23's
  heap); a 1024x736 image needs 24 strips of 512x64 (3 MiB), an 800x600 one 20.
- One kernel transfer of 128 KiB a strip; the uploaded texels, de-tiled with Mesa's `tileInfo_pro` layout,
  equal the image rows (with the repeated rows above and below each strip and the column right of a
  narrower strip), alpha one.
- Each frame: one draw a strip, its four corners at the scaled strip edges in screen pixels minus Mesa's
  `SUBPIXEL_X/Y` (within 0.002 px), texture coordinates of the strip's inner rows and columns, the texture
  address in the card heap (location bits 2, never AGP), descriptor 512x64 ARGB8888, destination the private
  front plane; opaque frames `SAM_One/DAM_Zero`, fading frames `SAM_SrcAlpha/DAM_1SrcAlpha` with the vertex
  alpha; one command buffer and one front-plane box copy a frame; no software fallback, span or rejection.
- 12 frames of a maximised close: 16,904 command bytes and 34,944 vertex bytes in all.
- The calibration probe: one strip (512x62) loaded, drawn over a maximised frame's box (0,24 1024x712) as
  24 quads, each at scale one (its size in pixels is its texel span), tiling the box exactly (corners at
  -0.5/23.625 and 1023.5/735.625 with Mesa's subpixel bias), the strip's card-heap texture, opaque, into the
  front plane; one command buffer, glFinish's BCI event waited for through the verifier, no present; a box
  beyond the screen and an unloaded strip refused.
- A refused command buffer (an engine fault) ends the client without ending the process (upstream Mesa would
  `exit(1)`): later calls report EIO without reaching the kernel; CLOSE still releases the heap.
- A game's OPEN while the desktop draws closes the desktop's client first; the desktop's next request is
  refused (EACCES) and the game keeps the device; beside the game the desktop's OPEN is EBUSY; under a lease
  (no desktop authority) EACCES; an image larger than the card heap is refused before any texture.

## Kernel host tests

- `tests/host/drm_framework_test.c` (in `test_mesa_savage.py`): the desktop client flag, QUERY EBUSY beside a
  client or a hardware context, yield on another process's OPEN (closes, unreserves, records the yield), a
  refused close keeps the desktop's client (the other OPEN gets EBUSY), `drm_yield_desktop` on a context.
- `tests/host/display_drawable_test.c` (`tests.host.test_presenter_display`): the desktop authority (only the
  live supervisor desktop with a presentable grant, the token, the generation; a lease, a suspended grant, a
  stopping desktop or an absent display refuse), OPEN of the screen's size only, lease presentations, window
  swaps and READ refused, PRESENT_BOXES under the lock with x = y = 0 and the record's boxes, bad records and
  plane refused, an empty record copies nothing, a lease refuses the copy.
- `tests/host/render3d_worker_test.c` (`tests.host.test_render3d` worker): without the display module the
  desktop token has no authority; a PRESENT_BOXES of the wrong size fails the wire check.
- ABI: `scripts/test/host_kernel_tests.sh --abi` (4,804 contract checks, the two new constants).

## T23 model of the desktop (`tests/host/desktop/deskaccel_test.c`, `DESKACCEL_ONLY=anim3d`)

The production compositor, motion and `apps/desktop/anim3d.c` over the fake display of the t23hw profile
(round 4's kernel with write-combined off-screen rows), the 3D backend replaced by a priced model of
`compositor.c` (`fake_gpu`, rates in the test's header and `window-animations.md` 16.3) that draws the image
with the CPU path's own sampling, so every frame is compared with the software scene (screen and RAM, the RAM
outside the 3D-drawn box). The 2D off-screen rows are refused while the 3D heap holds them (none was touched).
The backend's work in an idle turn (the calibration) takes that turn's time on the virtual clock, and its work
in the click's turn (the OPEN in `desk_anim3d_prepare`, 7 ms) delays the first frame. The calibration runs in
each scenario's setup idle turns (the 800x600 window is above the CPU budget): one probe, the device closed
again, nothing on the screen. See the tables in section "Results".

## Results

Run of 2026-11-22 (resumed run of this round), `build/codex/anim3d-logs/anim3d-strict.log`: the test
binary built with `tests/host/desktop/test_deskaccel.py`'s command (ASan/UBSan) and run with
`DESKACCEL_ONLY=anim3d`. The same rows run in `python3 -m unittest tests.host.desktop.test_deskaccel`
(method `test_anim3d`). Every gated row meets the directive:
- every frame within one refresh, none over 20 ms, 61 fps;
- the image moves from full size;
- the window is gone at the end (the oracle's last check);
- no 2D off-screen access while the rows are the 3D heap.

The gated rows are the maximised and 800x600 close and minimise, and the closes after a yield and after an
OPEN refusal. The oracle checks every frame against the software scene.

Calibration in the setup's idle turns, with the 800x600 window (806x627 frame, 505,362 px):

| open_us | probe_us | fill_ps | rate_ps |
| --- | --- | --- | --- |
| 7,060 | 3,807 | 7,237 | 20,237 |

The fill is the model's 7,000 ps plus Mesa's requests. Nothing is presented.

| motion | frames | fps | frame_max_us | commit_us | path | gpu | 3D frames | gpu_us_max | gpu_px_max | tex_upload_us | image |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| maximise-800x600 | 10 | 61 | 13482 | 13482 | cpu | off | 0 | 0 | 0 | 0 | 0 |
| close-maximised | 29 | 61 | 15654 | 5431 | 3d | on | 6 | 14370 | 704900 | 124831 | 1 |
| minimise-maximised | 29 | 61 | 15659 | 6311 | 3d | on | 6 | 14363 | 704592 | 124831 | 1 |
| restore-maximised | 18 | 61 | 14656 | 14656 | cpu | off | 0 | 0 | 0 | 0 | 1 |
| close-maximised-uncalibrated | 9 | 42 | 13482 | 13482 | blit | uncalibrated | 0 | 0 | 0 | 0 | 0 |
| close-maximised-fault | 21 | 57 | 34013 | 21209 | 3d | fault | 2 | 14370 | 704900 | 124831 | 1 |
| close-maximised-after-fault | 9 | 42 | 13482 | 13482 | blit | disabled | 0 | 0 | 0 | 0 | 0 |
| close-maximised-yield | 20 | 56 | 37724 | 24054 | 3d | yield | 1 | 14370 | 704900 | 124831 | 1 |
| close-maximised-after-yield | 29 | 62 | 15654 | 5431 | 3d | on | 6 | 14370 | 704900 | 124831 | 1 |
| close-maximised-refused | 9 | 42 | 13482 | 13482 | blit | refused | 0 | 0 | 0 | 0 | 0 |
| close-maximised-busy | 9 | 42 | 13482 | 13482 | blit | busy | 0 | 0 | 0 | 0 | 0 |
| close-maximised-open-race | 9 | 43 | 13482 | 13482 | blit | busy | 0 | 0 | 0 | 0 | 0 |
| close-maximised-open-refused | 9 | 43 | 13482 | 13482 | blit | refused | 0 | 0 | 0 | 0 | 0 |
| close-maximised-after-open-refused | 29 | 61 | 15654 | 5431 | 3d | on | 6 | 14370 | 704900 | 124831 | 1 |
| close-800x600 | 27 | 62 | 12523 | 3823 | 3d | on | 6 | 10057 | 489281 | 115012 | 1 |
| minimise-800x600 | 27 | 61 | 13176 | 5082 | 3d | on | 6 | 10054 | 489104 | 115012 | 1 |

Before (round 4, the same model):
- A maximised close drew no image: 9 frames, 42 fps, 13,482 us (the `refused` and `busy` rows show it).
- A maximised minimise drew 11 frames, with no image.
- An 800x600 close ran 17 frames / 65 fps / 13,472 us, from 0.56 of its size.
- An 800x600 minimise ran 21 / 62 / 12,303 us, from 0.57 (section 14.3).

The other rows:
- `uncalibrated`: a close before the session's calibration (`desk_anim3d_reset` and then an immediate
  close) takes round 4. The idle turns after it calibrate.
- `fault` and `yield`: the 3D path lost mid-motion. Each has one long frame (34 and 38 ms): the hold's
  commit of a box the 3D engine was drawing, whose rows were the 3D heap (`window-animations.md` 16.5).
  After a fault the next close takes round 4 (`gpu=disabled`). After a yield the next close takes the 3D
  path again.
- `open-race` (EBUSY) and `open-refused` (EIO): an OPEN refused at the motion's start. Since the resumed
  run the OPEN runs before the hold is chosen (`anim3d.c desk_anim3d_prepare`), so these rows keep round
  4's ring hold (13,482 us, no image). In the earlier run they were imageless motions with a 27,018 us
  commit; that run's table is superseded by this one.
- The first-frame change of the same run (the image bound in the first frame, strips from the second)
  took the 800x600 minimise's longest frame from 15,914 to 13,176 us.

Sensitivity to the model's 3D fill rate (`GPU_FILL_PS`, the whole scenario; `DESKACCEL_REPORT=1`, logs
`anim3d-fill10000.log` and `anim3d-fill13000.log`):

| fill | calibration fill_ps / rate_ps | maximised close, minimise | 800x600 close, minimise |
| --- | --- | --- | --- |
| 7 ns (model) | 7,237 / 20,237 | 3D, 15,654 / 15,659 us, image from full size | 3D, 12,523 / 13,176 us |
| 10 ns | 10,237 / 23,237 | round 4 (`gpu=slow`), 13,482 / 15,882 us, no image | 3D, 12,666 / 13,180 us |
| 13 ns | 13,237 / 26,237 | round 4 (`gpu=slow`), 13,482 / 15,882 us, no image | 3D, 14,134 / 14,136 us |

The report runs exit 1 by design: `missed` counts the maximised rows the 3D path no longer carries. In them,
the restore of the maximised window from the taskbar right after a round-4 minimise has one 17,047 us
frame. That is fx-animfluid's path, with no 3D device use (`window-animations.md` 16.5).

## Checks for the trial machine (the lead's)

1. `[3d] mesa open ... agp=desktop` and `[3d] mesa heaps ... card_bytes=4485120` (or the machine's) at the
   calibration (item 8) and at the first large close; `[display] desktop-3d first-frame pid=<desktop> boxes=1
   plane=front` at that close.
2. `[desktop] animate kind=close ... path=3d gpu=on image=1` for a maximised window: `frame_max_us` under
   16,700, fps 55 or more, `gpu_us_max` (the 3D frame: the model's is 14,370 for 704,900 px),
   `tex_upload_us` (the model's 124,831: opening plus 24 strips at the uncached rate).
3. The same for a minimise of a maximised window, and for an 800x600 close and minimise.
4. After the motion the `[3d] mesa close` record and the desktop's off-screen cache coming back (a new
   cache epoch: wallpaper copies resume).
5. Start Quake III (or a windowed GL program) during a large close: `[3d] desktop yield ... reason=open`,
   the game starts with its 3D path; the desktop's record says `gpu=yield`.
6. `gpu=slow` on a maximised close means the machine's measured 3D rate (`gpu_rate_ps=`, from the
   calibration and the frames since) does not fit a maximised image in a refresh: report it with the
   calibration record and the `gpu_us_max`/`gpu_px_max` of the closes that did run.
7. Self-test: no `anim_3d_no_image`; `anim_gpu`, `anim_gpu_us` figures on the window checks that close or
   minimise a large window.
8. The calibration, once a session, soon after the first window above the CPU budget appears (a maximise):
   `[desktop] anim3d calibrate box=... px=... open_us=... probe_us=... fill_ps=... rate_ps=... result=ok`;
   `fill_ps` is the machine's textured fill (the model's 7,237 with Mesa's requests). Above about 7,900 ps a
   maximised window's close and minimise keep round 4 (`gpu=slow`, its `gpu_rate_ps=` in the record).
   Report the figure: it settles the model's main assumption.
9. A large close whose OPEN the kernel refuses (for example with a windowed GL program open, which QUERY
   also reports as `gpu=busy`) says `path=blit` with round 4's frame times (about 13.5 ms on the model),
   never an imageless motion with a long commit frame: the OPEN runs in the click's turn, before the hold.

## Round 2 (lead decisions of 2026-11-22 08:33; evidence of 2026-11-22)

Design: `docs/design/window-animations.md` 16.7-16.8; kernel: `docs/design/mesa-drm-port.md` and
`docs/design/framebuffer-write-combining.md`, round-2 amendments. Host evidence only (no QEMU, no image).

### What changed

| item | where | what |
| --- | --- | --- |
| 0, merge | `abi.h`, `abi_layout_test.c`, `docs/developer-api.md` (regenerated), `window-animations.md`, `deskaccel_test.c` | both sides kept; `CIUKI_DRM_PRESENT_BOXES` moved to kind 11 (fx-q3cpu's `CIUKI_DRM_CONTROL_REF` took 10); this lane's design section renumbered 16 (fx-animfluid round 5 is 15) |
| 0, merge | `core/render3d_transport.c` `direct_control` | the desktop token's `CONTROL`/`CONTROL_REF`, which run in the calling thread since fx-q3cpu round 4, go through `display_desktop_drm_control` (they were all refused with EACCES after the merge) |
| 0, merge | `s3savage/savage3d_owner.c` | the desktop's client makes no shadow status page attempt (fx-q3cpu round 6: two marker writes at OPEN) |
| 1 | `s3savage/savage3d_owner.c` `heap_wc_map`, `memory_write_block`; `savage3d.c` `savage3d_mesa_transfer`; `savage3d.h` | write-combined alias of the 3D heap (MTRR extended over it), card-texture uploads copied through it in 64 KiB windows and drained; records `[3d] texture-wc`, `[3d] mesa texture wc_bytes= uc_bytes=` |
| 4 | `savage3d_owner.c` `mesa_open`, `lazy_zero`, `lazy_use`, `mesa_use`; `mesa_drm.c` `texture_valid`; `mesa_drm.h` `use` | the desktop's client zero-filled again: planes at OPEN, card texture heap page by page at first use (upload, read, verified sampling); record `[3d] mesa zero` |
| 2 | `apps/desktop/anim3d.c`, `anim3d.h`, `client.c`, `compositor.c` (`desk_sprite_stage_ps`) | calibration times a strip upload; a non-maximised window takes the 3D path only if its predicted start is within two refreshes (`gpu=start` otherwise) |
| 1 | `anim3d.c` `load_step` | a waiting frame fills its work budget with strips |
| records | `compositor.c`, `desktop.h`, `apps/areatest/model.c` | `start_us=`, `gpu_start_us=` in `[desktop] animate`; calibrate `load_us= upload_ps_b=`; self-test figure `anim_start_us` |
| 5 | (measurement) | static Mesa (Savage only) built for the target with the SDK: 524 units in 48.8 s on this workstation, `libmesa-savage.a` 49,695,384 bytes (with debug info); a program linking `anim3d_mesa.c` and it: text 2,920,294, data 13,168, bss 72,744 bytes against 7,894/1,476/1,636 without (14.9 MB file with debug info); the desktop of 2026-10-29 has 1,826,796 bytes of text |
| 7 | `client.c` `animation_at`, `animation_start_held`, `desk_animation_tick`; `anim3d.c` (`opening`, `desk_anim3d_final`, `desk_anim3d_opening`); `compositor.c` `desk_hold_gpu_cover`, `desk_hold_gpu_uncover`, `hold_commit`, `hold_note`, `hold_fit`, `desk_hold_begin_rows`; `sdk/mesa/compositor.c` `cm_comp_draw_exact`; `anim3d_mesa.c` `draw_exact` | open, restore out of the taskbar button and maximise of a maximised window through the 3D engine, the close reversed; last frame exact (nearest at scale one); the hold stages and the commit presents only what the image does not cover |

### Host tests added or changed

- `tests/host/render3d_completion_test.c`: the desktop's `CONTROL` and `CONTROL_REF` in the caller's thread
  under the desktop grant (counted as direct, no worker poll); the lease's token and a revoked grant EACCES.
  Without the `render3d_transport.c` change both are EACCES.
- `tests/host/savage3d_owner_test.c` variant 83 (the production owner, `savage3d.c`, `mesa_drm.c`): the
  desktop's client at 1024x768x32 (MTRR range granted: uploads through the write-combined alias,
  `texture_wc_bytes`), 640x480x32 and 400x300x32 (no range: uncached, `texture_uc_bytes`); OPEN fills the
  planes only (`[3d] mesa zero bytes=<texture - heap_first> lazy_texture=1`); a 64-byte upload into a stale
  page zeroes the rest of that page and nothing else; a second upload into it zeroes nothing; an 8 KiB
  page-aligned upload zeroes nothing; a read of a stale page returns zeros and cleans it; an out-of-heap
  upload is EINVAL before anything is zeroed. Variants 73-82: a game's client fills its whole heap
  (`[3d] mesa zero bytes=<heap_bytes> lazy_texture=0`).
- `tests/host/mesa_anim3d_test.c`: the verifier's `use` hook with the real Mesa stream: 312 sampled texture
  footprints, every page uploaded whole first (so the lazy heap zeroes nothing on the animation's path);
  `cm_comp_draw_exact`: the 24 strips at scale one with exact edges, every strip's texture control at
  `TFM_Point` (the frames before at `TFM_Bilin`), one box copy.
- `tests/host/desktop/deskaccel_test.c` anim3d rows: OPEN costs the planes' zero-fill at the engine's rate,
  uploads are write-combined (`GPU_UPLOAD_UC=1` for round 1's price); 800x600 rows pass as round 4 with an
  image (`gpu=start`) when the predicted start exceeds two refreshes, or as 3D within them; new rows for a
  maximise, a restore from the taskbar button and an open of a maximised window, gated like the closes
  (3D, every frame within a refresh, image moved, at least 12 frames, the self-test's 50 fps floor) with
  one exact last frame (`gpu_draw_exact`); the frozen image outside the image and every frame against the
  software scene as for every opening motion; the harness's wake for present damage as `desktop.c`.
- `tests/host/areatest/model_test.c`: `anim_start_us`, `gpu=start` with round 4's image passes, `gpu=load`
  without an image fails (`anim_ring_no_image` with ring rows, `anim_3d_no_image` without).

### Results on the T23 model (`DESKACCEL_ONLY=anim3d`, every frame checked against the software scene)

Log `build/codex/anim3d-logs/r2/anim3d-strict.log`. Calibration: `open_us=32712` (7 ms plus the planes'
fill), `probe_us=3807`, `fill_ps=7237`, `rate_ps=20237`, `load_us=1912`, `upload_ps_b=14587`.

| motion | path | frames | fps | frame_max_us | commit_us | tex_upload_us | start_us (predicted) |
| --- | --- | --- | --- | --- | --- | --- | --- |
| maximise (800x600 to maximised) | 3d | 18 | 61 | 14,868 | 10,442 | 78,541 | 126,545 (132,712) |
| close, maximised | 3d | 22 | 62 | 16,021 | 10,370 | 78,541 | 205,441 (249,378) |
| minimise, maximised | 3d | 22 | 60 | 16,064 | 11,250 | 78,541 | 215,309 (249,378) |
| restore of the maximised window from its button | 3d | 18 | 63 | 14,880 | 11,415 | 78,541 | 37,289 (3D part 166,045) |
| open of the maximised window | 3d | 18 | 63 | 14,868 | 10,442 | 78,541 | 35,329 (3D part 166,045) |
| close after a yield / after a refused OPEN | 3d | 22 | 61 | 16,021 | 10,370 | 78,541 | 215,302 |
| fault / yield mid-motion (as round 1) | 3d | 14 / 13 | 53 / 52 | 34,649 / 38,164 | 26,148 / 28,993 | 78,541 | 215,252 |
| refused, busy, open race, uncalibrated, disabled | blit | 9 | 41-43 | 16,320 | 16,320 | 0 | 10-18 ms |
| close, 800x600 | blit (`gpu=start`) | 18 | 62 | 13,648 | 7,126 | 0 | 4,822 (3D: 216,045) |
| minimise, 800x600 | blit (`gpu=start`) | 22 | 61 | 12,346 | 8,123 | 0 | 12,426 (3D: 216,045) |

The opening kinds' last frame is the exact 3D frame (`gpu_exact` counted once per maximise); their commit
presents the shadow and what is not the window (28 KiB of row presents against 2.9 MB before).

Sensitivity (report runs, exit 1 by design):

| run | log | result |
| --- | --- | --- |
| uncached uploads (`GPU_UPLOAD_UC=1`: no MTRR range) | `anim3d-uc.log` | `load_us=4909`; maximised close, minimise, open and restore `gpu=load` (round 4 or the CPU path: closes without an image, open/restore capped at 0.70/0.73), maximise 3D with `start_us=259878`; 800x600 `gpu=start` |
| 10 ns textured fill (`GPU_FILL_PS=10000`) | `anim3d-fill10000.log` | `rate_ps=23237`: every maximised motion `gpu=slow` (as round 1: above about 7.9 ns of fill a maximised image does not fit a refresh), 800x600 `gpu=start` |

Model note: the harness now wakes for a frame at the next refresh when only present damage is pending, as
`apps/desktop/desktop.c desktop_pause_ns` does (it waited for the motion's next tick before, which made a
waiting image's frames come every 1.5 refreshes: maximised close 240 ms instead of 205 ms).

The lead's start target (about 30 ms) is met for opens and restores of maximised windows (35-37 ms), not for
maximises (127 ms) nor for closes and minimises of maximised windows (205-215 ms); 800x600 windows keep
round 4 on this model (16.7, 16.8).

### Verification (round 2, final code; commands from the worktree root, one at a time, `nice -n 19`)

| check | command | exit | result |
| --- | --- | --- | --- |
| ABI section | `bash scripts/test/host_kernel_tests.sh --abi` | 0 | 4,821 contract checks, 124 devctl commands distinct |
| API reference | `python3 scripts/gen_api_reference.py` | 0 | regenerated after the merge, unchanged on the final run |
| target compile | `ciuki-cc` (lead's flags) on 11 app/SDK units; `scripts/build_kernel.py` flags on 7 kernel units | 0 | 4 KiB frame limit |
| T23 anim3d gate | `DESKACCEL_ONLY=anim3d deskaccel_test` (test_deskaccel's build) | 0 | `anim3d missed=0` |
| deskaccel suite | `python3 -B -m unittest -v tests.host.desktop.test_deskaccel` | 0 | 5 tests OK |
| Mesa savage (real Mesa, ASan/UBSan) | `python3 tests/host/test_mesa_savage.py` | 0 | anim3d stream, lazy heap, exact frame |
| WGL through shared Mesa | `python3 tests/host/test_mesa_wgl.py` | 0 | |
| q3perf3 (completion/transport) | `python3 -B -m unittest tests.host.test_q3perf3` | 0 | 6 tests OK |
| presenter/display | `python3 -B -m unittest tests.host.test_presenter_display` | 0 | 15 tests OK |
| self-test model | `python3 -B -m unittest tests.host.test_area_selftest` | 0 | 33 tests OK |
| window model | `python3 -B -m unittest -v tests.host.desktop.test_window_model` | 0 | 3 tests OK |
| desktop suite | `python3 -B -m unittest -v tests.host.desktop.test_desktop` | 0 | 44 tests OK, 3 skipped (need a built desktop) |
| render3d suite | `python3 -B -m unittest -v tests.host.test_render3d` | 0 | 39 tests OK (owner variants 1-83) |

### Checks for the trial machine (round 2, the lead's)

1. At the first large animation: `[display] mtrr wc extend base=... size=<about 15.5 MB> result=ok` and
   `[3d] texture-wc heap_first=... bytes=... wc=1 mapped=1`. `wc=0` or `mapped=0`: the uploads stay
   uncached (`[3d] mesa texture ... uc_bytes>0`); report the MTRR record.
2. `[3d] mesa zero bytes=7892992 us=<the planes' fill> lazy_texture=1 texture_bytes=4485120` for the
   desktop's client (the model's fill is 25.6 ms at the copy rate); a game's client says
   `bytes=<heap_bytes> lazy_texture=0`. Report `us`: it settles the fill-rate assumption and decision 2.
3. At the desktop client's close: `[3d] mesa texture wc_bytes=<24 x 131072 for a maximised window>
   uc_bytes=0 lazy_zeroed_bytes=0 lazy=1`.
4. `[desktop] anim3d calibrate ... open_us= load_us= upload_ps_b=` (the model's 32,712 / 1,912 / 14,587).
5. A maximised close and minimise: `path=3d gpu=on image=1`, `frame_max_us` under 16,700, `start_us`
   (the model's 240 ms) and `gpu_start_us` (its prediction, 150 ms): report both.
6. An 800x600 close and minimise: `gpu=start` with round 4's image (`path=blit image=1`) when
   `gpu_start_us` exceeds 33,400, else `path=3d`.
7. A maximise, a restore of a maximised window from its taskbar button, and a maximised program window
   opening: `path=3d gpu=on image=1`, `frame_max_us` under 16,700, `commit_us` about 10-12 ms (the model's),
   `start_us` (the model's 127 / 37 / 35 ms); the window on the screen at the end equals the window (no
   visible step at the last frame: it is drawn exact, GL_NEAREST at scale one). A maximise shows the
   window's new content growing from the old frame: say whether that reads well.
10. `gpu=load` on a maximised close means the machine's uploads would not be in within 300 ms (look for
   `wc=0`/`mapped=0` in `[3d] texture-wc`).
8. Quake III after a desktop animation: its `[3d] mesa texture wc_bytes=` (its texture loads now go
   write-combined) and its load time against an earlier trial.
9. Self-test: no `anim_3d_no_image`; the figure `anim_start_us` on the window checks.

## Round 3 (lead decisions of 2026-11-22 11:32; evidence of 2026-11-22)

Design: [window animations 16.9-16.10](../design/window-animations.md#169-round-3-lead-decisions-of-2026-11-22-1132);
kernel amendment: [mesa-drm-port, round 3](../design/mesa-drm-port.md). Logs: `build/codex/anim3d-logs/r3/`.

### What changed

- Every client's planes and card texture heap are zeroed lazily, page by page at first use (nothing at OPEN).
- The desktop's 3D frames are asynchronous on the retained ring (`CIUKI_DRM_PRESENT_ASYNC`, one frame in
  flight, finished at the next frame's start); a synchronous desktop copy gives the engine back.
- The scene behind the focused maximised window is staged ahead in idle turns and taken over by its close's or
  minimise's hold; its strips are resident (loaded and their plane pages used in idle turns), so that motion
  moves with its first frame.
- The CPU takes a 3D close's image for the fade only once it fits half the CPU image budget.
- `stage_region` stages every rectangle of what a frame uncovers (it stopped at 64); a hold without off-screen
  rows re-stages only the damaged parts (not whole rows).
- `compositor.c` defines every anim3d hook as an empty weak function, as the integration did for the round-1/2
  hooks: the SDK checker refuses undefined weak symbols. It also calls them without a null check, which
  gcc's `-Werror=address` refuses for a defined function in test_desktop's host builds.

### Host tests added or changed

- `tests/host/savage3d_owner_test.c` (`test_render3d.RenderTests.test_owner`): variant 83 checks OPEN fills
  nothing (`bytes=0 ... lazy_planes=1`) and a front-plane read zeroes exactly the pages of the tile row it
  touches; variant 73 checks a game's OPEN fills nothing either; variant 23's open-failure case now proves no
  initialization submission is made.
- `tests/host/mesa_anim3d_test.c` (real Mesa 7.11.2 savage, the pinned verifier, `test_mesa_savage.py`): the
  kernel routing of PRESENT_BOXES with the finish and the asynchronous flag; a close of 12 frames with 11
  queued copies each finished before the next frame and the last synchronous; `cm_comp_retain` (no upload);
  every draw's `host.plane` footprint is the front plane's quad bounds (no depth or back plane).
- `tests/host/display_drawable_test.c` (`test_presenter_display`): the finish, the asynchronous flag and its
  reply, refused format bits, synchronous copies flagged to give the engine back.
- `tests/host/desktop/deskaccel_test.c` (`DESKACCEL_ONLY=anim3d`, `test_deskaccel.test_anim3d`): the 3D model
  queues copies on an engine clock (`GPU_ASYNC`, default 1), charges the kernel's lazy zeroing of front-plane
  pages, keeps each strip's texels as uploaded (a stale strip would fail the oracle), mirrors the CPU path's
  half-image source, and counts 2D requests made while the claim is parked (must be 0). The scenario removes a
  closed window from the scene as `client.c` does (and brings it back for the next row), waits a second after a
  maximise (the resident warm-up), requires the maximised close and minimise to start within two refreshes with
  `resident=24/24` and the scene staged ahead, and adds an unmaximise row (the resident device closes first) and
  the Quake III texture-burst row.

The anim3d scenario also ran under MemorySanitizer (clang `-fsanitize=memory -fsanitize-memory-track-origins`,
the test's own sources): no report. That build pre-includes a copy of `apps/desktop/rows.h` whose
`desk_row_copy` is a C loop instead of `rep movsl`, because MemorySanitizer cannot see writes made by inline
assembly (with the original header every row it copies is reported as uninitialised; the repository's header
is unchanged).

### Results on the T23 model (`DESKACCEL_ONLY=anim3d`, every frame checked against the software scene)

| motion | round 2 | round 3 (`present_overlap=1`) | round 3, synchronous (`GPU_ASYNC=0`) |
| --- | --- | --- | --- |
| close, maximised | 22 frames, 16,021 us max, start 205,441 us | 14 frames, 65 fps, 14,396 us max, start **18,470 us**, `gpu_async=6`, `resident=24/24`, `prestaged_px=729088` | 13 frames, 16,021 us max, start **32,690 us** |
| minimise, maximised | 22 frames, 16,064 us max, start 215,309 us | 13 frames, 11,259 us max, start **19,142 us**, `prestaged_px=716326` | 16,553 us max, start **32,717 us** |
| maximise to maximised | 18 frames, 14,868 us max, start 126,545 us | 20 frames, 14,928 us max, start 116,892 us | (same) |
| restore / open of the maximised window | 14,880 / 14,868 us max, start 37,289 / 35,329 us | 14,928 / 14,928 us max, start 10,890 / 8,824 us | (same) |
| unmaximise with the resident device open | - | 9 frames, 13,608 us max, `gpu=off`, the device closed first, no row touched while it was the 3D heap | (same) |
| close / minimise, 800x600 | round 4 (`gpu=start`) | round 4 (`gpu=start`), 13,799 / 13,357 us max | (same) |
| close, maximised, the resident client taken meanwhile (the click's finish refused) | - | 3D after a new OPEN, 19 frames, 14,088 us max, `resident=0/0` | (same) |
| fault / yield in the third / second 3D frame (exceptional) | one frame of 34,649 / 38,164 us | one frame of 41,179 / 33,751 us (the motion starts at once, so the fault meets a larger image, composed and presented by the CPU in that frame) | (same) |
| resident warm-up after the maximise (idle turns) | - | 1 OPEN, 24 strip loads, plane pages of its 712 rows used (8,000 KiB of front-plane pages zeroed in the run so far: the calibration, the maximise and the warm-up) | (same) |

Two refreshes are 33,333 us. Sensitivity (report runs, exit 1 by design): with uncached uploads
(`GPU_UPLOAD_UC=1`) the maximised close and minimise still start at 18.5 ms (their strips load in idle turns);
the restore and open fall back to the CPU paths (`gpu=load`) as in round 2. With a 10 ns fill
(`GPU_FILL_PS=10000`) every maximised motion keeps round 4 (`gpu=slow`), as in round 2.

Quake III's texture burst (`TABLE t23hw q3-texture-burst`): 12,228,608 bytes in 47 records, measured 352,261 us on
the trial machine (boot 36, uncached), 394,135 us in the model uncached, 114,467 us write-combined (100,649 us at
the T23's measured 6.33 ns a byte).

### Verification (round 3, final code; commands from the worktree root, one at a time, `nice -n 19`)

| check | command | exit | result |
| --- | --- | --- | --- |
| ABI section | `bash scripts/test/host_kernel_tests.sh --abi` | 0 | 4,822 contract checks, 124 devctl commands distinct |
| API reference | `python3 scripts/gen_api_reference.py` | 0 | unchanged on the final run |
| target compile | `ciuki-cc` (lead's flags, `-Wframe-larger-than=4096`) on 10 app/SDK units; `scripts/build_kernel.py` flags on 83 kernel units | 0 | |
| host gcc on `compositor.c` | `cc ... -Wall -Wextra -Werror -fsyntax-only apps/desktop/compositor.c` (test_desktop's flags) | 0 | the round-1/2 hooks' null checks removed (always true since the integration's weak definitions) |
| owner test | `python3 -B -m unittest -v tests.host.test_render3d.RenderTests.test_owner` | 0 | variants 1-83 |
| q3perf3 (completion/transport) | `python3 -B -m unittest -v tests.host.test_q3perf3` | 0 | 6 tests OK |
| Mesa savage (real Mesa, ASan/UBSan) | `python3 tests/host/test_mesa_savage.py` | 0 | round-3 async frames, lazy planes footprints |
| WGL through shared Mesa | `python3 tests/host/test_mesa_wgl.py` | 0 | |
| d3d9 boundary | `clang <build.py's cflags> -fsyntax-only tests/host/win32/d3d9/mesa_boundary.c` | 0 | |
| presenter/display | `python3 -B -m unittest -v tests.host.test_presenter_display` | 0 | 15 tests OK |
| self-test model | `python3 -B -m unittest -v tests.host.test_area_selftest` | 0 | 33 tests OK |
| T23 anim3d gate | `DESKACCEL_ONLY=anim3d deskaccel_test` (test_deskaccel's build); `GPU_ASYNC=0`; MemorySanitizer build | 0 / 0 / 0 | `anim3d missed=0` each; the results table above |
| sensitivity | the same with `DESKACCEL_REPORT=1` and `GPU_UPLOAD_UC=1` / `GPU_FILL_PS=10000` | 1 / 1 (by design) | as described under the results table |
| desktop build | `python3 apps/desktop/build_desktop.py` | 0 | every program built and inspected; desktop text 7,042,798 bytes (static Mesa) |
| desktop suite | `python3 -B -m unittest -v tests.host.desktop.test_desktop` | 0 | 44 tests OK, none skipped |
| deskaccel suite | `python3 -B -m unittest -v tests.host.desktop.test_deskaccel` | 0 | 5 tests OK |
| window model | `python3 -B -m unittest -v tests.host.desktop.test_window_model` | 0 | 3 tests OK (742 s): every row of the window-manager model identical to a full redraw |
| render3d suite | `python3 -B -m unittest -v tests.host.test_render3d` | 0 | 39 tests OK (5,178 s), the owner variants 1-83 and the Quake III / T23 replays included |

### Checks for the trial machine (round 3, the lead's)

1. Every Mesa OPEN, the desktop's and Quake III's: `[3d] mesa zero bytes=0 us=0 lazy_texture=1 texture_bytes=...
   lazy_planes=1`. At Quake III's close, `[3d] mesa texture ... plane_zeroed_bytes=` (small: its full clears and
   swaps write whole tiles) and its first frames' times against boot 36 (`docs/validation/fx-gq3.md`).
2. Quake III's first match frame: `transfer_us=` of the texture burst (boot 36: 352,261 us for 12,228,608 bytes,
   uncached; the model's write-combined 101-114 ms) and `[3d] mesa texture wc_bytes=` above 0 with
   `uc_bytes=0`.
3. With `display3d.cfg present_overlap=1`, a maximised close and minimise a few seconds after the window got the
   focus: `path=3d gpu=on image=1 resident=24/24 prestaged_px=` near the box (model 729,088 / 716,326),
   `start_us` under 33,400 (model 18,470 / 19,142), `frame_max_us` under 16,700, `gpu_async=` at least 3,
   `gpu_wait_us_max` (model up to 10.5 ms in the first frames). With `present_overlap=0`: `gpu_async=0` and
   `start_us` still under 33,400 (model 32,690 / 32,717).
4. A maximised window focused for a few seconds: one `[3d] mesa open` of the desktop's client (the resident
   strips), `[3d] mesa zero ... lazy_planes=1`, no `[desktop] anim3d resident error=`. Typing in it, a menu
   over it, a small window dragged across it: no visible stall, the pointer smooth (the 2D off-screen cache is
   the 3D heap meanwhile: report any frame-time change of those).
5. Quake III started with a maximised window focused: `[3d] desktop yield`, Quake III runs. After it exits and
   the maximised window has the focus again, the resident client opens again; its close then says
   `resident=24/24` (or, if the click's finish was refused, `resident=0/0` with `path=3d`).
6. An unmaximise of the focused maximised window: the desktop's client closes first (`[3d] mesa close`) and the
   2D path's frames stay within a refresh (model 13,608 us).
7. A maximised close's fade starts later (once the image fits half the CPU budget) and runs faster: say whether
   it reads well.
8. An 800x600 close and minimise: round 4 (`gpu=start`, `path=blit image=1`), as in round 2.
9. Self-test: no `anim_3d_no_image`; `anim_start_us` of the maximised close under 33,400.

## Round 4 (lead decisions of 2026-11-22 17:40; evidence of 2026-11-22)

Design: [window animations 16.11-16.12](../design/window-animations.md#1611-round-4-lead-decisions-of-2026-11-22-1740);
kernel amendment: [mesa-drm-port, round 4](../design/mesa-drm-port.md). Logs: `build/codex/anim3d-logs/r4/`.

### What changed

- The resident strips are evicted when a window move needs off-screen memory, and when the focus goes from
  their window to a window that is not maximised; built again in the first idle turn without a move. The Start
  menu keeps them (it gives the focus back).
- The desktop's 3D client is on the retained ring whatever `display3d.cfg present_overlap` says; a cold close
  or minimise gives its waiting frames to the strips first.
- Cold motions, the resident warm-up and the calibration fill the front plane with the engine (Mesa's
  `SAVAGE_CMD_CLEAR`, whole pages of whole tiles) instead of probe draws whose pages the kernel zeroed with the
  CPU.
- A maximised window that appears or takes the focus is prepared at once; an opening 3D motion's strips stay
  resident when its window is the candidate (the commit marks stale only what differs from the image).
- Every windowed DRM swap gives the engine back when its copy completed; the desktop's row presents go through
  a parked claim whose queued work writes no scanout pixel; a batch refused at its admission is retried with
  its damage, not a whole-screen recovery frame.

### Host tests added or changed

- `tests/host/desktop/deskaccel_test.c` (`DESKACCEL_ONLY=anim3d`, `test_deskaccel.test_anim3d`): the model's
  backend has the engine fill (`gpu_clear`: half the measured copy rate a pixel on the engine's clock, whole
  pages marked used without CPU zeroing; the calibration asserts one clear and one timed probe); the cold
  maximise is repeated with round 3's backend (`maximise-800x600-probes`) for the comparison; new rows
  `close-after-open-*` and `close-unfocused-press-*` (round 4 and round 3's preparation, `desk_anim3d_prepare_round3`);
  `anim3d-2d-drag/menu/scroll` for rounds 2, 3 and 4 (`desk_anim3d_resident_disabled`,
  `desk_anim3d_evict_disabled`) with the T23's 16 MiB (`vram_rows=3791`; video memory now 1024x4096 in the
  model, 2048 rows offered to every scenario of before); `anim3d-foreign-gl` (a windowed GL client modelled in
  the fake kernel's present, batch and accel answers, before and after). Asserted: the eviction rows (moves
  find their memory, no more tearing than round 2, strips back afterwards), menus and scrolling no slower than
  round 2 with the strips kept, every prepared close within two refreshes, round 4's typing beside the GL
  window shown and faster than round 3's. Not asserted: the drag's first frame against round 2 (decision 1).
- `tests/host/mesa_anim3d_test.c` (real Mesa 7.11.2, `test_mesa_savage.py`): `cm_comp_clear` emits a
  `SAVAGE_CMD_CLEAR` the pinned verifier accepts, its `host.plane` footprint the front plane alone, covered
  (full mask), exactly the requested box; nothing presented; a later draw's footprint unclipped; bad boxes
  refused.
- `tests/host/savage3d_owner_test.c` (`test_render3d.RenderTests.test_owner`, variant 83): the desktop's client
  is on the retained ring (`present_overlap` and `drm_overlap`) with the switch off.
- `tests/host/display_drawable_test.c` (`test_presenter_display`): a windowed client's swap and its repaint
  carry `R3D_WINDOW_RELEASE`.
- `tests/host/fbdev_test.c` (`host_kernel_tests.sh`): `parked_present_tests` (a row present through a parked
  claim with the proof: written, no engine sync, the claim kept; refused with queued scanout work, for an
  entered claim, after resume; engine requests refused; the ordinary present after leave).

### Results on the T23 model (`DESKACCEL_ONLY=anim3d`, every frame checked against the software scene)

| row | round 3 | round 4 |
| --- | --- | --- |
| close / minimise of the focused maximised window | start 18,470 / 19,142 us | start 18,470 / 7,035 us, `resident=24/24`, frames within 14.2 ms |
| cold maximise of the 800x600 window (front plane) | start 116,892 us, 81.9 ms of loading, 2,880 KiB zeroed by the CPU | start 82,981 us, 53.1 ms, 0 KiB, one engine fill |
| cold close (resident client taken; after a refused OPEN) | 91,410 / 85,363 us | 91,410 / 85,363 us |
| close right after the 3D open (0 / 50 / 100 ms) | 100,050 / 68,670 / 68,670 us * | 19,701 / 18,470 / 18,470 us |
| close of an unfocused window, 0 / 100 / 200 ms after the press | 103,050 / 68,670 / 18,470 us * | 103,050 / 18,470 / 18,470 us |
| drag over the focused maximised window (2D) | see 16.11: worst 41.87 ms, a move without staging rows | worst 41.87 ms (round 2: 30.43), banded as round 2, no tearing, one eviction |
| Start menu / scrolling over it (2D) | 23.83 / 156.24 ms | 23.83 / 156.24 ms (round 2: 23.93 / 157.00) |
| glyphs typed beside a 30 fps windowed GL program | 39 of 40 not shown in 2 s | worst 16.7 ms, average 10.3 ms |
| fault / yield in the third / second 3D frame | 40.9 + 28.0 / 33.8 + 29.0 ms | unchanged (16.11 item 7) |

\* round 4's code with round 3's preparation rules. The other rows (refusals, busy, the open race, the
uncalibrated close, the 800x600 close and minimise on round 4's path, the unmaximise, restore and open of the
maximised window) keep their round-3 figures.

### Verification (round 4, final code; commands from the worktree root, one at a time, `nice -n 19`)

The table is in `build/codex/anim3d-report.md`, section 4 (exact commands and exit codes). In short: ABI section,
API reference (unchanged), target and kernel compiles, fbdev, presenter/display, q3perf3, Mesa savage (37 PASS),
WGL, Savage owner, self-test model, the T23 anim3d gate, deskaccel (5 OK), window model (3 OK), worktree SDK,
desktop build and the whole render3d suite (39 OK) exit 0. The desktop suite: 43 of 44 OK, `test_shell_launcher`
timed out in its media-retry worker wait (3 s of wall clock) under a host load average of 16-21, identically with
round 3's `input.c` and `compositor.c`. Sensitivity: without the retained ring (`GPU_ASYNC=0`) a close right after a
3D open starts at 138.8 ms (synchronous frames wait for the staging); the focused close and minimise stay at 32.7 ms.

### Checks for the trial machine (round 4, the lead's)

1. `[3d] mesa heaps ... present_overlap=1` at the desktop's OPEN with `display3d.cfg present_overlap=0`; a game's
   OPEN keeps the switch (`present_overlap=0`). Maximised closes: `gpu_async=` at least 3 with the switch off.
2. A maximised window opened, restored from its button or maximised, then closed within a second: one
   `[3d] mesa open` of the desktop's client for both motions, the close `resident=24/24`, `start_us` under 33,400
   (model 19,701 right after the open).
3. A maximised window behind a small focused window: click its close button. `start_us` under 33,400 when the
   press lasted about 100 ms (model 18,470); a close at the press itself (keyboard, taskbar) about 100 ms (model
   103,050).
4. Cold motions (a maximise of an 800x600 window): `gpu_clears=1`, and at the client's close
   `[3d] mesa texture ... plane_zeroed_bytes=` near 0 (round 3: about 2.9 MB for a maximised image box).
5. A maximised window focused for a few seconds, then a small window raised from the taskbar and dragged across
   it: `[desktop] anim3d evict close_us= count=` once at the press, no `[3d] desktop` errors, the drag's frames
   as before round 3 apart from the first (model: the first frame 41.9 ms against 30.4); after the maximised
   window takes the focus back, a new `[3d] mesa open` (strips rebuilt). The Start menu over the maximised
   window: no evict line.
6. A windowed GL program (fx-glwindow) running beside typing in Notepad: the typed text appears without the
   20 ms stalls (model: worst 16.7 ms from a key to the screen); no `[display]` refusal storms.
7. Fault and yield (exceptional): two long frames as in round 3 (decision 4).

## Round 5 (lead decisions of 2026-11-22 21:25; evidence of 2026-11-22)

Design: [window animations 16.13-16.14](../design/window-animations.md#1613-round-5-lead-decisions-of-2026-11-22-2125);
kernel amendment: [mesa-drm-port, round 5](../design/mesa-drm-port.md). Logs: `build/codex/anim3d-logs/r5/`.

### What changed

- The desktop's 3D client leaves the 2D cache the off-screen rows it needs (`desk_accel_keep_rows`: the window
  caches other than the maximised window's, a banded move's staging, the command row; 428 rows in the T23
  scene); the kernel hands over only the rest (`resource` of the desktop's QUERY/OPEN, a partial
  `savage2d_cache_transfer`, the 3D claim and mappings after the kept rows).
- The desktop's client has one colour plane (single-buffered context; back offset = front), so 24 strips fit
  beside the kept rows. Strips that do not fit are not loaded (`[desktop] anim3d resident nofit`) and that close
  starts cold.
- A device that keeps rows is evicted only for a page flip; a window that loses the focus keeps its strips
  without loading and is prepared at once when it takes the focus back; nothing loads while the Start menu is
  open; a stale strip whose texels did not change is not uploaded again (`strip_hash`).
- Item 5: an opening motion's image blends its rounded corners over the scene without the window (it blended
  them twice where the old window covered the new frame's corners); a maximise whose box does not change takes
  no 3D motion.
- Item 6: `media_retry_collect` waits on the media worker's completion event, bounded at 120 s.

### Host tests added or changed

- `tests/host/desktop/deskaccel_test.c` (`DESKACCEL_ONLY=anim3d`, `test_deskaccel.test_anim3d`): the model's
  QUERY/OPEN take the kept rows (`gpu_layout`: 7,639,040 bytes of card heap at keep 0, less the kept rows; the
  fake kernel's OFFSCREEN, copies, flips and batch targets end at the kept rows while a device keeps them, no
  new epoch at its close); the strip hash's CPU time (`desk_anim3d_hash_hook`, 2 ns a byte); a round-5 column
  in the 2D rows (drag, menu, scroll, and the refocus frame), the drags phase-aligned and compared over eight
  phases (`anim3d-2d-drag-phase*`); the preparation rows in three columns (round 3's preparation, round 4,
  round 5); `close-maximised-nofit`; `maximise-at-origin`, `maximise-full-surface`, `-past-edge` and the same
  without window animations; `DESKACCEL_ONLY=fullsurf` for diagnosis. Asserted: round 5 no slower than round 2
  in every 2D measure (worst and average frame, tearing, frames, refocus, and the worst input-to-frame time per
  phase as mean and maximum), no eviction, strips resident after the drag; every prepared close within two
  refreshes, the close at the very press of an unfocused window no later than round 4's; the no-fit close cold
  with every frame within a refresh; the maximise rows equal to the software scene.
- `tests/host/savage2d_test.c` (`test_savage_owner.py`): the partial take (the kept claim alone with its proof;
  OFFSCREEN, the WC alias and engine copies bounded at the kept end; EINVAL for a keep that leaves nothing or a
  second split), its return, a whole take after it.
- `tests/host/savage3d_owner_test.c` (`test_render3d.RenderTests.test_owner`, variant 83): one colour plane;
  QUERY with 429 kept rows (the layout after them, ENOMEM when the texture heap no longer fits), OPEN with them
  (the rows handed to the 2D transfer, the heap claimed and mapped after them, an upload landing there, its
  bounds), close.
- `tests/host/mesa_anim3d_test.c` (real Mesa 7.11.2, `test_mesa_savage.py`): the desktop's layout with one colour
  plane everywhere; 429 kept rows: QUERY, a single-buffered context, 24 strips loaded, drawn into the front plane
  and presented, the verifier accepting every buffer, no other plane named; `CM_COMP_HEAP_MIN` exact (3 MiB opens,
  a page less is refused by Mesa's own texture-size rule).
- `tests/host/desktop/media_worker_test.h` (`test_desktop.test_shell_launcher`): the event wait.
- `tests/host/desktop/interaction-goldens.json`: `minimize-outline` re-pinned (item 5: four corner pixels of the
  interrupted unmaximise's image, now the wallpaper and the border's blend with it instead of remnants of the
  maximised window; the old hash is reproduced with the fix disabled).

### Results on the T23 model (`DESKACCEL_ONLY=anim3d`, every frame checked against the software scene)

| row | round 4 | round 5 |
| --- | --- | --- |
| 2D drag over the maximised window: worst / average frame, worst input to frame (round 2: 30.43 / 4.86 ms, 45.5 ms) | 41.87 / 4.87 ms, 43.2 ms, one eviction | 30.17 / 4.85 ms, 45.5 ms, no eviction, 428 rows kept |
| the drag over eight phases: input to frame mean / max (round 2: 39.53 / 45.5 ms) | | 39.52 / 45.5 ms, no phase worse |
| refocus of the maximised window / Start menu / scrolling (round 2: 167.48 / 23.93 / 157.00 ms) | 167.25 / 23.83 / 156.24 ms | 166.93 / 23.84 / 156.47 ms |
| close / minimise of the focused maximised window | 18,470 / 19,142 us | 18,470 / 19,142 us, `resident=24/24` beside the kept rows |
| close right after the 3D open (0 / 50 / 100 ms) | 19,701 / 18,470 / 18,470 us | unchanged |
| close of an unfocused window, 0 / 100 / 200 ms after the press | 103,050 / 18,470 / 18,470 us | 97,009 / 18,470 / 18,470 us |
| close with 1,228 rows needed by the 2D path (strips do not fit) | - | 91,281 us cold, frames within 13.5 ms |
| maximise at the origin through the 3D engine | wrong pixel 1,24 (7c8b98 for 9facb6) | as the scene |
| maximise of a 1018x685 surface (frame unchanged) | wrong pixel 1,24 | CPU path, 9 frames within 13.5 ms, as the scene |
| windowed GL client: one engine re-entry a frame (code count, T23 bus model) | | about 36.5 us: -0.11 % at 30 fps, -0.22 % at 60 fps |

The other rows (cold motions, refusals, busy, the open race, the uncalibrated close, the 800x600 rows, fault and
yield, the foreign GL typing) keep their round-4 figures.

### Verification (round 5, final code; commands from the worktree root, one at a time, `nice -n 19`)

The table is in `build/codex/anim3d-report.md`, section 4 (exact commands and exit codes). In short: kernel compiles
(61 units with a changed header), target compiles, ABI section, API reference (regenerated: the abi.h comment),
fbdev, presenter/display (15 OK), q3perf3, Mesa savage (38 PASS), WGL, Savage 2D owner (19 PASS), Savage 3D owner
variants, self-test model (33 OK), the T23 anim3d gate (`missed=0`), worktree SDK, desktop build, desktop suite
(44 OK, `test_shell_launcher` included), deskaccel (5 OK), window model (3 OK), interaction and the whole render3d
suite (39 OK) exit 0. The desktop suite's first run failed the interaction golden that the item-5 fix changes
(re-pinned; the old hash is reproduced with the fix disabled).

### Checks for the trial machine (round 5, the lead's)

1. A maximised window focused with a small window behind it: at the desktop's OPEN, `[3d] runtime state=reserve
   ... keep_rows=` the 2D need (the model's scene: 428) `claimed_first=` the heap's first byte plus those rows,
   `[3d] mesa open ... back=` equal to `front=`, `[3d] mesa heaps ... card_bytes=` about 5.9 MB, and
   `[accel] savage offscreen-cpu first=768 end=` the kept end (768 + keep_rows).
2. The small window raised from the taskbar and dragged across the maximised one: no `[desktop] anim3d evict`
   line, the drag's `[desktop] accel` record as without a resident device (model: worst frame 30.2 ms against
   30.4 ms with no 3D client at all); then the maximised window's close from its button: `resident=24/24`,
   `start_us` under 33,400 (model 18,470).
3. The same window closed from the taskbar while the small window has the focus: `start_us` under 33,400 when the
   maximised window was refocused at least 100 ms before; at the very press about 100 ms (model 97,009: its
   border's inactive style changes every strip).
4. Two large windows behind the maximised one (an 800x600 and a 640x500): `[desktop] anim3d resident nofit
   keep_rows= texture= need=` once, no `[3d] mesa open` of the desktop's client until a motion, its close cold
   (model 91,281 us), every frame within a refresh.
5. A window placed at the work area's origin, smaller than it, maximised: no darker pixel at its top-left corner
   after the motion (the round-4 defect: 1,24); a window already at the maximised frame maximised: `path=cpu`.
6. A windowed GL program (fx-glwindow): its frame rate as before round 4 within the noise (the re-entry is about
   36.5 us a frame on the bus model: 0.1-0.2 % at 30-60 fps); `[3d] mesa cost ... idle_waits=` per frame as
   before plus one.
