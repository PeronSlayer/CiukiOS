# Savage frame CPU and attempt recovery

Directive: [fx-q3fps](../directives/fx-q3fps.md).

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
