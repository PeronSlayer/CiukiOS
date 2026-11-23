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

## 6. Round 2: the lead's decisions of 2026-11-23 11:16

Written 2026-11-23 11:52 CET on the integration head f6913fd33 (round 1 committed). Host evidence
only, no QEMU or trial machine.

### 6.1 Decision 1: a device lost by a 3D fault never keeps the framebuffer

The registry forbids releasing a quarantined claim (`registry.h`: "ordinary release/reclaim cannot
bypass it"); its one explicit way out is the f3-43 takeover
(`docs/design/device-firmware-ownership.md` "A stopped CPU PORT/MMIO access lease can explicitly offer
takeover to a named successor after a separate proof revokes its aliases and establishes safety. Only
an exact type/range claim consumes the offer, with a fresh generation"), already used by the Savage 2D
owner (`owner.c` `release_access`, `docs/design/savage-2d.md` f3-43) and by the firmware video broker
(`biosvm.c`). No registry change.

`src/kernel/drivers/video/render3d_lease.h` (new, `render3d_lease_retire`): the owner offers its own
quarantined lease to itself (its pinned owner name) with its idle proof
(`registry_offer_takeover`: quarantine, then the proof in thread context; the proof revokes the CPU
aliases), claims the exact range again (same slot, fresh generation) and releases it as a CLAIMED
rollback (no access, mapping or work under that claim). A lease not yet quarantined is quarantined
by the offer itself; a failed proof leaves it quarantined as before (`-EFAULT`).

Applied to every family's lost stop, always after the 2D owner's idle proof:

| Owner | Proof at the lost stop | Record |
| --- | --- | --- |
| Savage (`savage3d_owner_stop`) | `lost_proof`: no event pending, and CPU-safe or the fx-t29 3D-only containment (the verdict the lost stop already accepts and under which the 2D owner releases its own MMIO leases at this stop, `owner.c` `lease_quiet`) | `[3d] stop state=lost-released|lost-retained ... retire_error=` |
| Matrox, Radeon, SiS | their `release_proof` (2D CPU-safe) | `[3d] stop driver=<family> state=lost-released|lost-retained claim= error=` |
| 3dfx | `lost_proof` (`release_proof` without its lost refusal); a contained loss's claims are quarantined first, as before | same, with `index=` |
| Unichrome | `lost_proof` (CPU-safe, no job holding the engine) | same |
| VMware SVGA | `lost_proof` (CPU-safe and the FIFO drained) | same |
| Mach64 | the 3D stop runs before the 2D idle proof (`driver.c` `op_stop`): a contained loss retires at the 3D stop; a charged one in the new `mach64_3d_owner_retire`, called by `op_stop` after its idle proof and LeaveVT left the engine CPU-safe | `[3d] stop driver=mach64 state=... when=3d-stop|2d-stop` |
| Intel | no claim of its own | none |

The service and its memory stay retained (an unproven writer's memory is never freed) and 3D stays
off for the boot. Mach64 also checks a lost device before closing its consumer now, as every other
family does: with a charged loss its 3D stop closed the lost consumer (EIO) and returned that error
before the 2D idle proof and LeaveVT could run, so no mode set could ever succeed again (found while
testing this item; same class).

Matrox, Radeon, SiS, 3dfx, Unichrome and VMware SVGA keep their heap after every listed linear
scanout (`render3d_scanout.h`), so their lost claims could not collide with a later framebuffer; the
retire frees the VRAM anyway. Savage and Mach64 place the heap after the current mode's frame
(`heap_first=962560` at 800x600x16 in the trial), where the collision is real.

### 6.2 Decision 2: no attempt marker I/O under the presenter

`mesa_close` (Savage) no longer writes the AGP and shadow attempt ENDs when it runs inside the
accelerator stop's own close (`presenter_close`, set by `savage3d_owner_stop` around its
`render3d_close`; that close runs under the fbdev presenter of `change_begin`). The close itself is
unchanged (idle proof, DRI1 screen closed, AGP heap freed); the ENDs are owed
(`[3d] mesa attempt_end deferred agp= shadow= reason=accelerator_stop`) and written, once, by the first
of:

- the next game client's open, before its own BEGIN reads the marker (`why=open`);
- the next 2D activation's `attempt_retire` (display marker worker, no presenter), through
  `savage3d_attempt_owed` (`why=activation`);
- the power settle of a clean shutdown, before its first flush (`savage2d_attempt_settle`,
  `why=shutdown`; a busy store answers `-EBUSY` and is retried within the settle's bound).

Record: `[3d] mesa attempt_end owed why= agp= agp_error= shadow= shadow_error=`. A failed END stays
owed. The desktop's own animation client writes no marker, so it neither owes nor writes an END.
Closes outside the stop (the worker's reap, the client's CLOSE, the desktop yield) write their ENDs
at once, as before.

**A crash between the stop and the END.** The marker stays on disk exactly as if the client had
never closed. At the next boot the first game client's BEGIN finds it and runs the existing
fallback (`savage_agp_fallback`: `display3d.cfg` `agp=0`, `savage_shadow_fallback`: `shadow=0`,
then the marker cleared). The reading is conservative: one fallback that a clean close did not
need, never a missed one; `ciuki-update display3d agp=1` / `shadow=auto` re-enable the feature. The
window is the time from the revoke's mode set to the next activation's marker step (the activation
follows every successful mode set), the next game open, or a clean shutdown.

### 6.3 Decision 3: re-qualification after a refused close

The render3d service records why it is quarantined (`render3d.h`): `close_refused` when the display
worker's reap quarantined it for a close the driver refused (not a transient refusal), `faulted` for
`render3d_device_lost` or a failed driver poll (`drm.c` `drm_reap`). `render3d_close_refused_only`:
the stop's close failed only because of that quarantine, its DRM client is now closed, nothing is in
flight, and no fault was recorded. With the 2D owner's idle proof and no hardware fault
(Savage: CPU-safe, no event pending, no 2D quarantine, no 3D hang, the device not lost; Unichrome:
CPU-safe, no 2D quarantine), `render3d_close_requalified` lifts the quarantine and closes the
service normally (the hardware contexts and resources the quarantined close kept are collected, the
backend detached); the stop goes on as a clean one (claims released, device kept, raster evidence
kept), the transport's next `service_open` frees the old service, and the next mode qualifies 3D
again. Record `[3d] stop state=refused-close-requalified close_error= error=`. A real fault keeps the
round-1 path (`quarantined-released`, 3D off for the boot).

Only Savage and Unichrome qualify 3D again per mode generation. Matrox, Radeon, SiS, Mach64, 3dfx,
VMware SVGA and Intel qualify once per boot (`3d=probe`) and retire their generation at every stop
(`device.lost=true`), so for them the refused-close quarantine changes nothing.

### 6.4 Remaining gap 1: final stop failures only

fbdev counts `stop_retried` (`fbdev.h` `struct fbdev_selftest`, kernel-internal): the transient
refusals (EBUSY, EAGAIN, EINTR) that a later stop attempt of a change settled (a clean stop, or a final
failure counted on its own). `display.accel_after` (`selftest_checks.c`) now fails `stop_failed` only
for final failures: unsafe and abandoned stops of the run plus the refusals of the run that nothing
settled yet (always the newest ones); settled refusals are reported as `stop_retried=<n>`. The trial's
reap-first order (one EBUSY, then a clean retry) passes.

### 6.5 Host evidence

- `tests/host/savage3d_owner_test.c`: variants 10/17/18/19 (a lost device after a failed minimum: no
  offer while unproven, then both claims taken back and released, fresh generations, then
  `lost-retained claims=-1/-1`); variant 85 (stop first with the reap at the stop's `[3d] mesa close`,
  no marker I/O under the presenter, END owed and written by the activation; reap first as round 1;
  refused close re-qualified, owed END written by the next game open without fallback; a fault besides
  the refused close keeps 3D off, END written by the shutdown settle); new variant 86 (a 3D fault during
  the game at 800x600x16 under the 3D-only containment: both claims taken back, no claim left over
  the desktop's 1024x768x32 frame, service retained, attach refused).
- `tests/host/accellost_owner_test.c` (Radeon, Matrox, SiS, 3dfx, Unichrome, VMware SVGA, production
  owners): unproven stop refused with nothing offered; proven stop takes every quarantined claim back
  and releases it; 3dfx's contained loss quarantined and retired too.
- `tests/host/mach64_3d_owner_test.c` variants 17/19: the charged loss keeps its claim at the 3D stop,
  `mach64_3d_owner_retire` does nothing without the proof and retires it after LeaveVT.
- `tests/host/unichrome3d_owner_test.c` lifecycle: refused close with a live hardware context
  re-qualified (collected, heap released, next modes qualify); a fault keeps 3D off.
- `tests/host/render3d_test.c`, `tests/host/drm_framework_test.c`: the quarantine causes and the
  requalifying close.
- `tests/host/accellost_worker_test.c` (production fbdev and registry): two refused stops then a clean
  retry are `stop_retried`; an unsettled refusal stays open. `tests/host/selftest_checks_test.c`:
  settled refusals pass with `stop_retried=2`, an unsettled one fails, a refusal before the run that
  this run settled is not this run's, an unsafe stop fails.

## 7. Round 3: the lead's decisions of 2026-11-23 12:14

Written 2026-11-23 from 12:01 CET on the integration head 4235bf889 (round 2 committed, fx-wormsdd, fx-bksp and
fx-scinst merged). Host evidence only, no QEMU or trial machine.

### 7.1 Decision 1: the Savage lost retire needs the full idle proof

Round 2 let `lost_proof` accept the fx-t29 3D-only containment (vendor reset, hung job proven offscreen, not
yet CPU-safe). The lead's decision: containment alone is not enough to release a claim. `savage3d_owner.c`
`lost_idle` (CPU-safe and no event pending, the same verdict `release_claims` requires) now gates both the
takeover offer and `lost_proof`. Under containment alone the lost stop still goes on (fx-t29: the 2D stop
proceeds to its re-initialisation) but offers nothing: both claims stay quarantined
(`[3d] stop state=lost-retained ... retire_error=0 cpu_safe=0 event_pending=0`) until a later stop proves
the engine idle, which then takes them back (`lost-released ... cpu_safe=1 event_pending=0`). CPU-safe with an
event pending is refused as before (`stop_failed reason=device-lost ... event_pending=1`). The other families'
lost proofs already require their 2D owner's CPU-safe verdict (Mach64, Matrox, Radeon, SiS `release_proof`;
3dfx, Unichrome, VMware SVGA `lost_proof`); none of them has a containment verdict or an event tag, so
nothing changes there. Consequence (accepted with the decision): a contained loss can keep its claims over a
next mode's framebuffer until that later stop.

### 7.2 Decisions 2-4

Decision 2 (Mach64 checks a lost device before closing its consumer) and decision 3 (what settles a
transient refusal) are unchanged. Decision 4 accepted: when the accelerator is abandoned (no later 2D
activation) the owed AGP and shadow ENDs wait for the next game client's open or the clean-shutdown settle. A
crash or power loss before that write leaves both markers on disk. Nothing reads them at boot; the next
boot's first Savage game client reads them in its BEGIN (`savage_agp_client`, `savage_shadow_client`: a
previous attempt found) and falls back once: `display3d.cfg` `agp=0` (`savage_agp_fallback`, record
`[agp] fallback agp=0 reason=previous_attempt ...`) and `shadow=0` (`savage_shadow_fallback`); each marker is
cleared only after `display3d.cfg` carries the decision. The cost is AGP and the shadow status page off until
`ciuki-update display3d agp=1` / `shadow=auto`; a missed fallback is impossible.

### 7.3 Review finding 1: the reap read a client it did not hold

Cause (round 1, f6913fd33, kept in round 2): `drm_reap` read `s->drm`, then called the lease validator without
a user reference. The production validator sleeps (`display_present_drm_live` takes the `display.lease`
kmutex; `display_drawable_live` and `display_desktop_drm_live` their own). An accelerator stop in another
thread could meanwhile close and free the client (`drm_close_service` saw no user), and a validator answering
live led to `c->driver->poll` on freed memory before `drm_use`; the reload after `drm_use` came too late.

Fix (`drm.c` `drm_reap`): a user reference is taken before the client is read and held through the
validation and the poll; a close in another thread meanwhile is refused `EBUSY` (transient, retried by the
mode set). For a dead lease the reference is dropped first (holding it would refuse the reap's own close),
then the reap takes the exclusion and closes only the same client: handle (unique per service, never reused:
`next_handle` only grows, `ENOSPC` at its end), pid, token and generation re-checked under the exclusion. No
deadlock: the revoke runs its mode set with `display.lease` released (`display_present.c` `revoke`:
`transfer=true`, unlock, mode set), and a refused stop returns at once (fbdev `accel_stop`: transient refusal,
presenter released) and is retried after the revoke's deadline, never in a loop under a lock the validator
needs. Linux v6.1: an ioctl holds its file reference (`fdget`) and the file is released after the last one
(`fs/file_table.c` `fput` -> `__fput` -> `drm_release`).

Same class, also fixed: every other reader of the client outside a request now holds a reference or the
exclusion. The CLOSE request read the client's identity before any exclusion (now under it);
`drm_yield_desktop` read `c->desktop`/`c->pid` before its close took the exclusion (now under it, and
`render3d_create_context` no longer reads the client through `drm_client_desktop` first);
`drm_client_owned` (the transport's `retainable`, also from `idle_trim` without interrupts off) and
`drm_client_desktop` take a reference. `drm_client_pid` stays a plain read for a caller inside a request of
the client (Savage `mesa_perf_emit`), which already holds one.

### 7.4 Review finding 2: OPEN was not serialized against the teardown

Cause (round 1 added the close exclusion without OPEN; the OPEN path itself predates it): `drm_dispatch`'s OPEN
only checked the close flag and then reserved, allocated and ran the driver's open with `s->drm` still null.
Those steps sleep (Savage `reserve_heap`: `fbdev_render3d_prepare` takes the presenter and retries up to
100 ms; `mesa_open`: the AGP and shadow attempt marker writes; Savage's reservation pin is released before
`mesa_open`). A mode set's `render3d_close` in another thread skipped the DRM step on the null client
(`if(s->drm && ...)`), closed the admission and detached (the owner released its claims and revoked the heap
alias); the OPEN then resumed on the retired heap and published its client into the closed service without
re-checking the admission.

Fix: one lifetime exclusion (`render3d_service.drm_exclusive`, renamed from `drm_closing`; `render3d.h`
`render3d_drm_exclude`/`render3d_drm_unexclude`), held by:

- an OPEN from before its reserve to its publication or rollback (`drm.c` `drm_open_excluded`); the admission
  (admitted, not quarantined, this generation, qualified) is checked before the exclusion and again under
  it, before the reserve and before the publication. A device lost while the driver's open ran (another
  thread's stop calling `render3d_device_lost`, as VMware's 2D-fault stop does) rolls the client back:
  driver close, unreserve, free, `EACCES`. A rollback close the driver refuses keeps the client published
  for the existing close paths (drm.h: a failed close retains it); every request is refused (quarantined);
- the service teardown `render3d_close`, for the whole teardown (client close, admission, drain, collect,
  detach) and also with no client open; `render3d_close_requalified` lifts its quarantine under it too;
- every client close (`drm_close_service`, CLOSE, the reap, the desktop yield), as in round 1.

A try-lock, refused `EBUSY` (transient for every caller), never a sleeping wait: the teardown runs under
fbdev's presenter, which an OPEN's reserve takes, so blocking there would deadlock. An OPEN in flight makes
the revoke's stop refuse once (`stop_failed reason=consumer-close error=-16`, `stop_retried`) and the retry
closes the new client; an OPEN after a teardown finds the admission closed. Linux v6.1
`drivers/gpu/drm/drm_file.c`: `drm_open` and `drm_release` both take `drm_global_mutex` for a legacy driver
(`drm_dev_needs_global_mutex`), and `drm_lastclose` runs under it.

Audited and unchanged: QUERY runs the driver's open as a layout planner only (Savage `mesa_open`'s QUERY
branch allocates and frees a scratch record, no reserve, I/O or mapping) and is refused while the exclusion
is held; the service memory itself is freed only by the transport's `service_open` on the display worker,
which also runs every OPEN.

Sources: https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_file.c (`drm_open`,
`drm_release`, `drm_lastclose`, `drm_dev_needs_global_mutex`),
https://raw.githubusercontent.com/torvalds/linux/v6.1/fs/file_table.c (`fput`, `__fput` -> `f_op->release`),
https://raw.githubusercontent.com/torvalds/linux/v6.1/fs/ioctl.c (`ioctl` holds `fdget` across `vfs_ioctl`).
All three read 2026-11-23. `drm_open` takes the mutex before `drm_open_helper` and `drm_legacy_setup` and
undoes both under it on failure (`err_undo`), the model for the OPEN transaction's rollback here.

### 7.5 Host evidence

- `tests/host/drm_framework_test.c` (now linked with `render3d.c`, built by `test_mesa_savage.py`), ASan+UBSan:
  the reap's lease callback closes the client and answers live (the close refused EBUSY, the poll runs on the
  live client) or dead (the reap then closes the same client once); the mode set's teardown during an OPEN's
  driver open and during its reserve (refused EBUSY, the OPEN publishes, the retried teardown closes client
  and service; afterwards an OPEN is refused EACCES); a teardown holding the exclusion with no client open
  (OPEN refused before any reserve, the readers see no client, the reap does nothing); the exclusion held
  with the admission open refuses OPEN, CLOSE, a second teardown and the requalifying close; a device lost
  during the driver's open rolls the client back; a refused rollback close keeps it published until the
  stop's teardown closes it.
- The same file against round 2's `drm.c` and `render3d.c` (scratch copies, only the field renamed): the reap
  case fails with `AddressSanitizer: heap-use-after-free` in `drm_reap` at its `c->driver->poll` read; with
  the reap case removed, the OPEN case fails with `heap-use-after-free` in the model's driver open, the heap
  freed by `render3d_close` -> the owner's detach.
- `tests/host/savage3d_owner_test.c` variant 85 (new step `open85`, production Savage owner): the revoke's stop
  during a game's OPEN, inside `mesa_open`'s shadow attempt BEGIN, is refused EBUSY
  (`stop_failed reason=consumer-close error=-16 ... busy=0 quarantined=0`); `mesa_open` then refuses on its own
  (ENODEV: the stop cleared the qualification), ends its shadow attempt and releases its state, drm.c returns
  the reserve and frees the client, nothing is published; the retried stop is clean and every claim
  released. Variant 86 reworked for decision 1 (containment alone: `lost-retained`, no offer, both claims
  quarantined; CPU-safe with an event pending: refused; the full idle proof: `lost-released`).
- Suites (commands and exit codes in the round-3 report, `build/codex/q3exit-report.md`): kernel-flags compile
  of 22 units; drm_framework under ASan+UBSan and against round 2's code; the Savage owner variants 1-86;
  `test_mesa_savage.py` under UBSan and ASan+UBSan; every other suite linking `drm.c` (21: every family's Mesa
  and WGL suite, the lock, reference-wire, x86-asm and q3perf3 suites); `test_accellost.py`; the family 3D
  owner and target tests; the render3d service, worker, transport and Mesa tests; the self-test, display
  driver model, registry rollback, boot statics and area self-test suites; the Savage 2D owner, shadow and
  DDX suites. All pass.
