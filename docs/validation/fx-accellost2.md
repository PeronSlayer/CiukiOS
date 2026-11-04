# Charged lost-device stops and desktop restore (fx-accellost2)

Research checked 2026-11-03 (`date -Is` before writing). Directive:
[fx-accellost2](../directives/fx-accellost2.md). This is host evidence;
physical qualification and image integration belong to the lead.

## Primary sources and decisions

Initial upstream research preceded implementation; the restore audit also
checked the vendor G400 manual and the ATI/3dfx X.Org cursor implementations.
Upstream code was read through the GitHub source connector after the web fetch
cache refused the raw URLs. Existing register recipes are reused;
this change adds no reset, register address, command format or cursor capability.

| Family | Primary references | Existing completion and cursor proof reused |
| --- | --- | --- |
| Radeon R100/R200 | Linux [radeon_base.c v6.12](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/aty/radeon_base.c), `_radeon_engine_idle` and `radeon_engine_flush`; [radeon_reg.h v6.1](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/radeon/radeon_reg.h), `RADEON_CRTC_CUR_EN`, RBBM and RB2D cache definitions; X.Org ATI 6.14.6 [radeon_cursor.c](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-ati/blob/xf86-video-ati-6.14.6/src/radeon_cursor.c), `radeon_crtc_hide_cursor` | `radeon_engine_idle`: empty FIFO, inactive GUI, flushed destination cache; `radeon_cursor_hide`: CRTC_GEN_CNTL bit 16 cleared and read back. |
| Matrox G200/G400 | Linux DRM [mga_dma.c v6.1](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/mga/mga_dma.c), `mga_do_wait_for_idle`; Linux [matroxfb_DAC1064.c v6.12](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/matrox/matroxfb_DAC1064.c), XCURCTRL stop; vendor [G400 specification](https://old.vgamuseum.info/images/stories/doc/matrox/mga-g400_spec.pdf), pp. 3-141 and 3-386 (read online) | `matrox_engine_prove`: XCURCTRL=0 read back, common FIFO-empty flag and drawing busy clear. Preserve G400's 16-entry FIFO rule. |
| SiS 300 | Pinned X.Org [sis300_accel.h](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-sis/blob/0f50f8c3db2b9f1c9d4ecab8ad278e9db6418a92/src/sis300_accel.h), `SiSIdle`; [sis_cursor.h](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-sis/blob/0f50f8c3db2b9f1c9d4ecab8ad278e9db6418a92/src/sis_cursor.h), `sis300DisableHWCursor` | `sis_sync`: repeated all-engine/queue idle observations at 8240; `sis_cursor_hide`: 8500 bit 30 cleared and read back. Indexed restore stays in `sis_stop`. |
| 3dfx Voodoo3/VSA-100 | Linux [tdfxfb.c v6.12](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/tdfxfb.c), `banshee_wait_idle` and `tdfxfb_cursor`; pinned X.Org [tdfx_hwcurs.c](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-tdfx/blob/278042ff4c469f24ab7bc28e517e8a78e2821ddc/src/tdfx_hwcurs.c), `TDFXHideCursor`; pinned Glide references in [family contract](../design/f7-family-3dfx-voodoo.md) | Existing sync reserves room, emits the 3D NOP and observes not-busy three times; hide clears VIDPROCCFG bit 27 and checks it. Both donors hide through the I/O control bank independently of drawing-FIFO waits. |
| VIA UniChrome | Linux [via/accel.c v6.12](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/via/accel.c), `viafb_wait_engine_idle` and `viafb_show_hw_cursor`; access/VQ restore sources in [via-unichrome](../design/via-unichrome.md) | Existing sync requires the positive queue-empty bit and every busy bit clear, plus CURSOR_MODE bit 0 clear/read back. Native pointer support remains unqualified: successful restore advertises drawing only, with a software pointer. |
| VMware SVGA II | VMware's pinned MIT [svga_reg.h](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-vmware/blob/8f0cf7c03597532feb1a8ccf3bb1cafcd6170f89/src/svga_reg.h), FIFO Synchronization Registers and cursor bypass definitions | Existing sync drains a validated FIFO (STOP=NEXT_CMD, BUSY=0), disables CONFIG_DONE; existing hide uses CURSOR_ON=0 and, for bypass 3, increments CURSOR_COUNT. A retained idle host context is not a queued writer. |

The owner's Windows 98 Resource Kit was read in place at the supplied read-only
`build/rskt`: `wrkc24_3.htm` (Display Driver Overview, lines 208–212) and
`wrkc26_5.htm` (graphics compatibility options, lines 23–27). They describe
independent DIB fallback and cursor acceleration policy. No proprietary material
is copied. They do not supply device idle proofs; those come from the sources
above and the existing production engines.

## Implementation decisions

### Review follow-up (fx-accellost3)

Healthy-stop marker follow-up researched 2026-11-04. The pinned primary
sources above were reread: Linux's `banshee_wait_idle`, Radeon FIFO/cache idle,
Matrox `mga_do_wait_for_idle`, SiS `SiSIdle`, VIA queue/busy idle and VMware's
FIFO synchronization contract. The Resource Kit display/cursor sections were
reread in place. Those completion rules are unchanged. The marker lifetime
decision is a repository ownership rule: a healthy attached owner that closes
and releases its claims must relinquish its own runtime marker before DM8
checks the next 2D activation. It needs no lost-device recovery grant.

Only 3dfx creates a second marker on runtime attachment; the other five
families clear their qualification marker before attachment. The 3dfx stop
records a pending clear only after healthy close and successful claim release.
An optional driver worker hook clears that exact marker before DM8, outside
the presenter lock. A failed clear refuses activation and retains the pending
obligation. Cold retained markers and lost-owner markers acquire no such
permission; the existing bounded recovery policy still preserves lost-device
evidence. No VFS operation is added under the presenter and no new hardware
programming or recovery exemption is introduced.

Research rechecked 2026-11-04 with the pinned upstream sources above (GitHub
source connector; the web fetch cache refused the same URLs), before editing
code. Linux's Radeon and 3dfx mode paths drain the engine before switching;
3dfx checks pitch times virtual height against available framebuffer memory.
The SiS repeated idle checks, VIA queue/busy checks and VMware FIFO/cursor
definitions still match the existing proofs. The Resource Kit sections above
were reread in place. No new register recipe or memory limit is introduced.

The review requires three corrections to the committed implementation:

- DM8 must still reject cold retained attempts and all retained 2D attempts.
  After a successful bounded, idle-proven same-boot recovery only, the marker
  worker may preserve explicitly declared 3D files while running a fresh 2D
  BEGIN/start/pixel probe/CLEAR. The 3D marker bytes and lost owner survive;
  no 3D requalification or admission follows. Storage errors still fail closed.
- A 3dfx marker failure after recovery must handle a NULL engine reason.
- Quarantined 3D heaps must not overlap a later supported scanout. Before
  claiming a heap, exclude the maximum listed linear mode's pitch times height
  as well as the current framebuffer. Keep the existing measured VRAM/cursor
  bounds and refuse 3D when the remaining space cannot fit its existing need.
  Never release or move a lost claim to make a mode fit.

The reservation may reduce 3D eligibility on a small-VRAM card with a large
listed mode; that is an explicit tradeoff for keeping supported display mode
transitions available. It changes the heap's placement, not measured VRAM or
the existing attachment requirements. A malformed/truncated mode inventory
also refuses the heap instead of guessing a smaller scanout reservation.

These are ownership/persistence changes inferred from those sources and the
repository's DM8 and registry contracts, rather than vendor reset procedures.

Follow-up verification: the six actual charged-owner regressions and the
production marker-worker/registry regression pass under UBSan. The latter
uses paths/masks extracted from all six production descriptors: 36 scenarios,
plus a repeated healthy stop/start for each family, preserve the 3D marker and
quarantined heap while exercising cold/2D guards, unsafe stops, in-place
recovery, larger framebuffer claims and storage errors. Sparse/malformed masks
and keyed 2D aliases are covered too. The real Radeon owner reserves 800x600
before charging a loss while qualifying 640x480. 3dfx's post-recovery stat,
short-write, commit and close failures safely reject activation.

All six family lifecycle suites' available checks, all six production 3D-owner
suites, the shared display/presenter suites, render3d (25 tests) and desktop
(37 tests, three existing skips) pass. The final display-model rerun passes
14 tests, including 22 descriptors/39 declared paths and mask validation.
SiS's default pixel test, desktop self-test frames, the full kernel-host run
(at COM), and optional ASan owner/worker checks fail at LeakSanitizer's sandbox
ptrace restriction. H57 `--deice` fails before CPU tests: both fork builds stop
at `wmake` with `Bad system call`. These remain blocked checks, with no
sanitizer suppression. Exact commands/results and remaining lead validation
are in `build/codex/fx-accellost3-report.md` in the follow-up worktree.

The P1 regression additionally combines the production owners, render3d close,
fbdev mode-change/marker worker, attempt persistence and registry. Seventeen
fresh healthy scenarios cover mode changes and fullscreen returns in all six
families, with no recovery grant, and all five 3dfx CLEAR storage cuts. It checks
native fill dispatch/pixels and cursor SET/MOVE/SHOW (UniChrome retains its
existing software-pointer policy), a preserved unowned cold marker, and charged
3dfx evidence that the retirement hook must not clear. Qualification and GPU
hooks are modelled in this combined fixture; UniChrome's already attached state
is seeded. Independently, the 3dfx register fixture fully qualifies Voodoo3 and
VSA-100 before attaching and forcing a healthy stop without closing first.
The SiS register fixture now also stops its attached service directly.

- Stop proves idle and hides the sprite under the presenter before asking the
  3D owner to retire. A lost owner retains its service and quarantined scratch
  claims, including a charged loss; it never closes a quarantined service as a
  prerequisite for a safe 2D stop. Its old generation cannot be reattached.
- An unproven stop preserves the original errno, rejecting CPU/firmware drawing
  beside an unproven writer. Cursor disable is attempted independently of idle;
  a disabled sprite is not treated as completion. The desktop hide request can
  also resolve a hide after native capabilities have disappeared.
- Only a quarantine attributed to the shared 3D owner can recover, after a
  successful stop/release, at most twice per boot (the Savage policy). Marker,
  mapping, lease, 2D engine and cursor failures stay blocked. Recovery clears
  only this quarantine and reruns the normal marker/start/native pixel probe.
  Retained 3D claims and markers are never released or cleared by 2D recovery.
  UniChrome also attributes a failed 3D heap return as `render3d_release`;
  that explicit owner charge follows the same bounded recovery rule.
- SiS must retain its 2D access leases for this stop rather than irreversibly
  quarantining them in its record hook; the 3D scratch claims remain quarantined.
  A failed proof retains the 2D guard and mappings.
- 3dfx's old 3D generation must not reject a later stop of the restored desktop:
  the lost-device branch precedes that generation check. Non-lost stale owners
  still refuse. The owner regression repeats the stop after the 2D generation
  changes; the retained 3D context and claims stay with their old generation.
- Rage128 is outside the class: its backend has no qualification and uses
  `leave` as `quarantine`, with no corresponding charged lost-owner stop.

## Restore audit and acceptance limits

The six production engines have no `accel_ops.offscreen` implementation, before
or after this change. Their baseline `vram_rows` is therefore zero: fbdev's
`offscreen_end` refuses a missing hook. The restore re-enables their existing
native drawing and cursor capabilities; it cannot establish a new offscreen
lease or new cursor implementation. UniChrome's existing contract also refuses
native cursor support. These limits require the lead's acceptance interpretation
of the directive's `vram_rows` / `pointer=hw` wording if nonzero rows and a native
UniChrome pointer are required; those would need separately specified ports.

| Family | Restored baseline caps | Pointer after desktop shape/position/show | Offscreen rows |
| --- | --- | --- | --- |
| Radeon, Matrox, SiS, 3dfx, VMware | 3 (native drawing and cursor) | Hardware, with enable/readback checked in the model | 0 (no existing hook) |
| UniChrome | 1 (native drawing) | Software, existing cursor refusal preserved | 0 (no existing hook) |

The lifecycle tests stop a charged engine, release its access, call the recovery
hooks used by `fbdev_change_end`, and run the production marker/start/native
pixel self-test again on the same boot with a fresh desktop generation. Separate tests compile the actual six
3D owners with a charged, retained service: unsafe EIO, idle stop zero, no close,
no claim release and admission closed. This splits the two hardware boundaries
without presenting a fake owner as evidence of the production owner policy.

## Verification

All six actual-owner regressions and the family lifecycle/target checks passed
under the available UBSan configuration, including a separate SiS register-model
replay (562,553 checks). The shared display suites passed, as did all 25 render3d
tests and the broader desktop suite (37 tests, three skips). UniChrome's safe
restore covers both `render3d_fault` and `render3d_release`.

Default/optional ASan runs that require LeakSanitizer remain blocked by the
sandbox's ptrace restriction: the SiS display suite, the six-owner ASan matrix,
desktop self-test frames, UniChrome H1 and the full kernel script (which stopped
in COM before its later groups). H57 `--deice` was attempted: both pinned fork
builds stop at `wmake` with `Bad system call`, before any H57 CPU test runs.
These are failed commands, not passing qualification evidence; sanitizer policies
were preserved.

Exact commands, results and remaining integration work are recorded in
`build/codex/fx-accellost3-report.md` in the follow-up worktree.
