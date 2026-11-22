# fx-anim3d — large window animations through the 3D engine: host evidence (2026-11-22)

Directive: `docs/directives/fx-anim3d.md`. Design: `docs/design/window-animations.md` section 15
(13.4 now implemented), `docs/design/mesa-drm-port.md` (fx-anim3d amendment),
`docs/design/area-selftest.md` (`anim_3d_no_image`). Worktree `wt/anim3d` on wt/beta-img53L f941f7df6.
Host evidence only: no QEMU, no image, nothing has run on the trial machine.

## What changed

| layer | files | what |
| --- | --- | --- |
| ABI | `abi.h`, `abi_layout_test.c`, `docs/developer-api.md` | `CIUKI_DRM_PRESENT_BOXES` (DRM kind 10, the next after 9 on the integration base; main's abi.h predates the DRM kinds), `CIUKI_DRM_DESKTOP_TOKEN` (0xDE5C3D01); the record is the existing `ciuki_present_drawable` |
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
`compositor.c` (`fake_gpu`, rates in the test's header and `window-animations.md` 15.3) that draws the image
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
  commit of a box the 3D engine was drawing, whose rows were the 3D heap (`window-animations.md` 15.5).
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
frame. That is fx-animfluid's path, with no 3D device use (`window-animations.md` 15.5).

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
