# Display review corrections (fx-cxrevdisp)

The directive `docs/directives/fx-cxrevdisp.md` addresses the four findings in
`build/codex/review-disp.md`. The implementation report and exact host commands
are in `build/codex/cxrevdisp-report.md`. These are host results, without image,
QEMU or hardware qualification.

## Sources and implementation decisions

- [Linux DRM completion and state lifetime](https://docs.kernel.org/gpu/drm-kms.html#atomic-state-lifetime)
  distinguishes hardware programming, displayed buffers and final cleanup. A
  completed earlier stage does not establish completion of later stages. In
  CiukiOS, the analogous decision is to retain an admission's generation until
  the display worker has refreshed the service and published its capabilities.
  This is an application of the completion principle, not an assertion that
  Linux implements CiukiOS's admission protocol.
- [Linux fbdev API](https://www.kernel.org/doc/html/v6.1/fb/api.html)
  reports device capabilities and mode-dependent pixel formats. The review's
  [Linux 2.6.27 cfbcopyarea source](https://github.com/torvalds/linux/blob/v2.6.27/drivers/video/cfbcopyarea.c)
  calls the driver's `fb_sync` before copying CPU pixels. CPU ownership is
  assessed against the actual `present_begin_cpu` proof and the `fx-gldemo2`
  diff, rather than assuming an idle engine from a capability record.
- [X.Org Savage manual](https://xorg.freedesktop.org/archive/X11R7.5/doc/man/man4/savage.4.html)
  documents hardware and software cursor paths. The vendored upstream
  `third_party/xf86-video-savage-2.3.9/upstream/src/savage_cursor.c`, functions
  `SavageShowCursor`, `SavageHideCursor`, and `SavageLoadCursorImage`, separates
  visibility register writes from image loading. Its
  [upstream source mirror](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/blob/master/src/savage_cursor.c)
  was also fetched and its separate show/hide register writes checked against
  the vendored source.
  A refused replacement is therefore no proof that an old cursor is hidden.
  Keep the desktop's possibly-visible state until HIDE or replacement succeeds;
  invalidate the loaded shape so a later show still loads the requested image.
- [Mesa EGL driver documentation](https://docs.mesa3d.org/egl.html#developers)
  describes driver dispatch, fallback initialization and resource lifetime.
  [Mesa GLX context binding source](https://github.com/chaotic-cx/mesa-mirror/blob/main/src/glx/glxcurrent.c)
  publishes the current context only after a successful driver bind.
  [Wine opengl32 context creation](https://raw.githubusercontent.com/wine-mirror/wine/master/dlls/opengl32/wgl.c)
  (`wglCreateContextAttribsARB`) publishes a handle only after successful driver
  creation and frees failed client allocations. Neither specifies CiukiOS errno
  retries. The local decision is to free the failed local hardware wrapper,
  preserve software rendering and allow a later probe after EBUSY/EAGAIN.
  A timeout in OPEN's preliminary, read-only QUERY is converted to EAGAIN;
  ETIMEDOUT from the wire OPEN itself remains terminal because the kernel may
  already have created a context. No ambiguous OPEN is replayed.
  A refusal after partial resource creation stays retryable only if closing
  that context succeeds; failed cleanup returns terminal EIO.

## Scope and regression coverage

1. `858d4a219` already changes `fbdev_present_to` to borrow the retained claim
   only under `present_begin_cpu`'s proof, skips synchronization only when
   borrowed and releases through `present_end_cpu`. Its
   `tests/host/proc/desktop_test.c::test_gldemo_present_wait` exercises
   `grant_present` through the real fbdev path, verifies pixels, retained
   ownership, no engine synchronization, bounded waiting and unrelated refusals.
   Its `fbdev_test.c` also covers scanout-safe borrowing. No duplicate test or
   implementation is added here; integration of that separate commit belongs
   to the lead.
2. The production desktop lease-pointer fixture now refuses both monochrome
   and ARGB replacements, then refuses an owed HIDE, then releases contention.
   Both cases retain visibility bookkeeping and eventually hide the old cursor.
3. The OpenGL backend fixture tests a successful capability query followed by
   OPEN EBUSY/EAGAIN, software output and successful later probing. EIO and an
   ambiguous OPEN timeout stay terminal. The copied-wire provider fixture
   injects EBUSY/EAGAIN/ETIMEDOUT specifically into OPEN's own QUERY and verifies
   the returned admission error and successful subsequent OPEN. RESOURCE
   contention also checks successful versus refused cleanup before retry.
4. The actual syscall/worker fixture queries after the owner clears pending
   admission but before refresh. It checks EBUSY, no output copy, no prepare,
   no worker dispatch and no allocation; refresh then publishes the qualified
   capabilities. A refused backend attachment (native refresh EBUSY) retains
   the transient answer for another refresh. It also checks definitive refusal
   and a new mode generation. Cached snapshot and verdict share one IRQ
   critical section; queued replies retain their transient error at job
   completion. Controlled refreshes after the cached snapshot and before a
   queued caller resumes verify that a newer publication cannot convert an
   older transient reply into a definitive zero-feature result.

No public ABI/SDK header, vendor source, panic path or memory ceiling changes.

## Host verification

The 39-test render3d suite and focused production lease-pointer regression
pass. All six i686 compilation checks pass with a 4096-byte frame limit,
including the shared provider's native and GDI personalities. Five focused
OpenGL UBSan checks, the DRM UBSan suite and all ten WGL UBSan suites also pass.
The supplemental precise-clock UBSan check passes.

The requested default suites were run with their existing sanitizer settings.
Default GL/DRM/WGL processes encounter LeakSanitizer's ptrace restriction in
this sandbox; leak detection was not disabled. The full desktop and v3 suites
also expose baseline link, generated-payload, parser-expectation and reference
image failures. Recompiling the look test with the unchanged HEAD compositor
reproduces both dialog-image mismatches. Exact commands, results and remaining
integration checks are recorded in the implementation report.
