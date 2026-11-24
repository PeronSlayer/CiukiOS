# fx-revokebusy — the display revoke refused while the 3D consumer was still closing

Directive `docs/directives/fx-revokebusy.md`. Base: integration head 1f26524ed (upd12t tree). Written
2026-11-24 20:20 CET. Evidence read in place (private, never copied): the trial machine's netlog of boot 81
(`legacy/local/physical/upd12t/boot-000081-*.log`) and boot 73 (`legacy/local/physical/upd12r/boot-000073-*.log`).
Code: `src/kernel/drivers/video/drm/drm.c` (transaction count, the reap's deferral), `src/kernel/drivers/fbdev.c`
(`change_begin`'s close wait), declarations in `drm.h` and `include/ciuki/fbdev.h`, contract note in
`drivers/video/render3d.h`, design amendment in `docs/design/mesa-drm-port.md`; the five new comment lines that
name the desktop are classified in `config/native-layout-classes.json` (`reference`, `SYSTEM`).

## 1. Evidence (boot 81, Savage 5333:8c2e, self-test `games.q3.keys`)

Quake III (pid 31) quits with Alt+F4. Boot 81 line numbers:

| line | record | meaning |
| --- | --- | --- |
| 8492 | `[user 106] [user32] close phase=request hwnd=38932 lease=1` | the game's window closes, its lease goes |
| 8504 | `[display] present at=revoke path=direct us=5667 ...` | the desktop's revoke starts (lease no longer live) |
| 8505-8509 | `[3d] mesa close frames=1740 ... error=0`, `[agp] free handle=1`, `[3d] mesa agp close handle=1 ... error=0` | a DRM close of the game's client: idle proof passed, DRI1 screen and AGP heap closed; no `attempt_end deferred`, so not the stop's close (that one owes its ENDs): the display worker's reap (`drm_reap`, lease no longer live) |
| 8510 | `[display] mode_inflight_wait waited_ms=15 sleeps=2 bound_ms=500 result=drained` | the revoke's mode change waited 15 ms for the close's idle proof (`accel_inflight`) |
| 8511-8514 | `[3d] stop_failed reason=consumer-close error=-16 generation=17087 busy=0 quarantined=0`, `[accel] savage stop_step=render3d-owner error=-16 ... cpu_safe=1 event_pending=0`, `[accel] savage stop_lease step=render3d-owner ... lease_state=2`, `[display] revoke_failed step=accel-stop driver=s3savage error=-16 continuation=refused` | the stop's `render3d_close` found the DRM lifetime exclusion held (`busy=0`: no job; the engine idle) and was refused `EBUSY` |
| 8515-8518 | `mode_failure mode=280 stage=framebuffer-begin error=-16`, `present_lease=revoke token=17053 result=-16` | the revoke failed |
| 8520-8534 | `[win32] display request=refused ... error=-16` (several), second identical refusal at 8525-8528 | user32's retries |
| 8535-8538 | `[agp] attempt end ... error=0`, `[3d] shadow attempt end ... error=0`, `[3d] runtime state=release generation=17087 ...` | the reap's close wrote its two attempt ENDs (disk) and returned the heap: only now is the exclusion free |
| 8542-8548 | `[savage-ddx] step=leave_vt ...`, `[display] mode=280 1024x768x32 ... result=0`, `present_lease=revoke ... result=0` | the next retry stops cleanly |
| 8572 | `[console] [win32] display restore elapsed_ms=486 result=0` | the desktop returned 486 ms after the close |

Boot 73 (upd12r) has the same sequence: `mode_inflight_wait waited_ms=120` (7968), two
`stop_failed reason=consumer-close error=-16 ... busy=0 quarantined=0` / `revoke_failed ... continuation=refused`
pairs (7969-7988), `display restore elapsed_ms=601` (8051). The earlier run of the same boot (pid 29, line 5453)
had the other order (the stop closed first, `mesa attempt_end deferred ... reason=accelerator_stop`) and no
refusal (`display restore elapsed_ms=271`). The self-test rejects any `[display] revoke_failed step=` record.

## 2. Cause

`drm.c` (fx-q3exit) serialises every DRM client transaction and the service teardown with one try-lock per
service (`render3d_service.drm_exclusive`). The reap's close holds it through `mesa_close` (idle proof, DRI1 and
AGP close, then the AGP and shadow attempt END writes: disk I/O with a storage barrier each) and through the
backend's heap return. The revoke's mode change (`fbdev.c change_begin` → `change_admit`) takes the fbdev
presenter, sets `changing` and calls the accelerator stop (`owner.c runtime_stop` → `savage3d_owner_stop` →
`render3d_close`), which tries the exclusion once and returns `EBUSY` while the reap holds it; fbdev records it
as a transient refusal and the desktop retries. The existing 3D job wait (`mode_inflight_wait`, fx-q3stab)
covers only the close's idle proof (`accel_inflight`), not the marker writes after it.

The stop cannot simply wait for the exclusion: it runs under the presenter, and the closer takes the presenter
itself (its idle proof resumes a parked claim, `fbdev_render3d_resume`; its heap return asks for a preparation
pin, `fbdev_render3d_prepare`, and transfers the cache, `fbdev_render3d_cache`). A wait there would stall both
until its bound.

The class is wider than Savage: every 3D owner's stop calls `render3d_close` under the presenter (Savage,
Unichrome, Mach64, Matrox, Radeon, SiS, Intel, VMware SVGA, tdfx), and every client transaction holds the same
exclusion (an OPEN through its reserve and the driver's open with their marker writes, a CLOSE request, the
reap's close, the desktop client's yield, `drm_close_service`).

## 3. Sources and decision

- Linux v6.1 `drivers/gpu/drm/drm_file.c` (local copy `build/downloads/batch2/src/linux-6.1`, lines 52-70,
  405-449, 451-463, 479-498; upstream https://elixir.bootlin.com/linux/v6.1/source/drivers/gpu/drm/drm_file.c):
  for a legacy driver (`drm_dev_needs_global_mutex`: `DRIVER_LEGACY`) `drm_open` and `drm_release` both take the
  sleeping `drm_global_mutex`; `drm_release` calls `drm_lastclose` under it, and `drm_lastclose` ends with
  `drm_client_dev_restore` (the console's mode). A release in flight is waited for, never refused.
- Linux v6.1 `drivers/gpu/drm/drm_drv.c` `drm_dev_unplug` (local copy lines 462-477; upstream
  https://elixir.bootlin.com/linux/v6.1/source/drivers/gpu/drm/drm_drv.c): sets `unplugged`, then
  `synchronize_srcu(&drm_unplug_srcu)` so that "any critical section which might still have seen the old value
  of ->unplugged is guaranteed to have finished" before `drm_dev_unregister`.
- Linux 3.3 `drivers/gpu/drm/drm_fops.c` (`build/downloads/mesanv/linux/linux-3.3`, lines 43, 176-197, 468-590):
  the same `drm_global_mutex` around `drm_open` and `drm_release`/`drm_lastclose` in the DRI1 era.
- libdrm 2.4.0 `linux-core/drm_lock.c` `drm_lock` (`build/downloads/batch2/src/drm-git-libdrm-2.4.0`, lines
  51-102): the DRI1 hardware lock ioctl sleeps on `lock_queue` until the holder releases it.
- xf86-video-savage 2.3.9 `src/savage_driver.c` `SavageLeaveVT` (`build/downloads/f7-sources/xf86-video-savage`,
  lines 2239-2265): with DRI enabled it calls `DRILock(pScreen, 0)` (the lock ioctl above) before
  `SavageWriteMode` restores the console: the VT switch waits for the client's teardown.

Decision: the mode change waits for the client transaction in flight, bounded, before its admission and without
any display lock; the stop itself stays a single try (it runs under the presenter). A transaction that does not
finish within the bound is a fault and keeps today's refusal; nothing is released under a closer still inside
the driver.

## 4. Change

- `drm.c`: `transaction_begin`/`transaction_end` wrap every client transaction's hold of the exclusion (OPEN and
  CLOSE in `drm_dispatch`, the reap's close, `drm_yield_desktop`, `drm_close_service`) and count it over all
  services; `drm_transactions(&started)` returns the count in flight and the number of transactions begun.
  `render3d_close` (the teardown, the stop's own) is not counted.
- `fbdev.c change_begin`: after the existing 3D job wait, with `render3d_draining` set (new jobs and preparation
  pins refused), a change that has an accelerator to stop, no reset and no job still in flight waits in 1 ms
  sleeps for `drm_transactions` to reach zero, at most `FBDEV_CLOSE_BOUND_MS` = 2000 ms (the close's idle proof
  plus two attempt END writes; the trial machine's storage barriers reach 703 ms in boot 81). Record
  `[display] mode_close_wait waited_ms= sleeps= bound_ms= transactions= serial= result=finished|timeout|stuck`.
  A closer's heap return meets the draining latch and is deferred to the stop (`return_heap`:
  `cache_return_pending`), which releases the claims and lets the 2D stop retire the cache, exactly as when the
  stop closes the client itself.
- The reap's deferral: `fbdev_change_pending()` is true from the end of the job wait to the admission's return;
  `drm_reap` reads it after its close is counted and, if true, leaves the client to the stop's close (ENDs owed,
  written later by the marker worker). fbdev increments the flag before it reads the count; both sides use
  sequentially consistent atomics, so either the change sees the reap's close and waits for it, or the reap sees
  the change and makes no close. The flag is not raised during the job wait: a dead client's parked claim
  (`accel_inflight`) is released only by its close.
- Past the bound: the admission and the stop run as before (`stop_failed reason=consumer-close error=-16`,
  `revoke_failed ... continuation=refused`, `stop_refused` counted); the change's retries meeting the same
  transaction (same number) do not wait again (`result=stuck`), so the desktop thread is not held for the bound
  on every retry. A close the driver refuses keeps the fx-q3exit quarantine paths (`close_refused`,
  `refused-close-requalified`, `quarantined-released`).
- Lock order (fx-hlpanic): the wait is in thread context with interrupts enabled and no fbdev kmutex held; the
  new predicates are atomic loads (callable anywhere); no kmutex is taken under `irq_save`.

## 5. Host tests

| harness | what it reproduces |
| --- | --- |
| `tests/host/fbdev_revokebusy_test.c` (new; production `fbdev.c` on the `fbdev_test.c` fixture, console hooks defined, windowed frame) | (1) the trial's order: the closer's idle proof in flight 15 ms, then its END writes holding a transaction 250 ms; the change waits for both, its stop is clean, no `revoke_failed`, no refusal counted, `mode_close_wait waited_ms=250 ... result=finished`, `fbdev_change_pending` false during the job wait and true during the close wait and the stop, enter/pin refused during the close wait, no lock held across a slice; (2) a close in flight with no job; (3) a transaction stuck past the bound: waited exactly 2000 ms, `result=timeout`, stop refused `EBUSY`, `revoke_failed ... error=-16 continuation=refused`, `stop_refused`+1, accelerator kept, nothing latched; (3b) its retry: no second wait (`result=stuck`), refused and recorded again; (3c) the transaction ends: the retry is clean and settles the refusals (`stop_retried`); (3d) a later transaction is waited for again; (4) no accelerator: no wait; (5) the caller's own claim: refused at once, no wait; (6) a job that never ends: refused after the job wait, no close wait on top |
| `tests/host/drm_framework_test.c` (production `drm.c`, `render3d.c`) | OPEN, CLOSE (also a refused CLOSE), the reap's close, `drm_close_service` and the desktop yield counted while they hold the exclusion, balanced on every path; the teardown not counted; a reap during a mode change leaves its client (nothing closed or quarantined), a live lease's poll still runs, the stop's `render3d_close` then closes it once; a change published after the reap counted its close sees the close |
| `tests/host/savage3d_owner_test.c` variant 85 (production Savage owner, `mesa_drm.c`, `drm.c`, `attempt.c`, real attempt markers) | the trial's point: the revoke arrives inside the reap's shadow END write, sees the close counted (the change waits), the close completes with its heap return deferred to the stop, then the stop is clean (no `stop_failed`, claims released); the other order: the change published before the reap's poll, the reap leaves the client, the stop closes it once with the ENDs owed (`mesa attempt_end deferred ... reason=accelerator_stop`) and the next activation writes them. The existing reap-first case (a stop during the END write, refused `EBUSY` with the trial's record) stays as the past-the-bound behaviour |

Verification commands and exit codes: `build/codex/fx-revokebusy-report.md`.

## 6. Remaining

- QEMU and the trial machine are not run here (directive): the next trial image should show, for a Quake III
  Alt+F4, either `[display] mode_close_wait ... result=finished` followed by a clean stop, or the stop-first
  order (`mesa attempt_end deferred ... reason=accelerator_stop`), and no `[display] revoke_failed step=`.
- Not in this class and unchanged: `fbdev_accel_recover` and `fbdev_power_stop` still call the stop without the
  wait (recovery retries on `EBUSY`; the restart's stop is bounded on its own); a stop refused because a client
  request holds a user reference (`drm_users`) is still a transient refusal.
