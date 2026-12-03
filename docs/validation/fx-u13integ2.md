# fx-u13integ2 host integration

Primary sources checked against the integrated implementation:

- Microsoft [DrawAnimatedRects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects)
  describes caption motion between rectangles; [ANIMATIONINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-animationinfo)
  controls minimize/restore effects. Neither specifies Ciuki's preparation
  phase. Preserve fx-u13anim's preparation-before-playback contract and sample
  playback through ordinary heartbeat/redraw turns in the host fixtures.
- Microsoft [list-view controls](https://learn.microsoft.com/en-us/windows/win32/controls/list-view-controls-overview)
  describes report columns and scrolling. The seven queue columns introduced
  by fx-u13uismall exceed the native printer window's viewport. Enable the
  toolkit's existing horizontal column scrolling, preserve every column and
  its width, and verify that the rightmost Port column can be reached.
- Microsoft [JOB_INFO_2](https://learn.microsoft.com/en-us/windows/win32/printdocs/job-info-2)
  documents the job owner, document, size, pages and submission time. Keep
  fx-u13uismall's queue fields and local presentation of persisted UTC.
- The licensed read-only Windows 98 Resource Kit extraction, chapter 11
  `wrkc11_1.htm`, “Managing Printer Queues,” describes inspecting and managing
  queued jobs. Chapter 28 `wrkc28_4.htm`, “Process Scheduling and Multitasking,”
  describes preemptive Win32 threads and background processing. These support
  responsive queue and shell behavior; they do not establish exact pixel
  geometry, Ciuki's image animation, or a particular refresh rate. Current
  Microsoft API pages list modern support floors and are not Windows 98 SE
  execution evidence. No licensed text is reproduced.
- Upstream Linux [timekeeping documentation](https://docs.kernel.org/timers/timekeeping.html)
  separates the time line supplied by a clock source from clock events that
  schedule work on it. The existing replay's virtual pacing and measured host
  work remain separate; the repair supplies missing service/heartbeat events,
  without claiming a guest refresh-rate or hardware latency qualification.

The host-only link repairs restore dependencies added by fx-u13deskprops and
fx-u13stockapps round 2. Presentation leases remain tested with production
client.c; isolated toolkit fixtures link exactly one assertive presentation
stub. No public ABI/SDK change, vendor import or new panic path is required.

Later lead-run findings also expose test-only interface drift: the credentials
extractor must include the literal shared fd-close helper, and its poll wake
callback must accept fx-pollherd round 2's interrupt-context argument. The DOS
storage teardown fixture has no input; its fx-stuckfire telemetry seams assert
empty keyboard queues and no held mouse buttons. The persistent-save runner
preserves caller sanitizer options while enforcing `halt_on_error=1`; its
default leak-detection policy is unchanged.

Further host-suite integration repairs keep the framebuffer fixture's existing
external-preemption seam when the embedding console or 3dfx owner already
supplies it. The owner's aborting qualification seam remains in force. The
area-printing fixture now expects the exact `CP_PRESENT|CP_PAPER_KNOWN` word
for its three explicit complete-config records, with unused records still zero
(fx-u13uismall's paper-provenance contract).

The final lead-run scan also requires the common fd-close helper's new name
in the kernel latency extractor and the composed-lease conditions in the
frame/quiet-client source check. Their semantic gates and latency limits stay
intact. The i686 Mesa assembly replay links the same real presenter fixture
as the native WGL recipe, with unrelated capture seams that abort if called.
Its complete i686 link and six unique presenter exports are verified. The
standard i386 executable checks are blocked by SIGSYS in the sandbox and need
the exact lead rerun recorded in the report.

The native-layout inventory adds 19 explicitly reviewed `reference`/`SYSTEM`
fingerprints for desktop type/API names and renderer comments, removing three
obsolete hits. These lines perform no installed-path operation. The strict
classifier and all existing move/view/retain decisions remain unchanged.

Exact commands, results, reviewed recordings and outside-sandbox reruns are
recorded in `build/codex/u13integ2-report.md`.
