# VX900 H6 source and qualification record

Research started 2026-12-21 (local date checked with `date -Iseconds`).
Directive: `docs/directives/fx-chromeh6.md`; base `0de80b746`.

## Primary sources and implementation boundary

The recorded candidate is [rxrbln/via-chrome9,
f27a5925a27d3420b7ffac73e6ec3d6c28ba1543](https://github.com/rxrbln/via-chrome9/tree/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543).
The GitHub connector retrieved its immutable recursive tree, README,
kernel Makefile, driver/engine headers and Mesa build description before
implementation. The web reader could not open the same endpoints.

* The [README](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/README.md)
  identifies PCI **1106:7122**, Linux **7.2**, Mesa **26.2.2**, a separate
  GEM/GART/fence UAPI and an asynchronous command ring. It records failing
  shader-NIR and mipmap tests; importing its sources cannot turn those into
  passing qualification.
* The [kernel Makefile](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/linux/drivers/gpu/drm/chrome9/Makefile)
  selects twelve complete units, including KMS, HDMI, GEM, engine, CBU,
  fragment/vertex programs, program cache, queries and snoop support.
* The [Gallium meson.build](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/mesa/src/gallium/drivers/chrome9/meson.build)
  selects sixteen unconditional driver units and the llvmpipe-dependent
  software fallback. Its matching build patches modify shared Mesa code.
* The [device header](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/linux/drivers/gpu/drm/chrome9/chrome9_drv.h)
  owns GEM objects, sequencer serialization, VRAM and KMS state; this is
  not the Linux 6.1 VIA DRI1 master contract.

Decision: retain a complete, immutable source inventory for this candidate,
including both matching UAPI copies, whole kernel/Gallium directories and
all supplied Linux/Mesa integration patches. Keep its actual PCI identity.
Do not splice its commands into `via_dri1.c` or call H2 execution H6 evidence.
The existing shared Linux service layer is 6.1.100 and the Gallium core is
21.3.9; compile and dependency checks must establish the actual differences.
Source import alone grants no runtime admission or hardware ledger change.

The owner's read-only Windows 98 Resource Kit `wrkc24_3.htm:202–212` and
`wrkc26_5.htm:12–27` were read. They describe DIB drawing, generic display
fallback and independent acceleration compatibility settings. They provide
no VX900 command-ring, fence or IRQ algorithm; no private text is copied.

## Source import and compiler qualification

`third_party/via-chrome9-f27a5925/` retains 89 original files (3,231,243
bytes): the entire kernel, Gallium and supplied integration-patch source
trees plus README. Each file matches the immutable tree's Git blob and
byte size; `UPSTREAM.json` and `SHA256SUMS` record SHA-256 too. Both private
Chrome9 UAPI copies are identical. The upstream kernel Makefile's twelve
units and Gallium's seventeen units (including llvmpipe fallback) are all
present. No source was removed from either inventory.

`tests/host/test_chrome9.py` exercises these independent components:

| Component | Qualification |
| --- | --- |
| Source inventory | Every original file's size, Git blob and SHA-256; complete Makefile/Meson unit sets; identical kernel/client UAPI |
| Mesa shader code | Complete original shader-offline, scheduler and fragment-conversion test programs, ASan/UBSan |
| Kernel shader code | Complete original fragment and vertex selftests, allocation failure and balanced backing, ASan/UBSan |
| Matched compiler boundary | 256 actual Mesa semantic IR → original UAPI conversion → original kernel compiler cases across all 32 constant indices, four swizzles and both signs; every control/ALU word compared |
| Target objects | Both complete kernel shader units under canonical i686 flags; no FPU/SIMD, frames at most 4 KiB, explicit undefined-symbol seam |
| Private UAPI | Original client's eighteen size/offset assertions and two ioctl-size assertions, native client compilation/execution and i686 kernel compilation |
| Link namespace | `nm` checks strong definitions across the actual kernel/Mesa shader objects before linking; no duplicate is hidden by symbol localization |

The existing kmod runner registers these checks as
`k2-families-unichrome-chrome9-source`, included by its normal
`k2-families-unichrome*` selection. The group is explicitly a source/UAPI/
shader gate; it does not assert runtime admission.

The offline encoder carries native constant rows, whereas the kernel's
`chrome9_fragment_native_constant` maps logical c16–31 to rows 32–47.
The cross-library oracle checks this relocation separately instead of
assuming identical raw source IDs. This is test-oracle work, with no
change to either device encoder. The fixtures model engine configuration
inputs for shader compilation; they have no device, MMIO, ring or IRQ.

Only two API expressions change in a generated view of the **whole**
kernel `chrome9_fragment.c`: the one-object `kzalloc_obj` spelling becomes
the existing `kzalloc(sizeof(*program), GFP_KERNEL)`, and one `max` gains
an explicit unsigned comparison type for the older Linux service macro.
The [Linux 7.2 allocator definition](https://github.com/torvalds/linux/blob/v7.2/include/linux/slab.h#L1113-L1157)
and [6.1 zeroing definition](https://github.com/gregkh/linux/blob/v6.1.100/include/linux/slab.h#L675-L700)
were checked online first. All pristine files remain unchanged. The new
import's dated PATCHES/UPSTREAM section records every adaptation.

## Device qualification remains open

**This does not complete obligation 4 or admit VX900.**
`test_chrome9.py --probe` compiles every production kernel/Gallium unit
against the existing service/core APIs and returns failure for unresolved
dependencies. Exact commands and first diagnostics are retained in
`build/codex/chromeh6-dependencies.json`; the report records the final run.
Shader-only successes must not be substituted for a complete module link.

The separate module still needs the original GEM shmem, execution/reservation,
iosys-map, poll, VGA/aperture, cache/snoop, program-cache, KMS/HDMI and
client services connected to the existing owner. The new Gallium driver
still needs its matching Mesa core/NIR/draw/llvmpipe dependencies and the
native WGL/libdrm/presentation boundary. Complete upstream DDX paths must
share the same VRAM leases and stop/quarantine authority. No second master
or raw client hardware mapping is authorized by this source import.

In particular, `chrome9_pci_probe` identifies **7122**, and its unchanged
engine has distinct ring installation/stop, FE33 fence and IRQ setup/handler/
teardown paths. No CiukiOS register model yet executes that complete module
on the actual ID, verifies ring wraps/marker memory/interrupt acknowledgement,
or tests stale lease, DMA backing retention and quarantine through that path.
VX800/855 IDs 1122/5122 are not added to this VX900 source's PCI table.

Online rechecks of the [Linux 6.1 VIA PCI table](https://github.com/gregkh/linux/blob/v6.1.100/include/drm/drm_pciids.h#L771-L781)
and [drm-openchrome legacy table](https://github.com/rtd1250/drm-openchrome/blob/ac5e7e1ca4d4e000d8ab468816a26fc2f7480ae0/drivers/gpu/drm/via/via_drv.c#L160-L193)
confirm the recorded boundary: the former lacks H6 IDs and the latter maps
legacy command/ring/IRQ operations to `drm_invalid_op`. The
[DRM primary-owner contract](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
[aperture ownership](https://docs.kernel.org/6.1/gpu/drm-internals.html#managing-ownership-of-the-framebuffer-aperture)
and [X.Org lifecycle](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt)
were rechecked online. They require ownership/lifetime integration, not
identity relabeling or a second display owner. The lifecycle publication
describes 1.9.3; existing pinned 1.7.7 still controls native DDX signatures.

No public CiukiOS ABI/SDK header, canonical build recipe, hardware descriptor
or admission tier changes. No new panic path, successful missing service,
feature removal or accepted deferral is introduced. Parallel frontend,
rotation, recovery and live-context DOS lanes retain their scope.

All tests run sequentially under `nice -n 19 timeout 900`. The sandbox
invocations set `ASAN_OPTIONS=detect_leaks=0`, `CIUKI_SKIP_H1=1` and
`CIUKI_SKIP_I386=1` externally; scripts' default leak behavior is preserved.
Native-i386/H1 execution and default LeakSanitizer remain lead reruns,
separate from the outstanding implementation work. Exact commands/results,
the full remaining-work table and lead reruns are in
`build/codex/chromeh6-report.md`. No image, QEMU or physical-board evidence
is claimed.

## Recorded host results

The final independent component suite passed **five tests**, including the
256 compiler-boundary cases; the same five tests passed in the registered
kmod source group. VIA DRM, OpenChrome, Mesa UniChrome/WGL, UniChrome/3D,
shared Linux DRM, xddx/I2C/DDC/Render, window-present and the selected
render3d suites passed with the stated sandbox exclusions. ABI, API
generation/check, log-schema, hardware-ledger/hwreport and generated-view
checks passed.

The selected kmod run passed **17 of 18 groups**. Its unrelated NV04
production-module link group failed while refreshing the read-only shared
`linux-nouveau-3.3-ciuki` cache outside this worktree. The focused rerun's
escalation was rejected before execution with `approval request failed`;
no additional reason was supplied. The report retains the failure and
exact outside-sandbox rerun command; the kmod run is not reported green.

The final full-stack compile probe, with the current Mesa host-profile
defines and existing glibc/C11 compatibility header, compiles **6 of 29**
units and fails **23**. It includes the llvmpipe-dependent source. Concrete
API differences include the absent `pipe_blit_info.swizzle_enable` and
`pipe_screen.get_screen_fd`; other first diagnostics identify missing
kernel/format/generated-NIR headers and modern allocation APIs. These are
first diagnostics, not an exhaustive dependency audit or a sandbox waiver.
Whole-stack H6 implementation and positive actual-ID qualification remain
open.
