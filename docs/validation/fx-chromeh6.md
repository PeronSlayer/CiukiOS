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

## Part 3 — kernel owner, CHROME9_LINK and the fixed_iga1 display (2026-12-21)

Lead decisions D2–D4 (directive Part 3): presentation follows upstream
(X.Org modesetting DDX on the module's KMS, hosted by xddx); the four
shared-layer changes and the always-on staged dry run are accepted;
`CHROME9_LINK` turns on with the kernel owner.

### Kernel owner for 1106:7122 (obligation 4a)

`src/kernel/drivers/video/unichrome/chrome9_owner.c` is the family's second
display provider in UNICHROM.CKM (`providers[1]`, PCI record
`1106:7122` class 3): eligibility (safe mode, a previous boot's attempt
marker, PCI identity of 00:01.0 and D0F3 `1106:3410`, BAR validity against
E820 RAM and the kernel image, BAR sizes, overlaps, the firmware scanout
inside BAR2, 32 bpp), the registry claims of BAR0/BAR1 (16 MiB register
windows), BAR2 and the VGA ranges with their generations (every accessor
checks the lease; a changed generation quarantines and refuses before any
register write), the accessors over the kernel's MMIO windows and port I/O,
the layer platform (DMA runs below the module's `dma_bits`, `CLFLUSH` in one
reviewed function, the PCI interrupt line), `linuxdrm_ciuki_owner`
registration and the render3d service, and the stop order: render3d close →
unregister → `chrome9_port_destroy` (busy → `-EBUSY`, kept; `-EIO` → retained
and quarantined) → window revocation → claim release with the registry's
idle proof → the firmware's display (the family's generic handback). The
`wt/chromerec` lane's handback entry points are the UniChrome DRI1 session's
(`uc_via_session_*`), which do not apply to 7122; no change is needed there.

Module parameters follow upstream's defaults except `enable=1` and
`engine=1`: `fe33_fence` stays off (upstream: "Not silicon-tested"), so jobs
retire on polled `DST_POS` cookies and no interrupt is requested;
`fence_irq` 1 is still honoured when `fe33_fence=1` is set.

Defects fixed: the module's `devm_ioremap` glue now registers a devres
release (`chrome9/glue.c`): with the kernel owner's on-demand BAR2 mapping
the 72 KiB engine tail leaked on every unbind. Two module-stage defects of
fx-chromefin part 7 that refused UNICHROM.CKM were fixed so the module's
imports resolve: `miBrokenData` (xserver library, never written, compared by
`REGION_NAR`) is on `LIBRARY_REVIEWED_DATA`, and `drm_client_desktop`
(called by `unichrome/mesa_owner.c`) carries `CKM_EXPORT` in `drm/drm.h`.

`CHROME9_LINK = True`: UNICHROM.CKM carries the module object and, since
the presentation below, the modesetting DDX object; its 634 imports resolve
against the generated export table (840 kernel exports: 300 xserver, 190
layer).

Host evidence: `tests/host/test_chrome9_owner.py` (13 scenarios: bind,
fe33, pool, dos, lease, fbgen, wbinvd, polled, hang, refusals, module,
noedid, refused; ASan+UBSan+LSan, `--ubsan`, `--m32`, and
`--module-stage`, which runs `scripts/build_kernel.py`'s library,
`stage_chrome9` and `build_modules` recipes for UNICHROM.CKM). The i686
owner object imports only `CKM_EXPORT` names, the five `chrome9_port_*`
entry points and nine `chrome9_ddx_*` entry points of the DDX object.

### Display host model (obligation 4c, first half)

`tests/host/chrome9_vx900_model.h` gained the display side, written from the
seven upstream display notes now imported at the pinned commit
(`docs/research/chrome9-kms-bringup.md`, `display-flip-vblank.md`,
`iga1-sf-register-sequence.md`, `direct-sf-scanout-review.md`,
`vx900-dvp1-dvi-kms.md`, `chrome9-hdmi-cursor.md`,
`chrome9-local-fb-placement.md`; git blobs equal to the GitHub contents API
at `f27a5925`), standard VGA (IBM VGA Technical Reference / FreeVGA: CR11
protection, attribute flip-flop and IS1, DAC indices) and the T2 SDE
openchrome `vx900-hdmi.patch` (rxrbln/t2sde blob `92fc941b`, the VT3410
VBIOS I2C engine at ROM 0xBA55) for the HDMI DDC master:

- IGA1 CRTC decode (standard fields plus CR33/CR35/CR36/CR45), CR11 bit 7
  and CR47 bit 4 protection, CR17 bit 7 reset, the PLL latched at the SR40
  bit 1 release (14.31818 MHz × SR44 / (SR46 << SR45[4:2])), the raster at
  that clock (0x200 bit 1 vertical blank, IS1 retrace), the start address
  in two-byte units with CR48[7:6] SL/SF, 0x214 as its MMIO alias with the
  0x204 bit 1 pending update, pitch, fetch count, depth;
- the scanout fetch through the GART and the cache model, the IGA1 LUT
  (IGA2's selected by SR1A bit 0), the DAC mask, CR79 bit 0 dropping the last
  line on DVP1;
- DVP1 signal predicate (pads, CR91, CR9B skew/source/polarity, CR36 DAC,
  palette access), the SR31 bit-banged bus with a 256-byte EDID EEPROM at
  0x50 (a bit-level I2C slave);
- the hardware icon (0x2E4–0x2FC, 0x120C), ARGB image from VRAM only (an SF
  base is a violation);
- the HDMI PHY (C280, C618, C640, C740 range/PLL/lock, C744 calibration,
  C748, C74C) with the "range changed while the PLL runs" rule, and the
  hardware DDC master clocked only by the PHY PLL.

A scenario without `c9m_display_boot` keeps the generator in reset and the
display registers inert, so the 19 earlier scenarios are unchanged.

New port scenarios (`iga1`, `cursor`, `hdmi`) drive upstream's
`fixed_iga1=1` KMS through the layer's mode ioctls the way the modesetting
DDX does, starting from the firmware's 1024x768 DVI picture:

- `iga1`: DVI-I + HDMI-A on one CRTC; EDID over SR31 (preferred 1280x1024
  from the sink, 1024x768 established); HDMI disconnected without a sink
  (the DDC master's PLL brought up and given back); 1280x1024@60 and
  1024x768@60 from SF dumb buffers: timing, PLL within 0.5 %, pitch, fetch,
  identity LUT, DVP1 path decoded equal, 38 480 picture samples equal through
  the GART; DIRTYFB damage shown; CRTC off holds the generator in reset;
  unload restores every SR/CR/AR/GR/LUT/Misc/icon register and the firmware
  picture.
- `cursor` (`cursor_sf=1`): images in two SL nodes above 16 MiB; CURSOR2
  upload texel-equal, MOVE, top-left clipping (origin), image switch to the
  other node with the icon off, hide; registers restored.
- `hdmi`: HDMI-A detected through the DDC master; 1280x720@60 (TMDS range 1)
  then 1024x768@60 (range 2): the PLL is stopped around each range change
  and calibrated, IGA1 TMDS source and polarity, picture equal; CRTC off
  turns the transmitter off.

Upstream behaviours the model shows (recorded, no patch): the connector
probe leaves SR31 bit 0 (the DDC bus enable) set before upstream's snapshot
at the first modeset, so the restore keeps it set; the HDMI route's SR65
(DVP1 drive strength 0x0f) is not in upstream's saved list and stays set
after unload.

### Presentation: xf86-video-modesetting 0.9.0 on the module's KMS (obligation 4c, second half)

Per D2 the whole xf86-video-modesetting 0.9.0 release is imported at
`third_party/xf86-video-modesetting-0.9.0/` (release tarball SHA-256
`90cf0855…d75c`, equal to the signed xorg-announce message; 14 files,
`SHA256SUMS`, `UPSTREAM.json`, `PATCHES.md`; no upstream byte changed) and
built by `src/kernel/drivers/video/unichrome/msddx/build.py` with libdrm
2.4.110's KMS wrappers on the kernel's one X server (xddx, xorg-server 1.7.7
ABI). The glue (`msddx/`):

- `drm_chrome9.c`: the DRM provider of the server's libdrm personality on
  the Chrome9 module's display file (`linuxdrm_open_display`). An open by bus
  ID follows libdrm 2.4.110 `drmOpenByBusid`: `SET_VERSION` 1.4 (1.1 on
  refusal, then without a domain), `GET_UNIQUE`, `drmMatchBusID`
  (xf86drm.c 677-718); a mismatch closes the file and fails with `-ENODEV`.
- `ms_port.c`: the port descriptor (`chrome9_ddx_*`: open, start, enter,
  leave, surface, sync, cursor, dispatch, fault, destroy). Start runs
  `PreInit`/`ScreenInit` of the release, then the initial root cursor load
  of 1.7.7's start (`InitRootWindow`, then `InitCoreDevices` →
  `EnableDevice` → `InitializeSprite` → `DisplayCursor` →
  `xf86CursorSetCursor`), so the hardware/software cursor decision
  (`drmmode_load_cursor_argb` falls back to `sw_cursor` when `MODE_CURSOR2`
  is refused) is taken at start as in X.
- `libc.c`: the platform names `driver.c` uses (the DRM node open/close and
  `asprintf`), local to the module.

The module's `drm_set_busid` answers `pci:0000:00:01.0` because the Chrome9
glue presents its function as the PCI core does (`pdev->dev.bus =
&pci_bus_type`) and the layer now compiles `drm_pci.c` (shared change below);
modesetting's `probe_hw_pci` compares that answer with the bound function.

Host qualification: `tests/host/test_chrome9_ddx.py` composes the release,
libdrm, xddx, the shared layer and the Chrome9 module against the VX900
display model; ASan+UBSan+LSan, `--ubsan` and `--m32` (32-bit host build with
64-bit `off_t`, as libdrm's `libdrm_macros.h` asserts), plus the DDX
object's i686 kernel compile, whose exports are exactly the 14
`chrome9_ddx_*` entry points:

- `dvi`: DVI-I with an EDID sink: PreInit by bus ID, `ScreenInit` lights
  the sink's preferred 1280x1024@60 (timing, PLL, pitch, fetch, LUT, DVP1
  decoded equal), the root is the DDX's dumb front (38 480 samples equal
  through the GART), one server turn; without a cursor plane (`cursor_sf=0`,
  the kernel owner's case) the release falls back to the software cursor at
  start; LeaveVT/EnterVT set the mode again on the same front; CloseScreen
  turns the CRTC off and closes the DRM file; the unload restores the
  firmware picture.
- `clone`: DVI-I and HDMI-A sinks on IGA1's one CRTC: X clones both
  encoders at the largest common mode, 1024x768@60; DVI and HDMI (TMDS
  range, PLL, polarity) signals valid, 23 712 front samples equal;
  CloseScreen turns both off.
- `cursor` (`cursor_sf=1`): the presenter's 32x32 two-colour cursor through
  xddx's core-cursor path to the release's ARGB cursor
  (`drmmode_load_cursor_argb`, `MODE_CURSOR2` into the SL icon node): 1024
  texels equal, moved, hidden; teardown restores the icon registers.

### Owner presentation

`chrome9_owner.c` binds the module with `kms=1 fixed_iga1=1` and presents
through the DDX: it opens it by the function's bus ID, sets the firmware's
mode on IGA1/DVI, copies the firmware picture into the DDX's dumb front and
lends that front to fbdev (`fbdev_accel_scanout`, physical address 0: the
front has no linear alias). The DDX's services refuse register, port and
mapping access (counted; a refusal loses the owner), delays and time come
from the kernel. The cursor is the software cursor: the module's local
pool, which its cursor plane needs, does not fit the kernel's 64 MiB vmap
region, so the module runs without it (upstream's "no local frame buffer
pool" path) and `op_capabilities` reports no hardware cursor. Stop order: render3d close → front copied back to the
firmware scanout and the view withdrawn → DDX destroyed → unregister →
module destroy → windows → claims → firmware display. A DDX that cannot
close is retained (`ddx_retained`, claims quarantined); a refused lend
closes the DDX and unbinds in the same order (`refused`). The owner refuses
modes other than 32 bpp 8:8:8 between 320x200 and 4096x4096
(`mode_unsupported`).

### Shared changes in this part

- Linux DRM layer (fifth change, for D3): `drivers/gpu/drm/drm_pci.c` added
  byte-identical (`drm-$(CONFIG_PCI)`, Makefile line 30); `dev_is_pci` is
  Linux's bus test instead of the constant `false`; `pci_bus_type` defined.
  Other modules leave `dev.bus` NULL and keep their previous `GET_UNIQUE`
  answer (`third_party/linux-drm-6.1.100/PATCHES.md`, `UPSTREAM.json`
  `chromeh6_pci_busid`).
- xddx: 1.7.7's probe order, `xf86ClaimFbSlot`, `xf86ConfigFbEntity`,
  `xf86FindOptionValue`, `drmGetBusid`/`drmFreeBusid` (bounded), `O_RDWR`,
  and the offered cursor record in `xf86_config->cursor`
  (`docs/design/xddx.md`, last section). The shared cursor fixture
  `tests/host/xddx_cursors_test.c` asserted the field stayed NULL; it now
  checks the copy, that a refused offer keeps it, and that fini and a
  head's detach clear it.
- Module build: UNICHROM.CKM's recipes are the family's and, with
  `CHROME9_LINK`, `msddx/build.py` (`tests/host/test_kmod_build.py`).

### Verification (Part 3; host only, no QEMU, no image build)

Every command ran alone under `nice -n 19 chrt --idle 0 ionice -c3 timeout
900`, with the default LeakSanitizer and the native-i386/H1 paths
(`env -u ASAN_OPTIONS -u CIUKI_SKIP_H1 -u CIUKI_SKIP_I386
CIUKI_DISPLAY_ASAN=1`); logs in `build/codex/chromeh6-p3-*.log` (not
tracked). Exact commands, exit codes and times are in the lane report.

| Gate | Result |
| --- | --- |
| `tests/host/test_chrome9_owner.py` (ASan+UBSan+LSan; `--ubsan`; `--m32`; `--module-stage`) | PASS, 13 scenarios each; module stage links UNICHROM.CKM (634 imports, all exported) |
| `tests/host/test_chrome9_ddx.py` (ASan+UBSan+LSan with the i686 DDX object; `--ubsan`; `--m32`) | PASS, 3 scenarios each; exports exactly the 14 `chrome9_ddx_*` |
| `tests/host/test_chrome9_port.py` (ASan+UBSan+LSan; `--ubsan`; `--m32`) | PASS, 22 scenarios each |
| `tests/host/test_chrome9.py` | PASS after the inventory counts the 13 research notes |
| `scripts/test/host_kmod_tests.sh` with the Part 1 group list | PASS, 18 groups, 0 failed |
| Layer (fifth change): linuxdrm_kernel, linuxdrm (+ `--personality-only`), drm_render, vmwgfx_port (+ `--m32`), i915_owner, i915_port `--mesa`, nv30_port, radeon_kms, nv2d, nouveau_port, gallium_svga, gallium_svga_e2e, gallium_i915_e2e, mesa_i915_wgl_kernel, vmwaresvga, mesa_lock, display_driver_names | PASS |
| xddx (shared server changes): xddx, xddx_i2c, xddx_ddc, xddx_render, xddx_pixman, edid, and every DDX suite (openchrome, nouveau, intel, riva, sis, mga, trident, r128, cirrus, s3virge, savage, vmware, i740, tdfx, mach64, radeon), savage_owner, sis315, tdfx, tdfx_mesa_platform, gpuhist_s3v_retained | PASS (radeon after the shared cursor fixture learned the offered cursor) |
| UniChrome family and build graph: unichrome, via_drm, mesa_unichrome(_wgl), unichrome3d, gpu_admission, gpuhist window, render3d (Part 1 list), display_driver_model, kmod_build, kmod_exports, kmod_unbind_links, source_closure, hwledger, hwreport, ABI section | PASS (via_drm and render3d after the fixes in the report) |
| Pre-existing failures, inputs unchanged from HEAD | vesa_ddx (`xddx/gen` headers), gpuhist historical DRI server link, glmodules_image (radeon family regex), image_payloads (firmware count): reported to the lead, not touched |

## Part 4 — the Gallium driver on 21.3.9, the on-demand SL pool and the server log (2026-12-21)

Lead decisions (directive Part 4): `fe33_fence` stays off; presenter writes
without X damage, the always-connected `fixed_iga1` connector and the
absence of a uevent source are accepted; shared changes 1 and 2 of Part 3
are accepted subject to the lane review; the SL pool is mapped on demand so
that `cursor_sf=1` works. Owner decision D1: the upstream Gallium driver is
back-ported onto the CiukiOS Gallium 21.3.9 core.

### Sources read for this part

- Upstream driver and module at the pin: `mesa/src/gallium/drivers/chrome9/`
  (`meson.build`, `chrome9_screen.c`, `chrome9_context.c`, `chrome9_draw.c`,
  `chrome9_resource.c`, `chrome9_tcl.c`, `chrome9_drm.c`,
  `chrome9_public.h`), `linux/drivers/gpu/drm/chrome9/` (`chrome9_gem.c`
  `chrome9_sl_init`, `chrome9_engine.c` 7954-7958 and 184-187,
  `chrome9_kms.c` 62-64, `chrome9_cbu.c`, `chrome9_drv.c` 2636), and
  `patches/mesa-*.patch`.
- Mesa 26.2.2 (tag `mesa-26.2.2`, archive
  `build/downloads/chromeh6-mesa/mesa-26.2.2.tar.xz`, read from the
  extracted copy and gitlab.freedesktop.org/mesa/mesa at the tag):
  `src/compiler/nir/nir.h` (1357-1368 `nir_op_is_vec`, 1553-1605
  `fp_math_ctrl`), `nir.c` `nir_def_init`, `nir_opt_loop.c`,
  `nir_opt_peephole_select.c`, `nir_lower_tex_shadow.c`,
  `nir_opt_shrink_vectors.c` 244-634, `src/util/hash_table.c` 862-881,
  `src/gallium/auxiliary/util/u_screen.c` 41-197,
  `src/gallium/include/pipe/p_defines.h` 642-861,
  `src/gallium/auxiliary/util/u_framebuffer.c` 93-139,
  `src/gallium/auxiliary/draw/draw_context.c` 429-443,
  `src/compiler/glsl/glsl_to_nir.cpp` 1899-1902 and 2152-2537; Mesa commit
  `000679b9` (MR 33146, the varying-slot shift removed in 25.0).
- Mesa 21.3.9 (`third_party/mesa-21.3.9`): `nir.h` 1246-1260, `nir.c`
  1018-1025 and 1608-1639, `nir_from_ssa.c` `dest_replace_ssa_with_reg`,
  `nir_opt_if.c` 219-226 and 1529-1549, `util/hash_table.c` 767-823,
  `st_nir_fixup_varying_slots`, `st_cb_clear.c`, `sp_texture.c` 290-342,
  `nir_opt_shrink_vectors.c`.
- Linux `include/linux/ratelimit_types.h` (`DEFAULT_RATELIMIT_INTERVAL`
  `5 * HZ`, `DEFAULT_RATELIMIT_BURST` 10) and `lib/ratelimit.c`
  `___ratelimit` ("callbacks suppressed").
- xf86-video-modesetting 0.9.0 (`third_party/xf86-video-modesetting-0.9.0`):
  `drmmode_display.c` 393-399 (a failed `drmModeSetCrtc` is returned as
  TRUE by `drmmode_set_mode_major`).
- C11 7.24.1p2 (null pointers to the string functions, even for zero
  lengths).

### The Gallium driver (obligation 3)

The sixteen units of upstream `libchrome9` (its `meson.build`) are
compiled into `ciukigl-chrome9.dll`, Gallium family `CG_FAMILY_CHROME9` 24
(`sdk/gallium/ciuki_gallium.h`, `GL_MODULE_FAMILY_CHROME9` in
`sdk/win32/opengl32/module.h`), glue `sdk/gallium/chrome9.c`.
`chrome9_swfb.c` is not compiled because upstream builds it only with
llvmpipe, which CiukiOS does not have. The driver is its own winsys
(`chrome9_drm.c` unchanged); `sdk/gallium/chrome9/chrome9_platform.h`
binds its `ioctl`/`mmap`/`munmap` on the DRM descriptor to the module's
libdrm personality, as for the other families. The renames and interface
restatements are in `sdk/gallium/chrome9/` (`mesa26.h`,
`chrome9_compat.c`/`.h`, `chrome9_pipe_caps.h`,
`chrome9_framebuffer26.h`, `chrome9_nir26.c`, `include/util/`). The three
26.2.2 NIR passes the driver calls are vendored pristine in
`third_party/mesa-26.2.2-nir/` and compiled under renamed entry points.
Every adapted hunk (driver, NIR passes, core patches `0002`–`0008`) is
listed in `third_party/via-chrome9-f27a5925/PATCHES.md` ("fx-chromeh6
part 4") and `third_party/mesa-21.3.9/PATCHES.md`.

Same-named interfaces with a different meaning in the two releases were
audited as one class. Six were found and are restated under the 26.2.2
meaning: `nir_op_is_vec` (mov), the varying-slot shift (core patch 0008),
`nir_def_init` (a 21.3.9 destination's `is_ssa` and write mask; ASan SEGV
before the fix), the `nir_opt_loop` initial-break peel order (exit phis
before header defs; reproduced by restoring the 26.2.2 order),
`_mesa_hash_table_u64_create` ownership (LeakSanitizer leak per compiled
shader before the fix), and the boolean argument of
`nir_opt_shrink_vectors` (`shrink_start` in 26.2.2, `shrink_image_store` in
21.3.9: mapped to `false`; the 21.3.9 pass is weaker but does not change
results).

Bridge and owner: the client opens the module's DRM device through the
WGL family's personality; the owner's `layout` (registered with
`linuxdrm_ciuki_register`, as `vmwgfx_owner.c` does) leases a 32-bit
colour buffer of at most 2048x2048 and the screen, with a Z16 depth buffer
for a 16- or 24-bit request (the driver's X8Z24/S8Z24 stay behind its
`CHROME9_EXPERIMENTAL_X8Z24` switch, `chrome9_resource.c` 366-380); the
driver's command streams go to the module's own DRM requests;
`CG_DRM_IOCTL_PRESENT` reaches `present_bo`, and a window present of a
held object reads it under the module's CPU access rule
(`chrome9_gem_cpu_access_object`, kernel patch 0005). The native render3d
contexts stay software (no heap extent), as for the other linuxdrm owners.

### The local (SL) pool on demand

Upstream maps the whole pool (BAR2 from 16 MiB to the occlusion page)
with one `ioremap_wc`; the kernel's 64 MiB vmap region cannot hold it.
Kernel patches 0006-0008 map only what the module touches: the first page
as a probe at init, each 16 KiB cursor image on its node, a new object's
clear through windows of at most 1 MiB, and each CBU scratch surface on
its node. If the probe mapping fails, `chrome9_sl_init` returns `-ENOMEM`
and upstream's "no local frame buffer pool" path runs unchanged. The owner
now binds with `cursor_sf=1`. If the module then cannot initialise the
IGA1 cursor, the owner rebinds with `cursor_sf=0` (software cursor, as in
Part 3).

### The server log

The DDX's services now carry `.log`, as the radeon KMS host does
(`radeon2d/kms_host.c` `sv_log`). Nouveau's KMS DDX services set no
`.log` (`nv2d/nouveau61_platform.c` 1347), so there was no nouveau
behaviour to copy. Every line reaches the owner already formatted
(`"%s"`):

- xddx's `emit` formats the server's errors and warnings with its own
  formatter.
- libdrm's `fprintf` (`msddx/libc.c`) now formats with the server's
  `vsnprintf`.
- No unit of the composition references `drmMsg` (`test_chrome9_ddx.py`
  checks this with `nm -u`).

The kernel's `kvsnprintf` subset is therefore never given X's
conversions. The owner limits the log as `printk_ratelimited` does with
Linux's defaults: at most 10 lines per 5 s, lines cut at 159 characters,
and the suppressed count logged when the next interval opens.

### Verification (Part 4; host only, no QEMU, no image build)

Every command ran alone under `nice -n 19 chrt --idle 0 ionice -c3 timeout
900`, with at most 2 build jobs (`GALLIUM_JOBS=2`), the default
LeakSanitizer and the native-i386/H1 paths (`env -u ASAN_OPTIONS -u
CIUKI_SKIP_H1 -u CIUKI_SKIP_I386 CIUKI_DISPLAY_ASAN=1`). Logs are in
`build/codex/chromeh6-p4-*.log` (not tracked). Exact commands, exit codes
and times are in the lane report.

| Gate | Result |
| --- | --- |
| `tests/host/test_chrome9_owner.py` (ASan+UBSan+LSan; `--ubsan`; `--m32`; `--module-stage`) | PASS, 16 scenarios each (new: `nopool`, `ddxlog`; `bind` with the hardware cursor, `pool` on demand); module stage links UNICHROM.CKM (638 imports, all exported) |
| `tests/host/test_chrome9_port.py` (ASan+UBSan+LSan; `--ubsan`; `--m32`) | PASS, 22 scenarios each |
| `tests/host/test_chrome9_ddx.py` (ASan+UBSan+LSan; `--ubsan`; `--m32`) | PASS, 3 scenarios each; no `drmMsg` in the composition; EnterVT under another master logs both `(EE)` lines |
| `tests/host/test_gallium_chrome9_e2e.py` | PASS, 6 scenarios (clear, texture, texture-readback, texture-ff, window, flow), ASan/UBSan/LSan on the Gallium module too |
| `tests/host/test_gallium_profiles.py --pe-family chrome9` | PASS: `ciukigl-chrome9.dll` (i386, 32 boundary exports) and H1, loaded by name under Wine with the softpipe frame correct |
| `tests/host/test_chrome9.py` | PASS |
| Gallium core patches 0002-0008 on every family: gallium_core (sanitized and plain), gallium_svga, gallium_svga_e2e, gallium_i915, gallium_i915_e2e, gallium_nv30, gallium_r300, module selection (13 scenarios) | PASS |
| Inventory and build graph: display_driver_names, display_driver_model, kmod_build, kmod_exports, kmod_unbind_links, source_closure, hwledger, hwreport, via_drm, unichrome, sis315, voodoo_image, ABI section, `gen_api_reference.py --check` | PASS |
| `test_glmodules_image.py` | 9 of 10 (eleven DLLs, `test_2_cached` cached); the radeon family regex fails before this lane |
| `test_credits.py`, `test_release_beta.py` | the four trees of this lane pass; `third_party/videoproto-2.3.2` (fx-chromeops, tracked at 8bae0ef5c) has no credits row and no inventory entry (pre-existing); `mesa-26.2.2-nir` is matched once committed |
| `test_riva_module.py`, `test_i740_3d.py`, `test_voodoo_mesa.py` | one test each fails to link (`undefined reference to cm_resize`, opengl32 `module.c`); identical with `module.c`/`module.h` at HEAD (pre-existing) |

## Part 5 — the 26.2.2 `nir_opt_shrink_vectors` as the fourth NIR unit; depth and cursor decisions (2026-12-21)

Lead decisions (directive Part 5):

1. F3: port the Mesa 26.2.2 `nir_opt_shrink_vectors` as a fourth
   back-ported NIR unit, with no recorded deviation from upstream.
2. Depth: Z16 for a 24-bit request stays (upstream behaviour, recorded
   below).
3. Cursor: `cursor_sf=1` with the one-time fallback is accepted for the
   beta.

### Sources read for this part

- Mesa 26.2.2 (archive `build/downloads/chromeh6-mesa/mesa-26.2.2.tar.xz`,
  SHA-256 checked; gitlab.freedesktop.org/mesa/mesa at tag `mesa-26.2.2`):
  - `src/compiler/nir/nir_opt_shrink_vectors.c` (the whole file);
  - `src/compiler/nir/tests/opt_shrink_vectors_tests.cpp`;
  - `nir.h`: 129-133 `nir_round_up_components`, 141-146
    `nir_component_mask`, 1711-1715 `nir_alu_instr_channel_used`,
    3317-3320 `nir_scalar_resolved`, 7031 the prototype;
  - `nir.c`: 651-668 `nir_alu_has_trivial_src`, 1838-1871
    `nir_src_components_read`/`nir_def_components_read`, 3152-3168
    `nir_scalar_chase_movs`, 3265-3275 `nir_alu_instr_src_read_mask`;
  - `nir_lower_io.c`: 104-205 `nir_add_io_offset`, 1000-1144
    `nir_get_io_offset_src`;
  - `nir_builder.h`: 41 `constant_fold_alu`, 1055-1065 `nir_iadd_imm`;
  - `nir_intrinsics.py` (`OFFSET_SHIFT`).
- Mesa 21.3.9 (`third_party/mesa-21.3.9`):
  - `src/compiler/nir/nir_opt_shrink_vectors.c` (the pass of the same
    name);
  - `nir.h`: 1467-1487, 2815-2819, 4136-4142, 5596;
  - `nir.c`: 426-436, 1734-1770, 2772-2810;
  - `nir_validate.c:349`;
  - `nir_lower_io.c:2442-2516`;
  - `nir_builder.h:496, 823-833`;
  - the generated `nir_intrinsics.h`;
  - `src/gallium/auxiliary/nir/nir_to_tgsi.c:3056-3200`;
  - `draw/draw_vs_exec.c:229`, `draw/draw_fs.c:54`;
  - `src/mesa/state_tracker/st_glsl_to_nir.cpp`: 331, 1020-1022.
- Upstream driver at the pin:
  - `chrome9_context.c`: 730-736, 3509-3542 (`chrome9_ps_ubo_load`),
    7020-7052, 7714-7717, 8149-8160;
  - `chrome9_fs_split.c`: 645 and 719-725;
  - `chrome9_resource.c` 366-380;
  - `chrome9_screen.c`: 438 and 448.

### The fourth NIR unit

What was added:
- `third_party/mesa-26.2.2-nir/src/compiler/nir/nir_opt_shrink_vectors.c`
  is the archive member, unchanged. Its SHA-256 is in that tree's
  `UPSTREAM.json`, its notice in `NOTICE.txt`.
- The ten adapted hunks are in
  `sdk/gallium/chrome9/patches/nir26/nir_opt_shrink_vectors.c.patch`. It
  applies with `--fuzz=0`.
- The unit is compiled into libchrome9 only. It is renamed
  `chrome9_nir_opt_shrink_vectors` by `mesa26.h`, which also restates the
  26.2.2 interfaces it needs.

Every hunk, every restatement and the class audit are in
`third_party/via-chrome9-f27a5925/PATCHES.md` ("fx-chromeh6 part 5"). The
Part 4 mapping onto 21.3.9's pass of the same name (`false`) is removed, so
no deviation from upstream is recorded.

The 21.3.9 pass with the same name is a different pass:
- its second argument is `shrink_image_store`;
- it trims stores to their write mask;
- it neither shrinks phis, sparse results or a load's leading components
  nor splits vectors.

It stays in the core for the core's own callers. `test_chrome9_nir26.py`
checks with `nm` that no libchrome9 object references it.

One hunk is more than a member path. 21.3.9 keeps an ALU write mask, which
must equal the destination's components: `nir_alu_instr_channel_used` reads
it, and `nir_validate` rejects a wider mask. After shrinking an ALU
destination, the port therefore sets `write_mask = BITFIELD_MASK(rounded)`.
Dropping that line in a scratch build makes the translated upstream test
`simple` fail `nir_validate` (`nir_validate.c:349`).

### Compile results with the ported pass

- `tests/host/test_chrome9_nir26.py` (new, registered in
  `host_kernel_tests.sh`) compiles the patched unit, `chrome9_nir26.c` and
  21.3.9 `nir_validate.c` without `NDEBUG`, so validation and asserts are
  on. It runs ASan, UBSan and LSan against the sanitized core. Its 18 cases
  are:
  - Seven cases translated from the upstream unit test. All pass on the
    21.3.9 core.
  - Eleven of the port's own cases, each also run on 21.3.9's pass:
    - leading components by COMPONENT, by byte offset (`load_ubo`, with
      `align_offset`), by `load_ubo_vec4` and by the 26.2.2 offset table
      (`load_constant`);
    - vector splitting;
    - sparse texture and image results;
    - undef;
    - an intrinsic use that keeps a vector;
    - a store, which 26.2.2 leaves and 21.3.9 trims;
    - the driver's own fixpoint (shrink, copy propagation, DCE). It settles
      with a vec1 loop phi under the 26.2.2 pass and a vec4 phi under the
      21.3.9 pass.
- In the driver (`test_gallium_chrome9_e2e.py`), the six Part 4 scenarios
  produce byte-identical shader output under `CHROME9_DEBUG_SHADERS=1` and
  `CHROME9_DUMP_SEMANTIC_FS=1`, before and after the port (pointers
  stripped).
- A scratch A/B instrumented the driver's two call sites. Each call ran the
  ported pass on the shader and 21.3.9's pass on a clone, and logged both.
  Results:
  - On clear, texture, texture-ff, flow and a partly read vec4, neither
    pass makes progress at the driver's call sites.
  - On a loop-carried vec4, both shrink the same ALU chain. The loop is
    already unrolled there (`st_glsl_to_nir.cpp:331`,
    `chrome9_specialise.c` 457), so no phi reaches the pass.
  - On a uniform vec4 read as `.zw`, only the ported pass makes progress.
    The `load_ubo_vec4` becomes two lanes at `component=2`. Chrome9 has no
    native integers, so the state tracker emits `load_ubo_vec4`
    (`st_glsl_to_nir.cpp:1020-1022`). The driver reads the component
    (`chrome9_ps_ubo_load`).
  - The final semantic programs are identical with either pass.
- That last case is now the e2e scenario `uniform-zw`. The test checks
  that the textured fragment program has a constant source whose first two
  lanes are `u.z`/`u.w` (0.75 and 1.0, against 0.25 and 0.5 for `.xy`). A
  scratch negative control built the driver with
  `chrome9_ps_ubo_load` ignoring the component:
  - with the ported pass, the scenario fails (the program reads constant 1
    `.xy`);
  - with 21.3.9's pass, it passes (the load stays at component 0).

  So the scenario passes only through the 26.2.2-only path and the
  driver's handling of it.
- Upstream behaviour (no deviation): a `load_ubo` (byte offsets) trimmed at
  the start gets an `iadd` offset. 26.2.2's builder does not fold it either
  (`nir_builder_at` leaves `constant_fold_alu` false), so the driver's
  constant-offset UBO read would refuse it on both releases. Chrome9's
  loads are `load_ubo_vec4`, which take the COMPONENT path.

### Depth and cursor (lead decisions 2 and 3)

- A 24-bit depth request is granted Z16. Upstream answers
  `PIPE_FORMAT_X8Z24_UNORM` and `PIPE_FORMAT_S8_UINT_Z24_UNORM` only under
  `debug_get_bool_option("CHROME9_EXPERIMENTAL_X8Z24", false)`
  (`chrome9_resource.c` 366-380, "Enable only for guarded validation until
  the complete Gallium FBO/draw/clear/rebind path passes on silicon").
  CiukiOS keeps upstream's gate and does not set the switch. The e2e
  scenarios check the Z16 grant (`e2e_lease.depth_bits == 16` for the clear
  scenario's 24-bit request).
- The owner binds with `cursor_sf=1`. If the module cannot initialise the
  IGA1 cursor, the owner rebinds once with `cursor_sf=0` (Part 4). This is
  accepted for the beta. The tester's logs confirm it on hardware.

### Verification (Part 5; host only, no QEMU, no image build)

Every suite Part 4 ran was rerun, plus the new one. Each command ran alone
under `nice -n 19 chrt --idle 0 ionice -c3 timeout 900`, with at most 2
build jobs (`GALLIUM_JOBS=2`), the default LeakSanitizer and the
native-i386/H1 paths (`env -u ASAN_OPTIONS -u CIUKI_SKIP_H1 -u
CIUKI_SKIP_I386 CIUKI_DISPLAY_ASAN=1`). The run went from 2026-12-21 23:58
to 2026-12-22 00:32. Logs are in `build/codex/chromeh6-p5-*.log` (not
tracked). Exact commands, exit codes and times are in the lane report.

| Gate | Result |
| --- | --- |
| `tests/host/test_chrome9_nir26.py` (new) | PASS, 18 cases: 7 translated from upstream and 11 of the port's own, each against 21.3.9's pass too; `nir_validate` on; ASan+UBSan+LSan |
| `tests/host/test_gallium_chrome9_e2e.py` | PASS, 7 scenarios (new: `uniform-zw`) |
| `tests/host/test_chrome9_owner.py` (ASan+UBSan+LSan; `--ubsan`; `--m32`; `--module-stage`) | PASS, 16 scenarios each; module stage links UNICHROM.CKM (638 imports) |
| `tests/host/test_chrome9_port.py` (three variants) | PASS, 22 scenarios each |
| `tests/host/test_chrome9_ddx.py` (three variants) | PASS, 3 scenarios each |
| `tests/host/test_chrome9.py` | PASS |
| `tests/host/test_gallium_profiles.py --pe-family chrome9` | PASS. The 22 libchrome9 units were rebuilt for PE, the new unit included; `ciukigl-chrome9.dll` was loaded by name under Wine 10.0 and drew the softpipe frame correctly |
| gallium_core (sanitized and plain), svga, svga_e2e, i915, i915_e2e, nv30, r300, module selection (13 scenarios) | PASS |
| display_driver_names, display_driver_model, kmod_build, kmod_exports, kmod_unbind_links, source_closure, hwledger, hwreport, via_drm, unichrome, sis315, voodoo_image, ABI section, `gen_api_reference.py --check` | PASS |
| libchrome9 units `-fsyntax-only`, host, ciuki-i686 and pe profiles | 22 units each, rc 0, the same upstream diagnostics as Part 4; the two Part 5 units also compile to i386 objects under `-Werror=frame-larger-than` (4 KiB) |
| `test_glmodules_image.py` (jobs 2) | 9 of 10 (`test_2_cached` passes); the radeon family regex fails before this lane |
| `test_credits.py`, `test_release_beta.py` | fail only on `third_party/videoproto-2.3.2` (pre-existing, fx-chromeops); `mesa-26.2.2-nir` is now classified |
| `test_riva_module.py`, `test_i740_3d.py`, `test_voodoo_mesa.py` | the same `cm_resize` link error as in Part 4; the opengl32 sources and these tests are unchanged from HEAD (pre-existing) |

## Part 7 — the draw scan in the shared core, 0005 on the GLSL path, the varying packer (2026-12-22)

Review r2 (`build/codex/evidence/chromeh6-review-r2.md`) found two Medium
and four Low defects in Part 6 (whose record is the lane report and the
two `PATCHES.md` files). Lead decisions (directive Part 7, 2026-12-22
06:09): 1. add the `sincos-glsl` scenario and keep 0005; 2. fix the draw
scan in the shared core, not in a Chrome9 wrapper (owner rule: common-layer
fixes, audited across the whole class); 3. the review's fixes for the Lows;
4. depth textures without LLVM unchanged (the owner has been asked).

### Sources read for this part

- Mesa 21.3.9 (archive SHA-256 `91fe6f20…`, `third_party/mesa-21.3.9`):
  - `src/gallium/auxiliary/meson.build:343` (`if draw_with_llvm`) and
    `:422` (`nir/nir_to_tgsi_info.c` in that list only);
  - `nir/nir_to_tgsi_info.h:31-40` (the empty inline without
    `DRAW_LLVM_AVAILABLE`), `nir/nir_to_tgsi_info.c`;
  - `draw/draw_fs.c:43-58`, `draw/draw_pipe_wide_point.c:233-262`, and
    the readers of the fragment info: `draw_pipe_clip.c:787`,
    `draw_pipe_flatshade.c:201`, `draw_pipe_unfilled.c:260`,
    `draw_prim_assembler.c:60`;
  - every `draw_create_fragment_shader` caller: `i915_state.c:546` (NIR),
    `sp_state_shader.c:145-149` (softpipe converts NIR to TGSI first),
    `svga_pipe_fs.c:65` (TGSI); `i915_context.c:218-222,241` (render
    stage, point sprites);
  - `st_glsl_to_nir.cpp:286-301` (`st_nir_opts`), `ast_to_hir.cpp:1909-1943`
    (`?:` as an `if`), `nir_opt_if.c:1185,1494`
    (`opt_if_evaluate_condition_use`);
  - `st_extensions.c:1534-1541` (varying packing off for at most 8 texture
    indirections without transform feedback).
- Mesa 26.2.2 (archive SHA-256 `eeb29ca7…`): `src/gallium/auxiliary/
  meson.build:294,378` (the scan still only with draw LLVM);
  `nir_opt_if.c` 838, 1001-1044, 1150, 1265, 1445-1600 (the transforms
  the Chrome9 copy does and does not carry).
- libdrm 2.4.110 `intel/intel_decode.c` (the decoded text the i915 test
  reads: inline `3DPRIMITIVE` vertices, `S2`/`S4` of
  `3DSTATE_LOAD_STATE_IMMEDIATE_1`).
- Upstream driver at the pin: `chrome9_context.c:9038-9250`
  (`chrome9_fs_pack_varyings`), `:9267`; `chrome9_screen.c:437`
  (`lower_sincos`), `:557` (one texture indirection).

### Decisions and results

- **Core patch 0009** (`sdk/gallium/patches/0009-gallium-nir-tgsi-scan-without-draw-llvm.patch`):
  `nir_tgsi_scan_shader` is declared for every build, and
  `nir_to_tgsi_info.c` (the archive member) is compiled into libgallium, a
  recorded deviation (`derive_manifest.py` `DEVIATIONS`, manifest 1101
  units). The patched header is forced (`build.py` `HEADER_PATCHES`) into
  exactly the four units that include it; `test_gallium_core.py` checks
  that census and that libgallium defines the scan its three callers
  reference. The Chrome9 wrapper, its binding, its `nir21` copy and patch
  are removed: one scan, the core's. Core patch 0004 is live for every
  driver.
- **i915 evidence:** `gallium_i915_test.c` `sprite` (a size-4 point sprite
  with coordinate replace on the 915G) reads the decoded batch: before
  0009 the six inline vertices carried no generated coordinate (vertex 1
  read the 0xbe fill, -0.372549); after it, s and t are 0/1 at the corners
  of the exact 4x4 square, and the end-to-end tier (the i915 module port)
  presents the 16 texels. `test_gallium_i915.py --control-0009` relinks the
  module with `draw_fs.c` on the vendored empty scan and requires the
  scene to fail.
- **0005 reachable:** e2e `sincos-glsl` (`sin(b ? 0.5 : 0.75)` under
  `if (b)`, `u = 1.0`) needs a constant lane bit-equal to `sinf(0.5)` and
  every pixel within 1; control `0005-sincos` (the generator run on the
  reverted rules) fails it at that check.
- **Varying packer:** e2e `pack` samples an 8x8 texture at
  `vec2(a.x, b.x)` from two `vec2` varyings: the decoded program is a TEX
  of `VARYING 0 .xy` as its first instruction, moved to the colour, every
  pixel the texel exactly. Control `pack-off` (`CHROME9_PACK_VARYINGS=0`)
  fails at the shape check: without the packer the program builds the
  coordinate with two MOVs (`v0.x`, `v1.x`). `flow-pack` is retired.
- **Wording:** the `nir_opt_if` scope (the 21.3.9 implementations of the
  transforms 26.2.2's pass keeps; `opt_if_phi_src_unused` and
  `either_branch` not back-ported), the inert-controls docstring
  (`flow-peel` is the one inert control left) and the report's hash label.
- **Depth textures without LLVM:** unchanged (decision 4).

### Verification (Part 7; host only, no QEMU, no image build)

Every gate Part 6 ran was rerun, `test_gallium_i915.py` with
`--control-0009`. Each command ran alone under
`nice -n 19 chrt --idle 0 ionice -c3 timeout 900` (the e2e controls 2400),
with at most 2 build jobs, the default LeakSanitizer and the native-i386/H1
paths. The run went from 2026-12-22 06:41 to 07:11. Logs are in
`build/codex/chromeh6-p7-*.log` (not tracked); exact commands, exit codes
and times are in the lane report.

| Gate | Result |
| --- | --- |
| `tests/host/test_gallium_i915.py --control-0009` | PASS: the `sprite` scene (2 inline primitives, 6 vertices, s/t 0/1 at the corners of the 4x4 square); the control fails it at vertex 1 (no generated coordinate). Before 0009 the same scene failed (exit 1, `chromeh6-p7-before-i915.log`) |
| `tests/host/test_gallium_i915_e2e.py` | PASS, `sprite` with 64 pixels checked (16 texels, the clear around them); before 0009 exit -6 at the same vertex (`chromeh6-p7-before-i915_e2e.log`) |
| `tests/host/test_gallium_chrome9_e2e.py` | PASS, 15 scenarios (new: `sincos-glsl`, `pack`) |
| `tests/host/test_gallium_chrome9_e2e.py --controls` | PASS, 13 controls: 11 fail their scenario as required (`0005-sincos` at the bit-exact check of `sincos-glsl`, `scan-skipped`/`scan-texcoord` at the `sprite` pixels, `pack-off` at the `pack` shape check, `0006-clip` at its ASan report), `none` and the inert `flow-peel` pass |
| `tests/host/test_gallium_core.py --control-0007`, `--no-sanitize` | PASS; the header census (the patched `nir_to_tgsi_info.h` forced into exactly the 4 of 1135 units that include it) and the scan symbols |
| `tests/host/test_chrome9_nir26.py`, `--controls` | PASS, 27 cases, 15 controls; one 21.3.9 copy (`nir_opt_if.c`), no second scan in libchrome9, the driver calls the core `draw_create_fragment_shader` |
| owner (four variants), port and DDX (three each), radeon_ddx, chrome9, svga, svga_e2e, nv30, r300, module selection, PE `ciukigl-chrome9.dll` under Wine (845 core units, the new one included) | PASS |
| display_driver_names, display_driver_model, kmod_build, kmod_exports, kmod_unbind_links, source_closure, hwledger, hwreport, via_drm, unichrome, sis315, voodoo_image, ABI section, `gen_api_reference.py --check` | PASS |
| libchrome9 `-fsyntax-only` (host, ciuki-i686, pe) | 23 units each (the removed copy gone), rc 0, the upstream diagnostics of Part 6; the touched SDK units (`chrome9_compat.c`, `nir_opt_if.c`, `nir_to_tgsi_info.c`, `draw_fs.c`, `draw_gs.c`, `draw_tess.c`) compile to i386 objects under `-Werror=frame-larger-than` (4 KiB) |
| `test_credits.py`, `test_release_beta.py`, `test_riva_module.py`, `test_i740_3d.py`, `test_voodoo_mesa.py`, `test_glmodules_image.py` | the pre-existing failures of Part 6, same signatures (`videoproto-2.3.2`; the `cm_resize` link; the radeon regex) |

## Landing on the integration tree (fx-h6land, 2026-12-22)

Directive `docs/directives/fx-h6land.md`. `wt/chromeh6` was merged into
the integration base `402156bc6` (merge base `0de80b746`). Eight files
conflicted. Two more lines were duplicated where both sides added the same
name to a file that merged without a conflict. The lane report
(`build/codex/h6land-report.md`, not tracked) gives each resolution, the
loss check in both directions, and the exact commands with their exit
codes.

### One implementation where both sides wrote one

- **Shmem backing files.** Part 2 gave the GEM shmem helper its own page
  cache in `linuxdrm/port.c`. Meanwhile fx-intelops round 3 added the
  resident shmem service `linuxdrm/shmem.c` for i915. The integration
  keeps `shmem.c` for every module. chromeh6's copy is not kept: its page
  flags `0x1`/`0x2` would have overlapped
  `LDRM_PAGE_DIRTY`/`LDRM_PAGE_ACCESSED`. `invalidate_mapping_pages`, the
  one call only chromeh6 needed, moves into `shmem.c` with the Linux
  v6.1.100 semantics. A cached page leaves only when it is clean, has no
  reference besides the cache's, and no VMA of its file covers it
  (`mm/truncate.c` 563-568, 501-547, 269-282; the new `map.c`
  `ldrm_file_range_mapped`). The only caller is
  `drm_gem_shmem_purge_locked` (`drm_gem_shmem_helper.c` 483-485). It
  calls this after `shmem_truncate_range` has emptied the file, so the
  answer stays 0 there, as before. The record is in
  `third_party/linux-drm-6.1.100/PATCHES.md`, section fx-h6land.
- **`xf86FindOptionValue`.** fx-intelops round 4 (for xf86-video-intel's
  `get_accel_method`, `parser/Flags.c` 315-347 over a parsed list) and
  Part 3 (for xf86-video-modesetting's `kmsdev`, the native device
  section) each defined it in `xddx/xserver.c`. One definition now serves
  both: a NULL list or the screen's own `options` answers from the port's
  options, and any other list is walked as `xf86findOptionValue` walks
  it.
- **`O_RDWR`** (`xddx/include/libc/fcntl.h`): one definition, `02` (the
  same value as intelops' `2`).
- **`drm_client_desktop`** (`drm/drm.h`): fx-vialand and Part 3 each
  added the export marker. One declaration is kept.

### Harness changes

- `gallium_chrome9_e2e_test.c`, review r3 hardening: a scenario that draws
  more draws than `E2E_DRAWS` holds now fails with
  `CHECK(e2e_eval_draws <= E2E_DRAWS)`. Before, the extra draws went
  unrecorded.
- The e2e teardown check "no client mapping revoked" counted every
  platform `unmap`. On the merged tree, `shmem.c` truncation calls
  `unmap_mapping_range` on each backing file's own address space at GEM
  release. The layer forwards that range to the platform whether or not
  anything maps it, whereas Linux unmaps only a mapped folio
  (`mm/truncate.c` 172-175, `truncate_cleanup_folio`). For a file nobody
  mapped this is a no-op, but the check saw 3 such calls in `clear` and
  failed. `chrome9_port_test.c` now records the space each revocation
  names, and the e2e counts only the client's space, which is the one
  `linuxdrm_map` returned for every client map.
- `round3_driver.c` `ciuki_r3_shmem`, which `test_linuxdrm.py` runs under
  its allocation-failure sweep, checks `invalidate_mapping_pages`:
  - a clean, unreferenced page leaves the cache and reads back as a zero
    page;
  - a dirty page and a held page stay;
  - an empty range, or a NULL mapping, drops nothing.
- Review r3 finding 1 (Low; record only): the `0004` row of
  `third_party/mesa-21.3.9/PATCHES.md` now reads "i915 (cap 1,
  `i915_screen.c:402-403`) gets the same names as upstream's unpatched call
  with `true` (`draw_fs.c:54`)". Before, it said "the names it got
  before".

- `tests/host/fullscreen_models.py`: the unichrome model loaded
  UNICHROM.CKM with one provider. Since Part 3 the module declares two,
  `unichrome_driver` and `chrome9_driver` (`unichrome/module.c`), and
  `unichrome_test.c`'s own `main` loads both. The fixture now loads
  `sizeof(metas)/sizeof(metas[0])` providers for neomagic, unichrome and
  vmwaresvga, so it follows each module's descriptor. Before the fix,
  `test_presenter_display.py` with `CIUKI_FSLIFE_FAMILIES=unichrome`
  failed at `kmod_family_fixture.h:71`
  (`count == info->provider_count`). The same code is on `wt/chromeh6`.

### Verification (landing; host only, no QEMU, no image build)

The run went from 2026-12-22 22:27 to 2026-12-23 03:01.
- Each gate ran alone under
  `nice -n 19 [chrt --idle 0] ionice -c3 timeout 900`, with
  `GALLIUM_JOBS=2`, LeakSanitizer and the native-i386/H1 paths.
  `test_render3d.py` ran with its default sanitizer (UBSan).
- Logs are in `build/codex/h6land/gates/` (not tracked).
- The lane report has the 100-row table of commands, exit codes and
  times.

| Gate | Result |
| --- | --- |
| Private whole-kernel build (`build_kernel.py --out build/host/h6land-vmm`) | PASS, 265 s. 18 modules; boot-map, FPU/SIMD and server link guards. `CHROME9.CKM` imports `ldrm_invalidate_mapping_pages` |
| chromeh6's own gates: `test_chrome9_nir26.py` (and `--controls`), `test_gallium_chrome9_e2e.py` (and `--controls`), owner/port/DDX in every variant, `test_chrome9.py`, `test_gallium_core.py --control-0007` and `--no-sanitize`, svga, svga e2e, `test_gallium_i915.py --control-0009`, i915 e2e, nv30, r300, module selection, PE `ciukigl-chrome9.dll`, display_driver_names, kmod_unbind_links, source_closure, hwreport, riva_module, voodoo_mesa, voodoo_image, glmodules_image | PASS. The e2e runs 15 scenarios. Its 13 controls behave as in Part 7: 11 fail at their own checks, while `none` and `flow-peel` pass. `riva_module`, `voodoo_mesa`, `glmodules_image` and `i740_3d`, which Parts 6 and 7 recorded as failing, pass on this tree |
| Shared: `test_linuxdrm.py` (and `--ubsan`), `test_i915_port.py`, `test_xddx.py`, `test_radeon_ddx.py`, `test_intel_uxa.py`, `test_display_driver_model.py`, `test_kmod_build.py` (77 tests, the fx-vialand link guard included), `test_kmod_exports.py`, `test_linuxdrm_kernel.py`, `test_render3d.py --part 1..9` | PASS. `resident shmem` covers 8 allocation injections, 7 of them ENOMEM. Parts 4-9 of render3d ran without SCHED_IDLE, as fx-vialand ran them: under SCHED_IDLE and another lane's load, part 4 reached the 900 s bound with `test_fullsize` alone at 769 s. Without it, part 4 took 781 s |
| VIA/UniChrome: mesa_unichrome_wgl, via_drm, mesa_unichrome, unichrome, unichrome3d, presenter unichrome, win32 GL unichrome, OpenChrome 1-4, the kmod groups; sis315, i740_3d | PASS, presenter unichrome after the fixture fix. Every fullscreen family (`presenter-fslife-1..4`, 22 families) and `test_modeseam.py` pass: the six tests `host_kernel_tests.sh` runs, plus `test_mode_families` |
| ABI section, `test_mesa_core_d3dbeta.py`, `test_mesa_prog_cache.py`, `test_mesa_ptex_interp.py`, `gen_api_reference.py --check`, `hwledger.py check`, `test_hwledger.py`, OpenChrome views, `l10n.py check`, `native_layout_inventory.py --check-classes --summary` (unclassified 0, stale 0), `git diff --check`, conflict markers | PASS |
| `test_credits.py`, `test_release_beta.py` | Fail on `third_party/videoproto-2.3.2`, which is not listed. This is pre-existing: the same two failures occur on `402156bc6` alone and on `wt/chromeh6` alone (side worktrees). The directory came with fx-chromeops round 2 (`da39330f4`) |
