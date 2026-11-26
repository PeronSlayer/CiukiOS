# mesalock: Mesa DRM operations inside the presenter 3D section

Lane `mesalock`, 2026-11-20. It follows the tdfx DDX merge
(`docs/validation/fx-gap61-tdfxddx.md`), which found that the tdfx Mesa DRM
submissions ran on the display worker without the fbdev presenter. This
lane audits every other Mesa DRM family for the same defect and fixes it.

## The defect class

The desktop's 2D requests, the hardware cursor, stop/LeaveVT and the DOS
mode provider all reach the display engine under the fbdev presenter
(`drivers/fbdev.c`). A Mesa DRM operation (OPEN, CONTROL, UPLOAD/READ,
PRESENT, CLOSE, the dispatcher's POLL) runs on the display worker:
`display_present_drm_control` (`core/display_present.c`) holds only the lease
lock, and releases it before it calls `drm_dispatch`. So any family whose DRM
path touches the engine FIFO, ring, 2D registers or cursor without a
presenter 3D section (`fbdev_render3d_enter`/`leave`) can interleave with
those users. Two Mesa submitters can interleave with each other the same way,
because the section is the only thing that serialises them.

A second instance of the same class showed up during the audit. Rage 128,
Radeon and Mach64 `initialize` clear the client heap with
`fbdev_render3d_yield()` every 64 KiB. That function unlocks and relocks the
presenter, so it is valid only inside a section. Called from the DRM OPEN
path, which holds no presenter, it reaches `kmutex_unlock` from a non-owner,
and `kmutex_unlock` panics with "unlock by non-owner"
(`core/sync.c` `kmutex_unlock`).

## Upstream model

In Linux DRI1 every ioctl that touches the engine first checks that the
caller holds the DRM hardware lock: `LOCK_TEST_WITH_RETURN(dev, file_priv)`.
Examples in the pinned sources:

- `third_party/linux-dri1-drm/r128/r128_state.c:1213`
- `third_party/linux-dri1-drm/radeon/radeon_state.c:2164` (Linux v4.4, the
  last release with the radeon UMS/DRI1 paths; `third_party/linux-dri1-drm/README.md`)
- `third_party/linux-dri1-drm/mach64/mach64_state.c:784`

Upstream:
[git.kernel.org stable](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git),
`drivers/gpu/drm/{r128,radeon}`, and the drm.git mach64 module.

The X server's 2D acceleration shares that lock. Its DRI EnterServer and
LeaveServer hooks run when the server takes the lock back, and the next 2D
Sync reloads the server's own context. See xf86-video-mach64 6.9.7
`third_party/xf86-video-mach64-6.9.7/upstream/src/atidri.c` `ATIEnterServer`
("The X server's context is loaded in the XAA Sync callback if NeedDRISync is
set"; release archive
<https://www.x.org/releases/individual/driver/xf86-video-mach64-6.9.7.tar.xz>).
The same pattern appears in `R128EnterServer` (xf86-video-r128 `src/r128_dri.c`)
and `RADEONEnterServer` (xf86-video-ati `src/radeon_dri.c`, DRI1-era
releases), at <https://www.x.org/releases/individual/driver/>.

The CiukiOS ports turned `LOCK_TEST_WITH_RETURN` into a no-op, on the
grounds that "the dispatcher holds the lease"
(`radeon2d/mesa/include/ciuki_radeon_linux.h:283`,
`mach64/mesa/include/ciuki_mach64_linux.h:187`,
`rage128/mesa_drm_port.h:69`). The lease excludes other display processes.
It does not exclude the kernel's own 2D owner. In CiukiOS the counterpart of
the DRI hardware lock is the presenter 3D section, as the Savage owner
already uses it (`s3savage/savage3d.c` `enter` around
`savage3d_mesa_submit`/`savage3d_mesa_transfer`), and as tdfx uses it since
the tdfx DDX merge.

## Decision

Each family follows the Savage/tdfx model:

1. Every DRM operation that reaches the engine is one presenter 3D section.
   - For Rage 128, Radeon, Mach64 and nv2d, the dispatcher client
     (`mesa_owner.c`) brackets the whole operation through new owner hooks,
     `enter`/`leave`. The production platform (`mesa_platform.c`) installs
     those hooks as `fbdev_render3d_enter(owner generation)` plus the
     owner's validity check, and `fbdev_render3d_leave`.
   - The bracketed operations are OPEN (initialize, module or CP/CCE
     start, heap clear), CONTROL, UPLOAD/READ, PRESENT and CLOSE (idle
     proof, guards, CP release or module cleanup), plus POLL for nouveau.
   - A whole operation is one section, not each register write, because
     the ported Linux modules spread one command over many writes (the
     Mach64 pseudo-DMA stream, the CP start/submit/idle) and end it with
     the 2D restore. The section therefore spans exactly what the DRI1
     hardware lock spanned around one ioctl.
2. A refused section (`-EBUSY`: mode change, generation, busy presenter; or
   the owner no longer valid) returns before anything is touched, and the
   client is not quarantined. Because the refusal is detected where the
   section is entered, errors inside the section keep their meaning. A
   stuck CCE or CP, or a module timeout, still returns the module's own
   `-EBUSY` and still quarantines.
3. Every exit releases the section. The client quarantine (whose engine
   quarantine hides the cursor) runs before the section ends.
4. The heap clear's `fbdev_render3d_yield` now runs inside the OPEN section,
   as it requires.
5. Family-specific points:
   - **Rage 128**: the CCE teardown that the dispatcher's unreserve runs
     after CLOSE, or after a failed OPEN, gets its own section. A refused
     teardown leaves the CCE, its DMA pages and the heap reserved and
     untouched. The next reserve finishes the teardown first, and so does
     the 2D owner's stop, which already holds the presenter
     (`unreserve(true)`).
   - **nv2d (nouveau)**: while the port is loaded, the stopped 2D owner is
     marked `lent` (`nv2d.h`).
     - Its `sync` has no work to wait for and touches nothing, which
       `fbdev_render3d_enter` needs.
     - Its `stop` returns `-EBUSY` instead of writing PFIFO registers under
       nouveau, the same way the other families' live DRM client refuses
       the 2D stop. Since fx-nv30 round 6 it first runs the port's owner
       stop (the DOS hand-off): the client's close runs under the stop's
       presenter only while the service's DRM exclusion is held with no
       request at work, so no other DRM operation can run meanwhile; the
       probe enters the presenter itself.
     - `end`'s take-back (`nv2d_mesa_restart`) runs after the section,
       because `fbdev_accel_probe` takes the presenter itself.
     - The self-test hardware probe runs hand-off, load, swap and unload in
       one section, then the take-back.
   - **UniChrome**: retirement (CLOSE) runs inside a section whenever the
     presenter grants one. Its status poll writes the 2D owner's
     `cpu_safe`, and a failed guard quarantines, which hides the cursor.
     Only when the section is refused (revoked admission) does it retire
     without a section, as before.
6. The Matrox, SiS and i810 Mesa paths already bracket every submission and
   VRAM copy with their 3D owner's `enter` (`fbdev_render3d_enter`). The
   audit found nothing to change there.

## Cost

Each section costs one presenter mutex acquisition and one 2D engine
synchronisation (`acceleration->sync`), plus one `framebuffer_write_drain`
on leave. On an idle 2D engine the synchronisation is one or two status
reads. Rage 128 and Radeon already proved the 2D engine idle after every CP
or CCE use (`engine_idle` and `restore_2d`), and Mach64 after every ioctl
(`m64_dri_restore`). The new cost is therefore one more idle check per DRM
operation, not a new wait for each register write.

While a section is held, the desktop's 2D requests and cursor moves wait for
one DRM operation, including its GPU idle wait. Under a lease (a full-screen
game) the desktop does not draw. In the host models the counts per
operation are: Rage 128 900 sections for 2×150×3 operations; Radeon 1600 for
2×200×4; Mach64 1600 for 2×200×4; nouveau 1200 for 2×200×3. Each is exactly
one section per operation, with zero unlocked register accesses.

## Tests

`tests/host/test_mesa_lock.py` contains one class per family:
`Rage128`, `Radeon`, `Mach64` and `Nouveau`.

- **Setup.** Each class runs the real `mesa_platform.c`, `mesa_owner.c` and
  `drm/drm.c` against a shared host register file. A presenter-serialised
  2D producer runs on one thread and two Mesa submitters on two more. The
  Rage 128 class also uses its real verifier and CCE transport. For Radeon,
  Mach64 and nouveau, the Linux module is replaced by a model that
  programs the registers through the platform's own io.
- **Checks.** These hold for every family:
  - zero register accesses outside the presenter;
  - zero overlaps, where a 2D request sees its registers change;
  - exactly one section per operation;
  - a refused section touches nothing and quarantines nothing;
  - a fault inside a section quarantines and releases the presenter.
- **Family-specific scenarios.**
  - Rage 128 `deferred`: a refused teardown that the next reserve finishes.
  - Radeon `open`: OPEN and CLOSE each run in one section, with the CP's
    2D defaults given back.
  - nouveau `probe`: the self-test probe runs in one section, and the
    take-back runs outside it.
- **Against the old code.** All four fail. The OPEN heap clear trips the
  yield-outside-a-section assertion, which is the kernel's "unlock by
  non-owner" panic. With that check relaxed for diagnosis, the old code
  shows:
  - Rage 128: 19364 unlocked accesses and 24 overlaps;
  - Mach64: 6000 unlocked accesses and 193 overlaps;
  - Radeon: two submitters interleave the CP fence and the client is
    quarantined;
  - nouveau: submissions interleave, and the probe runs unlocked.
- **Existing suites.**
  - `tests/host/nv2d_test.c` adds the lent-engine check: `sync` touches
    nothing and `stop` returns `-EBUSY`.
  - `tests/host/mesa_unichrome_owner_test.c` adds the UniChrome retirement
    check, a section when granted and lockless when refused. It fails on
    the old code at the new lock count.
  - `tests/host/mesa_r128_platform_test.c` now asserts that every register
    access of its OPEN/UPLOAD/READ/PRESENT/CLOSE flow happens inside a
    section.

## Hardware evidence still needed

QEMU emulates none of these chips (Rage 128, Radeon R100/R200, Mach64,
NV04-NV2x, UniChrome). The following needs real-hardware confirmation:

- a Mesa client (for example Quake III) runs with the desktop cursor moving
  and with a DOS window open;
- no `[3d] rage128-mesa unreserve deferred` record after a clean exit;
- no `[3d] radeon-mesa lost`, `mach64-mesa quarantine` or
  `nouveau-mesa probe refused` record;
- on nouveau, `nouveau-mesa probe result=0 qualified=1` at the self-test
  boot, and, while a client is open, a mode change answers
  `revoke_failed step=accel-stop ... error=-16` and then succeeds after
  CLOSE. Superseded by fx-nv30 round 6 (`docs/design/f7-family-nvidia-nv30.md`
  18.1): the lent `stop` runs the port's owner stop, which closes the client
  under the stop's presenter (no section re-entry) and gives the engines
  back; expect `[3d] nouveau-mesa stop result=0` and the mode change at the
  first attempt, `stop refused=-16` only while a request is at work.
  `tests/host/test_mesa_lock.py` Nouveau `handoff*` scenarios.

## Amendment: Rage 128 retained claim (fx-legacydrm round 4, 2026-11-25)

Since fx-legacydrm round 4 (`docs/design/mesa-drm-port.md` L.8.1/L.8.2) the Rage 128 CCE keeps running between a
client's requests, as Savage's retained ring does. The rule of this record still holds: every DRM operation that
reaches the engine is one presenter 3D section. The section is now either a new claim (`fbdev_render3d_enter`) or the
client's parked claim resumed (`fbdev_render3d_resume`). Between requests the claim stays parked:
- the presenter is free;
- fbdev refuses the desktop's 2D requests and batches (`accel_inflight`), so the desktop draws with the CPU;
- the CPU presents and the pointer pass, because nothing the client queued writes the scanout.

The display worker's poll releases the claim after 20 ms without a request, or at once for a pending mode change.
Close releases inside its section. The release is the CCE idle and stop, then the 2D owner's 19 shared registers
written back and the 2D engine idle; the registers were saved at the first request after the previous release.

The Rage 128 class of `tests/host/test_mesa_lock.py` models this:
- the parked claim, with fbdev's refusal of 2D requests while a claim is held;
- the service reservation that serialises client requests with the poll;
- a poll thread.

Its checks:
- zero register accesses outside a claim, and zero overlaps;
- every Mesa operation is one entered or resumed section, so the count is no longer "exactly one enter per operation";
- `refused`: a 2D request against a parked claim is refused and touches nothing; after the poll's release the next 2D
  request runs;
- `deferred`: a parked claim's CLOSE resumes, releases and leaves, so the dispatcher's teardown still needs a section
  of its own.

The other families are unchanged.

## Amendment 2026-11-25 (fx-legacydrm round 5): the Radeon retained claim

The Radeon R100/R200 client now keeps its CP running between requests with the same retained claim as the Rage 128
(docs/design/mesa-drm-port.md L.8.1, L.9.3): park at the section's end, resume at the next request, release by the
display worker's poll after 20 ms, at once for a pending mode change, in close and in a suspend. The 2D registers
mesalock restores (`saved_2d`) are saved at the first request after a release and written back at the release.

Two Radeon operations run without a presenter section, by design: IRQ_WAIT (the verifier's handler on its scratch
snapshot, and the transport's sleep on the module's software interrupt or polled `LAST_SWI_REG`) and `CIUKI_DRM_AGES`.
Both read only the scratch registers SCRATCH_REG0-3 (or their writeback page), which are not 2D state; Mesa reads the
same registers from its register map without any lock in Linux.

`radeon_mesa_lock_test.c` models the same parked claim, the service reservation and a poll thread. Scratch reads are
counted apart from the register accesses that must hold the presenter. New scenarios:
- `parked`: a 2D request against a parked claim is refused and touches nothing; AGES and IRQ_WAIT read only scratch
  registers and take no section; the poll keeps the claim before the hold and releases it after (CP stopped, the
  desktop's 2D registers back); a pending mode change releases at the request's end;
- `parked_power`: a suspend with the claim parked stops the CP and keeps the desktop's registers; the next request
  resumes the claim and starts the CP again.

`concurrent` now runs the poll thread too.

## Amendment 2026-11-25 (fx-legacydrm round 5, continued): page flip and the kept power cycle

Page flip (docs/design/mesa-drm-port.md L.10) adds CRTC register accesses on the 3D side, all under the presenter:
- Rage 128: the verifier's `r128_do_init_pageflip`/`r128_do_cleanup_pageflip` reach CRTC_OFFSET and CRTC_OFFSET_CNTL
  inside the request's (or close's) 3D section, through the owner's CRTC-only access.
- Radeon: the owner's `flip_layout` reads CRTC_OFFSET_CNTL and CRTC2's registers at OPEN. Its first version ran before
  the OPEN's section; the new lock scenario `flip` counted 6 accesses without the presenter. It now runs inside the
  section (fixed before this record). `scanout_home` writes the console's scanout inside close's section.
- PRESENT of a flipping client is refused before any section.

`radeon_mesa_lock_test.c` scenario `flip` covers:
- only a present lease's OPEN of the mode's size and format flips;
- only with CRTC2 off on a two-CRTC chip;
- the 2D owner's scanout proof is lent until the release;
- PRESENT is refused with no section entered;
- the console's scanout (CRTC2's as read) comes back in close's section;
- no unlocked access anywhere.

The display side of power (L.11) runs each accelerator `power` op with the presenter held by fbdev's power
transaction. While the transaction is open, `changing` refuses 2D requests, presents and `fbdev_render3d_enter`. The
families' power entry points therefore keep the "presenter held" precondition of the round-3 record.
