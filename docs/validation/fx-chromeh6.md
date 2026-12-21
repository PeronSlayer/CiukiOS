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

## Part 2 — whole kernel module and actual-ID host qualification (2026-12-21)

Directive Part 2 (lead, 2026-12-21 09:55), base `7d547f2b2`. This part ports
the **whole** Chrome9 kernel module and qualifies its command ring, FE33
markers, interrupts, GART, ownership and quarantine on PCI **1106:7122** in
host tests. It does not port the Gallium driver, a DDX/presentation path or
the kernel owner wiring (see "Still open" below).

### Sources read for this part

- The pinned upstream's research notes, now imported (git blobs equal to
  the pinned tree):
  [chrome9-hd-hardware.md](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/docs/research/chrome9-hd-hardware.md),
  [cr-pause-stop-lifecycle.md](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/docs/research/cr-pause-stop-lifecycle.md),
  [monotonic-command-ring.md](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/docs/research/monotonic-command-ring.md),
  [fe33-persistent-ring-production.md](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/docs/research/fe33-persistent-ring-production.md),
  [chrome9-fence-irq-re.md](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/docs/research/chrome9-fence-irq-re.md),
  [chrome9-gart-flush-timeout.md](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/docs/research/chrome9-gart-flush-timeout.md).
- The H6 2D register layout: xf86-video-openchrome 0.6.0
  `src/via_regs.h` (`*_M1` registers, `VIA_GEC_BLT`, `VIA_GEC_FIXCOLOR_PAT`,
  `VIA_GEM_32bpp`) and `src/via_exa_h6.c` `viaExaCopy_H6` (pitch
  `dst >> 3 << 16 | src >> 3`), pinned in
  `third_party/xf86-video-openchrome-0.6.0/upstream/`.
- Linux [v6.1.100](https://github.com/gregkh/linux/tree/v6.1.100):
  `lib/vsprintf.c` (`address_val`, `hex_string`), `kernel/printk/printk.c`
  (`LOG_LINE_MAX`), `mm/vmalloc.c`, `mm/shmem.c`, `kernel/params.c` with
  `lib/kstrtox.c`, `kernel/up.c`, `kernel/kthread.c`,
  `drivers/gpu/drm/drm_ioctl.c` (`drm_copy_field`), `include/linux/dma-fence.h`,
  the GEM shmem/DMA helpers; Linux [v7.2](https://github.com/torvalds/linux/tree/v7.2):
  `include/drm/drm_fbdev_shmem.h`, `include/drm/clients/drm_client_setup.h`,
  `drivers/gpu/drm/drm_dumb_buffers.c`, `drivers/gpu/drm/drm_exec.c`.
  Every Linux file compiled beside the layer was checked blob-for-blob
  against the GitHub contents API at its tag
  (`third_party/linux-chrome9-support/UPSTREAM.json`).
- x86 `CLFLUSH` semantics (Intel SDM vol. 2A): a dirty line is written back
  and the line is invalidated in every cache level.

### Decisions

1. **Whole module, four patches.** The twelve units compile from the
   pristine import; four Linux 7.2 → 6.1.100 interface differences that the
   overlay cannot express are patches applied with `--fuzz=0` to copies
   (PATCHES.md "fx-chromeh6 part 2"). Everything else is overlay or glue,
   each item citing the Linux code it follows.
2. **Ownership.** BAR0/BAR1 register accesses, PCI configuration, legacy VGA
   ports and CLFLUSH all go through the display owner's accessors
   (`chrome9_port_io`); the lease is checked on every access, and a revoked
   lease takes the device out of service through
   `linuxdrm_quarantine_by_owner` before any register write reaches the
   device. PCI writes are limited to the registers the module programs.
3. **Retention.** Upstream keeps itself loaded (`__module_get`,
   `chrome9_take_quarantine_hold`) while its engine may still read memory.
   The port counts those references: destroy then answers `-EIO` and keeps
   the module, its ring and its pages, as `delete_module` refuses a module in
   use.
4. **Uniprocessor answers.** The kernel is uniprocessor: the snoop
   self-test's thread runs to its end on the creator's CPU (the order Linux
   gives it), `smp_call_function_single` runs at once, and
   `atomic64_cmpxchg` excludes the interrupt callback.
5. **Layer changes** (shared by all linuxdrm modules; regression suites
   rerun below): a shmem page cache for shmem-helper modules, page-aligned
   `vmalloc` (an 8-aligned run-staging buffer misaligned the engine's
   16-byte command headers), `%pa`/`%pad`/`%*ph` formatting, and 512-byte
   record lines (upstream's teardown counters were cut at 200 characters).
6. **`fixed_iga1` (native IGA1 KMS) and its fbdev client stay upstream's**
   code, compiled; `CONFIG_DRM_CLIENT_SETUP` and fbdev emulation are off as
   in a Linux build without them (CiukiOS has no fbdev/fbcon).
   `aperture_remove_conflicting_pci_devices` is the 6.1.100
   `include/linux/aperture.h` answer without `CONFIG_APERTURE_HELPERS`
   (0): no firmware framebuffer driver registers an aperture on CiukiOS,
   because the display owner lends the device, as for vmwgfx
   (`vmwaresvga/vmwgfx/glue.c`, `third_party/linux-vmwgfx-6.1.100/PATCHES.md`
   item 13). The exclusive IGA1 takeover upstream's comment asks for is the
   owner's lease, which the kernel owner wiring must take before it passes
   `fixed_iga1=1` (see "Still open"). The host tests exercise the `kms=1`
   scaffold, not `fixed_iga1` modesetting.

### The host qualification (`tests/host/test_chrome9_port.py`)

The harness (`tests/host/chrome9_port_test.c`) runs the combined module
object on the shared layer against an **independent VX900 model**
(`tests/host/chrome9_vx900_model.h`), written from the research notes and
the openchrome register definitions above, not from the driver's code
paths. The model executes the command reader (PID00 PAUSE, PID10 STOP, A68
trigger, END return, the 0x220-byte read-ahead captured at PAUSE and
compared on resume), decodes H0/H2/H3/FE33/FE43 headers and padding, writes
FE33 IDs to their bus addresses and raises the CR interrupt, keeps the GART
(TLB filled only by an SR6F flush, PTE validation against platform memory),
runs the H6 2D BitBLT/fill, and models **write-back CPU caches for
non-snooped GART pages** (memory behind each plain PTE, CLFLUSH write-back
and invalidation per 64-byte line). Any protocol violation fails the
scenario. Nineteen scenarios, each in its own process:

| Scenario | What it proves on 1106:7122 |
| --- | --- |
| params | `kernel/params.c` semantics through the seam; all 103 module parameters named |
| disabled | `enable=0` probe refuses, nothing written |
| scaffold | probe, VRAM sizing (D0F3), VGA SEQ through the owner, GEM through the layer file; no engine → `-EIO` |
| engine | GART at VRAM end, prime to PID00 PAUSE, IRQ gate; 3 draws: FE33 IDs 1..3 in their slots, 3 CR interrupts acknowledged, `n|n<<16` cookies, fence WAIT, GEM_BUSY; PID10 STOP and full restore; every plain page the GPU read was flushed first (0 stale reads) |
| wrap | 160 draws on a 16-page ring: 4 wraps through PID10 STOP + A68, read-ahead windows unchanged, no END return |
| async / polled | 12 fragment-program jobs through the asynchronous queue, retired on the CR interrupt / by the layer's polled handler |
| foreign | a shared line raised by another device: after 64 foreign interrupts the handler gives the gate back and the queue retires by polling (`%*ph` register dump) |
| dp | 0x1280 internal DP status acknowledged, submission unaffected |
| hang | FE33 never written: `-ETIMEDOUT`, job quarantined, engine wedged, later submissions `-EIO`, timeout segment readable, unload retained with 13 DMA runs |
| prime-hang | the prime PAUSE never reached: wedged at probe, retained for reboot |
| lease | revocation mid-submission: no register access reaches the device, the layer refuses the next entry (`-EIO`), unload retains |
| flush-retry / flush-traffic / flush-stuck | SR6F dropped once (re-request), completing only with reader traffic (cookie kick), never completing (bind and restore time out, retained) |
| quiesce | `engine_quiesce` refuses an open device, then stops and restores the engine and drops the module hold |
| snoop | the gated snoop ladder through 1006 COPY_RECT 2D jobs: the plain PTE shows stale lines (detector works), bit 25 is coherent, T5 soak, verdict COHERENT |
| noflush | negative control: with the owner's CLFLUSH dropped, the reader fetches stale ring words and the job times out |
| kms | `kms=1` scaffold through the layer's mode ioctls: GETRESOURCES (1 CRTC, 1 DVI-I connector with its SR31 DDC adapter, 1 encoder, 2048×2048), GETCONNECTOR with `count_modes 0` runs the master's probe (6.1.100 `drm_mode_getconnector` → `fill_modes` → `chrome9_connector_detect`): disconnected, no modes; unload restores |

Every scenario also checks that the layer's allocations and the platform's
DMA runs return to their baseline (or are retained exactly when upstream
retains them), with ASan+UBSan+LeakSanitizer, UBSan alone and a 32-bit
host build. The default run also compiles the layer (88 units) and the
module (19 units) with the `scripts/build_kernel.py` i686 kernel flags and
checks the combined object through the production stage
(`scripts/build_kernel.py` `stage_chrome9`, see "Build graph" below): only
the eight `chrome9_port_*` symbols are exported, the imports are layer
names, the seam and kernel libc, no static object reaches the 16 KiB
boot-statics limit, and no FPU/SIMD instruction occurs.

### Build graph

`tests/host/test_display_driver_model.py` requires every `.c` under
`src/kernel/drivers/video` to be a unit of the production build graph. The
module is therefore staged like the NV30 and i915 modules:
`build_family_objects` calls `stage_chrome9` on every canonical build
(compiled with the kernel CFLAGS against the shared layer library; exports
`chrome9_port_*` only; text/data/bss 379876/196/2203 bytes), and
`CHROME9_LINK` (False) decides whether UNICHROM.CKM's `prebuilt` list
carries it. The switch stays off while no kernel owner calls
`chrome9_port_create`: linked now, the object would have no caller.
`tests/host/test_chrome9_port.py` is registered in
`scripts/test/host_kernel_tests.sh` (default run and `host_h1 ... --m32`).

### Still open (no code exists for these yet)

- **Kernel owner wiring:** no kernel-side owner yet detects 1106:7122,
  leases the device to this port, and supplies the accessors, the DMA
  platform and CLFLUSH. `scripts/build_kernel.py` `stage_chrome9` compiles,
  combines and dry-runs the module object in every canonical build, but
  `CHROME9_LINK` stays `False` (UNICHROM.CKM does not carry it) until that
  owner exists to call it. Without these the module does not run in an
  image.
- **Gallium driver** (`mesa/src/gallium/drivers/chrome9`, Mesa 26.2.2 with
  llvmpipe/LLVM) on the 21.3.9 Gallium core: the Part 1 probe compiles 6 of
  29 units. No port exists.
- **Presentation/DDX:** upstream ships no DDX (X uses modesetting/DRI).
  CiukiOS needs a presentation path for the module's KMS (`fixed_iga1`,
  HDMI) under the same leases. The host model has no CRTC/PLL/HDMI model,
  so `fixed_iga1` modesetting, the cursor and HDMI are not exercised (the
  `kms=1` scaffold is).
- **Snoop self-test as hardware evidence:** the verdict comes from the
  model's cache, not from the board.

### Verification (host only; no QEMU, no image build)

Every command ran alone under `nice -n 19 chrt --idle 0 ionice -c3 timeout
900`, with the default LeakSanitizer and the native-i386/H1 paths
(`env -u ASAN_OPTIONS -u CIUKI_SKIP_H1 -u CIUKI_SKIP_I386
CIUKI_DISPLAY_ASAN=1`); logs in `build/codex/` (not tracked).

| Gate | Result |
| --- | --- |
| `tests/host/test_chrome9_port.py` (ASan+UBSan+LSan; `--ubsan`; `--m32`) | PASS, 19 scenarios each; default run also stages the module through `stage_chrome9` |
| `tests/host/test_chrome9.py` (Part 1 source/UAPI/shader suite) | PASS after the inventory count learned the research notes |
| `scripts/test/host_kmod_tests.sh` with the Part 1 group list (NV04 `k2-unbind-links` included) | PASS, 18 groups, 0 failed |
| Shared-layer regressions: via_drm, openchrome_ddx, mesa_unichrome(_wgl), unichrome(3d), linuxdrm_kernel, linuxdrm (+ `--personality-only`), drm_render, xddx(_i2c/_ddc/_render), gpuhist window, render3d, abi, hwledger, hwreport | PASS |
| Other layer modules: vmwgfx_port (+ `--m32`), i915_port `--mesa`, i915_owner, nv30_port, radeon_kms, gallium_svga_e2e, gallium_i915_e2e, vmwaresvga, nv2d | PASS |
| Build graph: display_driver_model, kmod_build, gpu_admission, source_closure; via_drm and openchrome_ddx again after the stage | PASS |
