# Savage frame CPU and attempt recovery

## Integrated review correction (fx-u13savage)

Research checked on 2026-12-02 against the integrated owners: Linux
[DRM file release](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_file.c)
separates file destruction from last-close hardware restoration. Retain only
GPU cleanup metadata after a terminal close; an idle proof may later retire
it. The pinned Linux `savage_bci.c` fake-DMA stores remain ascending and
FIFO-credit bounded. X.Org 2.3.9 `ShadowWait` and `ShadowWaitQueue` poll the
shadow directly, so their callback needs the same scheduling budget as MMIO
and bulk PIO. Preserve presenter serialization while scheduling, following
[Linux delay guidance](https://docs.kernel.org/timers/delay_sleep_functions.html).
The owner's Resource Kit `wrkc28_4.htm` describes preemptive Win32 scheduling;
`wrkc26_5.htm` describes graphics compatibility settings. Neither specifies
CiukiOS's explicit checkpoint implementation. Classified disk lockup/stall
events count even without a TCO breadcrumb; explicit terminal containment
records also veto an unrelated-reset retry.

Second-review lifecycle correction (2026-12-02): a successful post-fault 2D
recovery epoch and fresh idle/cleanup proof retire the failed service without
lifting its quarantine. The transport replaces that service in the same mode
generation, and the ordinary background probe qualifies the new device.
The periodic worker replaces it and publishes caps without depending on a new
OPEN; same-generation handle/fence seeds survive allocation and initialization
failures. Explicit module unbind cancels that background retry.
Terminal AGP cleanup is retried by the owner's record hook even when close
comes after recovery. Its failure cannot prevent independently idle-proven
VRAM ranges from retiring; unresolved VRAM errors refuse stop. Fault markers
remain retained. UC guard reads, including close and requalification scans,
use the shared scheduling budget without releasing presenter ownership.

Lead scope decision: capture the private retail stream on the trial machine
after this package, using the opt-in `ciuki-update display3d capture=<frames>`
switch. The same-chip Linux/Mesa comparison is deferred to that measurement.
Synthetic replay measures verifier/FIFO CPU only and establishes no 30 fps
floor. Retail assets and traces stay private and are never committed.

Active directive: [fx-u13savage](../directives/fx-u13savage.md); historical fx-q3fps research and policy are retained below.

Research before implementation:

- [Linux Savage BCI](https://kernel.googlesource.com/pub/scm/linux/kernel/git/will/linux/+/fdb9c3cd5124c9a6e4c824ed2bca5b4602e84a1a/drivers/gpu/drm/savage/savage_bci.c)
  and the pinned `third_party/linux-savage-drm/savage_bci.c` implement
  threshold-based shadow waits, FIFO credit and fake-DMA PIO emission.
  CiukiOS already retains credit between words. Preserve its bounds and
  whole-stream verification; batch only the writes within proven credit.
- [X.Org Savage](https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/blob/xf86-video-savage-2.3.9/src/savage_driver.c),
  pinned lines 1598–1602, disables **both** DMA paths on SuperSavage.
  [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
  pinned `savage_xmesa.c:506`, also refuses SuperSavage vertex DMA.
  Keep fake DMA on 5333:8c2e. AGP textures and status-page bus mastering
  are separate from command DMA; `agp=0` does not forbid the status page.
- Microsoft's [Windows 98 Display.txt, KB Q188481](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/188/481.HTM)
  and the supplied Resource Kit `wrkc24_3.htm` (Changing Hardware
  Acceleration Settings), `wrkc26_5.htm` (Setting Graphics Compatibility
  Options) describe a user-selected acceleration level, Full by default,
  and incremental troubleshooting. They do not specify Savage recovery or
  justify permanently changing a user's setting after an unexplained reset.
  Automatic retry below is CiukiOS policy required by this directive.

An attempt is evidence of use, not proof of a fault. For display keys,
consult the previous-boot classifier and black-box fault/close records.
A reset during an established desktop/3D session without display fault
evidence re-arms unfinished markers. A watchdog/GPU hang, display-worker
panic or refused GPU close keeps containment. Startup attempts without
usable session history retain the existing ASD protection. Storage errors,
read-only media and attempts still open in this boot never authorize retry.
Legacy BEGIN payloads may include `driver=` and `pci=` identity fields.
An annotated `status=` marker, unknown payload or unreadable marker does
not qualify as an unexplained reset. Existing startup ASD unrelated-panic
accounting remains intact. When re-arming a held session, clear its history
before its markers; a power cut must not strand a held record without a
marker that recovery can inspect.

Optional Savage fallbacks must leave `display3d.cfg` untouched. Keep their
attempt open during the fallback session and clear it only after the
existing healthy idle/close or stop proof. That clean session permits the
next activation to retry. Failed close retains resources and history.

Host CPU measurements must distinguish recorded application commands from
synthetic coverage. A replay benchmark can measure production verifier and
PIO dispatch CPU and deterministic bus operations; it cannot establish T23
frame rate. The hardware acceptance workload remains `timedemo 1; demo four`
on the retail 1.32c executable, followed by menu and match sessions, with
shadow status, per-second frames and CPU counters recorded.

## Replay format and limits

`nice -n 19 python3 -B tests/host/q3fps_bench.py --trace <capture> --loops 200`
replays captured command buffers through `mesa_drm_wire_control` and the
production FIFO owner. `--sanitize` enables ASan/UBSan; no option suppresses
leak checking. Without `--trace` the script explicitly labels its generated
3000-triangle fixture **synthetic**. A generated fixture is not retail Quake
III evidence. Captures belong with the lead's private evidence.

The little-endian `CQ3F0001` format contains:

1. Eight magic bytes, then the 16 uint32 fields of `mesa_drm_config` in
   declaration order, then a uint32 record count.
2. Each record has four uint32 fields: command, flags, byte count, frame-end
   (0 or 1), followed by that many bytes of the existing pointer-free
   `ciuki_drm_cmdbuf` wire representation. Only CMDBUF (command 1, flags 0)
   is admitted. Mark the final command buffer of each captured frame.
3. Bounds: at most 65536 records, 1 MiB per record and 64 MiB total payload.
   No input pointer is dereferenced. The production verifier checks every
   replay, including range, vertex and target validation.

Capture at the Savage wire encoder after serializing its command, vertex
and clip ranges, retaining the actual private layout. Include all state
needed to start a fresh verifier, and exclude event controls and waits,
uploads and presentation calls. This benchmark measures staging, verifier
and FIFO CPU per frame; it cannot measure application T&L, GPU raster time,
event waiting, lease presentation or desktop CPU. It models an immediately
draining MMIO sink, with separate register-status and shadow-status runs.

The comparison uses the former per-word `write32` dispatch and the new bulk
callback in the same production owner. The verifier is identical. A separate
35000-word check compares every actual store offset and value and verifies
FIFO credit: two MMIO observations or 35 shadow credit observations, never
one observation per word. Frame payload hashes, verification/copy counts
and status-read counts must match between modes. CPU timings have no pass
threshold because host load and instrumentation affect them.

The submission audit found that `direct_control` already executes in the
calling thread, snapshots command/vertex/clip ranges once and retains the
upstream verifier. Its ordinary path does not take a VFS namespace lock.
The `copy_up`, filesystem and clock symbols in a whole-game profile require
call-stack attribution before broader changes. The desktop already gates
composition and cosmetic wake deadlines under a lease, while input, IPC,
close and liveness work remain active. Preserve these proofs; benchmark
and trial evidence must precede further lock or scheduling changes.

The optional ASan owner fixture initially failed to link: its localized
framebuffer fixture and the owner fixture both had an instrumented `g_boot`
global. [LLVM's ELF global instrumentation](https://llvm.org/docs/doxygen/AddressSanitizer_8cpp_source.html)
groups globals and ODR indicators in COMDAT groups. Name the bridge's
boot/task/clock globals in its existing `owner_mode_` namespace at compilation, before
instrumentation, so linker localization cannot leave the two fixtures
sharing that group identity. Keep all sanitizer instrumentation enabled.
Once linked, ASan also found a stale seven-word lease tuple in
`render3d_cds_bridge.c`: the current `dd_lease` has eight words, and the
fixture copied its full size from the shorter array. Size that temporary
from the destination record and retain zero defaults for optional fields.

## One-shot stream acquisition

Run `ciuki-update display3d capture=N`, where N is 1 through 120 (0 cancels).
Like the other display3d settings this applies at the next boot. The first
successful non-desktop Savage Mesa OPEN consumes the request durably, then
records accepted command-buffer snapshots from that client. Choose the first
3D application deliberately; the recorder does not identify a retail title.
It counts accepted SWAP buffers as frame boundaries. INIT/events, texture
uploads and raster time are outside this verifier/FIFO replay format.

The complete stream is written to `C:\CiukiOS\Logs\SAVAGE.CQ3F` when N frames
have arrived. It uses CQ3F0001, the existing benchmark format, with the exact
64-byte private configuration and pointer-free CONTROL records. Both inline
and CONTROL_REF inputs use the verifier's staged bytes, never a later reread
of application memory. A rejected or partially failed control is not recorded.

Capture uses at most 8 MiB of transient NORMAL memory and 65,536 records.
Only initialized bytes are written; copies checkpoint every 16 KiB and page
retirement checkpoints every 16 pages. The kernel allocation skips an
unnecessary whole-buffer zero-fill. The recorder creates the requested
`C:\CiukiOS\Logs` directory through the ordinary VFS mkdir operation,
accepting existing parents. This directory is distinct from the system LOGS
folder (`C:\CiukiOS\System\Logs`).
Capacity exhaustion, failed allocation, early close or failed file I/O ends
the one-shot attempt with a diagnostic; an incomplete capture is not valid
performance evidence. A failed durable disarm refuses recording. The default
off path allocates no capture buffer and performs no capture settings I/O.
File output runs after the verifier has parked/returned presenter ownership,
under a bounded background VFS request. Capture perturbs CPU/frame timing, so
collect timedemo measurements separately with capture off.

Keep the retail trace private. Replay it with
`nice -n 19 python3 -B tests/host/q3fps_bench.py --trace "$CIUKI_Q3FPS_TRACE" --loops 200`
and the `--sanitize` form. Compare the same-chip Linux/Mesa result, control and
desktop CPU attribution, menu and match frame distribution separately. Those
trial measurements, including a sustained 30 fps claim, remain deferred by
the lead's explicit scope decision.
