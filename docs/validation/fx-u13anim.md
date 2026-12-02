# Animation pacing and bounded preparation (fx-u13anim)

Research date: 2026-12-02. The directive is `docs/directives/fx-u13anim.md`.
Host results and the per-check attribution are in `build/codex/u13anim-report.md`.

Primary sources read before implementation:

- Microsoft, [DrawAnimatedRects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects):
  USER animates the caption between two rectangles. This is not a specification
  for scaling an application's live content, or for waiting for its paint loop.
- Microsoft, [ANIMATIONINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-animationinfo):
  the animation preference controls minimise/restore effects.
- Microsoft, [AnimateWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-animatewindow):
  the duration describes playback (typically 200 ms); content comes through
  WM_PRINT/WM_PRINTCLIENT. Current Learn pages list Windows 2000 as their support
  floor; they do not prove the internal implementation of Windows 98 SE.
- Windows 98 Resource Kit, chapter 28, `wrkc28_4.htm`, “Process Scheduling and
  Multitasking”, supplied read-only extraction: preemptive Win32 threads permit
  background work without blocking other shell windows. Chapter 28,
  `wrkc28_8.htm`, “Core System Components” / graphics discussion:
  CPU-intensive GDI operations and optimised DIB drawing are separate from
  USER's small window-management operations. Chapter 26, `wrkc26_2.htm`,
  “Understanding System Performance”: locate and measure the limiting resource.
  The local licensed text is not copied into this repository.

CiukiOS keeps its own image motion, duration, palette, and identity, as required
by `docs/design/ciukios-design-language.md`. Windows 98 supplies the behavioural
reference, not evidence for a 60 Hz live-image zoom on this adapter.

Repository findings and implementation decisions:

1. `client.c animation_start_held` used the loop's old `now_ns` as the playback
   origin even after taking the image and preparing its hold. The reported
   preparation cost therefore consumed the animation duration. Playback must
   start after preparation; click-to-first-frame still includes preparation.
2. `compositor.c hold_stage` used a predicted pixel budget without checking
   elapsed time between scene/upload operations. A rate prediction is not a
   bound on a cold cache or a kernel wait. Compose/upload small bands and check
   the elapsed staging allowance between bands. Preserve pending damage and
   the exact eventual scene; do not lower any acceptance threshold.
3. Keep frame deadlines on their absolute phase. Millisecond waits and loop
   service work belong in the host replay, alongside the existing Pentium III-M
   / SuperSavage counted-work model. Report processing cost and cadence
   separately: a quick render does not prove that the display got every frame.
4. Kernel waits identified in `fx-kstall.md` and the S3 2D driver's waits are
   external dependencies. A user-space budget check cannot preempt a single
   blocking driver request. The Savage lane owns those changes.
5. A capped opening image used to upload all its off-screen cache rows before
   the first motion frame. Queue these transfers, service them in small bands
   using the staging allowance, and keep each row unclean until composition
   and transfer both finish. An interrupted motion still commits the exact
   scene. The image is already captured; this requires no application paint
   or disk I/O in an animation frame.
6. LOGON_UI froze its TSC calibration four seconds after starting. Share the
   desktop's bounded, continuously calibrated clock instead. The upstream
   [Linux timekeeping documentation](https://docs.kernel.org/timers/timekeeping.html)
   distinguishes clock sources from clock events and documents problems with
   frequency-dependent counters/delays. The existing precise-clock test drives
   the Pentium III-M frequency change and counter-reset cases. This repairs a
   measurement/timebase defect; it does not explain away the recorded 20 ms
   logon interval or relax its gate.
   Its native loop now schedules the next dissolve against the first
   presented frame's phase, reserving the measured render cost before that
   deadline. The session-start host replay uses the actual `pause_ms` function
   and millisecond sleep rather than an idealised fixed frame advance.
7. The driver's existing 300 ms post-check repaint grace was outside the
   check's log slice. Move its end marker after that grace so normal closing
   animations are attributed to the originating check. Preserve the existing
   timing figures and total delay. This repairs observed coverage (Task
   Manager's close immediately followed its end marker); a motion longer than
   the grace still needs a completion-aware measurement in a later interface.
8. The maximised RGB565 replay exposed a 16.94 ms exact final 3D open and a
   17.12 ms CPU fade handoff. The final exact copy may use the existing queued
   presenter, but its hold cannot commit or retain its textures until the next
   frame's fence proves completion. Reserve the capped CPU image margin when
   choosing the close's first fade frame too. Microsoft [glFlush](https://learn.microsoft.com/en-us/windows/win32/opengl/glflush)
   and [glFinish](https://learn.microsoft.com/en-us/windows/win32/opengl/glfinish)
   distinguish submission from completed effects; queue admission alone is
   never proof that the final pixels are ready.

No public ABI or SDK changes, new panic paths, acceptance threshold changes,
or driver-owned changes are required by these decisions.
