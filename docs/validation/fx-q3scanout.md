# fx-q3scanout — the front buffer of an exclusive full-screen GL client is the scanout

Directive `docs/directives/fx-q3scanout.md` (2026-12-04). Worktree `wt/q3scanout` from `wt/upd13g`
(`29caf4f1f`). Owner decision of 2026-12-04 15:52: while a GL client holds the exclusive full-screen lease its
front buffer is the scanout itself, as in Windows and in upstream DRI; Mesa stays unchanged and still calls its
swap; presenting the back plane while skipping Mesa's swap was rejected.

Evidence read: the trial machine's network log of package upd13f, boot 122 (private, read in place, never
copied here; the figures below are aggregates of its per-second records). Every figure under "expected" is
an expectation for the next package, not a measurement.

## 1. Sources

- Linux v6.1.100 `drivers/gpu/drm/savage/savage_state.c` `savage_dispatch_swap`
  (<https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_state.c?h=v6.1.100>;
  the pinned copy is `third_party/linux-savage-drm/savage_state.c`, upstream branch at lines 958-974): one blit
  per clip rectangle, `BCI_CMD_SRC_PBD_COLOR_NEW | BCI_CMD_DEST_GBD`, source `back_offset`/`back_bd`. The
  destination is the global bitmap descriptor: the screen. Upstream copies the back buffer to the screen once
  a frame and has no second copy.
- Linux `savage_bci.c` `savage_do_init_bci` (same tree, 703 and 822-849): `front_offset`, `front_pitch` and the
  bitmap descriptors come from the DDX's init record; they are data of the device, not code.
- xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/src`;
  <https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/tree/xf86-video-savage-2.3.9/src>):
  `savage_accel.c` 1322-1323 `frontOffset = pScrn->fbOffset; /* 0 */`, `frontPitch = widthBytes` (the front
  buffer is the screen); 1412-1440 the front, back and depth descriptors are tiled; 236-268 the screen itself is
  tiled when tiling is on (`bTiled`); `savage_driver.c` 3277-3280 "Direct Rendering requires a tiled
  framebuffer" (DRI is refused with `DisableTile`); `savage_exa.c` `SavagePrepareCopy`/`SavageCopy` (the
  `0x960400e2` E2-E5 descriptors and the `0x4bcc0900` blit our copies use).
- Mesa 7.11.2 (`third_party/mesa-7.11.2/src/mesa/drivers/dri/savage`;
  <https://gitlab.freedesktop.org/mesa/mesa/-/tree/mesa-7.11.2/src/mesa/drivers/dri/savage>): `savageioctl.c`
  `savageSwapBuffers` 440-474 (flush, wait for the previous swap's event only, queue `SAVAGE_CMD_SWAP` with the
  drawable's clip rectangles, emit an event: "don't sync, but limit the lag to one frame"); `savage_xmesa.c`
  202 and 608-620 (the front renderbuffer is at the screen's `frontOffset`); `savagestate.c`
  `savageDDDrawBuffer` (GL_FRONT points DESTCTRL at the front buffer: the 3D engine renders into it).
- Windows 9x DirectDraw: `IDirectDraw::SetCooperativeLevel`, `DDSCL_FULLSCREEN` with `DDSCL_EXCLUSIVE` ("the
  exclusive-mode owner is responsible for the entire primary surface. The GDI can be ignored",
  <https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel>): the
  primary surface of an exclusive full-screen application is the visible screen, and a flip or a blit to it is
  the presentation. OpenGL: `SwapBuffers` "does not really swap the contents of the two buffers, but rather
  copies the contents of one buffer to another"
  (<https://learn.microsoft.com/en-us/windows/win32/opengl/buffer-functions>), and the driver's
  `DrvSwapBuffers` "displays the contents of the window's ... hidden buffer on the specified surface"
  (<https://learn.microsoft.com/en-us/windows/win32/api/winddi/nf-winddi-drvswapbuffers>): one transfer to
  the visible surface. This is the display driver model of Windows 95/98; nothing here involves DOS sessions
  (neither V86 nor NTVDM).

## 2. What CiukiOS did

- `third_party/linux-savage-drm/PATCHES.md` item 5 (fx-q3swap): the port's `savage_dispatch_swap` writes
  `front_offset`/`front_bd` as an explicit destination instead of the GBD, because every CiukiOS DRI1 client
  has private planes (front, back, depth) in its own heap and the desktop's scanout stays linear (on the
  SuperSavage the DDX port runs with `DisableTile`, `s3savage/ddx.c`).
- The lease's `CIUKI_DRM_PRESENT` then copied the private front plane to the scanout
  (`savage3d.c mesa_present_from`: write mask, `0x960400e2 0 bd <front> <tiled>`, `0x4bcc0900`).
- So a frame of an exclusive full-screen client was two full-screen engine copies: back -> private front
  (Mesa's swap), private front -> scanout (ours). Upstream makes one. The trial log's Quake III session at
  1024x768x16 shows it in the totals (`[3d] mesa close frames=1825 ... scanouts=1825`: one kernel copy per
  frame on top of the 1825 swaps).
- The families whose module flips (rage128, radeon: `CIUKI_DRM_INFO_PAGE_FLIP`, fx-legacydrm round 5) already
  scan their planes out under the same lease condition and copy nothing.

## 3. Decision and design

The client of an exclusive full-screen lease gets upstream's meaning of "front buffer": the screen.

1. **Admission is common** (`drm.c drm_screen_lease`, `render3d_service.screen_lease`, contract in `drm.h`
   "exclusive full-screen front buffer"): the OPEN came through the present lease's own dispatch
   (`drm_dispatch_lease`), is not the desktop's client nor a window drawable's, is exactly the leased mode's
   size and pixel format on a scanout that is not a RAM shadow, and its frames need no 16-bit layout
   conversion. `flip_lease` is this plus a record that can carry the flip flag. Families read the flag during
   their OPEN and never widen it; a family without the route ignores it and nothing changes for it.
2. **Savage: the swap's destination is the scanout** (`savage3d_owner.c mesa_front2d`). At the client's first
   `SAVAGE_CMD_SWAP` whose box is the whole drawable, with the scanout proven
   (`savage3d.c savage3d_mesa_scanout_front`: the lease, generation and pixel-layout proof of the presentation
   copy, a client of exactly the mode's size, a linear mapped scanout, the retained ring Mesa's stream goes
   through), the verifier's `front_offset`/`front_bd` become the presentation copy's destination
   words (offset 0, `0x10000000 | bpp << 16 | pitch / cpp`): `mesa_drm.c mesa_drm_front_target`. The words
   upstream then emits are `0x960400e2 0 bd <back> <tiled>`, `0x4bcc0900`: exactly the words
   `CIUKI_DRM_PRESENT_PLANE` of the back plane has been sending on this hardware. The whole swap overwrites
   every pixel of the scanout, so nothing has to be moved when the state is entered. The proof is repeated at
   every later swap and front clear.
3. **PRESENT publishes** (`savage3d.c savage3d_mesa_publish`, called from `savage3d_owner.c
   mesa_present_source`): the same ordering as the copy (the lease and generation proof before any wait, the
   wait for the swap of the frame before, the guard samples of every plane at that proven moment), and no word
   to the engine. With `present_overlap` off (the default) the SuperSavage keeps its synchronous presentation:
   the barrier that drains the frame, its swap included, then the guard samples; only the copy is gone. The request is still made by Mesa's WGL front end, so `display_present.c` counts the same
   frames, first-frame record and method record as before.
4. **Everything that names the front buffer follows it.**
   - CPU reads and writes of `CIUKI_DRM_FRONT` (`glReadPixels`/spans on GL_FRONT) address the scanout's linear
     rows after the engine's barrier (`savage3d_mesa_transfer_scanout`).
   - A front clear is upstream's 2D fill of `front_offset`/`front_bd`: it fills the scanout.
   - `CIUKI_DRM_PRESENT_PLANE` of the front plane publishes; of the back plane copies it as before.
   - The 3D engine cannot render into the linear scanout (upstream requires a tiled screen for DRI). Before a
     draw whose DESTCTRL names the front plane, the verifier hands over everything emitted so far and asks the
     owner to leave (`mesa_drm.c draw_planes`, `mesa_front_leave`): the scanout's pixels are copied into the
     private tiled front plane (`savage3d_mesa_capture`: the owner's existing `capture` words, destination PBD
     the tiled plane, source SBD the linear scanout), and the client continues with the private plane and both
     copies. After 120 whole swaps without such a draw it enters again, so a single front draw (a loading
     icon) does not cost the second copy for the rest of the session and a client that draws into its front
     buffer regularly pays at most one capture per 120 frames.
   - A scanout that changed under the client (another display generation) is never written: the swap goes to
     the private plane again, without a capture, and the client keeps it until it closes (the common layer
     refuses that client's requests anyway).
5. **Each such swap is a write of the visible screen for the bookkeeping** (`savage3d_mesa_queue_scanout`):
   the batch is `drm_visible` (a hang's range includes the scanout; the desktop's CPU presents and the lease's
   pointer do not go through a parked claim until it is proven complete) and, once fenced, the presentation
   ticket. The lease's software pointer is told inside the claim that queued it
   (`fbdev.c fbdev_render3d_scanout_written`): its saved pixels, which the frame makes stale, are dropped
   unrestored and the pointer is drawn again at the next proven park or the claim's release. Without this the
   presentation's exclusion would put the previous frame's pixels back under the pointer.
6. **Lifecycle.** The state belongs to one client (OPEN to CLOSE). Losing the lease (Alt-Tab) closes the
   client as before; the new client after the lease is regained enters at its first whole swap. The private
   front plane stays allocated (the layout Mesa gets does not change), so leaving the state is always possible.
   When the lease ends the scanout holds the last frame, exactly as after a copy; the desktop's recomposition
   and the screenshots (which read the scanout) are unchanged.

Not taken: pointing the CRTC at the private front plane. It would need the tiled primary-stream programming
of `SavageSetGBD` on a desktop the port runs untiled, per chip class, with no hardware evidence; the swap
destination is data the DDX supplies and the words are ones the trial machine already executes.

### Upstream changes

None. `third_party/linux-savage-drm` and Mesa are byte-identical to the base; `front_offset`/`front_bd` are
values the port supplies in the DDX's place, and `PATCHES.md` item 5 now says which values. The new calls are
in the CiukiOS hooks that item 3 and 4 of that list already describe (`ciuki_savage_draw`,
`ciuki_savage_clear`, `ciuki_savage_swap`, all in `mesa_drm.c`).

### Other families

The admission and the contract are common; the route is the family's. rage128 and radeon flip (no copy).
i810, i740, UniChrome, Matrox, mach64, SiS, tdfx and the historical ports keep their private front and their
presentation copy: none of them reads `screen_lease`, and `tests/host/drm_framework_test.c` proves the
dispatch and PRESENT of a family that ignores it are unchanged. Giving each of them the route is one hook per
family (its module's swap destination) and needs that family's hardware or QEMU evidence.

## 4. Expected effect at 1024x768x16 (trial machine)

- One full-screen engine copy fewer a frame: a 1024x768x16 tiled plane is 1.57 MB read and 1.57 MB written.
  No record of the log times a single copy, so its duration is an estimate: 2-4 ms of engine time.
- In the log's 83 play seconds at 1024x768 the game thread waits for FIFO credit 4.3 ms a frame (median;
  2.9-6.2 interquartile; 0.4 ms at 800x600), the presentation's own wait is 0.2 ms and the frame is 54.6 ms
  (18.3 frames/s, median). The FIFO wait is the engine working through the large 2D operations of the frame
  (two copies and the depth clear) while the game's commands queue behind them. Expected: `fifo_wait_us` down
  by 1.5-2.5 ms a frame in the CPU-bound seconds, and the whole 2-4 ms in the GPU-bound ones.
- Together with fx-q3fps30 (expected about 25 frames/s, 40 ms): about 37-38 ms, 26-27 frames/s. This lane
  alone does not reach 30.

## 5. Tests

- `tests/host/savage3d_owner_test.c` variant 92 (`python3 -B -m unittest
  tests.host.test_render3d.RenderTests.test_owner`): the production driver through `drm_dispatch_lease`, the
  pinned verifier and upstream's dispatch, eight modes, 16 and 32 bpp. Counts the full-screen engine copies a
  frame: 2 for a window drawable's client, 1 for the lease's client (2 before this change: with the state
  never entered the case fails with "1 swap(s) into the private front, 1 copies to the scanout (want 0 and
  1)"). Also: CPU front reads and writes, front clear, PRESENT_PLANE, a scanout that changes under the client,
  lease regain, the capture before a 3D front draw, re-entry after 120 clean swaps.
- `tests/host/savage3d_async.inc scanout_front3d` (`... RenderTests.test_mesa_async`): the device functions on
  the timed serial GPU whose BCI model executes the copies: the proof and its refusals, pixels on the screen,
  the private front untouched, presentation returning with the frame in flight, CPU rows, capture, unfenced
  words, guard violation and hang classification.
- `tests/host/mesa_savage_test.c scanout_front_frames` (`python3 -B tests/host/test_mesa_savage.py`): the
  unchanged Mesa 7.11.2 driver: its swap's box is the whole drawable, its GL_FRONT draw makes the verifier ask
  the host to leave before the draw's words.
- `tests/host/drm_framework_test.c screen_lease_tests`: the common admission.
- `tests/host/display_present_frames_test.c` (`... test_presenter_display.PresenterTests.test_copy_frames`):
  the lease's software pointer across a swap to the scanout (fails with the hook disabled).

## 6. What needs the trial machine

Host models cannot show the copy's real duration nor the panel. In the network log of a Quake III session at
1024x768 (and one at 800x600):

- `[3d] mesa scanout-front state=open admitted=1 route=1 width=1024 height=768 color=16` at the game's OPEN.
- `[3d] mesa scanout-front state=enter enters=1 ... offset=00000000 bd=10100400 ... frame=1` (bd: 16 bpp and
  the scanout's stride in pixels, 0x400 for a pitch of 2048 bytes) and no `state=leave` during play.
- `[3d] mesa frame=1 front=... back=... screen=... error=0 front=scanout`: `front` equals `screen`, non-zero
  once the game draws.
- `[3d] mesa scanout-front state=close admitted=1 active=1 enters=1 frames=N swaps=N ... left=none` with N the
  session's frames; `[3d] mesa close frames=N ... scanouts=N`; `[3d] runtime state=release ... copies=N
  scanouts=N` (before: the same N kernel copies plus N swaps into the private plane).
- `[3d] driver ... fifo_wait_us=` per frame down from 4.3 ms (median) by 1.5-2.5 ms; `[3d] second ...
  avg_us=` down by 2-4 ms; no `[accel] savage 3d-hang`, no `event-late`.
- The picture: no tearing band or stale strip that was not there before, the last frame intact when the game
  quits or loses the lease, Alt-Tab out and back (a new `state=enter enters=1`), a screenshot taken in play.
- A game with a software pointer over its GL lease (Half-Life's menus): the pointer follows the mouse and
  leaves no rectangle of the previous frame; the `lease-cursor` record's `errors` stay 0.
- The capture copy (scanout to the tiled private plane) has never run on hardware in this log
  (`captures=0`): a game that draws into GL_FRONT with the lease held shows `state=leave reason=front_draw`
  and must keep a correct picture afterwards.
