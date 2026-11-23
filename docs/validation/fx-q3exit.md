# fx-q3exit — the desktop never came back after Quake III's timedemo (upd12o)

Directive `docs/directives/fx-q3exit.md`, base: the upd12o tree b05995425 plus test-only commits
(worktree head 0d88a0c8f). Written 2026-11-23 10:56 CET. Evidence read in place (private, never
copied): the trial machine's netlog of boot 62 (`legacy/local/physical/upd12o/boot-000062-*.log`),
the games summary `build/lead-scratch/upd12o-deploy.out` and the upd12n report
`legacy/local/physical/upd12n/games/AREAREPORT.TXT`.

## 1. What the trial machine did

Both Quake III runs end the same way: the game's window is destroyed, the desktop revokes the
full-screen lease (`[display] present at=revoke`), the revoke's mode set stops the accelerator,
the 2D owner stops the 3D owner (`savage3d_owner_stop`), which closes the render3d service and
its DRM client (`render3d_close` -> `drm_close_service` -> Mesa's `mesa_close`).

- Run 1 (pid 28, menu only): the client was closed first by the display worker (its poll reaps a
  client whose lease is no longer live, `drm_reap`). The revoke's stop arrived while that close
  was writing its attempt markers and called `mesa_close` on the same client a second time: the
  second `[3d] mesa close ... submissions=0` record, then `xddx_dri1_close_screen` on the already
  closed DRI1 screen returned -EBUSY, `[3d] stop_failed reason=consumer-close error=-16
  quarantined=0`, `revoke_failed ... continuation=refused`. Transient: the revoke's retry after the
  worker finished succeeded (`[savage-ddx] step=leave_vt`, `present_lease=revoke result=0`).
- Run 2 (pid 30, timedemo, closed by Alt+F4): the order was reversed. The revoke's stop (desktop
  thread, task 50) closed first; while it wrote the AGP and shadow attempt markers (the
  `[storage] barrier task=desktop#50` lines between the `[3d] mesa close` records), the worker's
  reap called `mesa_close` again, three times (`submissions=0` records). Each got -EBUSY from the
  closed DRI1 screen, and `drm_reap` quarantines the service on any close failure. When the stop's
  own close finished, `render3d_close` returned -EIO for the quarantined service:
  `[3d] stop_failed reason=consumer-close error=-5 busy=0 quarantined=1` with the engine proven
  idle (`cpu_safe=1 event_pending=0 status=07e00000`, event tag reached). Non-transient and
  CPU-safe, so fbdev abandoned the accelerator; the savage-3d heap claim stayed active from
  800x600x16's first off-screen byte (`heap_first=962560`) and the VESA fallback's framebuffer
  for 1024x768x32 (`e8000000-e8300000`) conflicted with it in the registry
  (`mode_failure ... stage=framebuffer-commit error=-22`). No mode could be committed again:
  `display lease=revoke ... result=-5/-19/-16/-11` for the rest of the boot.

The short session got only -EBUSY because the worker closed first there; the reap is the only
closer that quarantines on a failed close, so the order decides between a refused stop (recovered)
and a dead display.

## 2. Cause and the commits

Two closers of one DRM client run in different threads: the display worker's reap (under the
render3d service reservation) and the accelerator stop of a mode set (desktop thread, presenter
held, never under the reservation). Nothing serialized `drm_close_service`, and the driver's
close yields after its idle proof and after closing its DRI1 screen.

- `6fa102859` (fx-mesasavage, 2026-11-14): `drm_reap` quarantines the service on any close error,
  and `render3d_close` closes the DRM client first (both closers exist since then).
- `2b9fc6661` (fx-savageagp, 2026-11-21): `mesa_close` writes the AGP attempt marker (disk I/O)
  after `xddx_dri1_close_screen`, the first blocking point inside a half-closed client. upd12n had
  it (agp=1); its timedemo quit passed on the order.
- `375df431c` (fx-q3cpu round 6, 2026-11-22, new in upd12o): `mesa_close` also writes the shadow
  attempt marker after the DRI1 close, doubling the window. In run 2 the reaps fell into both
  marker writes. This is the commit that turned the latent race into the upd12o regression.

## 3. Sources and decisions

- Linux v6.1.100 `drivers/gpu/drm/drm_file.c`
  (https://raw.githubusercontent.com/gregkh/linux/v6.1.100/drivers/gpu/drm/drm_file.c, the
  stable tag; git.kernel.org refused the automated read): `drm_release` takes `drm_global_mutex`
  when `drm_dev_needs_global_mutex` (DRIVER_LEGACY, a `lastclose` hook: "Drivers with the
  lastclose callback assume that it's synchronized against concurrent opens"), tears the file
  down and calls `drm_lastclose` when `open_count` reaches zero; `drm_lastclose` calls the
  driver's `lastclose`, `drm_legacy_dev_reinit` for legacy drivers and `drm_client_dev_restore`
  unconditionally. One release per file, serialized, and the console is always restored.
- Linux v6.1.100 `drivers/gpu/drm/savage/savage_bci.c` (`third_party/linux-savage-drm`):
  `savage_driver_lastclose` only deletes the MTRRs; it has no failure path.
- Linux `drivers/video/fbdev/savage/savagefb_driver.c` `savagefb_release` (local copy
  `build/downloads/savage/savagefb_driver.c` lines 1627-1641): under `open_lock`, the last close
  writes the initial mode back (`savage_set_default_par`, `restore_vga`) and returns 0.
- X.Org xf86-video-savage 2.3.9 `src/savage_driver.c` `SavageLeaveVT` (local copy
  `build/downloads/f7-sources/xf86-video-savage/xf86-video-savage-2.3.9/src/savage_driver.c`
  lines 2239-2265): with DRI it takes the DRI lock (`DRILock`) so clients stop, then always writes
  the saved mode back (`SavageWriteMode`) and disables MMIO; no client state can veto it.

Decisions taken in the code (fx-q3exit):

1. One DRM closer at a time (`drm.c`, the Linux `drm_global_mutex` role). A flag in the render3d
   service (it outlives the client) is taken atomically before the client pointer is read; a
   second closer gets -EBUSY and never enters the driver's close. While a close runs, client
   requests get -EACCES (Mesa's device treats it as the lease's end, `sdk/mesa/device.c`), OPEN
   and CLOSE get -EBUSY, QUERY gets -EBUSY. A client request (CONTROL, CONTROL_REF, UPLOAD, READ,
   PRESENT, PRESENT_PLANE, PRESENT_WINDOW) and the reap's poll count as users of the client
   (`drm_users`, published before the close flag is read; the closer sets the flag before it
   reads the count, both sequentially consistent): since fx-q3cpu the caller's thread runs
   CONTROL/CONTROL_REF under the service reservation, which the accelerator stop does not take, so
   without this a stop could free the client under a preempted control. A close while the client
   is in use is refused -EBUSY (transient). Users may overlap each other, as the families' Mesa
   lock tests require (two submitters, `tests/host/test_mesa_lock.py`); an exclusive flag there
   failed their `concurrent` scenario and was replaced by the count.
2. `drm_reap` skips a client another thread is closing, and a transient refusal (-EBUSY, -EAGAIN,
   -EINTR) is retried at the next poll instead of quarantining. A close that fails its idle proof
   still quarantines (fail closed). The reap's `poll` of a live client is a user too, so a close
   from another thread can no longer free the client under a preempted poll.
3. A quarantined service never keeps the display (`render3d_close_retained`): when its close
   failed only because it is quarantined, with no job executing or queued and no close in
   progress, and the 2D owner proves the engine idle, the 3D owner releases its own claims with
   its existing idle proof, keeps the service retained and turns 3D off for the boot. Applied to
   Savage (record `[3d] stop state=quarantined-released`) and to every shared-render3d family
   owner: Intel (no claim of its own; the 2D stop proves completion), Mach64 (also requires the
   engine not quarantined and CPU-safe, because its 3D stop runs before the 2D idle proof),
   Matrox, Radeon, SiS, Unichrome (also marks the generation lost), 3dfx (a retained service never
   retires the runtime marker), VMware SVGA.

## 4. Host evidence

`tests/host/savage3d_owner_test.c` variant 85 (run by `tests/host/test_render3d.py` `test_owner`):
the production owner, render3d service, DRM framework and Mesa savage DRM with the shadow page on,
the shadow attempt marker write as the blocking point (the trial's), at 800x600x16:

- stop first (run 2): the reap runs inside the stop's marker write; one `[3d] mesa close`, no
  quarantine, stop 0, claims released, shadow attempt ended. On the upd12o sources (b05995425's
  `drm.c`, `render3d.c`, `savage3d_owner.c`) the same variant fails with the trial's records:
  two `[3d] mesa close` and `[3d] stop_failed reason=consumer-close error=-5 generation=47 busy=0
  quarantined=1`.
- reap first (run 1): the stop inside the reap's marker write is refused -EBUSY
  (`stop_failed ... error=-16 ... busy=0 quarantined=0`) without a second `mesa close`; the
  revoke's retry stops cleanly.
- the class, at 1024x768x32: a service quarantined by a reap whose close failed its idle proof
  (event pending), then the event arrives: the stop releases both savage-3d claims
  (`stop state=quarantined-released ... close_error=-5 error=0 ... claims=-1/-1`), the device is
  lost for the boot, the next stop is `lost-retained` with nothing to release, attach is refused.

`tests/host/drm_framework_test.c` (ASan+UBSan, `drm.c` alone with a model driver): a second
closer, a reap, a late CONTROL, an OPEN, a QUERY and a CLOSE issued while the driver's close
blocks get -EBUSY / nothing / -EACCES / -EBUSY / -EBUSY / -EBUSY and the driver's close runs once;
transient close refusals leave the client for the next reap without quarantine; a close during
the reap's poll or during a client's CONTROL is refused and the client survives. On b05995425's `drm.c` the same test aborts with an AddressSanitizer
double free: without the trial's DRI1 state check a second closer frees the client twice.

`tests/host/matrox3d_owner_test.c` variant 18: a quarantined consumer with the owner's claim still
active refuses the stop while busy (-EBUSY) and, idle, releases the claim at the stop (device lost,
attach refused, the next stop clean).

## 5. Not changed here (open)

- A device already lost by a 3D fault keeps its claims registry-quarantined (`lost_notify`) and
  its stop returns 0 (`lost-retained`). If the lease ran at a smaller mode than the desktop's, the
  desktop's framebuffer commit overlaps the quarantined heap claim and fails the same way. The
  registry contract forbids releasing a quarantined claim (`registry.h`: "ordinary
  release/reclaim cannot bypass it"); the existing explicit way out is
  `registry_offer_takeover` with a fresh idle proof. Using it for the owner's own claims once the
  2D owner proves idle is a contract decision for the lead (report).
- `mesa_close` still writes the attempt markers when the accelerator stop closes the client, that
  is under the fbdev presenter; the serialization makes it harmless for the race, but disk I/O
  under the presenter is against the tdfx/probe rule ("Filesystem I/O cannot nest under the
  caller's presenter lock").
- The accelerator stop runs `render3d_close` without the service reservation, so a render3d
  (non-DRM) job the worker is executing at that moment still refuses the stop (-EBUSY, transient);
  unchanged.
