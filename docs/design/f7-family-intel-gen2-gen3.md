# Intel gen2 and gen3: complete hardware 3D (fx-i915)

Round 1, 2026-11-25 01:45 (`date`), directive [fx-i915](../directives/fx-i915.md),
lane 8 of the hardware matrix (`build/codex/cxhwmatrix-report.md`, rows Intel i830
to i915G and "Exact graphics upstream inputs"). This contract **supersedes the 3D
parts** of [f7-family-intel-i830.md](f7-family-intel-i830.md) (the partial gen2
backend it describes is retired below) and extends its 2D, GTT and publication
findings, which stay valid. It is the design the port must follow; each round adds a
dated amendment instead of rewriting a decision.

## 1. Decisions and scope

- Owner decision 2026-11-25 00:30 (directive context): the 1.0 beta carries complete
  hardware 3D for every graphics family under AGENTS.md rule 3: the complete upstream
  Mesa driver with its complete Linux DRM module; CiukiOS writes only platform glue and
  lists every change to upstream code. This reverses D1 of 2026-11-22 for Intel.
- Lead pins (directive): gen2 is the **Mesa 7.11.2 classic i915 driver** (its `i830_*`
  context; no Gallium substitution); gen3 is **Mesa 21.3.9 Gallium i915** (MG21) on the
  Gallium core of the fx-gpuplat lane; the kernel side is the **Linux stable v6.1.100
  i915 module** (the parts these generations use) and `drivers/char/agp/intel-gtt.c`;
  2D stays the X.Org DDX lane (xf86-video-intel 2.21.15, fx-ddx-intel) on the shared
  `xddx` framework. One display owner; bounded failure with fallback to the 2D/VESA
  path and the software renderer (Windows 98 model: the DIB engine draws whatever the
  adapter does not accelerate, and a driver that fails falls back to the generic
  driver: Resource Kit `wrkc24_3.htm` lines 208 and 214, SHA-256 `d4a5b4b5…bf1d`).
- **Old backend retired** (directive: "Replace the old partial gen2 backend; no
  state-by-state reimplementation"): `intel2d/intel3d*.c` and its tests are removed in
  round 1 (section 7). Until the port's DRM client exists (port plan P3) gen2 and gen3
  report `R3D_NOT_IMPLEMENTED` and run 3D in software, which is what an ordinary boot
  already did (the old backend attached only with `3d=probe` and never had silicon
  qualification).

Devices (PCI vendor 8086). "Linux" is the v6.1.100 `i915_pci.c` table entry the port
matches (compiled unchanged); "Mesa" is 7.11.2 `include/pci_ids/i915_pci_ids.h` and the
context `intel_screen.c` 508-515 creates (`IS_9XX` selects i915, else i830).

| Device | Chip | Linux platform (info) | Client | intel2d 2D today | Round 1 host evidence |
| --- | --- | --- | --- | --- | --- |
| 3577 | 830M | `I830`, gen2, `hws_needs_physical` | classic, i830 context | refused (`i830m_chipset_flush_unproven`) | create, 67 requests, CS-TLB copy and pinned paths, hand-back |
| 2562 | 845G | `I845G`, gen2 | classic, i830 | admitted | same as 830M |
| 3582 | 852GM/855GM | `I85X`, gen2 | classic, i830 | admitted | create, 67 requests (`gen3_emit_bb_start`), faults, intel2d hand-over |
| 358e | 852GM variant | `I85X`, gen2 | **absent from Mesa 7.11.2's table** | not matched | none (decision 4) |
| 2572 | 865G | `I865G`, gen2 | classic, i830 | refused (`i865g_chipset_flush_unproven`) | create, 67 requests, hand-back |
| 2582 | 915G | `I915G`, gen3 | Gallium i915 (MG21) | admitted (2D) | create/resume and stop (`STOP_RING`), hand-back; submission refused (gen3 flush, section 5) |
| 2592, 258a | 915GM, E7221 | `I915GM`, `I915G` | Gallium i915 | not matched by intel2d | none |
| 2772 and later | 945G/GM, G33, Pineview | gen3 | Gallium i915 | not matched | outside the 1998–2004 baseline (decision 3) |

## 2. Stack and seams

```
application (OpenGL / WGL, later D3D via WineD3D)
  -> sdk/mesa GL front end and libdrm personality (dri_platform.c, fake fd)     [CiukiOS glue]
  -> gen2: Mesa 7.11.2 src/mesa/drivers/dri/i915 (i830_*, intel_*)            [upstream, unchanged]
     gen3: MG21 src/gallium/drivers/i915 + winsys/i915/drm                     [upstream, unchanged; P6]
  -> libdrm 2.4.33 intel/ (intel_bufmgr_gem.c: GEM create/pwrite/exec2...)    [upstream, unchanged]
  -> /dev/dri/card0 DEVCTL W32_RENDER3D CONTROL_REF (ciuki_drm_ioctl_ref)     [existing transport]
  -> drivers/video/drm/drm.c dispatcher -> i915 struct drm_driver              [P3 glue]
  -> Linux v6.1.100 i915 module port (drivers/video/intel2d/i915, i915_port_*)        [upstream units + service layer]
       ioctls -> GEM/VMA/GGTT -> request -> legacy ring submission -> HW
       GGTT through gt/intel_ggtt_gmch.c -> drivers/char/agp/intel-gtt.c
  -> the lease of the display owner drivers/video/intel2d (hand-over, sec. 6)
```

Seams the port keeps (each named in the code):

| Seam | Today (round 1) | Replaced by |
| --- | --- | --- |
| Linux services (`include/`, `port.c`) | single-operation model, polled waits, owner allocator, MMIO tokens, GTT write gate | stays (platform glue); fx-gpuplat may generalise it for other whole-module ports |
| SEAM-OBJ/VMA/TL/RQ/ENG (`seam.c`) | stand-ins for `i915_request.c`, `intel_timeline.c`, `i915_vma.c`, `intel_ggtt.c`, GEM object units, `intel_engine_cs.c`, `intel_uncore.c` gen2 I/O, `i915_driver.c` create | the upstream units (P2) |
| Execbuffer (`i915_port_submit`) | one batch, batch-internal relocations | `gem/i915_gem_execbuffer.c` behind the ioctl table (P2/P3) |
| DRM transport | none yet (no production caller) | `drm.c` driver id and CONTROL_REF wire (P3), coordinated with fx-gpuplat's DRM core contract |
| Excluded paths (`excluded.c`) | gen5+, reset, heartbeat, context destruction: refusal + fault | stay excluded; reset is not admitted (section 5) |

fx-gpuplat coordination: its contract (`docs/design/gpu-platform-complete.md`) did not exist
when round 1 started; the port is therefore built against the existing DRM layer
(`docs/design/mesa-drm-port.md`) and the seams above are its integration points. Proposal
for that lane: the Linux v6.1.100 service layer of `drivers/video/intel2d/i915/include` (which
already compiles 160 unmodified upstream headers: 124 of `drivers/gpu/drm/i915`, the DRM core, TTM, UAPI and AGP ones) is a candidate
for the shared "Linux DRM services" of whole-module ports, instead of each lane forking
one (decision 6).

## 3. Upstream inputs

| Input | Archive | SHA-256 | Imported (round 1) |
| --- | --- | --- | --- |
| Linux stable v6.1.100 | `https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.1.100.tar.xz` | `b9aa6ec1a00f234d6c6f2d428fbb0a6bf459606c259263df978f86685b65a8b9` (matches kernel.org `sha256sums.asc`; its PGP signature was not verified, no key locally) | `third_party/linux-i915-6.1.100/`: 171 files, 2.3 MiB: the 7 compiled units, the `clang -M` closure of every header they and the glue include, the i915 `Makefile`, `COPYING`, `LICENSES/preferred/{GPL-2.0,MIT}`; `UPSTREAM.json` has every file hash, `PATCHES.md`: no change |
| Mesa 7.11.2 (M7) | `https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2` | `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` | `third_party/mesa-7.11.2/src/mesa/drivers/dri/i915/` (51 sources + Makefile) and the 19 `intel/*.h`; `I915-SHA256SUMS` (71), `UPSTREAM.json` files, `I915-PATCHES.md`: none. The archive's `intel/*.c` are hard links of the `i915/*.c` (identical, checked) |
| libdrm 2.4.33 | `https://dri.freedesktop.org/libdrm/libdrm-2.4.33.tar.bz2` | `2d7b9d94ada0e3a6ede6243509883df2ded01c2983e24322759a366283898fea` | `third_party/libdrm-intel/`: `intel/` (13 files) and `include/drm/i915_drm.h`; the same release as `libdrm-nouveau` (one libdrm for the tree). Mesa 7.11.2 needs ≥ 2.4.24 (`configure.ac` 27), xf86-video-intel 2.21.15 ≥ 2.4.29 (`configure.ac` 236) |
| Mesa 21.3.9 (MG21) | `https://archive.mesa3d.org/older-versions/21.x/mesa-21.3.9.tar.xz` | `91fe6f20339884e37a7c47bfba42fb1cd397512c9ed5ad423de369f047cd8b5c` | not imported (P6, after fx-gpuplat imports the Gallium core): `src/gallium/drivers/i915` + `winsys/i915` = 57 files in the lead's cached tree, listing digest `0d2371f7…c1fd169` |
| xf86-video-intel 2.21.15 | `https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2` | `7d5a140f82a72fd1cbc8a664d66c3d4eca47ee240ca4927b8a98d7af6f65d6fc` | the DDX lane's (fx-ddx-intel) |

Linux i915 ioctls against libdrm_intel 2.4.33 (`intel_bufmgr_gem.c`): every ioctl it uses
exists in v6.1.100 `i915_driver.c` 1835-1893 except `I915_GEM_EXECBUFFER` (v1,
`drm_invalid_op`: libdrm uses EXECBUFFER2 when `I915_PARAM_HAS_EXECBUF2`) and
`I915_GEM_PIN/UNPIN` (`i915_gem_reject_pin_ioctl`; the DRI2 path does not pin).

## 4. Linux service layer

`src/kernel/drivers/video/intel2d/i915/build.py` compiles the upstream units unchanged against
`include/ciuki_i915_linux.h` (with `ciuki_i915_struct.h`, `_sync.h`, `_mm.h`, `_fence.h`)
and one-line `linux/`, `asm/`, `trace/`, `xen/` headers (144 files). No i915 or DRM
header is replaced: the 160 upstream headers of the closure (124 i915, 36 DRM core, TTM,
UAPI, AGP and PCI-ID headers) are used as shipped. The
combined object exports only `i915_port_*` (checked). Differences from Linux, all in the
service layer:

1. **One operation at a time** under the owner's exclusion: locks, RCU and seqlocks are
   bookkeeping (as the nouveau and agpgart ports).
2. **No interrupt**: waits poll the status page (the CPU line is flushed before each read:
   no snoop is assumed for gen2 HWS writes) and call the lease's `relax`; work items run
   at wait steps; `irq_work` runs at once.
3. `BUILD_BUG_ON` is Linux's `compiletime_assert` (diagnosed after inlining through an
   `error` attribute), so the port is always built optimised (kernel `-O2`, host `-O1`).
4. `jiffies` is refreshed from the lease clock at every entry (upstream code reads it
   directly, e.g. `intel-gtt.c` `i830_chipset_flush`'s 1 s deadline).
5. Allocation is the owner's allocator; **pages come only from the leased window**
   (`alloc_pages`, internal objects, intel-gtt's scratch page). Stolen memory and local
   memory are never adopted (`create_stolen`/`create_lmem` return `-ENODEV`, as upstream
   when they fail).
6. MMIO: `ioremap` recognises only the lease's register BAR and GTT (gen2 BAR+0x10000,
   gen3 GTTADR) and returns tokens that `readl`/`writel` hand to the lease. **GTT writes
   outside the window are refused** (port fault); after a fault **no `RING_TAIL` write
   that starts work reaches the hardware**; with the lease invalid no write does. PCI
   configuration writes are refused (the GTT is not re-enabled, the GMCH not changed:
   `intel_gmch_enable_gtt` is never called).
7. `set_pages_uc/wc/wb` are no-ops: CiukiOS keeps one write-back view of every page and
   **publishes** CPU stores instead of mapping the ring write-combined (section 5).
8. `vm_alias` (`intel_ring_submission.c` 143-149) forms `&ggtt->alias->vm` with no alias
   on gen2/gen3; Linux relies on `-fno-delete-null-pointer-checks` (kept); the host
   UBSan build disables only the `null` check for upstream units.

## 5. Round-1 submission path (gen2)

`i915_port_create` (the order of `i915_driver_probe`): `i915_pci_register_driver()`
(upstream) records the PCI table, the device ID selects its `intel_device_info`, the
device info and runtime info are copied (`i915_driver_create` 832-859),
`intel_device_info_subplatform_init` (upstream) runs, the uncore gets the gen2 MMIO
functions, `intel_ggtt_gmch_probe` (upstream) runs the upstream `intel_gmch_probe` of
`intel-gtt.c` on the lease (no hardware write), the GT scratch is 256 KiB on gen2
(`intel_gt.c` 654-656, for the i830 CS-TLB copy), the status page is an internal page,
`intel_ring_submission_setup` (upstream) selects the vfuncs (`gen2_emit_flush`,
`i830_emit_bb_start` on 830M/845G and `gen3_emit_bb_start` on 855/865/915,
`gen3_emit_breadcrumb`), creates the timeline and a **16 KiB ring** (upstream size) and
pins them, the final-breadcrumb length is measured as `measure_breadcrumb_dw` does
(74 dwords), and `engine->resume` = upstream `xcs_resume` stops and programs the ring
(`HWS_PGA` physical, `HWSTAM` with the user interrupt unmasked, `RING_START`,
`RING_CTL`).

`i915_port_submit` (one batch; the execbuffer seam): the batch is copied into an internal
object, bound by the upstream `gmch_ggtt_insert_entries` → `intel_gmch_gtt_insert_sg_entries`
(PTE writes, read-back, `i830_chipset_flush`), relocated (batch-internal, `relocate_entry`
form), then the upstream request flow runs: `ring_request_alloc` (`gen2_emit_flush`
invalidate), `emit_bb_start` (on 830M/845G the COLOR_BLT TLB eviction, the SRC_COPY of the
batch into the scratch, MI_FLUSH and MI_BATCH_BUFFER_START of the copy, unless
`I915_DISPATCH_PINNED`), the commit (`__i915_request_commit`), `i9xx_submit_request`
→ `__i915_request_submit` (`gen3_emit_breadcrumb`: 16 scratch and 8 seqno stores and
MI_USER_INTERRUPT) → `RING_TAIL`.

**Publication rule (CiukiOS addition, in `__i915_request_submit`):** before the TAIL write
the port calls the upstream `intel_gmch_gtt_flush` (WBINVD and the I830_HIC chipset flush)
and on gen2 **proves the flush completed** (HIC bit 31 clear). Upstream silently gives up
after 1 s; the port instead faults, and the MMIO gate refuses the TAIL write. This keeps
the old gen2 design's rule (publish before TAIL, f7-family-intel-i830.md "Positive heap
ownership") with upstream code doing the flush.

Gen3 (915G): set-up, resume and stop run; **submission is refused (`-EOPNOTSUPP`)** in
round 1: gen3's chipset flush is the IFP page (`intel_i915_setup_chipset_flush`), which
the lease does not name yet (P6 decision 5).

Waiting, retiring and faults: `i915_port_wait` polls the breadcrumb (bounded, `-ETIME`)
and retires in order; a hung engine keeps everything (`destroy` → `-EBUSY`, retry later);
after a publication fault, requests the hardware never received are cancelled once the
engine is proven idle at the last TAIL it got (the role of `reset_cancel`), the ring is
stopped and the lease handed back, and `destroy` returns `-EIO` so the owner stays
quarantined. No GPU reset is admitted: Linux v6.1.100 has none for gen2
(`gt/intel_reset.c` 681-701 `intel_get_gpu_reset` returns NULL below gen3) and uses
`i915_do_reset` (GDRST through PCI configuration space) on 915; the port refuses PCI
configuration writes, and a hung engine stays with the quarantined owner (decision 8).

## 6. Hand-over (intel2d ↔ i915 port)

`intel2d/engine.c`:

1. `intel_engine_handover(engine, &h)`: gen2 with the reserved heap; requires an active,
   unquarantined engine; runs the existing `intel_engine_stop` (sync submission = idle
   proof, ring disabled, `HWS_PGA`/START/HEAD/TAIL/CTL restored, every PTE it wrote
   restored and published); records `HWS_PGA` and `HWSTAM`; marks the engine **handed**
   (start refuses `-EBUSY`, 2D operations refuse, capabilities 0, the owner's
   `runtime_stop` refuses `-EBUSY` so a mode change waits for the port's destroy).
2. The port leases: the window = the heap's GTT entries and pinned pages (all invalid as
   leased; the port refuses a valid entry), the register BAR, the GTT, `HWS_PGA`/`HWSTAM`
   values to put back.
3. `i915_port_destroy`: last request retired (or `-EBUSY`, nothing touched), upstream
   `reset_prepare` (`intel_engine_stop_cs` on gen3, `stop_ring`), ring verified disabled
   and empty, `HWS_PGA`/`HWSTAM` put back, every window entry written back as leased and
   read back, published, `intel_gmch_remove`.
4. `intel_engine_takeback(engine, deadline)`: only after `destroy` returned 0; checks the
   window and the owner's own entries, `HWS_PGA`, `HWSTAM`, ring disabled/empty, chip idle;
   then `intel_engine_start` and the real 2D self-check (fill, copy, read-back). A refusal
   leaves the engine handed. `intel_engine_start` now resets its software TAIL and
   breadcrumb (it did not after a stop; the restart path had never run before).
5. Lease revoked (mode change, display loss): `i915_port_abandon` frees the port's
   software state without any register or GTT access; the owner recovers the hardware by
   its own path.

Window under `3d=probe` (round-1 placeholder, decision 2): `intel_i915_window_bytes` =
fixed objects (16 KiB ring, status page, 256 KiB scratch, intel-gtt scratch page, 256 KiB
batch pool) + three planes of the mode at 32 bpp + 2 MiB textures; reserved by the
existing producer with its guards (`intel2d_adapter_test.c`). Nothing in production calls
the hand-over or the port in round 1: the port object is linked into the kernel image by
`scripts/build_kernel.py` (as the nouveau port, so the canonical build compiles it) but has
no caller until its DRM client exists (P3).

## 7. Retired backend (round 1)

Removed: `src/kernel/drivers/video/intel2d/intel3d.{c,h}`, `intel3d_owner.c`,
`intel3d_probe.c`, `intel_engine_submit3d`, `intel2d_3d_link/live/memory/submit`, the
`accel-intel3d-8086-*.cfg` marker, the boot diagnostic and desktop-presented hooks;
`tests/host/intel3d_test.c`, `intel3d_owner_test.c`, `test_intel3d.py`, the GL harness's
`i830` family (`tests/host/win32/gl/intel_h1.c`, `I830GLTests`, its `GL_KERNEL_FAMILY_I830`
branches); `config/native-layout-classes.json` entries of the deleted files. The host suite
runs `tests/host/test_i915_port.py` in its place. Behaviour: gen2 and gen3 render3d families
are `NOT_IMPLEMENTED`; `3d=probe` reserves the port window only.

## 8. Port plan

| Phase | Content (Linux v6.1.100 unless stated) | Evidence |
| --- | --- | --- |
| **P1 (round 1, done)** | submission core (linked into the kernel, no caller yet): `gt/gen2_engine_cs.c`, `gt/intel_ring.c`, `gt/intel_ring_submission.c`, `gt/intel_ggtt_gmch.c`, `i915_pci.c`, `intel_device_info.c`, `drivers/char/agp/intel-gtt.c`; service layer; seams; intel2d hand-over; old backend retired; Mesa/libdrm sources imported | host model (all gen2 IDs, 915G set-up), i686 object |
| P2 | replace the seams with upstream units: `i915_request.c`, `i915_active.c`, `i915_sw_fence.c`, `i915_scheduler.c`, `gt/intel_timeline.c`, `gt/intel_context.c`, the gen2/3 parts of `gt/intel_engine_cs.c`, `gt/intel_breadcrumbs.c` (polled), `i915_vma.c`, `i915_vma_resource.c`, `gt/intel_ggtt.c` with `drm_mm.c`, `gt/intel_ggtt_fencing.c` (gen2/3 fence registers for tiling), `gem/i915_gem_object.c`, `i915_gem_internal.c`, `i915_gem_pages.c`, `i915_gem_domain.c`, `i915_gem_create.c`, `i915_gem_tiling.c`, `i915_gem_wait.c`, `i915_gem_busy.c`, `gem/i915_gem_execbuffer.c` (relocations, gen2/3), `i915_getparam.c`, the ioctl table of `i915_driver.c`, `intel_uncore.c` gen2 I/O; GEM backing from the window (shmem is the window, decision 1) | host model with libdrm-shaped ioctl sequences |
| P3 | the client: `struct drm_driver` for i915 in `drm.c` (next free private driver id), CONTROL_REF wire carrying the i915 ioctls with copied arguments (`ciuki_drm_ioctl_ref`), `sdk/mesa/drivers/i915` adapter (DRI2, as `nouveau`), libdrm_intel in the SDK recipe, buffer mapping (copies or RAM images as the nouveau port), present through the owner; intel2d `driver.c` builds the lease from its callbacks, hands over at OPEN and takes back at CLOSE/revoke | real Mesa replay (`i830_vtbl.c` packets) through the port into the model; GL harness family restored on the new path |
| P4 | modes beyond the DDX (if any) from `display/` for gen2/3 (CRT/LVDS/DVO/TV encoders), DOS/VGA restore; one display owner with fx-ddx-intel | host + board |
| P5 | interrupts (`i915_irq.c` i8xx/i915 handlers, breadcrumbs) only if measured polling cost requires | board |
| P6 | gen3: MG21 `drivers/i915` + `winsys/i915/drm` on fx-gpuplat's Gallium core, the IFP chipset flush lease, 915GM/E7221 | host + board |
| P7 | qualification: canonical image, acc-t23 gate, boards, tester logs | lead |

## 9. Evidence boundary

Round-1 evidence is **host only**: `tests/host/test_i915_port.py` (ASan/UBSan, leak
detection) runs the port on a command-streamer model (`tests/host/i915_port_test.c`) that
executes the ring, MI_FLUSH, MI_STORE_DWORD_INDEX, MI_USER_INTERRUPT, MI_BATCH_BUFFER_START
and the blits of the CS-TLB workaround and of the 2D owner, and checks the publication rule
at every TAIL write; and the i686 kernel object with the `scripts/build_kernel.py` flags.
It proves command sequence, ordering, publication, ownership and hand-back, **not**
silicon behaviour. QEMU has no Intel gen2/gen3 device model (matrix report, "What QEMU can
and cannot establish"): every hardware claim needs a real board (one per platform row of
section 1) or tester logs, after P3.

## 10. Decisions needed (lead/owner)

1. **GGTT ownership.** Linux's i915 owns the whole GGTT (clears every hole at init,
   enables the GMCH); intel2d's policy keeps the BIOS GTT and leases a window. Round 1
   follows intel2d (window, no enable, no clearing). P2 needs a decision: keep the window
   (GEM backing = the window; `intel_ggtt.c` drm_mm restricted to it) or let the port own
   the GTT after the display owner hands everything over.
2. **Window size and when it is reserved** (round 1: a placeholder at boot under
   `3d=probe`; proposal: reserve at the first DRM OPEN from the owner's pool, sized from
   the client's planes).
3. **Gen3 scope**: 915G/915GM/E7221 are 2004; 945/G33/Pineview (2005+) are outside the
   1998–2004 baseline although MG21 supports them.
4. **0x358e** (852GM variant): Linux supports it, Mesa 7.11.2's table does not
   (classic `IS_GEN2` would treat it as unknown); options: alias to 0x3582 in the adapter
   (a change to report) or leave software.
5. **Gen3 chipset flush**: lease the BIOS IFP page to the port (and verify it is enabled)
   or keep gen3 submission refused until P6.
6. **Shared Linux service layer** with fx-gpuplat (section 2).
7. **830M and 865G**: intel2d refuses them for unproven chipset flush; the upstream port
   runs the same `i830_chipset_flush` and the port proves HIC completion per submission.
   Keep the refusals until a board shows the flush, or admit them under the per-submission
   proof.
8. **Gen3 reset**: whether to admit Linux's `i915_do_reset` (GDRST) on 915G in P6 or keep
   hang recovery to the owner's quarantine (round 1).

## 11. Research consulted

- Linux v6.1.100 (archive above): `gt/gen2_engine_cs.c` (whole file), `gt/intel_ring_submission.c`
  143-149, 173-271, 308-345, 438-445, 976-1001, 1117-1188, 1311-1422; `gt/intel_ring.c`;
  `gt/intel_ggtt_gmch.c`; `gt/intel_ggtt.c` 473-501; `gt/intel_gt.c` 456-466, 650-656;
  `gt/intel_engine_cs.c` 360-375, 1480-1520; `i915_request.c` 605-690, 890-1015;
  `i915_driver.c` 832-859, 1835-1893; `intel_device_info.c` 234-305;
  `gem/i915_gem_execbuffer.c` 3375-3390; `drivers/char/agp/intel-gtt.c` 700-735, 844-880,
  1361-1430 and `intel_gtt_init`, `i830_setup`, `i9xx_setup`, `intel_i915_setup_chipset_flush`.
- Mesa 7.11.2: `configure.ac` 25-31, 1135-1136; `include/pci_ids/i915_pci_ids.h`;
  `drivers/dri/intel/intel_chipset.h` 33-36, 162-172; `drivers/dri/i915/intel_screen.c` 485-515.
- libdrm 2.4.33 `intel/intel_bufmgr_gem.c` (ioctls and `I915_PARAM_*` queries).
- xf86-video-intel 2.21.15 `configure.ac` 227-236.
- Existing CiukiOS designs: [f7-family-intel-i830.md](f7-family-intel-i830.md),
  [intel-ring-gtt-reservation.md](intel-ring-gtt-reservation.md),
  [mesa-drm-port.md](mesa-drm-port.md), the nouveau and agpgart whole-module ports
  (`drivers/video/nv2d/mesa`, `drivers/agp`).
- Windows 98 Resource Kit (read-only): `wrkc24_3.htm` 208 (DIB engine for everything not
  accelerated; acceleration added incrementally), 214 (fallback to the generic driver when
  a display driver fails). No text is copied.

## 12. Round 2 amendment (2026-11-25 05:09)

Directive round 2 (lead, 01:59): the request/timeline/VMA/GEM units in place of the
round-1 stand-ins, on fx-gpuplat's linuxdrm services where they have landed (thin adapter
otherwise, listed), the gen2 classic Mesa client through libdrm_intel to a first rendered
triangle in the host model, the verifier (fx-gpuplat lead decision D5), the intel2d
hand-over; then gen3 on the shared Gallium core. The merge of `wt/beta-img53L` the lead
started here (head `f9b6527e9`) carries fx-gpuplat round 1 only; its rounds 2 and 3
(`4776170b9`, `fe637d3ad`: `drivers/video/linuxdrm`) reached the integration later, so this
round keeps the thin adapters of section 13.

**P2 done: the port is the upstream GEM stack.** `seam.c` is gone. The recipe compiles 57
unmodified `drivers/gpu/drm/i915` units (round 1's 6 plus `i915_request.c`, `i915_active.c`,
`i915_sw_fence.c`, `i915_scheduler.c`, `i915_syncmap.c`, `gt/intel_timeline.c`,
`gt/intel_context.c`, `gt/intel_breadcrumbs.c`, `gt/intel_engine_cs.c`, `gt/intel_engine_pm.c`,
`gt/intel_gt_pm.c`, `gt/intel_gt_requests.c`, `intel_wakeref.c`, `i915_vma.c`,
`i915_vma_resource.c`, `gt/intel_ggtt.c`, `i915_gem_gtt.c`, `i915_gem_evict.c`,
`gt/intel_ggtt_fencing.c`, the GEM object, internal, pages, domain, region, clflush, ww,
create, tiling, wait, busy, throttle, context and execbuffer units, `i915_gem.c`,
`i915_getparam.c`, `gt/intel_gt.c`, `gt/intel_reset.c`, `gt/intel_gtt.c`,
`gt/intel_engine_user.c`, `gt/intel_engine_heartbeat.c`, `gt/intel_gt_buffer_pool.c`,
`gt/intel_renderstate.c`, `gt/intel_workarounds.c`, `intel_uncore.c`, `i915_drm_client.c`,
`i915_sw_fence_work.c`, `i915_cmd_parser.c`, `i915_config.c`, `i915_scatterlist.c`,
`i915_user_extensions.c`), `drivers/char/agp/intel-gtt.c`, `lib/rbtree.c` and
`drivers/gpu/drm/drm_mm.c`: 60 upstream units and 6 glue files in one object exporting
only `i915_port_*`; 284 vendored files, all byte-identical (`UPSTREAM.json` `changes` is
empty). The seam (`i915_port.h`) is now Linux's own interface: `i915_port_create` (the
`i915_driver_probe` GEM/GT subset on the lease: GGTT probe and init ballooned to the
window, the memory regions, `i915_gem_init`/`intel_gt_init`), `i915_port_open`/`close`
(`drm_open`/`drm_release` with `i915_driver_open`/`postclose`), `i915_port_ioctl` and
`i915_port_ioctl_out` (`drm_ioctl` semantics over the `i915_driver.c` 1835-1893 table),
`i915_port_pread` (the DRI2 swap's read), `i915_port_poll`, `destroy`, `abandon`,
`stats`. Glue (each function names the upstream lines it follows): `probe.c` (probe and
teardown order, ballooning, polled breadcrumbs), `drm.c` (the DRM core subset, section
13), `region.c` (`i915_gem_shmem.c`'s region with the leased window as backing: shmem is
the window, decision 1 as proposed; pages cleared on allocation; stolen region empty),
`verifier.c` (below), `excluded.c` (functions of units not compiled: ABSENT, REFUSED,
EXCLUDED).

**Verifier (D5).** `verifier.c` wraps the engine's `emit_bb_start`: execbuffer's batch is
copied through the GTT into a kernel-owned shadow pool, verified there and run from the
shadow (the client can no longer change it). Admitted: the MI no-ops/flush/user interrupt/
batch end, the 2D blits Mesa and the 2D owner use, the gen2 3D state of libdrm 2.4.33's
`decode_3d_i830/1c/1d` plus `_3DSTATE_COLOR_FACTOR_N` (Mesa 7.11.2 `i830_reg.h` 53-54,
`i830_texblend.c` 90-91, absent from the decoder), inline `3DPRIMITIVE`. Refused:
everything else (chaining, stores, register loads, waits, display commands, indirect
vertices). Every address a command names must lie, with the extent it can touch, inside
one GGTT binding of an object of the submitting file that this execbuffer lists.
Round-2 review closed five holes the first version had:

1. **Signed blit pitches.** BR13/BR11 pitches are signed 16-bit (Mesa 21.3.9
   `intel_blit.c` 262-265; Mesa 7.11.2 passes negative pitches for flipped copies,
   `intel_tex_copy.c` 129-133 and `intel_pixel_read.c` 118-121). The first version read
   them unsigned, so a negative pitch could make the hardware write below a client's
   object while the check passed. The scan direction of a negative pitch is not stated in
   the sources consulted (decision 9), so a rectangle is admitted only when it is inside one
   binding under both readings (rows at `base + y*pitch` and at `base + y*|pitch|`); XY
   coordinates with bit 15 set are refused; the arithmetic is 64-bit.
2. **Texture state persists between batches** (gen2 has no context image). Every shadow
   now starts with a 32-dword kernel prologue that loads the four map units with a 1x1 map
   in a kernel-owned scratch page (the pool's first page), disables cube faces and sets
   cartesian coordinates; a client map is checked at each primitive.
3. **Map extents.** The first version allowed `2 x height x pitch`. Now: the whole mip
   chain of `i915_tex_layout.c` `i915_miptree_layout_2d` (the layout Mesa 7.11.2 uses on
   gen2, `intel_mipmap_tree.c` 91-94: `ALIGN(h, 2)` rows per level down to 1x1, so a 256x1
   map reads 18 rows), or for a unit with cube faces enabled or vector coordinates the cube
   layout of `i915_miptree_layout_cube` (127-128: 4 x dim rows of a double pitch), plus the
   widest row of the format. Tiled or fenced maps and tiled 3D buffers are refused (the SDK
   personality never creates tiling).
4. **Pattern size**: `XY_SETUP_BLT`'s pattern is checked for 256 bytes (8x8 at 32 bpp).
5. **Only this execbuffer's objects.** The first version admitted any GGTT binding of the
   file's objects. An object the execbuffer does not list has no guarantee: a `GEM_CLOSE` or
   an eviction can unbind it and reuse its range before the queued batch runs. Before
   `emit_bb_start`, `eb_move_to_gpu` makes every listed object active on the request
   (`_i915_vma_move_to_active` adds `&rq->fence` to the object's reservation,
   `gem/i915_gem_execbuffer.c` 2081-2142, `i915_vma.c` 1866-1925); execbuffer holds their
   locks meanwhile (6.1 validates with `PIN_VALIDATE`, no pin count, `i915_gem_gtt.h` 47) and
   the request keeps them bound until it retires. The verifier now admits only bindings of
   objects whose reservation carries this request's fence. libdrm lists every object Mesa
   relocates against (`intel_bufmgr_gem.c` `drm_intel_gem_bo_process_reloc2`), so Mesa's
   batches are unaffected; the host test adds the refused case.

The host model now executes signed pitches (the linear reading) and the end-to-end test
draws a mip-mapped 2D texture and a cube map with real Mesa: both pass the verifier
(before the `COLOR_FACTOR_N` admission, Mesa's first textured batch was refused, which ends
the client: `intel_batchbuffer.c` 138-140 exits on any execbuffer error).

**Shrinker bookkeeping (round-2 review).** `i915_gem_object_make_unshrinkable/
shrinkable/purgeable` were empty stand-ins while the compiled `__i915_gem_object_set_pages`
(`gem/i915_gem_pages.c` 77-94) links every shrinkable (internal) object onto
`mm.shrink_list`: freed objects stayed linked (a dangling list a later `list_add_tail`
would write through) and `i915_gem_cleanup_early`'s `drm_WARN_ON(shrink_count)` fired at
every destroy. `excluded.c` now reproduces `i915_gem_shrinker.c` 475-588 (list bookkeeping
only; no shrinker is registered, `i915_gem_shrink` frees nothing). Every host scenario now
fails on any upstream `WARN`/`drm_WARN_ON` (generic `WARN` prints a `WARN file:line` record).

**The kernel DRM driver** (`drivers/video/intel2d/i915_drm.{h,c}`, DRM driver id 15 =
`CM_I915_DRIVER_ID`; 11-14 stay the Gallium families of gpu-platform-complete.md 7.3; no
ABI number is used: the id is a convention between the kernel driver and the SDK, as 6-10
are). OPEN: the owner's `begin` (intel2d `intel_engine_handover`, the lease and the
scanout), `i915_port_create`, `i915_port_open`; CONTROL_REF: one Linux i915/core ioctl per
request (`i915_port_ioctl`, out bytes from `i915_port_ioctl_out`), user pointers through the
transport's `drm_user_copy`; `INTEL_I915_SWAP` (wire.h `CM_I915_SWAP`): the back buffer is
read with GEM PREAD (which waits for its rendering) straight into the leased scanout, one
read for a full-width drawable, else one per row, through a sink that accepts only
addresses inside the scanout; CLOSE: `i915_port_close`, `i915_port_destroy` (`-EBUSY` keeps
everything for the next close; a lost lease abandons), the owner's `end` (take-back); a port
fault quarantines the service. The PRESENT kinds are refused (the SDK presents through the
swap, `window_present` 0). It is compiled into the kernel (build_kernel.py) but **no render3d
backend registers it yet**: the owner's platform side is P3 (section 13).

**The gen2 client** (`sdk/mesa/drivers/i915`): the complete Mesa 7.11.2 classic i915
driver (`DRIVER_SOURCES`, unchanged; gen2 runs its `i830_*` context) and libdrm 2.4.33
`libdrm_intel` (`libdrm_intel_la_SOURCES`, unchanged) in the shared classic library
(`sdk/mesa/build.py` FAMILIES, `drivers.c` registry entry `cm_i915_driver`), with a static
DRI2 loader and libdrm personality (`i915.c`: GEM objects of the client as DRI2 buffers,
flink names valid only in the same DRM file, RAM shadows for GEM_MMAP/MMAP_GTT kept
coherent through PWRITE/PREAD, `SET_TILING` answered `I915_TILING_NONE`), the wire
(`wire.c`: one `CIUKI_DRM_CONTROL_REF` per request whose resource is the Linux ioctl number)
and the forced include `platform.h`. Every unit of the family compiles with the CiukiOS
SDK compiler in the native and PE (`opengl32.dll`) profiles; the CiukiOS glue also with
`-Wall -Wextra -Werror` and the 4 KiB frame limit.

**Evidence (host model, `tests/host/test_i915_port.py [--mesa]`).** All four gen2 IDs:
upstream probe and GT init, 67 EXECBUFFER2 with relocations, ring wrap, CS-TLB copy and
pinned paths, faults (stuck HIC, hung engine), refusals, the verifier's 18 refusal cases (10 + 8)
and its texture-state prologue, 915G probe to `i915_init_ggtt`, the intel2d hand-over
chain; end to end: Mesa 7.11.2 i830 through the SDK personality, the copied records and the
kernel DRM driver into the port, a clear, a flat triangle, a mip-mapped texture and a cube
map, `glReadPixels` and the kernel present agree, no fallback, no GL error; 845G and 855GM
hand the real intel2d owner over at OPEN and take it back at CLOSE (2D fill afterwards),
830M and 865G (refused by the 2D owner) on a direct lease. Not evidence: silicon behaviour,
interrupts, real chipset flushes (section 9 unchanged).

## 13. Thin adapters, linuxdrm switch-over, P3 and gen3 (round 2)

Thin adapters this round keeps because fx-gpuplat's linuxdrm layer is not in this merge
base (each is replaced, not extended, when it is):

| Adapter (this port) | Upstream it reproduces | Replaced by (gpu-platform-complete.md on the integration head) |
| --- | --- | --- |
| `i915/drm.c`: `drm_file` alloc/free, GEM handles, flink/open (same-file names only), `drm_ioctl` copies and `drm_ioctl_permit`, `drm_managed` | `drm_file.c` 145-300, `drm_gem.c` 149-915, `drm_ioctl.c` 520-890, `drm_managed.c` | the 18 linuxdrm units (section 11) through `linuxdrm_open/close/ioctl/ioctl_out` (4.1), which `i915_port_open/close/ioctl/ioctl_out` already mirror |
| `lib/rbtree.c`, `drm_mm.c` compiled into the port's object (local symbols) | themselves | linuxdrm's copies (section 5), one per image |
| `intel2d/i915_drm.c` (`struct drm_driver` id 15) | the X server's DRI2 swap; `drm_open`/`drm_release` | `linuxdrm_ciuki_driver` + `linuxdrm_ciuki_register` with a present hook (4.1, 4.8) |
| `i915/port.c` services (locks, waits, work items, allocation, MMIO tokens, GTT gate) | the kernel services | linuxdrm's service header where it covers them; the GTT gate and publication proof stay i915 glue |
| `excluded.c` shrinker bookkeeping | `i915_gem_shrinker.c` 475-588 | the upstream unit, if a shrinker is ever wanted |

The i915 module then registers as a `linuxdrm_module` (`name` "i915", `family` 15, no
TTM/AGP/IRQ/FIRMWARE services; KMS per D3, below) with its own probe glue (`probe.c`).

**P3 remaining** (the production path): the owner's platform file (`i915_port_io` over the
kernel's MMIO, PCI configuration read, GTT and cache services; the window reservation at
OPEN, decision 2; presenter sections; the render3d backend whose `.drm` is
`intel_i915_drm_driver`, admitted only after a hardware probe of this boot, as
`nv2d/mesa_platform.c` does), the self-test check that runs the probe on a board, the GL
harness family on the new path, and the full-stack host test through `drm.c` and the WGL
front end (the current end-to-end test calls the driver's callbacks directly).

**KMS (fx-gpuplat D3).** xf86-video-intel 2.21.15 needs KMS, so on the 2D lane the i915
module becomes the mode provider; fx-gpuplat round 4 publishes the KMS object core. Until
then the port compiles no `display/` unit and the intel2d owner keeps modes (P4).

**Gen3 (P6), not started this round.** Kernel: the engine stays down on 915G until the IFP
chipset-flush page is leased (decision 5); `intel-gtt.c` `i9xx_setup_flush` uses the BIOS
IFP page without a configuration write when its enable bit is set, so the proposal is to
lease that page when enabled and refuse gen3 otherwise; the verifier gains the gen3 3D
state (`i915_reg.h`, `decode_3d_1d` gen3 entries, `LOAD_STATE_IMMEDIATE_1` with S0/S1
vertex buffers through the same binding check). Client: MG21 `src/gallium/drivers/i915`
and `src/gallium/winsys/i915/drm` (57 files, section 3) with libdrm 2.4.110 `intel/` (the pin
fx-gpuplat 7.4 proposes; MG21 needs ≥ 2.4.75), derived into `sdk/gallium/manifest.json`
by re-running the meson oracle with `-Dgallium-drivers=swrast,i915` (7.1), a `cg_family`
`CG_FAMILY_I915` (14) whose `screen_create` calls `i915_drm_winsys_create` on the libdrm
personality, and a gen3 3D model in the host fixture. Evidence: host model, then a 915G
board or tester logs.

**Decision added.**

9. **Negative blit pitches.** The verifier admits a negative-pitch blit only when both
   readings stay inside the client's binding; Mesa's flipped copies (window-system
   `glCopyTexSubImage`, `glReadPixels` with `GL_PACK_INVERT_MESA` into a PBO) use a
   negative pitch from the object's base with rows `y >= 0`, so under the linear reading
   every row after the first lies below the object: they are refused (a copy of one row
   passes) and end the client (`intel_batchbuffer.c` 138-140). Options: keep the refusal; or establish the
   hardware's reading on a board (a probe blit with a negative pitch into a scratch object,
   read back) and admit the one reading it shows. Recommendation: the board probe during
   P7, refusal until then.

Research added this round: Linux v6.1.100 `gem/i915_gem_shrinker.c` 460-588,
`gem/i915_gem_pages.c` 60-94, `i915_gem.c` 1270-1285, `drm_file.c`, `drm_gem.c`,
`drm_ioctl.c`, `drm_managed.c` (the lines in `i915/drm.c`); Mesa 7.11.2 `i830_reg.h`
(266-320, 521-620), `i830_texstate.c` 160-300, `i830_texblend.c` 85-95,
`i915_tex_layout.c` 100-240, `intel_mipmap_tree.c` 85-100, `intel_blit.c` 86-215,
`intel_tex_copy.c` 120-160, `intel_pixel_read.c` 110-160, `intel_batchbuffer.c` 110-145;
Mesa 21.3.9 `src/mesa/drivers/dri/i915/intel_blit.c` 250-320 (signed 16-bit pitch);
libdrm 2.4.33 `intel_decode.c` `decode_3d_1d` (1177-1240); a web search for the Intel
blitter's negative-pitch semantics found only that the field is a signed 16-bit value
(mesa-dev review "intel/isl: Add support for blitter restrictions", 2017-07,
`https://lists.freedesktop.org/archives/mesa-dev/2017-July/164001.html`; Intel Ivy Bridge
PRM Vol 1 Part 4, `https://www.x.org/docs/intel/IVB/IHD_OS_Vol1_Part4.pdf`, BR13), not the
scan direction (decision 9).

**Round-2 closure (2026-11-25 08:38).** Owner `end` semantics, fixed in `i915_drm.h`
to match the code: `lost = 0` after a successful destroy and after a failed
`i915_port_create` (which puts everything back before it returns), so the 2D owner takes the
engine back; `lost = 1` only for a faulted or stranded port (destroy `-EIO`, `-EBUSY`,
`-ENODEV`), after which the owner stays stopped and the service is quarantined. Client
stack: libdrm 2.4.33 `aub_build_dump_ringbuffer` (`intel_bufmgr_gem.c` 1910-1913,
`uint32_t ringbuffer[4096]`) is inlined through `aub_exec` (2138) into
`drm_intel_gem_bo_mrb_exec2`, a 16,500-byte frame on i686 at every execbuffer even with AUB
dumping off; upstream code, unchanged. Native threads have 1 MiB stacks (`sdk/mesa/build.py`
fx-d3dsav note); a Win32 client's stack comes from its PE header's reserve. Recorded for the
stack budget if a desktop path ever links this family. P3 sizing for the next round: the i810 owner's equivalent (`i810/i8103d_owner.c`,
`i8103d_probe.c`, `i8103d_runtime.c`: reservation producer, liveness check of the leased GTT
range, presenter sections, probe worker and qualification) is about 850 lines; the i915
platform side needs decisions 1, 2 and 7 first.

## 14. Round 3 amendment (2026-11-25 09:46)

Directive round 3 (lead, 2026-11-25): decisions 1 (GGTT: the round-2 proposal), 2 (3D
window), 7 (admit 830M and 865G) and 9 (negative-pitch blits as the PRM defines them);
the merge of `wt/beta-img53L`; the move onto linuxdrm's services; P3; then gen3 (P6).
The merge (`git merge --no-commit --no-ff wt/beta-img53L` at `1e9d7c355`, fx-gpuplat
rounds 1-3) applied without conflicts and is not committed. This section records what
changed; sections 1-13 stay as written where it does not say otherwise.

### 14.1 Decision 7: 830M and 865G admitted

The 2D owner admits both chips (`intel2d/engine.c` chip table: no refusal). Linux v6.1.100
drives every gen2 chip with the same `i830_chipset_flush` (`drivers/char/agp/intel-gtt.c`
700-735), and the owner still proves the flush completed at every publication
(`intel_hic_flush`). What the refusal also guarded, the stolen-memory decode, now follows
`arch/x86/kernel/early-quirks.c` exactly (245-324, 354-402; registers
`include/drm/i915_drm.h` 59-95):

| Chip | Stolen size | TSEG | Base |
| --- | --- | --- | --- |
| 830M (3577) | `i830_stolen_size`: GMCH_CTRL GMS 0x20/0x30/0x40 = 512 KiB/1 MiB/8 MiB, local memory refused | `i830_tseg_size`: ESMRAMC 0x91, bit 1 = 1 MiB else 512 KiB | TOM (DRB3 0x63 x 32 MiB) - TSEG - stolen |
| 845G (2562) | as 830M | `i845_tseg_size`: ESMRAMC 0x9e bits 2:1 | TOM - TSEG - stolen (unchanged) |
| 852GM/855GM (3582) | `gen3_stolen_size` | `i85x_tseg_size`: ESMRAMC 0x61 enabled = 1 MiB | DRB3 of 0:0.1 (0x43) - TSEG - stolen (unchanged) |
| 865G (2572) | `gen3_stolen_size` (1-32 MiB) | `i845_tseg_size` (0x9e) | `i865_stolen_base`: TOUD (0xc4) x 64 KiB + TSEG |

The live-lease check compares the same configuration dwords per chip. Host evidence:
`tests/host/intel2d_adapter_test.c` (`stolen_decode`: every rule above, refusals for local
memory, unknown GMS/ESMRAMC values and TOUD 0; the start path of all four gen2 chips),
`tests/host/intel2d_test.c` (the 830M and 865G run the whole 581-scenario battery);
the Mesa end-to-end test hands the real 2D owner over on all four gen2 IDs. Board
evidence (the flush on 830M/865G silicon) is P7.

### 14.2 Decision 9: blit pitches as the Intel BLT documentation defines them

No gen2 (830-865) programmer's manual is public. The two Intel documents that bracket the
BLT engine of gen2 are:

- *Intel 815 Chipset: Graphics Controller Programmer's Reference Manual*, order number
  298237-001, July 2000 (gen1; the address-register blits gen2 keeps): BR13 and BR11
  (12.3.14, 12.3.12): "the signed memory address offset value by which the destination
  address originally specified in the Destination Address Register is incremented or
  decremented as each scan line's worth of destination data is written" (likewise for the
  source); SRC_COPY_BLT (12.2.10): "The source and destination pitches can be either sign";
  BR09: "the starting pixel address of the destination data". Retrieved from
  `https://vgamuseum.info/images/doc/chipset/intel_815_prm.pdf` (SHA-256
  `b6f6d4be4e19e457b3ffa5f3a6137970824abc330e05a4570b8c641e3f4bd678`).
- *Intel Open Source HD Graphics PRM, Broadwell, Volume 10: Blitter*, IHD-OS-BDW-Vol
  10-11.15, revision 1.2 (the XY commands, unchanged in form since gen2): "2D (XY) BLT
  Instructions" (p. 33): "Destination pixel address = (Destination Base Address +
  (Destination Y coordinate * Destination pitch) + (Destination X coordinate * bytes per
  pixel))" and the same for the source; "BLT Programming Restrictions" (p. 31): "Either of
  the pitches can be programmed to a negative value if required to do mirroring"; p. 30:
  XY_PIXEL_BLT, XY_TEXT_BLT and XY_TEXT_IMMEDIATE_BLT "(Negative Stride (=Pitch) Not
  Allowed)". Retrieved from
  `https://cdrdv2-public.intel.com/690807/intel-gfx-prm-osrc-bdw-vol-10-blitter.pdf` (SHA-256
  `a01a89f36c39dc543a7734871419149a3a44860eebbfe2915eead1cbb0180273`). The 965/G45 volumes
  on x.org refused the automated fetch (HTTP 403).

Reading adopted by the verifier (`verifier.c` header):

1. **Address-register blits** (COLOR_BLT, SRC_COPY_BLT): row j of an operand lies at
   `address + j * pitch` with the signed pitch (i815 PRM, explicit).
2. **XY blits** (XY_COLOR_BLT, XY_SRC_COPY_BLT): an operand covers the rows `[Y1, Y2)` of its
   surface at `base + y * |pitch|`; the sign of the pitch reverses the scan-line order
   (mirroring, or a backward copy when both are negative). This is the reading the
   upstream driver relies on: Mesa 21.3.9 `src/mesa/drivers/dri/i915/intel_blit.c` 212-216
   ("the rectangle within that miptree will be inverted (including scanline order) when
   copying") with 276-284 (`src_y` the rectangle's top row, the base the miptree's start,
   the pitch negated), as Mesa 7.11.2 `intel_tex_copy.c` 129-133 does for window-system
   reads. Taking the p. 33 formula with the signed pitch on Y as the hardware's address
   would put every flipped copy Mesa ever emitted below its source object; the classic
   i915 driver shipped that path through Mesa 21.3, so the formula's Y term is read with
   the rectangle's rows. A board measurement can confirm it (P7); the lead ruled out a
   probe-gated refusal.
3. XY_SETUP_BLT with a negative pitch is refused (the text blits it serves do not allow
   one).

Evidence (host): the verifier's refusal cases (rectangle past the object's end with a
negative source or destination pitch; COLOR_BLT rows below the object; the text-blit
setup) and admissions (Mesa's flipped copy from the object's start; COLOR_BLT inside);
the model executes the reading (`i915_gpu_model.h`, a negative-pitch operand starts at its
last row); the Mesa end-to-end test now runs a real `glCopyTexSubImage2D` from the window
(Mesa 7.11.2's flipped blit, one mirrored XY_SRC_COPY_BLT per chip) and checks the texels
are the right way up.

### 14.3 Decision 2: the 3D window

Sources: Linux v6.1.100 `gt/intel_ggtt.c` 549-560 ("Let GEM Manage all of the aperture",
one guard page at its end) and 625-635 (holes cleared to the scratch page), 94-98 (the
colour guard page between nodes of different colours on gen2/gen3), `i915_gem.c` 92-112
(`GET_APERTURE`: `aper_size` = the GGTT, `aper_available_size` = it less reserved and
pinned), `i915_vgpu.c` 148-206 (balloons count in `ggtt->vm.reserved`),
`drivers/char/agp/intel-gtt.c` 533-542 (gen2 aperture 64/128 MiB from GMCH_CTRL);
xf86-video-intel 2.21.15 `src/sna/kgem.c` 1261-1286 (the DDX sizes its working set from
the kernel's `GET_APERTURE`: 3/4 of it, halved below gen 3.3).

Rule as built:

- **Size**: the window is the part of the aperture Linux's GEM would manage less what the
  display owner keeps: the longest run of invalid GTT entries below the owner's own entries
  (`intel2d/engine.c` `free_run`); the firmware's and the scanout's valid entries are never
  adopted (decision 1). The port balloons the rest of the GGTT and counts the balloons in
  `vm.reserved` as `vgt_balloon_space` does, so `GET_APERTURE` reports the window as the
  available aperture, the figure libdrm_intel (`intel_bufmgr_gem.c` `gtt_size`) and the DDX
  size their batches from. The guard comes from upstream: the colour adjustment leaves a
  scratch page between an object and a balloon.
- **When**: found and reserved at the hand-over (`intel_engine_handover`, DRM OPEN or the
  hardware probe: the 3D owner loads), released at the take-back (`intel_engine_takeback`
  checks every window entry is invalid again). It is never taken from a running 2D owner:
  the entries below the owner's own are never the owner's, and a board without a free run
  answers `-ENOSPC` before the 2D ring is stopped. The boot-time window of `3d=probe`
  (`intel_i915_window_bytes`, the heap in the 2D owner's allocation) is retired: intel2d
  reserves only its own 25 pages at boot.
- **Pages**: Linux gives an object shmem pages when it first needs them; the port does the
  same through the owner's `run_alloc` (one physically contiguous, pinned, zeroed run per
  object: CiukiOS has no vmap of page lists, and a pinned map of an object needs one linear
  range; the contract of linuxdrm's `dma_alloc_run`, gpu-platform-complete.md 12.1). Runs
  go back with the object; `ram_pages` bounds what the port holds at once (the system
  region's size). The kernel platform sets it to the render3d resident ceiling
  (`R3D_RAM_LIMIT`, 32 MiB), the budget linuxdrm applies until measured (gpu-platform-complete.md
  4.4, 12.2), or the window if smaller. A lost or faulted port never gives its runs back
  (the hardware may still use them): the platform keeps them claimed and pinned and records
  them.
- **Floor**: the GT pins its ring, status page, 256 KiB gen2 scratch and the verifier's
  256 KiB shadow pool with `i915_ggtt_pin`, which retries `-ENOSPC` for ever (`i915_vma.c`
  1580-1603). A window or page budget below 256 pages is refused with `-ENOSPC` before any
  upstream code runs.

Upstream quirk recorded: `intel_gtt_init`'s error path frees `intel_private.scratch_page`
after a failed scratch allocation, and that static still names the previous port's page
(`intel_gmch_remove` does not clear it). The port ignores (and records) a free of a page it
did not give out.

### 14.4 linuxdrm

- **N5 resolved for i915 on the client side.** The SDK personality
  (`sdk/mesa/drivers/i915/i915.c`) now serves the DRI2 names inside the process:
  `GEM_FLINK` gives a process-local name, `GEM_OPEN` of it answers the object's own handle
  with a reference, `GEM_CLOSE` drops references and only the last one reaches the kernel.
  No global name is created, so the gen2 client runs on a kernel that refuses
  `GEM_FLINK`/`GEM_OPEN` (linuxdrm). Host evidence: the Mesa end-to-end test asserts that
  neither ioctl reaches the kernel (106 ioctls per run, 7 fewer).
- **Services**: of TTM, DMA, IRQ and firmware, gen2/gen3 i915 uses only pages: v6.1.100 i915
  backs these generations with shmem objects (TTM serves local memory on discrete parts),
  runs without interrupts here (polled, P5) and loads no firmware (no GuC/HuC/DMC before
  gen9). The page contract is now linuxdrm's `dma_alloc_run`, so the port takes the layer's
  page service unchanged when it moves.
- **Not moved this round**: compiling the 60 upstream units against
  `linuxdrm/include/ciuki_linuxdrm.h` replaces the port's own Linux service layer (48
  one-line `linux/` headers of the port have no linuxdrm counterpart; `struct page`,
  locks, waits and fences become the layer's) and its `drm.c` core with the layer's 18
  units, and links the result with `combine_module`. The layer's kernel platform
  (`linuxdrm/kernel.c`) and build step reached the integration with fx-svga round 4
  (`4d17b0a4c`) after the merge base of this round, so the switch is the next round's
  first item, on that head. The thin adapters of section 13 stay until then.

### 14.5 P3: production wiring

- `intel2d/i915_platform.c` (kernel): the port's services over the owner's leases
  (`intel2d/i915_platform.h`, implemented in `driver.c`: register reads/writes of the
  gen2 register lease, GTT entries, configuration reads of the GPU and host bridge,
  CLFLUSH, the clock, the hand-over and the take-back through `fbdev_accel_probe`), page
  runs from the PMM (below 1 GiB, no foreign cache alias, `MM_DMA`, `mm_pin` per run with
  the display generation), the owner's `begin`/`end`, presenter 3D sections around every
  operation that reaches the engine (as nv2d's mesalock), and a DRM-only render3d backend
  (`.drm = &intel_i915_drm_driver`, no native features, no VRAM heap) qualified only after
  this boot's hardware probe. The gen2 family is `R3D_UNQUALIFIED` with that backend; gen3
  stays `R3D_NOT_IMPLEMENTED`.
- **Hardware probe** (`intel_i915_probe`, the display driver's `qualify_3d`, run by the
  self-test check `3d`): hand-over, `i915_port_create`, `i915_port_selftest` (port glue
  `i915/selftest.c`: one DRM file, GEM_CREATE, PWRITE, EXECBUFFER2 with a relocation,
  GEM_WAIT and PREAD of two COLOR_BLT batches through the verifier, the pixels compared),
  destroy, take-back with the 2D self-check. Without it every OpenGL client keeps the
  software provider. The self-test record is now `driver_probe=<e> driver=<id>` (it named
  nouveau only).
- Host evidence: the probe on the port (hand-over scenario: two verified batches read back;
  a stuck chipset flush fails it and the port reports the fault at destroy). The platform
  file itself is compiled with the kernel flags only (it calls the PMM, pinning, presenter
  and registry services); its behaviour needs the kernel (QEMU has no gen2 device) or a
  board.
- **Not done this round**: the GL harness family on the new path (the full-stack test
  through the production WGL front end, `sdk/mesa/device.c`, `drm.c` and DRM driver 15, as
  `tests/host/test_mesa_nouveau_wgl_kernel.py` does for nouveau). The current end-to-end
  test drives the same Mesa driver, personality, wire and kernel driver from `cm_create`.

### 14.6 Gen3 (P6): not started

Inputs located: Mesa 21.3.9 (`mesa-21.3.9.tar.xz`, SHA-256 `91fe6f20…cd8b5c`) and libdrm
2.4.110 (`libdrm-2.4.110.tar.xz`, SHA-256 `eecee4c4b47ed6d6ce1a9be3d6d92102548ea35e442282216d47d05293cf9737`)
in the lead's download cache; `src/gallium/drivers/i915` (51 files) and
`src/gallium/winsys/i915/drm` (6 files). Plan unchanged from section 13 (IFP page lease
when the BIOS enabled it, gen3 verifier tables from `i915_reg.h` and libdrm's
`decode_3d_1d`, the Gallium family `CG_FAMILY_I915` with libdrm 2.4.110 `intel/` through
`derive_manifest.py`, a gen3 model). Evidence: host, then a 915G board or tester logs.

### 14.7 Evidence boundary

Unchanged (section 9): host model and i686 compiles only. Nothing here is silicon evidence:
the 830M/865G flush, the window's size on real BIOS GTT layouts, the page budget's
adequacy for games, the XY negative-pitch reading and the probe itself need a gen2 board
or tester logs (P7).

## 15. Round 4 amendment (2026-11-25 14:17)

Directive section "Round 4" (2026-11-25 10:20): the merge of the integration head
(`47282ee40`, `wt/beta-img53L`: linuxdrm's kernel platform from fx-svga round 4, fx-r300,
fx-legacydrm), the full linuxdrm switch, the full-stack WGL host test, the 3D RAM budget,
then gen3 (P6). The merge ran `--no-commit` and is staged; this round's work is on top.

### 15.1 The module on the shared layer (the switch)

The i915 port is now a whole module of `src/kernel/drivers/video/linuxdrm` (fx-gpuplat;
`gpu-platform-complete.md` sections 4, 5, 12), built and linked as fx-svga's vmwgfx:

- **Units**: the 58 upstream units of `intel2d/i915/build.py` (57 of
  `drivers/gpu/drm/i915`, `drivers/char/agp/intel-gtt.c`) compile against the layer's
  `ciuki_linuxdrm.h` with the family overlay `include/ciuki_i915_overlay.h` forced first
  (`-include`). `lib/rbtree.c` and `drivers/gpu/drm/drm_mm.c` left the recipe: the layer
  compiles them once (both are byte-identical in the two imports; the test checks it).
  `scripts/linuxdrm_combine.py combine_module` links the module against the layer
  library's renamed names; the i686 object exports only `i915_port_*` and needs only the
  layer's names (`linuxdrm__*` and the seam `linuxdrm_bind/call/close/get_stats/ioctl/open/
  parent_device/poll/quarantined/unbind`) and the kernel's `memcpy memset memmove memcmp
  strlen strcmp` and stack protector. `scripts/build_kernel.py` builds it after the layer
  library (it was built before it, on its own services).
- **Retired** (the thin adapters of section 13): `i915/port.c` (the Linux services: arena
  allocator, strings, printf, timers, work items, RCU, xarray/idr/radix tree, dma-fence,
  dma-resv, waits), `i915/drm.c` (the DRM core subset: files, handles, GEM objects, the
  ioctl table walk, names), `include/ciuki_i915_linux.h` with its five companion
  `ciuki_i915_*.h` headers and 124 one-line `linux/`/`asm/`/`trace/`/`uapi/` headers, the
  port's private `struct i915_port_file`
  and `i915_port_open/close/ioctl/ioctl_out`, and `intel2d/i915_drm.c` (the owner's private
  DRM driver id 15 with its `INTEL_I915_SWAP` command). Kept: 28 headers under `i915/include` that only
  redirect a Linux header name the layer does not carry to the overlay.
- **Overlay** (`ciuki_i915_overlay.h`, 883 lines; implementations in `i915/glue.c`): only
  what the layer lacks and gen2/gen3 i915 needs: the PCI functions of the lease and their
  configuration reads, the MMIO gate (`readl`/`writel`/`ioremap` cookies through the
  owner's lease: the TAIL publication proof, the GTT window), CPU cache operations of
  non-snooping GPUs (`clflush_cache_range`, `wbinvd_on_all_cpus`, `drm_clflush_*`, which
  the layer's coherent-page modules do not need), the module's page record
  (`pfn_to_page` of frames the module holds), hrtimers over the layer's timers, tasklets
  run at once, address-hashed wait queues for `wake_up_var`, `cmpxchg64` without a
  libatomic call on i686 (`i915_active.c` 263: the 8-byte operand is 4-byte aligned there),
  Kconfig defaults, `i915_modparams`, `llist_add_batch` and small library helpers.
- **Seam** (`i915_port.h`, `i915/device.c`): `i915_port_create` binds the module
  (`linuxdrm_bind`); its probe glue runs `i915_module.c`'s init functions and the upstream
  probe subset (`probe.c`: `i915_driver_create` with `devm_drm_dev_alloc` on the
  function's `struct device` below the layer's parent, early probe, MMIO, GGTT ballooned to
  the window, regions, `i915_gem_init`, `intel_gt_init`, the polled interrupt
  `request_irq(0, ...)` = the layer's polled mode, `intel_engines_driver_register`), then
  `drm_dev_register`. Clients are layer files (`linuxdrm_open/ioctl/close` on
  `i915_port_device`). `i915_port_destroy` proves the GT idle and unbinds (the module's
  remove: `drm_dev_unregister`, the upstream teardown, the window put back, the function's
  devres = `drm_dev_put`, `destroy_workqueue`, module exits). The `struct drm_driver` is
  `i915_driver.c` 1812-1938 minus what the port does not provide (KMS, syncobj, PRIME, dumb
  buffers, mmap; the ioctls of units not compiled are NULL entries, which upstream
  `drm_ioctl` answers `-EINVAL`).
- **Failure classes**: a probe that returns an error is a bounded failure (the probe glue
  ran the upstream teardown, the layer released the bind; after a gate fault no request had
  started, so nothing is retained, `-EIO`); a probe the layer unwound (BUG, hung wait)
  leaves the device quarantined and retained (`-EIO`, the port record kept). A lost lease:
  `i915_port_abandon` quarantines the layer device with `BUG()` inside a layer operation,
  so no module code runs again and everything stays retained.
- **Pages**: the system region's objects (`region.c`) take the layer's pages as
  `gem/i915_gem_internal.c` takes them (v6.1.100 35-120): the largest order that fits the
  remaining pages, lower orders when a run is refused, one scatterlist entry per run.
  Round 3's one-contiguous-run-per-object rule is retired: no CPU path of these objects
  needs a linear map (pread/pwrite and relocation map page by page, the verifier copies
  batches page by page), and the kernel platform has no `vmap` (12.9).
- **intel-gtt.c state across binds**: `intel_private` is the module's static state and
  outlives a remove (Linux keeps it across an unbind/bind: `intel_gmch_remove` does not run
  `driver->cleanup`, and `intel_i9xx_setup_flush` returns at once when the flush page is
  set). The glue's ioremap cookies and the gen3 flush page therefore live as long as that
  state (`glue.c` `module_maps`, `module_ifp_page`). Its error path tears down a stale or
  NULL scratch page (`intel_gtt_teardown_scratch_page` after `intel_gmch_remove` left the
  pointer): the one upstream change of the port, a listed patch applied to a copy
  (`intel2d/i915/patches/0001-intel-gtt-scratch-page-teardown-once.patch`,
  `third_party/linux-i915-6.1.100/PATCHES.md`), replacing round 3's glue tolerance
  (14.3). Linux reaches it on a rebind with a failed page allocation; CiukiOS binds at
  every hand-over.

### 15.2 Shared-layer changes this lane needs (for fx-gpuplat)

Two changes to `src/kernel/drivers/video/linuxdrm`, both Linux semantics the layer lacked;
they are in this lane's diff and must be coordinated with fx-gpuplat:

1. `include/ciuki_linuxdrm.h` `struct irq_work` gains the member `node` (Linux's
   `struct __call_single_node` of `include/linux/smp_types.h`), appended:
   `i915_request.c` chains its execute callbacks on `work.node.llist`
   (`__notify_execute_cb`, `__await_execution`). The layer's queue keeps using `entry`.
2. `port.c` `kmem_cache_*` honour `SLAB_TYPESAFE_BY_RCU` (`include/linux/slab.h`
   v6.1.100 90-131): a freed object's memory is released by an RCU callback at the
   layer's next grace point, so a reader inside `rcu_read_lock` may still dereference an
   object freed under it. The i915 request caches rely on it
   (`gt/intel_breadcrumbs.c` `signal_irq_work` walks `ce->signals` with
   `list_for_each_entry_rcu` while a signalled request is put): without it ASan reported a
   heap use-after-free there on the first wait. `kmem_cache_destroy` of such a cache runs
   the pending callbacks first (`mm/slab_common.c` `rcu_barrier()`).

`tests/host/test_render3d.py` `test_target_objects` now leaves the layer's library units to
their recipe (it compiled a changed `linuxdrm/port.c` with the plain kernel flags);
`adapter.c` and `kernel.c` stay in its list.

### 15.3 Production wiring on the layer's adapter

`intel2d/i915_platform.c` follows the vmwgfx and radeon KMS owners: the render3d backend
is DRM-only with `.drm = &linuxdrm_ciuki_driver` (the layer's CiukiOS adapter), qualified
after this boot's hardware probe, and registers a `linuxdrm_ciuki_owner` at attach:

- `reserve` (drm.c, before the first client's OPEN): inside one presenter 3D section the
  owner hands the engine over (`intel_engine_handover`) and `i915_port_create` binds the
  module on that lease; `owner.device` is the bound device. `unreserve` (after the last
  CLOSE): `i915_port_destroy` (unbind) in a section, then the take-back through the
  owner's activation path. A destroy that cannot prove the engine idle keeps the module
  bound (retried); a lost or quarantined module keeps the owner stopped and the layer's
  pages retained.
- `layout`: the client's `ciuki_drm_info` with family 15 (the classic Mesa 7.11.2 i915
  driver, `sdk/mesa/drivers/i915/wire.h` `CM_I915_DRIVER_ID`) and the DRI2 buffer pitches.
- `present_bo` (the adapter's `CIUKI_DRM_IOCTL_PRESENT`, the X server's DRI2SwapBuffers):
  the module's `GEM_PREAD` (`i915_gem_pread_ioctl` waits for the object's rendering) writes
  the client's rows straight into the leased scanout at (0,0), inside a section; the
  "user" sink accepts only the scanout's visible rows. The SDK's swap sends this request
  (`CM_I915_PRESENT`, a private copy of the abi.h record the test checks); the private
  `CM_I915_SWAP` (0xa0) is gone.
- The hardware probe (`intel_i915_probe`, self-test check `3d`): the same load path, then
  `i915_port_selftest` (two COLOR_BLT batches through a layer file, the verifier and the
  ring, read back), unbind, take-back.
- The WBINVD of the port reaches the CPU through the owner (`driver.c`
  `intel2d_i915_wbinvd`), as CLFLUSH already did, so the platform file has no inline
  assembly and the host tests compile it unchanged.
- Presenter sections: the load, unload and present run in one; client ioctls run through
  the adapter without one, as the vmwgfx and radeon KMS families' do (the 2D engine is
  stopped while handed, its acceleration answers `-EIO`, the presenter draws with the
  CPU). Round 3 wrapped every port call in a section; that serialisation is the owner's
  only for the operations that touch the scanout or the hand-over now.

### 15.4 3D RAM budget (lead decision, round 4)

`ram_pages` = the aperture in pages (the GTT size upstream sizes for the chip: on
gen2/gen3 the GGTT is the aperture, `gt/intel_ggtt.c` `i915_ggtt_probe_hw`,
`intel-gtt.c` 518-549 `intel_gtt_mappable_entries`: gen2 64 or 128 MiB from
`I830_GMCH_CTRL`, gen3 the GMADR BAR length, 128 or 256 MiB on 915G/945G), at most a
quarter of physical RAM (`pmm_total_usable() / 4`, the kernel's usable pages; the direct
map uses RAM below 768 MiB, `hardware-baseline.md` contract issue 2). It is
`linuxdrm_owner.ram_budget`, which the layer's page service enforces (`linuxdrm/mem.c`
`budget_pages`), and replaces round 3's 32 MiB `R3D_RAM_LIMIT`. Figures:

| Usable RAM | quarter | aperture 64 MiB (gen2) | aperture 128 MiB (gen2/gen3) | aperture 256 MiB (gen3) |
| --- | --- | --- | --- | --- |
| 64 MiB (F0–F2 scope target) | 16 MiB | 16 MiB | 16 MiB | 16 MiB |
| 128 MiB (reference gate) | 32 MiB | 32 MiB | 32 MiB | 32 MiB |
| 256 MiB (qemu-e500 twin) | 64 MiB | 64 MiB | 64 MiB | 64 MiB |
| 512 MiB (qemu-t23/-desktop-2002 twins) | 128 MiB | 64 MiB | 128 MiB | 128 MiB |
| 768 MiB and more (direct-map limit) | 192 MiB | 64 MiB | 128 MiB | 192 MiB |

Measured on the host model (`pages_peak`): the GT's own pinned objects (16 KiB ring, the
status page, the 256 KiB gen2 scratch, the verifier's 256 KiB shadow pool) and the probe's
two objects peak at 136 pages (544 KiB); the module's floor stays 256 pages (section 14.3).
A game's working set on hardware is tester-log evidence (P7).

### 15.5 Full-stack WGL host test

`tests/host/test_mesa_i915_wgl_kernel.py` (`mesa_i915_wgl_kernel_test.c`), an i686 build
(the i915 wire names its argument records by 32-bit addresses, as on CiukiOS; the
`test_mesa_ref_wire.py` libraries): the production WGL front end (`sdk/win32/opengl32`),
`sdk/mesa/device.c`, Mesa 7.11.2 i915 and libdrm 2.4.33 through the wire, the production
transport's copies, `drm.c` (reserve before OPEN, unreserve after CLOSE), the layer's
adapter, `intel2d/i915_platform.c`, the module on the layer and the 855GM model, with the
real intel2d engine handing over and taking back. Scenarios: the hardware probe, the
windowed refusal (no `present_window`: software provider), frames with two texture units
presented into the scanout, read-back, a share group, close = unbind + take-back, single
buffer (`glFlush` presents the front), the software provider without qualification.
`test_i915_port.py --mesa` keeps the four-chip `cm_create` end to end on the same
production path (adapter + platform).

### 15.6 Gen3 (P6): client, verifier, flush page, model

**Client** (Gallium, `CG_FAMILY_I915` = 14, `sdk/gallium/i915.c`): Mesa 21.3.9
`src/gallium/drivers/i915` (`libi915`, 26 units) and `src/gallium/winsys/i915/drm`
(`libi915drm`, 4 units), unchanged, on libdrm 2.4.110 `libdrm_intel` (6 units of
`intel/meson.build`, unchanged, the intel subset of `third_party/libdrm-2.4.110`, one tree since round 9) and the module's one
libdrm personality (`sdk/gallium/libdrm.c`); screen creation as Mesa's static DRM target
(`drm_helper.h` 76-88). Glue decisions, each with its source:
- Chips (lead decision 3): 915G 0x2582, 915GM 0x2592, 945G 0x2772, 945GM 0x27a2, probed
  before upstream code runs (`drmGetVersion` "i915", `I915_PARAM_CHIPSET_ID`,
  `I915_PARAM_HAS_EXECBUF2`: without it `drm_intel_bufmgr_gem_init` returns NULL,
  `intel_bufmgr_gem.c` 3611-3618, which the winsys dereferences). The kernel admits the
  same four (`i915/device.c` `gen3_id`): E7221 0x258a (with the 915G in Linux's table,
  not taken by the Gallium screen) and 945GME 0x27ae are refused before the bind.
- Maps: no client mapping of the aperture or GTT (`gpu-platform-complete.md` 4.3). The
  winsys maps with `drm_intel_gem_bo_map_gtt`; the family serves `GEM_MMAP_GTT` with a
  map token, `CG_DRM_IOCTL_MAP` of it with a process-local shadow, `CG_DRM_IOCTL_UNMAP`
  ends it, none reaching the kernel; shadows go to the kernel with `GEM_PWRITE` before the
  next request that names the object and come back with `GEM_PREAD` after a GPU write;
  libdrm's VMA cache is 0 (`intel_bufmgr_gem.c` 3047-3056) so a mapping is live exactly
  while libdrm uses it; a writer mapped across batches (the vertex buffer) uploads only the
  4 KiB blocks that differ.
- Tiling: never (`buffer_create_tiled` asks for `I915_TILE_NONE`, `i915_winsys.h`
  147-156); a tiled `SET_TILING` is refused before the kernel.
- Present: one `CG_DRM_IOCTL_PRESENT` (the adapter's PRESENT) names the frame's linear
  colour object after a fence wait; `-ENOTTY`/`-EOPNOTSUPP` falls back to a read-back.
- Context destroy unbinds the vertex buffers first (`i915_destroy` never releases the
  references `i915_set_vertex_buffers` keeps: 512 KiB per destroyed context otherwise).
- Upstream leaks measured and suppressed by name in the host test (r300 precedent), not
  patched: `i915_delete_fs_state` keeps the draw module's copy (`i915_state.c` 591-603),
  `i915_create_vs_state` the converted TGSI tokens (622), `i915_destroy` the two transfer
  slab pools (`i915_context.c` 137-166). Decision for the lead (patch or keep).

**Chipset flush** (lead decision 5, upstream unchanged): `intel-gtt.c`
`intel_i915_setup_chipset_flush` (1015-1036) reads `I915_IFPADDR` (0x60) of the host
bridge: a firmware-enabled page is used as is; otherwise
`intel_alloc_chipset_flush_resource` (`pci_bus_alloc_resource`) takes the page the
platform reserved (`i915_port_config.ifp_bus`) and the enable write `page | 1` is the one
configuration write the gate admits for it. `i9xx_chipset_flush` writes the page through
the gate (`io->ifp_write`); a TAIL that starts work is published only when a flush-page
write happened during its flush (`glue.c` `flush_proven`). Without a page the probe stops
before `intel_gt_init` (GEM only, no engine, no request can be published). The page and
its cookie live with intel-gtt's static state (15.1). The GDRST reset writes of decision 8
are admitted by the same gate (request and release); Linux's gen3 reset path
(`intel_reset.c` `i915_do_reset`) is the only user.

**No context image**: Linux 6.1.100 gives gen2 and gen3 render engines no hardware
context (`gt/intel_engine_cs.c` 314-318: size 0), so every 3D state register keeps the
previous batch's value, possibly another client's; Mesa 21.3.9 re-emits all state at the
start of each batch (`i915_flush.c` 82-85). The gen3 verifier therefore starts every
shadow with a 112-dword kernel prologue (448 bytes): all 16 maps as 1x1 maps in the
kernel's scratch page, sampler n bound to map n, a program that samples nothing
(`MOV oC, C0`), `LOAD_STATE_IMMEDIATE_1` S5 = S6 = 0. Decision for the lead: the cost per
batch.

**Gen3 verifier** (`i915/verifier.c`, D5; no gen3 PRM is public: the encodings are what
the upstream driver programs and the upstream decoder reads): MI `MI_NOOP`,
`MI_USER_INTERRUPT`, `MI_FLUSH`, `MI_BATCH_BUFFER_END` only (libdrm 2.4.110
`intel_decode.c` decode_mi 224-300); the 2D table and checks of gen2 (decision 9);
one-dword 3D states of `opcodes_3d` (2540-2600) and the gen3 0x1c states (588-616);
0x1d states of decode_3d_1d (1266-2240, lengths there): `BUFFER_INFO` (tiled/fenced
refused, Mesa 21.3.9 `i915_reg.h` 92-102), `DEST_BUFFER_VARIABLES`, `DRAWING_RECTANGLE`,
`SCISSOR_RECTANGLE`, `CLEAR_PARAMETERS`, `LOAD_STATE_IMMEDIATE_1` (S0-S7, 312-416),
`MAP_STATE` (675-757), `SAMPLER_STATE` (760-823), `PIXEL_SHADER_PROGRAM` (455-660) and
`_CONSTANTS`, and the data-only entries valid on gen3; `LOAD_INDIRECT` only when it loads
no state (Mesa's one-dword invariant, `i915_state_emit.c` 90-93); `3DPRIMITIVE` inline
only (Mesa draws through the draw module's render stage, `i915_context.c` 218-222),
types 0-8 and CLEAR_RECT. Per primitive: colour buffer and drawing rectangle set in this
batch, the depth buffer too when S6/S5 depth or stencil test/write or a depth/stencil
CLEAR_RECT need it, the rectangle narrowed to what the buffers cover. Texture reads: the
program's sampler declarations and `SS3_TEXTUREMAP_INDEX` decide which map is read and
as what (a TEX on an undeclared sampler is refused); each map must lie inside one client
binding with the extent of Mesa 21.3.9's layout for the chip (`i915_resource_texture.c`
915 2D/3D 361-431, 945 2D/3D 462-580, cubes 325-353 and 642-700; NPOT maps one level,
`i915_state_sampler.c` 294-303; otherwise up to MS4 MAX_LOD, quarter levels rounded
up); tiled maps and the MS4 layout bit are refused. Every refusal is `-EACCES` without a
fault.

**Gen2 verifier amendment** (found by the WGL test): a gen2 map's chain ends at the
deepest level its sampler can address: TM0S3's maximum-LOD field (855GM/865G quarter
levels at bit 3, rounded up; 830M/845G whole levels at bit 5; Mesa 7.11.2
`i830_texstate.c` 259-276, `i830_reg.h` 606-611) plus TM0S2 BASE_MIP_LEVEL (588; Mesa
programs 0; their interaction is not publicly documented, so the sum is the safe
reading); with MIPFILTER_NONE (591-595; Mesa's GL_NEAREST/GL_LINEAR minification,
`i830_texstate.c` 195-202) only the base level, although Mesa writes the object's whole
chain into the LOD field (`texobj.c` 491-493). A refused map logs its state for tester
logs.

**Gen3 model** (`tests/host/i915_gpu_model.h`): the gen3 publication rule (a TAIL that
starts work follows a flush-page write), `BUFFER_INFO`, `DEST_BUFFER_VARIABLES`,
`DRAWING_RECTANGLE`, `LOAD_STATE_IMMEDIATE_1` S1/S2/S4/S6, 2D 32-bit maps and samplers
(nearest, wrap), the pixel program subset (DCL, NOP, MOV, ADD, MUL, MAD, TEXLD, TEXLDP
with swizzles, negation, saturation and masks) and inline TRILIST/TRISTRIP/TRIFAN/POLY/
RECTLIST into 8888/565 buffers. Depth test and blending are a model error, never a
silently wrong picture.

**Not wired this round**: the production gen3 platform. `intel2d` hands over only gen2
engines (`intel_engine_handover` requires a gen2 chip) and the gen3 render3d family stays
`R3D_NOT_IMPLEMENTED`: the gen3 owner needs its hand-over (the 915/945 2D ring, the
GTTADR lease, the window), a PCI memory page for the flush page from the kernel's bus
allocator (`cfg.ifp_bus`) when the firmware left it disabled, and the same adapter
platform as gen2 (15.3) with family 14. Host evidence covers the module and the client
(`test_i915_port.py` gen3 scenarios, `test_gallium_i915_e2e.py`).

### 15.7 Evidence boundary

Unchanged in kind (sections 9 and 14.7): the host model and i686 compiles. New host
evidence this round: the module on the layer (all scenarios), the four-chip Mesa end to
end and the full-stack WGL test through the production adapter and platform, the gen3
module scenarios and the gen3 Gallium end to end with pixels. Silicon evidence still
needed (board or tester logs, P7): the gen2 probe and flush, the window on real BIOS GTT
layouts, the RAM budget under games, the negative-pitch reading, the gen3 flush-page proof,
the gen3 prologue and `map_extent3` against real sampling, and every gen3 owner path.

## 16. Round 5 amendment (2026-11-25 15:04)

Directive section "Round 5" (2026-11-25 14:36) and the owner decision of 14:35. No merge
this round (the branch is round 4, `db310a629`); everything below is on top of it.

### 16.1 Owner decision: the 3D memory is the whole GTT aperture

Replaces 15.4 (the round-4 bound of a quarter of physical RAM). `ram_pages` =
`linuxdrm_owner.ram_budget` = the chip's GTT aperture in pages, as Linux sizes it
(`intel-gtt.c` `intel_gtt_mappable_entries` 518-549: gen2 64 or 128 MiB from
`I830_GMCH_CTRL`, gen3 the GMADR BAR length, 128 or 256 MiB on 915/945; the GGTT is the
aperture, `intel_gtt_total_entries` 506-516). `i915_platform.c` `i915_ram_budget`
returns it unbounded:

| Chip | Aperture | 3D memory (pages) |
| --- | --- | --- |
| 830M, 845G, 855GM, 865G (`I830_GMCH_CTRL` 64M bit) | 64 or 128 MiB | 16384 or 32768 |
| 915G, E7221, 915GM, 945G, 945GM, 945GME (GMADR length) | 128 or 256 MiB | 32768 or 65536 |

The layer's page service still answers `-ENOMEM` when the PMM has no page left (the
client's allocation fails as on Linux without swap); the module's floor stays 256 pages
(14.3). Host evidence: the four-chip Mesa 7.11.2 end to end reports `ram_pages` 32768 on
the model's 128 MiB aperture with 4096 usable PMM pages.

### 16.2 Admission follows upstream: E7221 and 945GME

- **Module** (`i915/device.c gen3_id`): every gen3 chip of the baseline period in Linux's
  table, `include/drm/i915_pciids.h` 71-83: 915G 0x2582 and E7221 0x258a
  (`INTEL_I915G_IDS`), 915GM 0x2592, 945G 0x2772, 945GM 0x27a2 and 945GME 0x27ae
  (`INTEL_I945GM_IDS`). G33/Pineview stay outside (decision 3). Host: `gen3-upstream-ids`
  binds both new IDs (E7221 as `I915G`, 945GME as `I945GM`) with blits, flat and textured
  3D, the 13 verifier refusals and hand-back.
- **Display owner** (`intel2d/engine.c chips[]`, `driver.c gen3_matches`): the same six
  gen3 IDs with their host bridges (0x2580, 0x2588, 0x2590, 0x2770, 0x27a0, 0x27ac),
  because the module's hand-over needs an owner on the board (16.3). Their stolen memory
  is Linux's `i915_early_ops` decode (BSM at 0x5c, `gen3_stolen_size`), which this owner
  already used for the 915G.
- **Client** (`sdk/gallium/i915.c admitted`): exactly the Gallium driver's own table
  (`i915_screen.c` 661-682, `i915_reg.h` 945-954) less G33/Q33/Q35/Pineview: 945GME is in.
  **E7221 is not in Mesa 21.3.9's Gallium i915 table** (its screen fails upstream with
  "unknown pci id"); the family refuses it before any object exists and the client keeps
  the software provider. Mesa lists E7221 only in the classic i915 driver (Mesa 7.11.2
  `intel/intel_chipset.h` 39 and 113, `i915/intel_context.c` 95-96: an i915-context
  chip). Decision for the lead (16.8).

### 16.3 Gen3 production wiring

- **Hand-over** (`engine.c intel_engine_handover`/`_takeback`): gen3 too. The window is
  the free run of the GTTADR table below the owner's entries, as on gen2; HWSTAM is
  32 bits on gen3 (Linux `gt/intel_engine_cs.c` `intel_engine_set_hwsp_writemask`
  360-373: 16 bits only for GRAPHICS_VER 2) and is put back as found.
- **Leases** (`driver.c`, `i915_platform.h`): the view reports gen3's MMADR (BAR 0,
  `intel-gtt.c` 1134 `I915_MMADR_BAR`), GTTADR (BAR 3, 1143 `I915_PTE_BAR`) and the
  flush page. Register bounds are gen2's (writes `[0, 0x10000)`, reads also
  `[0x70000, 0x72000)`, both inside the 512 KiB MMADR lease on gen3) plus one gen3 read:
  DCC in the MCHBAR mirror at MMADR + 0x10200 (`intel_mchbar_regs.h` 22 and 36), which the
  upstream bit-6 swizzle detection reads once at probe (`gt/intel_ggtt_fencing.c` 667;
  found by the model's new lease counter). The host model now counts every register
  access outside these bounds and `check_handback` requires none.
- **Aperture**: the GMADR length when the kernel measured it (`pci_bar_bytes`,
  fx-gpuplat round 5, on the integration; referenced weakly here because this lane's base
  predates it), as Linux reads it; without it the 915G keeps this owner's MSAC reading and
  the other gen3 chips are refused (`aperture_unsized`), never guessed.
- **Flush page** (decision 5): a firmware-enabled `I915_IFPADDR` is used as before. When
  the firmware left it disabled, the owner takes a page of PCI memory space and enables
  it at its start, as `intel_i915_setup_chipset_flush` does (1020-1024), restores the
  firmware value at release and reuses the same page for the whole boot (the module's
  intel-gtt.c keeps it in static state across binds, 15.1). The page
  (`driver.c ifp_bus_page`) follows `intel_alloc_chipset_flush_resource` (1005-1013): one
  aligned page from `PCIBIOS_MIN_MEM` (`asm/pci.h` 85: `pci_mem_start`, the start of the
  largest gap below 4 GiB of the sorted e820 table, `e820.c` `e820_search_gap` and
  `e820__setup_pci_gap` 616-680, at least 4 MiB, 0x10000000 when none), the lowest page
  there that no resource holds (`kernel/resource.c` `__find_resource`), above the ISA range
  (`arch/x86/pci/i386.c` `pcibios_align_resource` 155-172). "Held" is: every e820 entry,
  the kernel image, the owner's stolen memory, every function's memory BAR with its
  measured size (an unsized memory BAR stops the search: nothing is provably free), each
  PCI-PCI bridge's memory and prefetchable windows (config 0x20, 0x24), the registry's
  live claims, and `[0xfec00000, 4 GiB)` (the IO-APIC, HPET, local APIC and firmware
  resources Linux inserts there). Difference from Linux: no ACPI `_CRS` root windows
  (CiukiOS has none); the gap rule is Linux's fallback for a root bus without them. The
  module then finds the page enabled (the other branch of the same upstream function);
  `cfg.ifp_bus` names the same page should it ever take the allocation branch. The 2D
  ring publishes through the page as before.
- **Configuration writes** (`intel2d_i915_config_write`): the bridge's `I915_IFPADDR`
  only with the leased page enabled (the value it holds), the GPU's `I915_GDRST` byte
  0 or 1 (`intel_reset.c i915_do_reset`, decision 8); anything else `-EPERM`, and nothing
  on gen2. `intel2d_i915_ifp_write` writes the leased page.
- **Platform** (`i915_platform.c`): `io_gen3` with `ifp_write` and `pci_write`, the
  config with `gtt_bus` and `ifp_bus`, layout family 14 (`CG_FAMILY_I915`, the Gallium
  client; `levels` 0 admitted as the other Gallium families), the same reserve/unreserve,
  present_bo and probe paths as gen2.
- **render3d family**: `gen3_family` is `R3D_UNQUALIFIED` with the module's DRM-only
  backend (8 units, 2048 maps: `i915_screen.c`), admitted only after this boot's hardware
  probe; `qualify_3d` runs the probe on gen3 too. The SDK loader mapping already exists
  (`sdk/gallium/drm_wire.c` `cm_drivers[]`: family 14 is the i915 wire).
- **Host evidence**: `test_gallium_i915_e2e.py` binds the module through the production
  platform on 945GME and 945G (`GALLIUM_I915_KERNEL_PLATFORM`): the real intel2d engine
  on the gen3 model starts and self-checks through the flush page, the hardware probe
  qualifies the backend, attach registers the owner, layout answers family 14, reserve
  hands the gen3 ring over and binds the module, the Gallium frames render, present_bo
  writes the frame into the scanout (compared with the object), unreserve unbinds and
  takes back (a 2D fill after it), no access outside the owner's leases.
  `test_i915_port.py handover-gen3` runs the same hand-over at the module level (945GM,
  32-bit HWSTAM); `test_intel2d.py` covers the six gen3 IDs, the aperture rule, the bus
  page (past the stolen memory and a BAR, reused, restored), the gen3 bounds and the
  admitted writes.

### 16.4 Gen3 model coverage: depth, blending, cube and volume sampling

`tests/host/i915_gpu_model.h` now models, with Mesa 21.3.9 `i915_reg.h` encodings: the
vertex's window z (VFMT_XYZ/XYZW) interpolated per pixel; the depth test (S6 bits 19 and
18-16, `COMPAREFUNC_*` 893-900) and write (S6 bit 3) on 16-bit and 24/8 depth buffers
(`DEST_BUFFER_VARIABLES` `DEPTH_FRMT`, 171-173; the stencil byte kept); the alpha test;
colour blending (S6 15-4: `BLENDFUNC_*` 239-244, `BLENDFACT_*` 928-942) with the
independent alpha blend (`_3DSTATE_INDEPENDENT_ALPHA_BLEND`, 226-237) and the constant
colour (`_3DSTATE_CONST_BLEND_COLOR`, 116); the S5 channel write masks; the sampler type
each program declares (`D0_SAMPLE_TYPE` 644-648 on a sampler DCL); cube maps
(OpenGL 1.3 table 3.19 face selection; faces at Mesa's `i9x5_texture_layout_cube`
offsets, `i915_resource_texture.c` 57-61 and 324-354, used by both chips for
uncompressed maps) and volume maps (slice q at q times the nine-level stack on 915,
`i915_texture_layout_3d` 388-431; at q times MAX2(rows, 2) on 945,
`i945_texture_layout_3d` 524-580). MI_MODE's idle bit reads set whenever the ring is
empty (`ring_is_idle` reads it while the ring runs), which the 2D owner's gen3 idle proof
needs. Stencil, logic ops, depth offsets and fog remain model errors.

`tests/host/gallium_i915_test.c scene_3d`: one frame through the upstream driver with
the depth test (four overlapping quads at four depths, one fully hidden), blending (alpha
0.5 white over black, 0.25 blue over red), a 4x4 cube map with one colour per face
sampled along the six axes, and a 4x4x4 volume map with one colour per slice; 19 pixels
checked on 915G (the i915 layouts) and on 945GME through the production platform (the
i945 layouts). The verifier's cube and 3D map extents (15.6) pass for both layouts.

### 16.5 The kernel link behind one switch

`scripts/build_kernel.py` `I915_LINK` (as fx-r300's `RADEON_KMS_LINK`): `stage_i915`
compiles the module's units with the kernel CFLAGS, combines them against the shared
layer library (`combine_module`) and links them with the platform glue
(`intel2d/i915_platform.c`, moved out of the ordinary kernel list) into one staged
object, which `main()` appends to the link only when the switch is True. Checked either
way: the staged object leaves undefined only the layer's names, the seam
`linuxdrm_*`, the kernel libc and `I915_KERNEL_IMPORTS` (the intel2d owner's lease
services, fbdev's presenter section, the render3d framework, the layer's adapter and
kernel platform, `pmm_total_usable`, `klog`), each defined by the kernel objects (a dry
run of the link); it defines nothing the kernel defines; it exports only `i915_port_*`
and `I915_EXPORTS` (`render3d_intel_i915_backend`, `intel_i915_probe`,
`intel_i915_stats`); no static of 16 KiB or more; no FPU/SIMD instruction. With the
switch False, `intel2d/driver.c` reaches the backend and the probe only through weak
references, so both Intel families stay software and the 2D owner is unchanged. Default
True (the production wiring of both generations is complete on the host model).
`test_i915_port.py kernel_object` runs the real `stage_i915` with the import dry run
against the layer library and the eight kernel files that define its imports.

### 16.6 Shared-layer changes and upstream leaks

Unchanged from 15.2 and still to be carried by fx-gpuplat through the integration: the
`irq_work.node` member and `SLAB_TYPESAFE_BY_RCU` in `linuxdrm`. Lead decision: the three
Mesa 21.3.9 i915 leaks stay suppressed by name in the host tests, no upstream patch.

### 16.7 Evidence boundary

New host evidence: the production gen3 path end to end on the model (16.3), the gen3
model's depth, blend, cube and volume paths with pixels (16.4), the module on E7221 and
945GME, the staged kernel object's link dry run. Silicon evidence still needed (board or
tester logs, P7): everything of 15.7, plus the flush page from the PCI gap on a board
whose firmware left `I915_IFPADDR` disabled, the DCC read, the 945-class aperture from
the measured BAR, and the 2D owner on the five gen3 chips it now owns.

### 16.8 Decisions needed

1. **E7221 3D**: Mesa 21.3.9's Gallium i915 driver does not list it; under rule 3 the
   driver that lists it is the classic Mesa 7.11.2 i915 (its i915 context), which would
   need gen3 verifier tables for that driver's batches (vertex buffers through S0/S1 and
   indirect primitives, which the Gallium tables refuse). Until then E7221 binds the
   module (2D, the probe) and keeps software 3D.
2. **`I915_LINK` default**: True (proposed). False drops the module from `VMM.ELF`
   without other change.
3. **Display owner on the five new gen3 chips**: admitted with the 915G's checks (needed
   for the hand-over); confirm, or keep them on VESA until a board log.

## 17. Round 6 amendment (2026-11-25 15:58)

Directive section "Round 6" (2026-11-25 15:11). The lead-allowed `git merge --no-commit
--no-ff wt/beta-img53L` (tip `d340fe080`: fx-gpuplat round 6, the i686 Gallium profiles,
fx-r300 round 6) is resolved in the working tree, not committed; this round's work is on
top of it.

### 17.1 Merge and the layer's versions

- `scripts/build_kernel.py`: both switches kept; the radeon staged object is appended
  (`RADEON_KMS_LINK`) before `stage_i915` runs its dry link against the kernel objects, so
  a name defined by both staged modules would be refused. `sdk/gallium/families.c`: the
  profile lists of fx-gpuplat round 5 plus `CG_MODULE_FAMILY_I915` (softpipe + i915); the
  host module lists every family. `sdk/gallium/profiles.py`: `FAMILY_LIBRARIES['i915']`
  = libi915, libi915drm, libdrm_intel and `FAMILY_GLUE['i915']` = i915.c, so every other
  profile module leaves them out (the i915 family's own profile module, `MODULE_FAMILIES`,
  is not added this round: 17.7).
- **Weak reference**: `intel2d/driver.c` calls the layer's `pci_bar_bytes`
  (`ciuki/registry.h`, fx-gpuplat rounds 5-6); the weak declaration and its
  `if (!pci_bar_bytes)` paths are gone. The flush-page search (16.3) follows the round-6
  registry: a 64-bit BAR whose upper dword is set lies above 4 GiB and holds no page below
  it (the registry leaves it unsized), and an expansion ROM with an address is held as
  Linux claims it (`arch/x86/pci/i386.c` `pcibios_allocate_dev_rom_resource` 321-340: any
  ROM with `r->start`, enabled or not; size `pci_bar_bytes(p, PCI_BAR_ROM)`).
- **Header shim**: the family overlay (`i915/include/ciuki_i915_overlay.h`) no longer
  defines what the layer now carries — `struct resource` and its `IORESOURCE_*` flags,
  `resource_size`, `struct pci_bus`, `struct pci_dev`, `struct device_driver`,
  `struct attribute`/`device_attribute`, `to_pci_dev`, the `pci_resource_*` accessors,
  `memchr_inv`, `lock_release`, `sync_file_create`/`sync_file_get_fence` and `struct
  sync_file` — nor implements `list_sort`/`llist_add_batch` (the layer compiles
  `lib/list_sort.c` and `lib/llist.c` unchanged, `linuxdrm/build.py` `KMS_EXTRA`) or
  `memchr_inv`; the family redirect `linux/list_sort.h` is gone (upstream's header is
  used) and `linux/sync_file.h` keeps only upstream's include list (`include/linux/
  sync_file.h` 15-21: the fence and fence-array headers, which the layer's own redirect
  leaves out and `i915_gem_execbuffer.c` 3195 needs). For the Gallium client the
  round-4/5 diagnostic `<sys/ioccom.h>` shim is replaced by fx-gpuplat's
  `sdk/gallium/compat/ciuki`: `sdk/gallium/i915.c`, `families.c` and `libdrm.c` compile
  with ciuki-cc, `-Werror` and the 4 KiB frame limit. `libdrm.c`'s ioctl(2) fallback is
  the host profile's only (`__linux__`): the CiukiOS `<sys/ioctl.h>` carries request
  encodings, no ioctl(2). The merge also turned `cg_device.display` into a copy
  (fx-gpuplat round 5, F-G1); `cg_drm_ioctl` uses it.

### 17.2 E7221 3D through Mesa 7.11.2's classic i915 context (lead decision)

Mesa 21.3.9's Gallium i915 does not list 0x258a (`i915_screen.c` 661-682); Mesa 7.11.2's
classic i915 driver does (`intel_chipset.h` `PCI_CHIP_E7221_G` 39, `IS_915` 113;
`intel_context.c` 95-96; `intel_screen.c` 507-511 creates its i915 context). So:

- **Client selection**: `i915/device.c` `classic_client` (gen2 and 0x258a) registers the
  module's classic family (15) for E7221; `i915_platform.c` `layout` answers driver 15
  with the gen2 DRI2 buffer layout (depth required) for 0x258a. The other five gen3 chips
  keep the Gallium client (14). Everything below the client (gen3 hand-over, GTTADR lease,
  flush page, gen3 prologue and verifier) is the gen3 hardware path of 16.3.
- **Verifier tables the classic batches need** (`verifier.c`, gen3 block):
  - Sequential indirect primitives. Mesa 7.11.2 draws gen3 primitives from a vertex
    buffer (`intel_tris.c` `intel_flush_prim` 243-276: `LOAD_STATE_IMMEDIATE_1` S0 = the
    buffer's relocation, S1 = vertex width and pitch, then `3DPRIMITIVE` `PRIM_INDIRECT |
    PRIM_INDIRECT_SEQUENTIAL` with the count and a start-vertex dword; `i915_vtbl.c`
    `i915_new_batch` 826-840 resets the current buffer and vertex size, so S0/S1 are in
    every batch). Admitted when S0, S1, S2 and S4 were loaded in the same batch and
    vertices `start .. start + count - 1`, S1-pitch dwords apart, each `max(S1 width, the
    S2/S4 format)` dwords, lie in one binding of the client (`check_vertices3`; the
    format per libdrm 2.4.110 `decode_3d_primitive` 2380-2460, unknown codes counted at
    their widest). Refused: indexed draws (`PRIM_INDIRECT_ELTS`, never emitted by Mesa),
    bit 16, a start vertex above 16 bits, S0 bits 31:28 or 1 (`S0_VB_OFFSET_MASK`
    0x0ffffffc, Mesa 7.11.2 `intel_reg.h` 91-92), S1 bits outside width/pitch.
  - Samplers: SS2 is kept per sampler; `MIPFILTER_NONE` reads the base level only, so the
    map is checked with MAX_LOD 0 (Mesa 7.11.2 `i915_texstate.c` 185-190 programs MAX_LOD
    from the texture object's whole chain while `intel_tex_validate.c` keeps a
    GL_NEAREST/GL_LINEAR miptree at its base level: the gen2 rule of `map_top_level`).
  - The 915-class 2D extent is the layout Mesa's classic driver gives the chip for its
    whole life (Mesa 7.11.2 and 21.3.9 `i915_tex_layout.c` `i915_miptree_layout_2d`: each
    level ALIGN(height, 2) rows below the previous, compressed ALIGN(height, 4)/4 block
    rows; the map's own MS3 width/height, an NPOT rectangle map its actual rows). The
    round-4 reading (level 1 below max(width, height) rows, from the Gallium layout's
    `nblocksy(width)`, `i915_resource_texture.c` 367) refused every wide map of the
    classic driver. Gallium's 2D allocation stays inside the new bound wherever it is at
    least as large (square and wide maps). See decision 17.8-2.
  - Exact lengths and reserved bits (both generations). Linux runs gen2/gen3 batches
    unparsed, so the verifier's length must be the hardware's: a variable-length command
    is admitted only with the lengths of the upstream decoder's table (libdrm 2.4.33 and
    2.4.110 `decode_3d_1d` `opcodes_3d_1d` min/max; `CLEAR_PARAMETERS` 7; the i830-only
    entries on gen2 only), with the dw0 bits above its length field clear where no
    upstream driver sets them (`LOAD_STATE_IMMEDIATE_1` 15:12 on gen3, 15:13 on gen2;
    `LOAD_STATE_IMMEDIATE_2` 15 and 5:4; `MAP_STATE`/`SAMPLER_STATE` 15:6; the 4-bit-length
    commands 15:4; `LOAD_INDIRECT` all 16; `PIXEL_SHADER_CONSTANTS` 15:8 and a length that
    matches its mask). The pixel-shader program length is the 9-bit field both Mesa
    drivers program (Mesa 7.11.2 asserts `Program[0] & 0x1ff`; 123 instructions = 370
    dwords, the bound libdrm 2.4.110 2010 accepts although it masks 8 bits); bits 15:9 are
    refused. 2D: the dw0 flags an admitted blit may carry are `BLT_WRITE_ALPHA/RGB` (and
    `XY_TEXT_BYTE_PACKED`); `XY_SRC_TILED`/`XY_DST_TILED` are refused (gen2/gen3 read
    tiled surfaces through fences; the tiled flag's dword pitch is the gen4 rule,
    xf86-video-intel 2.21.15 `sna_blt.c` 129, 278-285; Mesa 7.11.2 sets neither under
    `#ifndef I915`, `intel_blit.c` 174-181).
  - The drawing rectangle (both generations): its maximum is a buffer coordinate, not an
    offset from the origin. Every upstream driver programs min = origin = the drawing
    offset and max = offset + size - 1 (Mesa 7.11.2 `i915_vtbl.c` 664-669, `i830_vtbl.c`;
    Mesa 21.3.9 `i915_state_static.c` 123-125); the round-2..5 bound (max + origin inside
    the buffer) narrowed every rendering into a mip level or cube face to nothing.
    `buffer_limits` now bounds max by the buffer's last column/row; an origin outside the
    buffer is still refused. Decision 17.8-3.
- **SDK personality** (`sdk/mesa/drivers/i915/i915.c`):
  - libdrm 2.4.33's one raw ioctl(2) is GEM `SET_TILING`
    (`drm_intel_gem_bo_set_tiling_internal`, `intel_bufmgr_gem.c` 2229-2264), not the KMS
    query the round-2 header named; it now takes the personality's answer
    (TILING_NONE) as drmIoctl does. Before, every tiled allocation failed (and libdrm's
    error path 721-724 freed a buffer with uninitialised lists): this affected gen2 too.
  - The driconf option `texture_tiling` (Mesa 7.11.2 `intel_screen.c` 54, default true;
    what a drirc sets; the Savage adapter sets its options the same way) is false. With it
    Mesa asks X tiling for every texture at least 64 texels wide and every framebuffer
    object renderbuffer (`intel_mipmap_tree.c` 121-131, `intel_fbo.c` 162-172) and keeps
    the requested mode whatever SET_TILING answers (libdrm `drm_intel_gem_bo_alloc_tiled`
    returns `*tiling_mode` unchanged), so it programs tiled maps and buffers over objects
    this personality fills linearly and the verifier refuses them. Untiled is what the
    personality and the verifier have assumed since round 2. Decision 17.8-4.
- **One listed upstream patch** (Mesa 7.11.2 classic i915,
  `sdk/mesa/drivers/i915/patches/0001-i915-upload-program-declarations.patch`, applied by
  `recipe.py` to a copy in `build/external/mesa-7.11.2-i915-ciuki/`;
  `third_party/mesa-7.11.2/I915-PATCHES.md`): `i915_upload_program` (549-557, unchanged
  up to 21.3.9) re-uploads the fragment program only when its instructions differ, not
  its declarations, so the same combiner on a 2D map and on a cube map keeps the earlier
  `DCL S0` sample type: a cube map sampled through a 2D declaration, or a 2D map through a
  cube declaration (whose extent the verifier refuses; Mesa then exits in
  `do_flush_locked`). The comparison now covers the declarations. Decision 17.8-1.
- **Upstream defect in the shared classic core** (not patched): Mesa 7.11.2
  `src/mesa/program/prog_cache.c` `_mesa_search_program_cache` 173-190 compares a cached
  key with `memcmp(.., keysize)` without checking the cached key's own size (a read past a
  shorter key); fixed upstream later (Chris Forbes, mesa-dev 2013-03/04; Mesa 21.3.9
  179-191 compares the size first). The i915 context is the first context of this lane
  that keeps fixed-function fragment programs. The host test skips ASan's report for
  `memcmp` inside that one function only (`interceptor_via_fun`); the shared core is the
  classic-Mesa SDK's, not this lane's to patch. Decision 17.8-5.
- **Upstream behaviour kept**: the i915 context draws cube maps only with CLAMP or
  CLAMP_TO_EDGE coordinates (`i915_texstate.c` 311-317; REPEAT is a software fallback).

### 17.3 The 2D owner on the five gen3 chips as xf86-video-intel drives them

xf86-video-intel 2.21.15 (`xf86-video-intel-2.21.15.tar.bz2`, SHA-256
7d5a140f82a72fd1cbc8a664d66c3d4eca47ee240ca4927b8a98d7af6f65d6fc) drives 915G, E7221
and 915GM as gen 030 and 945G, 945GM and 945GME as gen 031 (`intel_module.c` 72-77,
122-126, 223-226; `i915_pciids.h` 62-75). Its 2D (BLT) path does not distinguish them:
acceleration is enabled on every gen below 060 (`sna/kgem.c` `is_hw_supported` 878-904),
the tiled-BLT pitch rule applies only from 040 (`sna_blt.c`), and the mappable aperture is
PCI region 2's size for every gen from 030 (`kgem.c` `agp_aperture_size` 685-692, else the
kernel's `GET_APERTURE`); the only 030/031 differences are Xv/XvMC overlay
(`sna_video_hwmc.c` 213, `uxa/intel_video.c`). The intel2d owner treats the six gen3 chips
alike (round 5, 16.3) and sizes the aperture from the measured BAR 2 (the layer's
`pci_bar_bytes`, 17.1), so the 945 class now starts where round 5 refused it
(`aperture_unsized`). Unchanged: the MSAC reading of the 915G when the registry could not
size the BAR (not a DDX rule; it applies only to an unsized BAR); the owner accepts the
firmware's scanout on plane A only (pipe A or B), as before.

### 17.4 The flush page by Linux's fallback rule

As 16.3 (the e820 PCI gap, the lowest free page), with the round-6 iomem holders of 17.1.
`I915_LINK` stays True (directive); the canonical build's boot-map guard is fx-bootmap2's
and fx-kmod's.

### 17.5 Host evidence (round 6)

- `test_i915_port.py --mesa` (ASan+UBSan+LSan) and `--ubsan --mesa`: the staged object
  against the merged layer (88 layer units, 65 module units, text/data/bss
  361354/236/10792, no FPU/SIMD); 15 scenarios, new `gen3-classic` (E7221: an indirect
  triangle drawn from a vertex buffer, the buffer's last vertex admitted, a drawing offset
  drawn unnarrowed, the 915 layout and the mip-filter rule admitted, 19 refusals); the
  gen2 `verifier` scenario with 4 new refusals; Mesa 7.11.2 end to end on 830M, 845G,
  855GM, 865G and **E7221** (its i915 context: 7 sequential indirect primitives drawn by
  the gen3 model from Mesa's vertex buffers, a mip-mapped 2D map, a cube map through its
  cube declaration (210 cube texels), a wide mip-mapped map, a 64-wide map untiled, a
  rendering into mip level 1 read back, glReadPixels and the kernel present agree).
- The gen3 Gallium end to end and stub tests, the WGL full stack, intel2d (595 scenarios
  and the adapter, with the ROM and 64-bit BAR cases), render3d and the display driver
  model pass on the merged head.

### 17.6 Model

`tests/host/i915_gpu_model.h`: sequential indirect primitives (S0 buffer, S1 pitch,
start vertex), the 9-bit program length, and the drawing rectangle in buffer coordinates
for both generations (17.2).

### 17.7 Evidence boundary and what remains

Silicon evidence still needed (board or tester logs): everything of 16.7, plus E7221 3D
(the classic i915 context's vertex buffers on the chip), the drawing-rectangle reading
(a rendering into a mip level), and the 915-class mip layout of a wide map. Not done this
round: the i915 family's own Gallium profile module (`MODULE_FAMILIES`: libdrm_intel
compiled for the i686/PE profiles, `ciukigl-i915.dll`, a `test_gallium_profiles.py`
case), which `sdk/win32/opengl32/module.c` already names for family 14.

### 17.8 Decisions needed

1. The listed Mesa 7.11.2 classic patch (`i915_upload_program` declarations): keep, or
   revert and accept that E7221 applications switching texture targets under one
   combiner sample through the wrong declaration (or die on the verifier's refusal).
2. The 915-class 2D extent is the classic driver's layout (height-based levels). Evidence
   is the classic driver's 13 years as the production driver for this hardware (7.11.2
   through 21.3.9 unchanged); no gen3 PRM is public. Confirm, or ask for a tester log of
   a wide mip-mapped map on a 915-class chip.
3. The drawing rectangle's maximum read in buffer coordinates (three upstream drivers
   agree). Confirm.
4. `texture_tiling` false in the classic personality (the round-2 "no tiling" design made
   effective). The alternative, upstream's default tiling, needs fence-backed detiled maps
   in the personality and fence-aware checks in the verifier.
5. The shared classic core's `prog_cache.c` defect: backport the upstream fix as a
   listed change to the classic-Mesa SDK (cross-lane), or keep the host-test suppression.

## 18. Round 7 amendment (2026-11-25 18:55)

Directive section "Round 7" (2026-11-25 16:14). Owner decision (16:10): the listed Mesa
patch for the fragment-program re-upload is kept (17.2, `0001-i915-upload-program-
declarations.patch`). The other items follow upstream; no lead choice.

### 18.1 Kept as upstream programs them (17.2)

- **915-class mip layout**: the classic driver's `i915_miptree_layout_2d` (Mesa 7.11.2
  and 21.3.9 `i915_tex_layout.c`), as in 17.2; round 7 adds the tiled reading (18.5).
- **Drawing rectangle**: maximum = offset + size - 1 in absolute buffer coordinates, as
  Mesa 7.11.2 `i915_vtbl.c` 664-669, `i830_vtbl.c` and Mesa 21.3.9 `i915_state_static.c`
  123-125 program it (17.2, `buffer_limits`).

### 18.2 `texture_tiling`: upstream's default

- **Mesa 7.11.2 classic (gen2 and E7221)**: the driconf option is declared with default
  true (`intel_screen.c` 54-56) and read for every chip (`intel_context.c` 866-867); no
  chip-specific default exists, and `MesaLib-7.11.2.tar.bz2` (SHA-256 57746aa8…5357)
  ships no drirc. With it Mesa asks X tiling for every uncompressed texture at least 64
  texels wide (`intel_mipmap_tree.c` 124-130) and every renderbuffer below gen 4
  (`intel_fbo.c` 162-172), and maps tiled regions through the GTT
  (`intel_regions.c` 121-124, `drm_intel_gem_bo_map_gtt`). The personality no longer sets
  the option (round 6 set it false).
- **Mesa 21.3.9 Gallium i915 (915G/915GM/945G/945GM/945GME)**: `I915_NO_TILING` unset =
  tiling on, `I915_USE_BLITTER` default true = X tiles (`i915_debug.c` 51-62);
  `i915_texture_tiling` (`i915_resource_texture.c` 163-180) tiles every 2D, cube and
  volume texture X, and window colour buffers take `i9x5_display_target_layout` (226-253:
  X). The glue no longer decorates `buffer_create_tiled` (rounds 4-6 asked
  `I915_TILE_NONE`).
- **What tiling needs on Linux**: the client sees a tiled object through its fenced GTT
  mapping (the fault handler pins the object mappable with a fence register:
  `gem/i915_gem_mman.c` `vm_fault_gtt` 293-, `i915_vma_pin_fence` 392), while
  PREAD/PWRITE move raw bytes ("pread/pwrite currently are reading and writing from the
  CPU perspective, requiring manual detiling by the client", `i915_gem.c` 776-781). No
  CiukiOS client maps the aperture (contract 4.3), and the raw bytes of a tiled object
  carry the machine's bit-6 swizzle, whose bit-17 form depends on each page's physical
  address (`gt/intel_ggtt_fencing.c` `i915_gem_object_do_bit_17_swizzle` 775-798), which
  only the kernel knows. Hence 18.3.

### 18.3 GTT_COPY: the fenced GTT view as a private request

Withdrawn in round 8 (section 19.1): the request, its record and the
platform hook are gone; clients map objects through the GTT mmap path.

New private request of the linuxdrm adapter (`abi.h`): `CIUKI_DRM_IOCTL_GTT_COPY` =
`_IOW('C', 4, struct ciuki_drm_gtt_copy)` = 0x40204304, the next free private number
after `PRESENT` ('C' 3) on the integration head (`main` has no private DRM request; no
other lane branch uses 'C' 4). Record (packed 4, 32 bytes): `handle`, `write`,
`offset`, `bytes`, `data`. `abi_layout_test.c` carries the size, alignment, five offsets
and the number; `docs/developer-api.md` is regenerated.

- **Semantics**: copies `bytes` bytes of the caller's GEM object at byte `offset` of the
  view a CPU access through Linux's fenced GTT mapping sees, into (`write` 0) or from
  (`write` 1) the caller's memory at `data`. An untiled object's view is its bytes; an
  X-tiled object's view is its linear rows, each byte at its place in the tiles with the
  machine's swizzle.
- **Geometry**: X tiles are tile_width bytes by tile_height rows, row-major in the tile,
  the tiles of a tile row side by side: 128 x 16 on gen2, 512 x 8 on gen3 (Linux
  `gem/i915_gem_tiling.c` `i915_tiling_ok` 148-155; libdrm 2.4.33/2.4.110
  `drm_intel_gem_bo_alloc_tiled` height alignments; xf86-video-intel 2.21.15
  `sna/kgem.c` `kgem_get_tile_size`). View bytes past the object (the fence region is a
  power of two of at least 512 KiB on gen2 and 1 MiB on gen3, `i915_gem_fence_size` 55-83,
  the rest of the vma node maps the scratch page) read as zero and are not written.
- **Swizzle**: the module's own detection, `ggtt->bit_6_swizzle_x`
  (`detect_bit_6_swizzle` 570-738: none on gen2, 626-632; on 9xx by DCC, 666-735: single
  or asymmetric channels none, interleaved 9/10, 9/10/11 or 9/10/17), applied to each
  64-byte span with bit 17 of the page's physical address. A machine whose swizzle Linux
  could not detect (`GEM_QUIRK_PIN_SWIZZLED_PAGES`: DCC unreadable or an unknown mode)
  gets `-EOPNOTSUPP` for tiled objects and the log line `[i915] GTT_COPY: the machine's
  bit-6 swizzle is unknown (MCHBAR unreadable)`. Y tiling: `-EOPNOTSUPP` (no upstream
  client of these chips allocates Y with its defaults: 18.2).
- **Waits, locking, caches**: as `i915_gem_shmem_pread/pwrite` (`i915_gem.c` 227-277,
  651-708): object wait (interruptible; all fences for a write), lock, pin pages,
  `prepare_read/prepare_write`, finish access, unlock, copy with the clflush rule, unpin;
  `flush_frontbuffer(ORIGIN_CPU)` after a write. One request moves at most
  `CIUKI_DRM_GTT_COPY_MAX` = 4 MiB (`linuxdrm/adapter.h`; the personalities split larger
  views), through a 4 KiB bounce inside the module's serialised call.
- **Path**: adapter `ld_private` checks the record (write 0/1, 1..4 MiB, no wrap) and
  calls the owner's new optional `gtt_copy` hook with the caller's memory (`-ENOTTY`
  without it); the gen2/gen3 platform (`i915_platform.c`) runs `i915_port_gtt_copy`
  inside the presenter section, a lost device answering `-ENODEV`/`-EIO` as PRESENT does.
  Errors: `-ENOENT`, `-EINVAL` (range, read-only object), `-EOPNOTSUPP`, `-EFAULT`, the
  wait's error.
- **PRESENT** now reads the colour object's GTT view (the scanout shows what the display
  engine would read of a tiled buffer; an untiled object's view is the PREAD of rounds
  4-6).

### 18.4 The two personalities

- **Classic** (`sdk/mesa/drivers/i915/i915.c`): `SET_TILING`/`GET_TILING` are the
  kernel's, the effective mode and stride kept per object. Each object has up to two
  private views: the CPU view (`GEM_MMAP`, `drm_intel_bo_map`: PREAD/PWRITE) and, for a
  tiled object, the GTT view (`GEM_MMAP_GTT`, `drm_intel_gem_bo_map_gtt`: GTT_COPY). When
  one view's bytes go to the kernel the other is read again; a PWRITE re-reads a GTT view;
  a tiling change flushes and drops the GTT view. `CM_I915_GTT_COPY` in `wire.h` is checked
  against `abi.h` by `test_i915_port.py`.
- **Gallium** (`sdk/gallium/i915.c`, `cg_drm.h` `CG_DRM_IOCTL_GTT_COPY`, checked the same
  way): the kernel's SET/GET_TILING answer kept per object; a tiled object's shadow is its
  GTT view (GTT_COPY instead of PWRITE/PREAD); a layout change uploads the shadow in the
  old layout and reads it in the new; a PWRITE under a GTT view re-reads it.

### 18.5 Verifier: tiled surfaces

- Tiled texture maps (gen2 `TM0S1_TILED_SURFACE`/`TILE_WALK`, gen3 `MS3_TILED_SURFACE`/
  `TILE_WALK`) and tiled 3D buffers (`BUF_3D_TILED_SURFACE`/`TILE_WALK_Y`) are admitted;
  the extent is whole tile rows (rows [0, R) at base B, pitch P: P x ALIGN(R, th) bytes),
  the tile geometry the module's (gen2 128 x 16 = 2 KiB; gen3 X and 915-class Y 512 x 8,
  945-class Y 128 x 32 = 4 KiB: `i915_tiling_ok` and libdrm's height alignments); a pitch
  that is not a whole number of tiles is refused; a base that is not tile-aligned (Mesa
  7.11.2 `i830_texstate.c` 153-157) is bounded from the tile boundary below it to the base
  plus the tile rows. Fence-addressed maps and buffers (`TM0S0_USE_FENCE`,
  `MS3_USE_FENCE_REGS`, `BUF_3D_USE_FENCE`) stay refused (no upstream driver sets them;
  their extent would be the fence registers'). `XY_SRC_TILED`/`XY_DST_TILED` stay refused
  (17.2): the gen2/gen3 BLT reaches tiled surfaces through the fences the kernel programs
  for `EXEC_OBJECT_NEEDS_FENCE` objects.
- Gen2: a primitive needs the depth buffer of its batch only when the batch enabled a
  depth or stencil test or write (Mesa 7.11.2 `i830_vtbl.c` 507-512 emits no depth
  `BUF_INFO` for a framebuffer object without depth, gen3's rule since round 4). The gen2
  prologue now also turns the four off (`_3DSTATE_ENABLES_1/2`, `i830_reg.h` 106-152) and
  is padded with `MI_NOOP` to 48 dwords (64-byte multiple).

### 18.6 Shared classic core: `prog_cache.c` backport

Listed change of the classic-Mesa SDK (`third_party/mesa-7.11.2/CORE-PATCHES.md`,
`sdk/mesa/patches/0001-mesa-dont-memcmp-off-the-end-of-a-cache-key.patch`): upstream Mesa
commit `c4629ad3f9440ec7ad3d9f4881d0aba41a93f2f5` (Chris Forbes, authored 2013-04-01,
committed 2013-04-06, Reviewed-by Paul Berry; hunks identical to the upstream commit,
checked on https://android.googlesource.com/platform/external/mesa3d/+/c4629ad3f9440ec7ad3d9f4881d0aba41a93f2f5;
thread https://lists.freedesktop.org/archives/mesa-dev/2013-March/036949.html). `sdk/mesa/
build.py` (`CORE_PATCHES`, `core_patched`) applies it with `patch --fuzz=0` to a copy in
`build/external/mesa-7.11.2-core-ciuki/` that every classic driver, profile and tier
compiles; the vendored file stays byte-identical to the release. Own test:
`tests/host/test_mesa_prog_cache.py` (the patched copy passes three lookups under
ASan/UBSan; the release file stops with `heap-buffer-overflow` in
`_mesa_search_program_cache` on each). The round-6 ASan suppression is gone.

### 18.7 `ciukigl-i915.dll` on fx-gpuplat's PE profile

`profiles.MODULE_FAMILIES` adds `i915`: the module is softpipe + Mesa's `driver_i915` +
the `i915/drm` winsys + libdrm 2.4.110 `libdrm_intel`, with `i915.c` as its glue, the name
`opengl32/module.c` gives family 14. `build.py` `profile_libdrm_commands` compiles the
family's libdrm libraries with the profile's toolchain and libdrm's meson units/flags
(PE: `HAVE_VISIBILITY` 0, as meson answers for Windows targets); `pe_runtime.c` adds the
two POSIX calls libdrm_intel makes that msvcrt.dll does not export: `getpagesize` (4096)
and `posix_memalign` (alignment up to msvcrt's 8 bytes, else `ENOMEM`; its one caller,
libdrm's `has_userptr`, runs only at a first `drm_intel_bo_alloc_userptr`, which Mesa's
Gallium i915 never makes, and then reports no userptr; the CiukiOS module has no USERPTR,
its table entry being NULL, although Linux offers it on gen2/gen3: `has_snoop`). Audit
(`test_gallium_profiles.py`): i386 DLL, subsystem 4.0, base 0x6A000000, exactly the 31
boundary exports, 86 msvcrt names (all in Wine 10.0's msvcrt.spec) and 23 reviewed
kernel32 names, i686/x87 only; the i915 and libdrm_intel functions only in this module.
Wine 10: the DLL loads by name, the boundary resolves, a softpipe frame through it is
correct, it unloads. The image does not package any `ciukigl-*.dll` yet
(`scripts/build_image.py`): fx-gpuplat's integration.

### 18.8 Model and harness

`tests/host/i915_gpu_model.h`: X tiles for the 3D engine (surfaces and maps), the fence
registers for the BLT, the bit-6 swizzle by DCC (bits 9/10, 9/10/11, 9/10/17) on the bus
address, 32 MiB of model RAM for the layer's page runs apart from the GTT window, tiled
pixel/texel and fenced-span counters. The Gallium end-to-end harness leases the whole
model aperture above the window start (32 MiB) as production leases the chip's aperture
(16.1): with tiling the 2 MiB window of rounds 4-6 left no room for two 1 MiB-aligned
fence regions (execbuffer `-ENOSPC`, which the winsys only logs: the test now fails on
any refused submission or GTT copy).

### 18.9 Evidence boundary

Host model only. Silicon still needed (board or tester logs): everything of 17.7, plus
tiled rendering and sampling on gen2 and gen3, the BLT through fences, GTT_COPY against
real swizzled memory (a dual-channel interleaved 915/945 board: DCC 9/10/17), and the
present of an X-tiled colour buffer.

## 19. Round 8 amendment (2026-11-25 20:00)

Directive section "Round 8" (2026-11-25 19:05). Follow Linux where upstream has
a path: no new CiukiOS ABI. Merge of `wt/beta-img53L` (`1bc22ccd8`) done in the
working tree, not committed: one conflict, `linuxdrm/adapter.h` (this lane's
round-7 `gtt_copy` hook against fx-r300 round 7's `poll` hook), resolved to the
integration's side because 19.1 removes the hook.

### 19.1 GTT_COPY withdrawn

`CIUKI_DRM_IOCTL_GTT_COPY` ('C' 4), `struct ciuki_drm_gtt_copy`, their
`abi_layout_test.c` rows and `docs/developer-api.md` entry, the adapter's
dispatch and `gtt_copy` owner hook, `CIUKI_DRM_GTT_COPY_MAX`, the module's
`i915_port_gtt_copy` (software fence emulation), the SDK copies (`wire.h`
`CM_I915_GTT_COPY`, `cg_drm.h` `CG_DRM_IOCTL_GTT_COPY`) and both personalities'
GTT views are gone: `abi.h`, `abi_layout_test.c`, `developer-api.md` and the
adapter equal the integration head's again. With it goes round 7's refusal on
machines whose bit-6 swizzle Linux cannot read (`GEM_QUIRK_PIN_SWIZZLED_PAGES`):
through the fence registers the hardware detiles and swizzles every access,
so nothing needs the swizzle (19.6 proves it on the model).

### 19.2 The GTT mmap path (Linux v6.1.100 `gem/i915_gem_mman.c`)

- **Units**: `gem/i915_gem_mman.c`, `i915_mm.c` (`remap_io_mapping`,
  `remap_io_sg`) and `i915_mm.h`, vendored from the pinned archive and compiled
  unchanged. `i915_driver_fops.mmap = i915_gem_mmap`; GEM_MMAP
  (`i915_gem_mmap_ioctl`) and MMAP_OFFSET (= MMAP_GTT, `i915_gem_mmap_offset_ioctl`)
  in the ioctl table, as `i915_driver.c` 1812-1868. GETPARAM
  `MMAP_GTT_VERSION` answers 4.
- **A client's map** (libdrm 2.4.33 and 2.4.110 `drm_intel_gem_bo_map_gtt`):
  MMAP_GTT gives the object's mmap offset; mmap(2) of it is the adapter's MAP
  (`linuxdrm/adapter.c ld_map` -> `linuxdrm_map`: the module's `i915_gem_mmap`
  gives the vma the device's anonymous file and `vm_ops_gtt`; every page is
  faulted as `MAP_POPULATE`); `vm_fault_gtt` pins the object mappable
  (`PIN_MAPPABLE`, partial views when it does not fit), takes a fence register
  for a tiled object (`i915_vma_pin_fence`) and inserts the aperture frames
  `ggtt->gmadr.start + vma->node.start` write-combined through
  `remap_io_mapping`; the kernel maps them into the process (the owner's
  `linuxdrm_kernel_owner_hooks`: device areas carrying the frame's memory type,
  PAT WC or UC- under the aperture's WC MTRR, gpu-platform-complete.md 13.1).
- **Where the frames may lie** (D2 amended, gpu-platform-complete.md 16.5): the
  module's owner record lends the leased window as `vram_first =
  gtt_first << 12`, `vram_bytes = gtt_count << 12` of the aperture BAR; the
  layer (`map.c vram_frame`) maps an I/O frame only there and only WC or UC.
  The GGTT outside the window is ballooned, so every mappable vma lies inside.
- **Revocation**: a fence steal (`fence_update` -> `i915_vma_revoke_mmap`), an
  eviction or unbind, a tiling change (`i915_gem_object_set_tiling` ->
  `i915_gem_object_release_mmap_gtt`) call `unmap_mapping_range` on the device's
  anonymous address space; the layer's platform unmap revokes the client's
  pages (`linuxdrm_ciuki_revoke`), and the next access faults through
  `linuxdrm_ciuki_fault` into `vm_fault_gtt` again (a new fence, the same
  bytes).
- **CPU mmap offsets**: MMAP_OFFSET WB maps the object's own pages
  (`vm_fault_cpu` -> `remap_io_sg`, layer pages, D2); WC and UC answer -ENODEV
  as Linux without PAT (the module's `pat_enabled()` is false; PAT use by the
  module is a later item). The legacy GEM_MMAP answers -ENXIO: the port's
  objects have no shmem file (`i915_gem_mmap_ioctl` 86-92).
- **Runtime PM record**: the fault handler extends the userfault wakeref
  (416-418), so `intel_runtime_pm_init_early` now runs where
  `i915_driver_early_probe` calls it (i915_driver.c 359) and
  `intel_runtime_pm_driver_release` at teardown (1023-1025, after
  `enable_rpm_wakeref_asserts`, 1140): `excluded.c`, as upstream's for a
  device without runtime PM (intel_runtime_pm.c 629-660).

### 19.3 Y tiling as Linux handles it

Nothing CiukiOS-specific remains for Y: SET_TILING Y is the module's
(`i915_tiling_ok`), the fence register is written by `i830_write_fence_reg` /
`i915_write_fence_reg` (Y bit 12; pitch in 128-byte units for a 945-class Y
fence, `HAS_128_BYTE_Y_TILING`, else 512, gen2 128), and the CPU's accesses go
through the fence. The verifier admits Y-walk 3D buffers and maps as in 18.5.
Model: Y fences with Linux's own geometry (`gem/selftests/i915_gem_mman.c`
`setup_tile_size` 288-310, `tiled_offset` 42-87: 945 Y 128 x 32 with 16-byte
columns of 512 bytes, 915 Y 512 x 8 with 32-byte columns of 256 bytes) and the
Y swizzle (`detect_bit_6_swizzle` 666-735: 9, 9/11, 9/17). Gen2's Y tile
(128 x 16, `setup_tile_size` 290-293) is modelled with 16-byte columns of 256
bytes: the selftest's 512-byte column would overflow a 2 KiB tile and no public
gen2 document states the walk (silicon evidence needed). The 3D engine's
Y-tiled surfaces stay unmodelled (no upstream default asks Y on these chips).

### 19.4 The present through the GTT

`i915_port_present_gtt` (device.c) reads the client's colour object as a CPU
read through its GTT mapping: the object's wait, `set_to_gtt_domain`, then
`vm_fault_gtt`'s order (ww lock, `intel_gt_reset_trylock`, ggtt pin
`PIN_MAPPABLE`, `i915_vma_pin_fence`), rows through `i915_port_io.aperture_map`
(new optional lease hooks; the platform admits only the leased window;
`driver.c intel2d_i915_aperture_map` = `vmm_ioremap` write-combined, freed
after the read). An X-tiled colour buffer (Mesa 21.3.9 Gallium window
buffers, Mesa 7.11.2 renderbuffers) is detiled by the fence on every machine.
Cost on hardware: WC reads of the aperture (an uncached read path) for every
presented frame; Linux's X server copies with the BLT instead, which needs the
scanout inside the module's GGTT (port plan P4, the module as mode provider).

### 19.5 USERPTR as the Linux module supports it on these chips

- **Module**: `gem/i915_gem_userptr.c` compiled with `CONFIG_MMU_NOTIFIER`
  (Linux offers it on gen2/gen3: `has_snoop`, i915_pci.c 187/208/247;
  `i915_gem_userptr_ioctl` 489-583), its ioctl in the table, upstream's
  `__i915_gem_object_release_shmem` (excluded.c), `sg_alloc_table_from_pages_segment`
  (glue.c, lib/scatterlist.c's chunking), user pages found by frame
  (`ciuki_i915_pfn_lookup` -> `ldrm_user_pfn_to_page`).
- **Layer** (listed for fx-gpuplat): `struct mm_struct` per client process
  (created by the first interval notifier, freed with the last), interval
  notifiers (`mmu_interval_notifier_insert/remove`, `read_begin/retry`,
  `set_seq`: mm/mmu_notifier.c's sequence rule), `pin_user_pages_fast`/
  `unpin_user_pages` over the optional platform hooks `user_pin`/`user_unpin`,
  `user_plain` for `I915_USERPTR_PROBE`'s VMA walk (a one-vma
  `VMA_ITERATOR`), and `linuxdrm_user_invalidate(pid, start, end)`, which the
  platform calls before it removes or changes user memory (munmap, mprotect,
  exit). Without `user_pin` the notifier cannot be inserted and USERPTR
  answers -ENODEV, Linux's answer without `CONFIG_MMU_NOTIFIER`.
- **Kernel platform**: not provided this round (decision needed, report):
  `proc/uaddr.c` pins (`ua_pin`) are short-lived by design (`ua_destroy`
  panics with a live pin; a quarantined module retains its objects, so a
  pinned userptr object would outlive the process), and munmap of a pinned
  range answers EBUSY where Linux succeeds and notifies. A kernel
  `user_pin` needs long-lived frame holds that survive the VA (Linux's
  FOLL_PIN), released at unpin or reclaimed at quarantine, and notifier calls
  from `ua_munmap`, `ua_mprotect` and the address space's teardown.
- **libdrm**: libdrm 2.4.110's `has_userptr` probe (`posix_memalign` of a
  page, 980) now gets its page on the PE profile too (19.7); with the kernel
  answering -ENODEV it reports no userptr, as on Linux without the notifier.

### 19.6 Model and harnesses

- `tests/host/i915_gpu_model.h`: fence decode with Y and the 945-class pitch
  unit; `aperture_rw` (CPU accesses through GTT entry, fence and swizzle);
  `model_aperture_map` (the present's view); the platform's `unmap` hook
  (counts the module's revokes and hands them to the harness); a machine whose
  MCHBAR read fails (DCC reads 0xffffffff) while its memory swizzles; user
  memory for USERPTR (`user_pin`/`user_unpin`/`user_plain` over a reserved
  RAM region).
- `tests/host/i915_aperture_host.c` / `.h`: the kernel's half of a client
  mapping on the host: addresses below 4 GiB per MAP, the first access to a
  page faults (SIGSEGV), the page is loaded through `aperture_rw` (an absent
  page first through the owner's fault path, `linuxdrm_ciuki_fault`), the
  bytes the client changed are written back before every kernel request, at a
  revoke (before the fence or GTT entry changes) and at UNMAP.
- Module scenarios (`tests/host/test_i915_port.py`): `gtt-mmap` (915G),
  `gtt-mmap-945` (128-byte Y, dual channel 9/10), `gtt-mmap-gen2` (855GM),
  `gtt-mmap-unknown` (945GM, MCHBAR unreadable, memory 9/10/17: Linux reports
  no swizzle, the raw bytes are swizzled, the round trip through the fence is
  exact), each: untiled, X and Y objects written through their maps with the
  raw bytes where Linux's `tiled_offset` puts them, a tiling change revoking
  the map, more tiled maps than fence registers (steals revoke, the first
  object faults back intact), a WB CPU mmap offset, WC/UC -ENODEV, legacy
  GEM_MMAP -ENXIO; `userptr` (915G, 855GM).
- End to end: Mesa 7.11.2 classic on 830M/845G/855GM/865G/E7221 (plus the
  E7221 9/10, 9/10/17 and MCHBAR-unreadable runs) and Mesa 21.3.9 Gallium on
  915G/945G/945GME (production platform on 27ae/2772) map their tiled objects
  through the GTT mmap path; the i686 WGL full stack does so through the
  production wire (CONTROL_REF of MAP/UNMAP).

### 19.7 `posix_memalign` in the PE profile

`sdk/gallium/platform/pe_aligned.c` (a new PE platform unit): any power-of-two
alignment that is a multiple of `sizeof(void *)` (EINVAL otherwise); up to 8
bytes msvcrt's malloc block, above it msvcrt's `_aligned_malloc` (an
msvcrt.dll export) recorded in a table; the units that call it (libdrm_intel,
the only caller: Mesa's PE profile has no `HAVE_POSIX_MEMALIGN`) take `free`
and `realloc` through `cg_pe_free`/`cg_pe_realloc` (`compat/pe/aligned_free.h`,
forced into their PE build by `build.py`), which release a recorded block with
`_aligned_free` and give every other block to msvcrt. Wine test: a 4096-byte
page, 16..8192-byte alignments, realloc keeping the bytes, EINVAL, 64 live
blocks (`tests/host/gallium_pe_aligned_wine.c`).

### 19.8 Evidence boundary

Host model only. Silicon (board or tester logs): CPU accesses through the
aperture with fences on gen2 and gen3 (X and Y, the 945-class Y pitch, gen2's
Y walk), fence steals under load, the WC mapping's memory type (PAT/MTRR), the
present's WC read cost, a machine whose MCHBAR is unreadable, and USERPTR once
the kernel platform provides user memory.

## 20. Round 9 amendment (2026-11-25 21:06)

Directive section "Round 9" (2026-11-25 20:29). Follow Linux (not lead
choices): USERPTR completed with the kernel's user-memory hook, PRESENT by the
blitter with the module owning the display (port plan P4, as the X server
does), `pat_enabled()` from the layer, libdrm's VMA cache kept at 0 with its
reason. Primary sources: the pinned `linux-6.1.100.tar.xz`
(`display/intel_plane_initial.c`, `display/i9xx_plane.c`,
`gem/i915_gem_stolen.c`, `gem/i915_gem_userptr.c`, `i915_mm.c`,
`include/linux/mm.h`, `include/linux/mmu_notifier.h`, `mm/gup.c` semantics as
the module calls them), xf86-video-intel 2.21.15 (`src/uxa/intel_dri.c`,
`intel_uxa.c`, `intel_batchbuffer.[ch]`, `intel_driver.c`, `i830_reg.h`;
archive `7d5a140f…6fc`, fetched from x.org and matched against section 3),
libdrm 2.4.33 `intel_decode.c` (MI lengths), libdrm 2.4.110
`intel_bufmgr_gem.c`.

### 20.1 Merge of `wt/beta-img53L` (`b2da4820b`)

`git merge --no-commit --no-ff` (lead-allowed), not committed. Eleven files
conflicted against fx-nv30 round 10 (and fx-kmod K1): `scripts/build_kernel.py`
(the i915 stage and the kmod module list both kept; `stage_i915` and
`stage_nouveau61` both run), `sdk/gallium/{build.py, ciuki_gallium.h,
derive_manifest.py, families.c, manifest.json, profiles.py}`,
`tests/host/test_gallium_profiles.py`, `third_party/mesa-21.3.9/{NOTICE.txt,
UPSTREAM.json}`, `config/native-layout-classes.json`. Every family of both sides
is kept: `CG_FAMILY_I915` (14) and `CG_FAMILY_NV30` (12) in the host module and
each in its own profile module (`ciukigl-i915.dll`, `ciukigl-nv30.dll`;
`profiles.MODULE_FAMILIES` = softpipe, svga, i915, nv30), `LANE_LIBRARIES` =
r300, i915, svga, nouveau (the manifest's library list derives from it),
both vendor lists (2113 files, sorted, the union), Mesa's `NOTICE.txt`
regenerated by `derive_manifest.notice` from the merged `UPSTREAM.json` (the
generator reproduces both sides' committed files but for fx-gpuplat's one
hand annotation of `include/GLES/glplatform.h`, kept). fx-nv30 round 8 made
one libdrm 2.4.110 tree (`third_party/libdrm-2.4.110`, the radeon and nouveau
subsets); this lane's `third_party/libdrm-2.4.110-intel` is folded into it
(17 files added; its six files in common, `drm.h`, `drm_mode.h`, `xf86drm.h`,
`libdrm_lists.h`, `libdrm_macros.h`, `xf86atomic.h`, are byte-identical and
kept once; `SHA256SUMS` 46 files, `UPSTREAM.json` paths plus an `intel`
section, `NOTICE.txt` and `PATCHES.md` intel subsets); `build.py`
`LIBDRM_INTEL_TREE` names the one tree, as `LIBDRM_NV` does.

### 20.2 P4: the module owns the scanout (the initial plane object)

Linux v6.1.100 takes the firmware's framebuffer over at probe:
`i915_driver_probe` runs `intel_modeset_init_nogem` (whose
`intel_crtc_initial_plane_config` reads the plane, `i9xx_get_initial_plane_config`,
and `intel_find_initial_plane_obj` wraps it) before `i915_gem_init`, so the
scanout is reserved in stolen memory before the rings and the scratch ask for
stolen pages. `initial_plane_vma` (`intel_plane_initial.c` 47-150): base
rounded down to `I915_GTT_MIN_ALIGNMENT`; on a non-DGFX device the stolen offset
*is* the GGTT base (`phys_base = base`: the firmware maps stolen 1:1 from GGTT
0); size rounded up to the region's page size; `i915_gem_object_create_region_at`
on the stolen region; cache coherency `I915_CACHE_NONE` (no WT on gen2/gen3);
the plane's tiling; a fixed GGTT pin at the base.

The port now does the same with upstream units:

- `gem/i915_gem_stolen.c` compiled unchanged (the round-1 empty stolen region
  of `region.c` is gone). Its region covers `intel_graphics_stolen_res`, which
  `arch/x86/kernel/early-quirks.c` publishes on Linux; here the display owner's
  decode with the same rule (`intel2d/driver.c stolen_valid`), passed in
  `i915_port_config.stolen_bus/stolen_bytes`.
- The plane is what `i9xx_get_initial_plane_config` reads; the owner already
  validated it (`driver.c scanout_valid`: plane A enabled, linear, base 0,
  pitch = the mode's, contiguous stolen pages) and passes it
  (`scan_gtt/pitch/width/height/cpp/pipe`, the pipe from DSPACNTR bit 24).
- `present.c ciuki_i915_takeover` runs in the probe after
  `intel_memory_regions_hw_probe` and before GEM init, checks Linux's 1:1
  assumption entry by entry (a different firmware mapping: no takeover, and
  PRESENT keeps round 8's GTT read), and creates the object as
  `initial_plane_vma` does.

Deviations, each recorded: (a) no fixed GGTT pin at the plane's base: the GGTT
outside the window is the owner's in this lease (ballooned, section 15); the
object binds inside the window, its entries naming the same stolen pages the
plane scans out, so the plane keeps showing it; (b) the fbcon size rule
(`CONFIG_FRAMEBUFFER_CONSOLE`) does not apply (no fbcon); (c) **this round the
owner lends only the stolen pages its scanout occupies**
(`i915_platform.c i915_stolen_lent`), so the stolen region holds the initial
plane object and the rings and the scratch keep internal pages. Linux places
them in stolen when it has room (`intel_ring.c create_ring_vma`,
`gt/intel_gt.c intel_gt_init_scratch`), but the CPU reaches a stolen object
only through the aperture, and the port's aperture io_mapping
(`glue.c ciuki_i915_aperture_map`) resolves only the module's own pages; the
whole range follows when that path maps stolen pages through the owner's
write-combined aperture view (decision 1, section 20.9).

Not yet P4 (the rest of the port plan's row): the module programming planes,
pipes and encoders (`display/` for gen2/gen3: the KMS mode provider of
gpu-platform-complete.md D3, xf86-video-intel's KMS path), DOS/VGA restore by
the module, the second pipe. The plane stays as the firmware and the owner set
it; while the engine is handed the owner refuses mode changes (section 6).

### 20.3 PRESENT by the blitter, as the X server does

`i915_port_present_blt` (`present.c`), called by the platform's PRESENT hook
(`i915_platform.c present_bo`; round 8's `i915_port_present_gtt` when the
module holds no initial plane object):

- The present client is a DRM file of the module (`linuxdrm_open`, as the X
  server opens the device), holding the front object's handle and a 4 KiB batch
  object. The client's colour object is opened in it with
  `drm_gem_handle_create` (the core of GEM_OPEN of the name Mesa's DRI2 buffer
  carries) and closed after the copy.
- The batch is `I830DRI2CopyRegion` (`intel_dri.c`): on gen < 6 with
  `swapbuffers_wait` (on by default, `intel_driver.c` 599-601) the scan-line
  window of the covering CRTC's pipe: `MI_LOAD_SCAN_LINES_INCL | pipe`, the
  window `(y1 << 16) | (y2 - 1)`, the pair repeated ("always comes in pairs"),
  `MI_WAIT_FOR_EVENT` with that pipe's `SCAN_LINE_WINDOW` bit; a full-height copy
  ends two lines early on gen < 4; then CopyArea of the drawable at (0,0):
  `intel_uxa_prepare_copy` (BR13 = `I830CopyROP[GXcopy]` (`ROP_S`) << 16, depth
  bits 24/25) and `intel_uxa_copy` (destination clipped to the drawable,
  `XY_SRC_COPY_BLT_CMD` with `WRITE_ALPHA | WRITE_RGB` at 32 bpp, no tiled-blit
  bits before gen 4: both operands relocated with `OUT_RELOC_PIXMAP_FENCED`, a
  tiled operand through its fence register: `EXEC_OBJECT_NEEDS_FENCE`), then
  `intel_batch_submit` (`MI_BATCH_BUFFER_END`, an `MI_NOOP` pad,
  `I915_EXEC_DEFAULT` on a chip without a BLT ring). Constants:
  `i830_reg.h` 46, 54-66, 80-83.
- The module's execbuffer runs it and the verifier (D5) checks it as every
  batch. New verifier rule: `MI_LOAD_SCAN_LINES_INCL` (two dwords: libdrm
  2.4.33 `decode_mi` 163) and `MI_WAIT_FOR_EVENT` are admitted **only for the
  present client's file**, only for the scanout's pipe, a window inside its
  visible lines, and the event only after a load pair; every client batch keeps
  the refusal (a wait on an idle pipe never ends).
- The X server does not wait for the copy; CiukiOS's PRESENT ends inside the
  owner's presenter section, so the present waits for it (`GEM_WAIT` on the
  front object, 1 s bound, as the self-test).

The round-8 WC aperture read per frame is gone wherever the takeover holds:
the GPU copies, the CPU reads nothing.

### 20.4 USERPTR: the kernel's user memory (Linux's FOLL_PIN and mmu notifiers)

Round 8 left `user_pin` NULL in the kernel platform (USERPTR -ENODEV). Now
(memory core, `proc/uaddr.c`, `uaddr.h`):

- `ua_user_pin(space, base, pages, write, phys[], &pin)`: Linux
  `pin_user_pages_fast` as `i915_gem_userptr.c` calls it (pages of the
  process, `FOLL_WRITE` for a writable object). A short VA lease (`ua_pin`)
  faults every page in and makes it the space's own private frame (a zero or
  copy-on-write frame is copied first, as FOLL_PIN breaks COW); then each frame
  takes a hold (`struct ua_frame.holds`, the count reclaim's queue already uses)
  and a descriptor pin (`mm_page_descriptor.pins`: reclaim, Win32 spares and
  `pmm_free` leave it alone), and the lease goes. All or nothing. Refused
  (-EFAULT): a hole, a device area (`get_user_pages` refuses VM_IO|VM_PFNMAP), a
  shared area, an eager frame without a backing object, a read-only range for
  write, an unaligned base, a closing space.
- The frames **outlive their range**: munmap, Win32 decommit or the space's
  destroy drop the slots (`slot_clear` clears the frame's owner, so nothing
  pages it) and `frame_put` keeps a held frame; `ua_user_unpin` releases the
  holds and frees a frame whose range went meanwhile (Linux frees a FOLL_PIN
  page at `unpin_user_pages` once its mapping is gone). Unpin may run in any
  task, after the space is gone (a quarantined module that retains its objects
  keeps the frames, as it keeps everything else).
- The change notifier (`ua_set_user_notifier`; Linux's mmu notifiers), called
  in the mutating task before anything changes and before any space lock is
  taken: `ua_munmap` (MMU_NOTIFY_UNMAP), `ua_mprotect` (PROTECTION_VMA),
  `ua_brk` shrink, `ua_w32_change` decommit and protect, `ua_w32_release`,
  `ua_release_owner` (a thread's own mappings), a private-copy `ua_alias` of
  the source range (Linux notifies the COW write-protect), and `ua_destroy`
  with `exiting` (exit_mmap's `mmu_notifier_release`).
- Kernel platform (`linuxdrm/kernel.c`): `user_pin`/`user_unpin`/`user_plain`
  on the named live process (`proc_find`, `PROC_LIVE`), the frames' kernel
  addresses from the direct map; the notifier forwards to
  `linuxdrm_user_invalidate` (or the new `linuxdrm_user_release` for the
  destroy: the task `PF_EXITING`, so `i915_gem_userptr_invalidate` does not
  wait, 75-77) under the DRM reservation (`w32_render3d_locked`, re-entrant
  for its holder: an UNMAP inside a client's request), only while some process
  has interval notifiers (`linuxdrm_user_watched`, a lock-free count).
- With this, USERPTR is upstream's end to end: `I915_PARAM_HAS_USERPTR`-style
  probing by libdrm 2.4.110 (`has_userptr`, a `posix_memalign`'d page) finds
  it; an invalidation advances the notifier's sequence and the next
  submission unpins and pins again (round 8's module scenario).

### 20.5 `pat_enabled()` from the layer, and WC/UC views of RAM pages

The module's `pat_enabled()` (`gem/i915_gem_mman.c` 79, 777, 833, 843;
`gem/i915_gem_pages.c` 438) is now the layer's `linuxdrm_pat_enabled()`
(`ciuki_linuxdrm.h`, every module), the kernel platform's new optional
`pat_enabled` hook = `mtrr_pat_write_combining()` (PAT index 1 is WC since
boot, gpu-platform-complete.md 14.6). MMAP_OFFSET WC/UC and `I915_MMAP_WC` now
follow Linux with PAT. x86 Linux makes such views as aliases of another type
than the linear map (`remap_io_sg` skips `track_pfn`, `i915_mm.c` 125-131;
`vmap` with `pgprot_writecombine`); the layer keeps one type per page
(doc 13.1), so a WC/UC request for a write-back RAM page changes the page
run's type first (`set_caching`, as `set_pages_array_wc/uc`; `mem.c
ldrm_request_caching`, from the client-mapping collector and `vmap`), every
later alias takes it, and the run goes back to write-back when freed
(`run_free`). A WC run asked UC keeps WC (one type); an earlier write-back
client mapping of the same pages keeps its PTEs until it refaults (Linux has
the same alias there).

### 20.6 libdrm's VMA cache

Kept at 0 (`sdk/gallium/i915.c`, lead decision with its reason): libdrm
2.4.110's default `vma_max = -1` ("unlimited by default",
`intel_bufmgr_gem.c` 3738) keeps every GTT/CPU mapping it ever made, which a
CiukiOS process (`CIUKI_MAPPING_MAX` = 256, and the personality's table as
many) would exhaust long before Linux's `vm.max_map_count` (65530:
`include/linux/mm.h` 201-202). The classic personality keeps libdrm 2.4.33's
default.

### 20.7 Model and harnesses

- `tests/host/i915_gpu_model.h`: `MI_LOAD_SCAN_LINES_INCL`/`MI_WAIT_FOR_EVENT`
  (the window, pipe and event recorded; the model's display is always inside
  the window); the platform's `pat_enabled` and `set_caching` (the linear
  map's type per RAM page; a run must be freed write-back).
- Module scenario `present-blt` (855GM pipe A, 915G pipe B, 945G pipe A): the
  takeover (stolen +0, 16 pages), an X-tiled colour buffer written through its
  GTT map and presented 200 x 50 from (16, 2), a linear one full height (the
  wait two lines early), a taller one clipped, the rest of the plane intact,
  refusals, a client batch with the scan-line commands refused, no stolen
  memory: -ENODEV, hand-back with the firmware's GTT entries.
- `gtt-mmap*`: with PAT the WC offset maps the object's pages write-combined
  (their runs changed first), UC keeps that type; without PAT -ENODEV.
- `tests/host/proc/ua_user_pin_test.c` (production `uaddr.c`): pins, the
  frames outliving munmap and the destroy, the notifier at munmap, mprotect,
  alias and destroy, refusals, `user_plain`; `tests/host/linuxdrm_kernel_test.c`:
  the kernel platform's hooks and the forwarding rule.

### 20.8 Evidence boundary

Host model only. Silicon (board or tester logs): the takeover on real firmware
(the 1:1 stolen mapping Linux assumes, per chip and BIOS), the blitter copy
through a fence into the scanout on gen2 and gen3, the scan-line wait on a
running pipe (no tearing, no hang), PAT WC user mappings of RAM pages, USERPTR
with a real client (libdrm 2.4.110 `has_userptr`).

### 20.9 Decisions needed

1. **Stolen range lent to the module** (20.2 c): this round the scanout's
   pages only. Linux owns the whole stolen range and puts rings and the scratch
   there; that needs the port's CPU path to stolen pages (the aperture
   io_mapping on the owner's WC view, kept mapped while a ring is pinned).
   Proposed: next round, then lend the whole decoded range.
2. **The rest of P4** (20.2): the module as KMS mode provider (`display/`
   for gen2/gen3: i9xx planes, pipes, CRT/LVDS/DVO/TV encoders, the VBT, GMBUS,
   watermarks, DOS/VGA restore) is a multi-round port; ordering and the
   owner hand-over of the display (fbdev and DOS sessions) need a plan review.

## 21. Round 10 amendment (2026-11-25 21:47)

Directive section "Round 10" (2026-11-25 21:17). Following Linux (not lead
choices): the module gets the whole stolen range as Linux uses it (rings and
scratch included); the taken-over framebuffer keeps its original fixed GTT
address as Linux does. P4 (the module drives the display): the plan section
only (21.4), for the lead's Codex plan review; no P4 code this round. Primary
sources: the pinned `linux-6.1.100.tar.xz` (`b9aa6ec1…65a8b9`;
`gem/i915_gem_stolen.c`, `gt/intel_ring.c`, `gt/intel_gt.c`,
`gt/intel_ggtt.c`, `i915_vma.c`, `display/intel_plane_initial.c`,
`display/intel_display.c`, `display/intel_fbdev.c`, `display/intel_vga.c`,
`display/intel_bios.c`, `display/intel_gmbus.c`, `display/intel_crtc.c`,
`display/intel_fbc.c`, `display/intel_display_power_well.c`, `i915_pci.c`,
`i915_driver.c`, `i915_suspend.c`, `gem/i915_gem_object.c`,
`drivers/char/agp/intel-gtt.c`), xf86-video-intel 2.21.15
(`xf86-video-intel-2.21.15.tar.bz2`, `7d5a140f…6fc`, section 3:
`src/intel_module.c`), the Windows 98 Resource Kit (`build/rskt`).
Round 9's decisions 1 and 3 (20.9) are settled by 21.1 and 21.2; its
decision 2 is 21.4.

### 21.1 The whole stolen range (rings and scratch in stolen memory)

**Linux.** `i915_gem_init_stolen` (`gem/i915_gem_stolen.c` 395-501) takes the
range `intel_graphics_stolen_res` publishes; `i915_adjust_stolen` (80-178)
keeps the GTT out on gen <= 4 other than G33/Pineview/G4x (the GTT's range
from `PGTBL_CTL`, the larger chunk kept) and requests the region; gen2/gen3
have no reserved part (the reserved-area readers start at G4x); the
allocator spans `[0, stolen_usable_size)` and allocations start at
`I915_GEM_STOLEN_BIAS` (128 KiB, `i915_gem_stolen.h` 37). On these chips its
users are the initial plane object (taken first, 20.2), the ring
(`create_ring_vma`, `gt/intel_ring.c` 117-122: lmem, else stolen when the GGTT
has an aperture and the chip has no LLC, else internal), the scratch
(`intel_gt_init_scratch`, `gt/intel_gt.c` 420-426: stolen, else internal; 256
KiB on gen2, 4 KiB on gen3) and, with the display (21.4), FBC's compressed
buffer (FBC is off by default on these chips: `intel_fbc.c` 1640-1652).

**Lent.** `i915_platform.c i915_stolen_lent` now lends the owner's whole
decoded range (`driver.c stolen_valid`, the `early-quirks.c` rule), bounded
below 4 GiB; round 9 lent the scanout's pages only. The owner holds nothing in
stolen memory besides the scanout: its ring, status page and DMA pages are a
PMM run (`driver.c start`). The firmware's 1:1 entries for the rest of stolen
stay the owner's (ballooned); they alias frames the module's window entries
name, and nothing reads through them.

**CPU path.** Linux gives stolen objects no `struct page`: `intel_ring_pin`
(`gt/intel_ring.c` 34-60) pins a stolen ring `PIN_MAPPABLE` and maps it with
`i915_vma_pin_iomap`, an `io_mapping_map_wc` of the GGTT aperture at the vma's
offset, kept until the unbind's `__i915_vma_iounmap`. The port's io_mapping
(`glue.c ciuki_i915_aperture_map`) resolves a range whose entries all name
frames of the stolen region (`i915->dsm`, after the adjustment) to the
owner's write-combined view of that part of the aperture (`io.aperture_map`:
`driver.c intel2d_i915_aperture_map`, `vmm_ioremap` WC), recorded (16 slots)
until `io_mapping_unmap`; a range of the module's own pages keeps the direct
map; a mixed or foreign range is refused (the atomic forms fault, as before).
Views still mapped at teardown are released and logged
(`ciuki_i915_aperture_release_all`). The platform's view stays limited to the
window (a stolen ring is bound there). Publication is unchanged: the TAIL
gate's WBINVD (serializing: it drains the write-combining buffers) and chipset
flush precede every request.

**Statistics** (appended to `i915_port_stats`): `ring_stolen`,
`scratch_stolen`, `stolen_views`, `stolen_views_live`, `stolen_usable_pages`.

### 21.2 The initial plane object at its fixed GGTT address

**Linux.** `initial_plane_vma` (`intel_plane_initial.c` 139-149) pins the
object `PIN_GLOBAL | PIN_OFFSET_FIXED | base`, `PIN_MAPPABLE` on GMCH chips,
in `intel_modeset_init_nogem`, before `i915_gem_init` -> `init_ggtt`, whose
hole clearing skips it (`gt/intel_ggtt.c` 549-642); the plane state holds the
pin (`intel_find_initial_plane_obj` 258-259: `__i915_vma_pin`,
`plane_state->ggtt_vma`).

**The lease.** The owner leases the scanout's GTT entries with their values:
`[scan_gtt / 4096, ceil((scan_gtt + pitch * height) / 4096))` (the platform's
`i915_scan_lease`: valid, contiguous stolen pages as `scanout_valid` admitted
them at the owner's start; otherwise no lease and no takeover; the port's
`probe.c lease_record`). `i915_port.h` documents it on `scan_*`.

**The pin.** `present.c ciuki_i915_takeover`: the 1:1 check now compares with
`i915->dsm.start` (the pages the object will name after
`i915_adjust_stolen`), the object range must equal the lease, then
`i915_gem_object_create_region_at`, `I915_CACHE_NONE`, `i915_vma_instance` on
the GGTT and `i915_vma_pin` with `initial_plane_vma`'s flags; any failure: no
takeover (PRESENT reads through the GTT, round 8). The pin is the plane
state's; the port holds it (`p->front_vma`) and releases it at teardown
(`intel_unpin_fb_vma`'s `i915_vma_unpin`, then the object).

**Order and balloon.** The pin runs before the balloon, as Linux pins before
`init_ggtt`'s `intel_vgt_balloon`. The balloon now reserves the complement of
the window and, when the object is pinned, of the lease widened by one page
on each side: `i915_ggtt_color_adjust` (`gt/intel_ggtt.c` 36-53) keeps a
guard page between nodes of different colours, so a balloon
(`I915_COLOR_UNEVICTABLE`) cannot touch the plane object (`I915_CACHE_NONE`);
no node fits in those guard pages, and their clears are dropped as the owner's.
Without a takeover the lease is ballooned with the rest. Up to three balloon
nodes.

**Writes and clears.** The GTT gate admits an entry of the lease only with
its leased value, which is exactly what binding the object writes
(`intel-gtt.c i830_write_entry` 733-742: `I810_PTE_VALID` for
`I915_CACHE_NONE`; the owner admits only such entries); any other value is
refused and faults the port; the platform's own bound does the same. A
`clear_range` reaching the lease (the object's unbind) writes the leased
values back instead of the scratch page: Linux clears them only after the
display stopped scanning them out (`intel_modeset_driver_remove` disables the
planes before the framebuffers go), and here the owner's plane keeps scanning
them. The GGTT cleanup and the teardown's last resort put the lease back and
read it back (`lease_restore` fault otherwise); the platform's `end` checks
the lease before the take-back (otherwise the owner is quarantined,
`i915_lease_not_restored`).

**Remaining deviations.** No plane state exists yet (no KMS), so the port
holds the pin; `GET_APERTURE` counts the two guard pages as available (no
object can ever use them).

**Statistics** (appended): `front_gtt`, `front_fixed`, `lease_writes`,
`lease_restores`.

### 21.3 Host evidence (round 10)

- `present-blt` (`tests/host/i915_port_test.c`) on 855GM, 915G and 945G, and
  on 830M with the GTT in the top 128 KiB of stolen memory: the whole model
  stolen range lent (512 pages; 480 usable when the GTT is inside, Linux's
  adjustment), the plane object pinned at GGTT 0, bound with the leased
  values (the model counts any other value as a write outside the leases),
  ring and scratch stolen objects, the ring's CPU path one owner view
  (aliasing the model's memory), every present as before, the unbind's clear
  answered with the leased values, every view given back, the firmware's
  entries at hand-back; without stolen memory the lease stays ballooned and
  untouched.
- The model's aperture view (`tests/host/i915_gpu_model.h`): a linear range
  that no fence covers aliases the memory (the CPU's write-combined path to a
  ring the GPU runs); a fenced or scattered range is a copy as before;
  `check_handback` requires every view given back.
- Production platform (`i915_platform.c` on the model): the Mesa 7.11.2 end to
  end (830M, 845G, 855GM, 865G, E7221 variants), the Gallium end to end
  (945GME, 945G) and the WGL stack assert the whole range lent, the fixed
  front, the stolen ring and scratch and the lease writes.

### 21.4 Port plan P4: the module drives the display (plan for review; no code this round)

**Why.** D3 (`gpu-platform-complete.md` 4.8, 13.2) makes the module the
family's mode provider because the family's DDX requires KMS: xf86-video-intel
2.21.15 takes its UMS path only for gen < 2 (`src/intel_module.c` 462-465:
`lg_i810_init`), every gen2/gen3 chip goes to UXA/SNA on the kernel driver
(466-476). Linux binds i915 at boot and the module owns planes, pipes,
encoders and connectors from then on.

**P4.1 Lifetime.** Today the module binds at a 3D client's reserve and unbinds
after the last close (sections 6, 15.3); a KMS owner cannot do that (every
bind and unbind would be a mode set: Linux enables fastboot only on display
version >= 9 and VLV/CHV, `intel_display.c` 5500-5515, so a commit on these
chips is a full modeset). Proposed, as fx-nv30 round 10 does for nouveau
(`f7-family-nvidia-nv30.md` 22.1): the module binds once per mode generation at
the device binding (intel2d's `start` after its activation, in the shared
idle-priority worker, released by the desktop's first frame), under an
Automatic Skip Driver session marker (`display_attempt_session`; RSKT
`wrkc27_3.htm` 305), and stays bound; GL programs only open and close files. The
intel2d engine is lent for the bound time (its ring is the module's).

**P4.2 Units** (Linux v6.1.100, compiled unchanged as the GT units are, with
the functions of other generations they reference as excluded stand-ins in
`excluded.c`): `display/intel_display.c` (CRTC enable/disable for gen2/gen3:
`i9xx_crtc_enable/disable`, `i9xx_get_pipe_config`, `intel_setup_outputs`,
`intel_modeset_init_noirq/nogem`, `i830_enable_pipe/disable_pipe`),
`intel_modeset_setup.c` (readout and sanitize), `intel_atomic.c`,
`intel_atomic_plane.c`, `intel_crtc.c`, `i9xx_plane.c`, `intel_cursor.c`,
`intel_fb.c`, `intel_fb_pin.c`, `intel_frontbuffer.c`, `intel_plane_initial.c`
(replacing the port's `cfg.scan_*` stand-in with
`i9xx_get_initial_plane_config` itself), `intel_dpll.c` (i8xx/i9xx limits and
the DPLL/FP programming), `intel_cdclk.c` (the per-chip readers: PCI
configuration reads of the GPU), `intel_display_power.c`,
`intel_display_power_map.c`, `intel_display_power_well.c` (the i830 "pipes"
well that keeps both pipes running, 1032-1051), `intel_pm.c` (gen2/gen3 FIFO
and watermarks: `i9xx_update_wm`, `i845_update_wm`, `DSPARB`, `FW_BLC`),
`intel_fifo_underrun.c`, `intel_hotplug.c`, `intel_vga.c`, `intel_bios.c`,
`intel_gmbus.c`, `intel_quirks.c`, `intel_connector.c`, `intel_color.c`,
`intel_global_state.c`, `intel_modeset_verify.c`, the encoders below, the
display halves of `i915_irq.c` and `i915_suspend.c`, `gem/i915_gem_phys.c`
(the cursor and overlay need physical objects on these chips:
`cursor_needs_physical`, `overlay_needs_physical`, `i915_pci.c`), and
`display/intel_fbdev.c` (P4.6). Later, with fx-ddx-intel: `intel_overlay.c`
(Xv). FBC (`intel_fbc.c`) is compiled but stays off by upstream's default.

**P4.3 Pipes and planes** (`i915_pci.c` `I830_FEATURES`, `I845_FEATURES`,
`GEN3_FEATURES`): 830M, 852GM/855GM and every gen3 chip have pipes A and B;
845G and 865G pipe A only. Primary planes are `i9xx_plane` (plane A/B);
cursors `i845_cursor` on 845G/865G, `i9xx_cursor` elsewhere (physical
objects); no sprites. The 830M keeps both pipes running (the "pipes" power
well). Watermarks and the FIFO split follow `intel_pm.c`; cdclk is read, not
set. The desktop drives one CRTC; the other outputs follow upstream's client
modeset (clone where the modes allow).

**P4.4 Encoders and connectors** (`intel_setup_outputs`, `intel_display.c`
7911+; gen3 8088-8131, gen2 8132-8137): gen2: LVDS on 852GM/855GM
(`intel_lvds.c`), CRT (`intel_crt.c`, `ADPA`), DVO (`intel_dvo.c` with
`dvo_ch7xxx.c`, `dvo_ivch.c`, `dvo_ns2501.c`, `dvo_sil164.c`, `dvo_tfp410.c`,
`dvo_ch7017.c`: the 830M's IVCH LVDS and the ADD cards' DVI); gen3: LVDS on
the mobile chips, CRT, SDVO B/C (`intel_sdvo.c`, ADD2 cards, by the SDVO
detect straps), TV-out on 915GM/945GM (`intel_tv.c`, `supports_tv`). Panels:
`intel_panel.c` (fixed mode from the VBT, EDID or the firmware's timings),
`intel_backlight.c` (`BLC_PWM_CTL`; the legacy combination mode also writes
the GPU's `LBPC`, configuration byte 0xf4: a configuration write the owner
must admit), panel power sequencing in `intel_lvds.c`. Detection: CRT hotplug
on 945G/945GM (`has_hotplug`), load detection or DDC elsewhere; output
polling otherwise (the layer's hotplug hook, 13.2). I2C: `intel_gmbus.c`
(GMBUS; the i830 bit-bangs, 930-931) over the Linux I2C core and
`i2c-algo-bit` (already in the layer, 13.2): the I2C core and client devices
are fx-gpuplat's, to be shared with fx-nv30's request (`f7-family-nvidia-nv30.md`
22.4).

**P4.5 VBT.** `intel_bios_init` reads the VBT from the ACPI OpRegion, else
from the option ROM (`intel_bios.c` 3059-3067, 3140-3160: `pci_map_rom`, for
the IGD the shadowed VGA BIOS at 0xC0000). CiukiOS has no ACPI interpreter:
proposed, build without `CONFIG_ACPI` as Linux allows (the Makefile builds
`intel_acpi.o`/`intel_opregion.o` only with it; the header stubs answer),
and give the layer's `pci_map_rom` the BIOS VM's copy of the shadowed image.
Machines whose VBT lives only in the OpRegion then use the VBT defaults
(`init_vbt_defaults`), as Linux without ACPI: tester logs will tell.

**P4.6 The CiukiOS console and mode setting.** Linux 6.1's i915 objects have
no GEM `vmap` (`gem/i915_gem_object.c` 798-802), so the layer's
`linuxdrm_kms_set` (`drm_client_buffer_vmap`, 13.2) cannot serve this module.
Linux's own in-kernel console on i915 is `intel_fbdev.c`: the BIOS framebuffer
reused when it is large enough (`intel_fbdev_init_bios`), else a stolen
object (shmem fallback; `intelfb_alloc` 134-189), pinned and mapped through
the aperture (`i915_vma_pin_iomap`, 298): write-combined and coherent with the
scanout, no clflush. Proposed: build `intel_fbdev.c` with `drm_fb_helper.c`
for this module (an amendment for fx-gpuplat: 13.2 leaves the helper out),
with `register_framebuffer` handing the `fb_info` (screen base = that view,
pitch, mode) to the CiukiOS fbdev, which draws as the DIB engine on it; mode
changes (Display Properties) through the helper's `set_par` path, DPMS
through its blank. The round-9/10 initial plane object becomes that
framebuffer (Linux's own reuse) and PRESENT's blitter copy targets it
unchanged.

**P4.7 DOS/VGA restore** (DM6 full-screen transaction, `display_driver.h`
`display_mode_provider`). `begin`: the display half of `i915_drm_suspend`
(`i915_driver.c` 1167+: `intel_display_suspend`, i.e. the atomic state saved
and every CRTC off; `intel_suspend_encoders`; `i915_save_display`,
`i915_suspend.c` 86-101: `DSPARB` and the VBIOS scratch registers `SWF*`),
then the VGA state the firmware had before the module's `intel_vga_disable`
(`intel_vga.c` 27-46: `VGACNTRL` and sequencer `SR01`, saved at the module's
first bind; legacy decode stays on: `intel_vga_set_state`, 100-125, runs only
through the VGA arbiter with several VGA devices); the BIOS VM's INT 10h then
sets the DOS mode (the VBIOS programs pipe, PLL and the VGA plane, as after an
S3 POST). `end`: `i915_drm_resume`'s display order (`i915_ggtt_resume`, every
bound vma's entries rewritten; `i915_restore_display`, 104-121: `SWF*`,
`DSPARB`, `intel_vga_redisable`; `intel_modeset_init_hw`;
`intel_display_resume`, `intel_display.c` 8943+: readout and sanitize, then
the saved state committed). The layer's `linuxdrm_kms_suspend/resume` (14.8)
uses the generic `drm_mode_config_helper_suspend/resume`, which lacks the
`SWF`/`DSPARB`/VGA steps: proposed, a module suspend/resume hook in that seam
(amendment) running the upstream halves above. While a DDX is DRM master, the
full-screen transaction waits for its LeaveVT (a VT switch). Windows 98 keeps
the primary adapter's VGA resources available ("the VGA device cannot be
stopped", RSKT `wrkc30_3.htm` 236).

**P4.8 Hand-back** (unbind: quarantine, a new mode generation, safe mode,
shutdown): `i915_driver_remove`'s display teardown (planes and CRTCs off,
`intel_vga_unregister`), then P4.7's VGA step, then the generic `vesa` mode
owner sets the desktop mode through VBE in the BIOS VM (DM6 amendment,
xf86-video-vesa 2.3.0) and intel2d activates on it (as at boot). A display
driver that fails falls back to the generic driver (RSKT `wrkc24_3.htm` 212).

**P4.9 Interrupts and vblank.** Atomic commits wait for flip-done and vblank;
gen2 has no frame counter (`intel_crtc.c` 100-112: 24 bits from gen3, none on
gen2), so vblank accounting is interrupt driven and the display needs the
module's own `i8xx`/`i915` handlers (`i915_irq.c`: `PIPESTAT`, flip pending)
instead of the port's breadcrumb-only stand-in: P5 joins P4. Either the
layer's interrupt route (`gpu-platform-complete.md` 16.8, `IER` written as
upstream) or the polled service calling the upstream handler with `IER`
clear; the second relies on `IIR` latching unmasked events with `IER` clear,
to be checked in the PRM's interrupt-control description before the choice
(not assumed here).

**P4.10 Leases.** While bound the module owns the device: the register lease
grows to the whole MMADR BAR (display 0x60000-0x72000, GPIO/GMBUS
0x5000-0x5fff), the VGA ports 0x3c0-0x3df for `intel_vga_*`, the GPU's `LBPC`
write, the whole GGTT (no window, no balloon, the lease of 21.2 becomes the
plane state's own); the 2D owner writes nothing until the hand-back.

**P4.11 One display owner with fx-ddx-intel.** The DDX is DRM master on the
module (its modes through the KMS ioctls, its 2D through libdrm_intel); the
CiukiOS fbdev client restores its mode at lastclose (`drm_fb_helper`'s restore,
Linux's console behaviour); DOS full screen only with no master.

**P4.12 Phases and evidence.**

| Phase | Content | Evidence |
| --- | --- | --- |
| P4a | P4.2 units compiled; readout only (no commit): pipes, planes, encoders, connectors and the initial plane from upstream readout; EDID/DDC over the GMBUS/GPIO model | host display-register model per chip (pipe masks, encoder sets of P4.3/P4.4) |
| P4b | P4.1 lifetime (bind at the device binding, ASD marker), P4.10 leases, P4.6 console framebuffer (BIOS fb reuse) | host (production platform harness); board or tester logs |
| P4c | mode setting (DM6 desktop modes, DPMS, panel and backlight) through the helper; P4.9 interrupts | host model of the DPLL/pipe/plane programming against upstream values; boards |
| P4d | P4.7 DOS/VGA restore and P4.8 hand-back | host model of the sequence; boards and tester logs (no gen2/gen3 QEMU device) |
| P4e | overlay (Xv) and the DDX as master (with fx-ddx-intel) | with fx-ddx-intel |

**P4.13 Decisions needed (for the review).** (1) P4.1 lifetime: bind once per
mode generation at the device binding (recommended, Linux and fx-nv30) or
keep the per-session bind with readout only until fx-ddx-intel. (2) Desktop
2D while bound: the DIB engine on the console framebuffer until
fx-ddx-intel's UXA (as nv2d does while lent), or an interim in-kernel BLT
client like the present client (not upstream code). (3) P4.6: `intel_fbdev.c`
with `drm_fb_helper.c` (recommended, upstream's path) or a layer seam without
`vmap`. (4) P4.9: interrupt route or polled upstream handler. (5) P4.5:
without `CONFIG_ACPI` (VBT from the ROM image) or an OpRegion reader. (6)
Layer amendments for fx-gpuplat: I2C core and client devices, `drm_fb_helper.c`,
`pci_map_rom` of the shadowed VBIOS, the module suspend/resume hook of P4.7,
the VGA ports and `LBPC` write. (7) P4.7 through the module's own suspend and
resume halves instead of the generic helper.

## 22. Round 11 amendment (2026-11-26 10:04)

Directive section "Round 11" (2026-11-26 09:57). The Codex plan review of
21.4 (`build/codex/i915-p4-plan-review.md`: 3 P1, 2 P2, 1 P3) is answered in
22.2, following Linux v6.1.100 and xf86-video-intel 2.21.15 (not lead
choices); the implementation records follow from 22.3. Primary sources: the
pinned `linux-6.1.100.tar.xz` (`b9aa6ec1…65a8b9`: `drivers/gpu/drm/drm_client.c`,
`drm_client_modeset.c`, `drm_auth.c`, `drm_file.c`, `drm_fb_helper.c`,
`i915/i915_driver.c`, `i915/i915_suspend.c`, `i915/display/intel_fbdev.c`,
`intel_display.c`, `intel_hotplug.c`, `i915/i915_irq.c`, `i915/gt/intel_ggtt.c`,
`i915/gem/i915_gem_pm.c`, `i915/intel_device_info.c`), xf86-video-intel
2.21.15 (`third_party/xf86-video-intel-2.21.15/upstream`, archive
`7d5a140f…6fc`: `src/uxa/intel_display.c`, `src/uxa/intel_driver.c`),
`gpu-platform-complete.md` 4.8, 6, 13.2, 14.8, 16.7.

Revised 2026-11-26 15:13 (the same round, after its first report): 22.9 to
22.11 are new, 22.3 and 22.5 to 22.8 are brought up to date. Further
sources of that part, all from the pinned archive: `drivers/char/agp/intel-gtt.c`,
`i915/display/intel_hotplug.c`, `intel_backlight.c`, `intel_fb_pin.c`,
`intel_frontbuffer.c`, `intel_plane_initial.c`, `intel_modeset_setup.c`,
`intel_crt.c`, `intel_tv.c`, `drm_probe_helper.c`, `drm_atomic_helper.c`,
`drm_atomic_uapi.c`, `drm_mode_config.c`,
`drivers/video/backlight/backlight.c`, `kernel/power/suspend.c`.

### 22.1 Merge

`git merge --no-commit --no-ff wt/beta-img53L` (`afd35aff2`; the directive
allows it) merged without conflicts and is left uncommitted for the lead.

### 22.2 The P4 plan, amended

Unchanged from 21.4: P4.2 (units), P4.3 (pipes and planes), P4.4 (encoders and
connectors), P4.5 (VBT without `CONFIG_ACPI`), P4.9 (interrupts and vblank).
The items below replace P4.1, P4.6, P4.7, P4.8, P4.10, P4.11 and P4.12 where
they differ.

**P4.1a The module's files: kernel users are internal clients (review 1).**
Linux counts and masters only files opened through the character device:
`drm_open` increments `dev->open_count` (`drm_file.c` 420) and
`drm_open_helper` calls `drm_master_open` for a primary file (346-351), which
makes the first one the master (`drm_auth.c` 333-352); the last `drm_release`
runs `drm_lastclose` (`drm_file.c` 492-493: the driver's `lastclose`, then
`drm_client_dev_restore`, 451-463). A kernel user is an internal client:
`drm_client_init` (`drm_client.c` 79-114) calls `drm_client_open` (35-51):
`drm_file_alloc(dev->primary)` (the driver's `open` runs, so the file has its
GEM context) and a link on `dev->filelist_internal`; no `open_count`, no
master, released by `drm_client_release` (171-183) from the client's
`unregister` at `drm_dev_unregister` (185-203). Round 9's present client
(`present.c`: `linuxdrm_open(p->ldev, 0, 0, ...)`, an ordinary primary open
kept for the module's life) is therefore replaced:

- The present client is a `struct drm_client_dev` of the module
  (`drm_client_init(&i915->drm, &client, "ciukios-present", &funcs)`,
  registered with `drm_client_register`; `funcs.unregister` releases it). Its
  requests are the same ioctl functions called in the kernel with
  `client->file`, as `drm_client.c` itself calls `drm_mode_create_dumb(dev,
  &args, client->file)` and `drm_mode_addfb` (289, 404):
  `i915_gem_create_ioctl`, `i915_gem_pwrite_ioctl`,
  `i915_gem_execbuffer2_ioctl`, `i915_gem_wait_ioctl`, `drm_gem_handle_create`
  and `drm_gem_handle_delete`. Their user pointers name kernel memory: one
  layer entry carries a kernel accessor (`linuxdrm_client_call`: listed for
  fx-gpuplat).
- Consequences, each a host test: a client's primary open with the module
  bound is the first open and becomes the master; a console commit answers
  `-EBUSY` while it is master and succeeds after DROPMASTER; SETMASTER takes
  the display back; the DDX's exit (last close) reaches `lastclose`
  (`i915_driver_lastclose`, `i915_driver.c` 1054-1059:
  `intel_fbdev_restore_mode`) and the console's restore; a GL session's open
  and close (render node: never a master, `drm_is_primary_client`,
  `include/drm/drm_file.h` 381) leaves all of that unchanged, any number of
  times; `linuxdrm_unbind` is not held by the internal files (it counts
  character-device opens only).
- The module binds once (21.4 P4.1 kept: at the device binding, under the
  Automatic Skip Driver marker) and its `drm_driver` is upstream's
  (`DRIVER_MODESET | DRIVER_ATOMIC` with `dumb_create`; `i915_driver_probe`
  clears `DRIVER_ATOMIC` before ILK, 883-885). An owner that does not lend
  the display (the production platform until P4b) binds a device without
  display as upstream defines one: `HAS_DISPLAY` false (`i915_drv.h`: no
  pipe in `pipe_mask`), for which `intel_device_info_runtime_init`
  (`intel_device_info.c` 432-444) clears `DRIVER_MODESET | DRIVER_ATOMIC` and
  the display information of the device; the module then runs as today and
  the present client stays an ordinary file until the display is lent.

**P4.6a Console framebuffer and Display Properties (review 2).**
`intel_fbdev_set_par` (`intel_fbdev.c` 80-92) is `drm_fb_helper_set_par`
(`drm_fb_helper.c` 1460-1493), which only commits the helper's existing
modesets again and returns 0 whatever the commit answered;
`drm_fb_helper_check_var` (1370-1446) refuses a size beyond the framebuffer
and every format change ("changes ... are currently not pushed back to KMS").
So fbdev is not the mode-setting path. Amended:

- `intel_fbdev.c` with `drm_fb_helper.c` stays for what it does upstream: the
  first console framebuffer (`intel_fbdev_init_bios` 372-515 reuses the
  firmware's when every active pipe fits in it; `intelfb_create` 191-340
  releases one that is too small, 214-224, and `intelfb_alloc` 134-189 takes a
  stolen object when twice its size fits in stolen, else shmem), its pin and
  its write-combined aperture mapping (`intel_pin_and_fence_fb_obj`,
  `i915_vma_pin_iomap`, 244-298), the `fb_info` handed to the CiukiOS fbdev at
  `register_framebuffer`, blanking (`fb_blank`: DPMS through
  `drm_client_modeset_dpms`), `lastclose` restore and hotplug.
- A Display Properties change is a KMS commit by an in-kernel DRM client, the
  DDX's sequence in the kernel: `intel_xf86crtc_resize`
  (`src/uxa/intel_display.c` 1514-1605) allocates the new front buffer,
  `drmModeAddFB` (1559), applies every enabled CRTC with `drmModeSetCrtc`
  (`intel_crtc_apply`, 448-503), removes the old framebuffer (1586) and on
  any failure puts the old front buffer and framebuffer id back (1592-1603).
  The console client does the same with upstream's calls: a new object as
  `intelfb_alloc` allocates it and `intel_framebuffer_create` (growth beyond
  the firmware framebuffer is an ordinary allocation), pinned and mapped as
  `intelfb_create` does; the CRTC routing of `drm_client_modeset_probe`
  (`drm_client_modeset.c`) with the requested mode in each `drm_mode_set`
  (the user mode `drmModeSetCrtc` carries: on a fixed panel the encoder's
  `compute_config` scales it, `intel_lvds.c`), then
  `drm_client_modeset_commit`, which builds the atomic state with
  `__drm_atomic_helper_set_config`, the function behind SETCRTC's
  `drm_atomic_helper_set_config`.
- Master exclusion: `drm_client_modeset_commit` holds
  `drm_master_internal_acquire` (`drm_auth.c` 455-465) for the commit and
  answers `-EBUSY` while a master exists; the request then fails unchanged
  (the DDX owns the modes).
- Errors and rollback: the commit's error is the request's result. On any
  failure after the allocation the previous framebuffer and modesets are put
  back in the client and committed again when the failed commit had touched
  the hardware (an atomic check failure touches nothing), the new framebuffer
  is released, and the console keeps the previous `fb_info` view. On success
  the fb helper adopts the new framebuffer (`helper->fb`, its client's
  modesets and `fb_info` geometry and view), so `lastclose`, blanking and
  hotplug act on the current mode, and the previous framebuffer is released
  after the commit (its unpin is the plane state's).

**P4.7a The DOS/firmware hand-over as one transaction (review 3).** The DM6
full-screen transaction runs upstream's system suspend and resume around the
VBIOS mode set, with the PCI device powered (no `pci_save_state`,
`pci_disable_device`, `pci_set_power_state`: the firmware needs the device),
serialized under the display owner's presenter section and the DRM
reservation, so no client request, present, hotplug work or fbdev access runs
between `begin` and the end of `end`.

`begin`, in upstream's order (`i915_pm_prepare`/`i915_pm_suspend`/
`i915_pm_suspend_late`, `i915_driver.c` 1154-1278):

| Step | Upstream | Gen2/gen3 |
| --- | --- | --- |
| refuse with a master | — | CiukiOS: `-EBUSY` while a file is the DRM master (P4.11a); nothing touched |
| GEM idle | `i915_drm_prepare` → `i915_gem_backup_suspend` → `i915_gem_suspend` (`gem/i915_gem_pm.c` 23-84: user fault mappings revoked, the GT idle within `I915_GT_SUSPEND_IDLE_TIMEOUT`, else wedged) | the lmem backup steps do nothing (no lmem) |
| power domains, polling | `intel_power_domains_disable`; `drm_kms_helper_poll_disable` | as upstream |
| display off | `intel_display_suspend` (`intel_display.c` 2422-2439: `drm_atomic_helper_suspend`, the state kept in `modeset_restore_state`) | as upstream; `intel_dp_mst_suspend`: no DP, not called |
| interrupts, hotplug | `intel_runtime_pm_disable_interrupts` (`i915_irq.c` 4614), `intel_hpd_cancel_work` (`intel_hotplug.c` 724) | as upstream (queued hotplug and poll work cancelled, so nothing commits under the firmware) |
| encoders, hw | `intel_suspend_encoders`, `intel_suspend_hw` | encoders without a `suspend` hook; `intel_suspend_hw` is LPT only |
| GGTT | `intel_dpt_suspend`; `i915_ggtt_suspend` (`gt/intel_ggtt.c` 131-203: unpinned vmas evicted, every entry cleared) | no DPT; then CiukiOS writes the firmware's entries back (the 1:1 stolen map the owner recorded at the binding: a VBE mode's linear framebuffer is reached through them) |
| display registers | `i915_save_display` (`i915_suspend.c` 86-101: `DSPARB`, `SWF*`) | as upstream; `intel_opregion_suspend`: no ACPI |
| console | `intel_fbdev_set_suspend(SUSPENDED, true)` (`intel_fbdev.c` 633-691: the fbdev suspended, fbdev hotplug processing held) | as upstream; the CiukiOS fbdev stops drawing |
| late | `i915_gem_suspend_late` (126-211), `intel_uncore_suspend`, `intel_power_domains_suspend` | as upstream; no DMC, no `vlv_suspend_complete` |
| VGA | — | CiukiOS: the firmware's `VGACNTRL` and `SR01` the module saved before its first `intel_vga_disable` (21.4 P4.7), then the VBIOS mode set in the BIOS VM |

`end`, in upstream's order (`i915_pm_resume_early`/`i915_pm_resume`,
1299-1440): `intel_uncore_resume_early`, `intel_gt_check_and_clear_faults`,
`intel_power_domains_resume`; `sanitize_gpu` (312-321: nothing on gen2/gen3,
whose reset clobbers the display, `i915_pci.c` 182, 204, 244);
`i915_ggtt_enable_hw` (`gt/intel_ggtt.c` 1222: `intel_gmch_enable_gtt`, the
firmware may have changed `PGETBL_CTL`); `i915_ggtt_resume` (1308: every bound
vma's entries rewritten, fences restored); `i915_restore_display`
(`i915_suspend.c` 104-121: `SWF*`, `DSPARB`, `intel_vga_redisable`);
`intel_runtime_pm_enable_interrupts` before any batch and any mode set (the
comment at 1325-1335); `drm_mode_config_reset`; `i915_gem_resume`
(`gem/i915_gem_pm.c` 213: the engines restarted from reset state: the
firmware's engine configuration is not trusted); `intel_modeset_init_hw`,
`intel_init_clock_gating`, `intel_hpd_init`; `intel_display_resume`
(`intel_display.c` 8943: readout, sanitize, the saved state committed);
`intel_hpd_poll_disable`, `drm_kms_helper_poll_enable`;
`intel_fbdev_set_suspend(RUNNING)` (a stolen console framebuffer is cleared
first, 676-679: the CiukiOS fbdev repaints); `intel_power_domains_enable`.
Not called on these chips: `i915_pcode_init`, `intel_dpt_resume`,
`intel_dmc_ucode_resume`, `intel_pps_unlock_regs_wa`, `intel_init_pch_refclk`,
`intel_dp_mst_resume`, `intel_opregion_resume`, `intel_gvt_resume`,
`vlv_resume_prepare`, `intel_display_power_resume_early` (HSW+/VLV paths).
Stolen memory is volatile across the session as across S3 (the firmware
draws in it): upstream keeps nothing there that outlives a suspend (rings are
reset, the scratch is rewritten, the console is cleared).

The transaction completes only when `end` did: a step of `begin` that fails
before the display went off aborts with the display untouched; a failure
later, or in `end`, is P4.8a's containment (the display stays the
firmware's, the generic `vesa` owner takes it). While DOS owns the display
SETMASTER is refused (`-EBUSY`, the dispatcher's guard: the transaction holds
the reservation), so no master is acquired between `begin` and `end`. The
layer's `linuxdrm_kms_suspend/resume` (generic helper, 14.8) is not used for
this module: it has none of the GEM, GGTT, interrupt, hotplug, fbdev or
`SWF`/`DSPARB`/VGA steps (a module hook in that seam, listed for fx-gpuplat).

**P4.10a PRESENT follows the committed scanout (review 4).** The presenter
keeps no probe-time copy of the plane (`cfg.scan_*`, `front_handle`). The
module publishes one scanout record: the framebuffer reference
(`drm_framebuffer_get`), its object's handle in the present client, pitch,
visible size, bytes per pixel, tiling, GGTT view and the pipe of the CRTC
that scans it out, taken from the committed plane state under the modeset
locks; `valid` only while the console client's configuration is the
committed one. Publication is transactional: every commit path of the
console (initial configuration, a Display Properties change and its
rollback, `lastclose` restore, hotplug reconfiguration, the DOS transaction)
first withdraws the record and drains presents (a present holds the record
across its batch and its `GEM_WAIT`; replacement waits for the holder, bounded
by the present's own wait), commits, then publishes the new one. PRESENT
answers `-EAGAIN` with no valid record: while a file is the DRM master (the
DDX presents its own clients through DRI2), during the DOS transaction, and
between a failed commit and its rollback. The scan-line wait is emitted only
for an active pipe (`crtc_state->hw.active`); the round-8 GTT read stays the
fallback when the scanout is not a blitter target.

**P4.8a Clean removal and containment (review 5; gpuplat D3, section 6,
16.7).** Two different ends:

- *Clean removal* (a new mode generation, safe mode, shutdown, a refused
  qualification), only while the leases are valid and nothing is open: in
  upstream's order (`i915_driver_remove`, `i915_driver.c` 972-1001):
  `i915_driver_unregister` (767-790: `intel_fbdev_unregister`,
  `drm_kms_helper_poll_fini`, `drm_atomic_helper_shutdown`: every CRTC off;
  `drm_dev_unplug`), `i915_gem_suspend`, `intel_modeset_driver_remove`,
  `intel_irq_uninstall`, `intel_modeset_driver_remove_noirq`,
  `i915_gem_driver_remove`, `intel_modeset_driver_remove_nogem`
  (`intel_vga_unregister`), `i915_driver_hw_remove`, then the release. Only
  after it returned does authority move: the firmware's GTT entries and VGA
  state written back (P4.7a's last row), the `vesa` owner sets the mode
  through VBE and intel2d activates on it. `i915_port_destroy` still answers
  `-EBUSY` with an open character-device file or a client mapping, and then
  nothing is torn down (gpuplat 13.2: unbind refuses while the client is
  open).
- *Containment* (the engine not proven idle, an unwound probe or teardown, a
  lost lease, a failed `end` of P4.7a, a failed VBE takeover after a clean
  removal): no module code runs again (`i915_port_abandon`, the layer's
  quarantine); every page that may still be DMA-visible (ring, status page,
  scratch, bound objects, the console framebuffer) stays retained for the
  boot; intel2d does not activate on the device (the owner stays stopped and
  quarantined: no competing register access); the display falls to the
  generic driver only through a VBE mode set, which reprograms the pipes from
  the firmware's own state, and when that fails too the last committed
  scanout stays on screen and the failure is reported in the self-test
  record (RSKT `wrkc24_3.htm` 212: the generic driver is the fallback, never
  a second programming of the same chip).

**P4.11a One display owner with fx-ddx-intel.** As 21.4 P4.11, with P4.1a's
consequences: the DDX's primary open is the master while X runs
(`I830EnterVT`/`I830LeaveVT`: `drmSetMaster`/`drmDropMaster`,
`src/uxa/intel_driver.c` 1114-1132); the console commits and PRESENT are
refused meanwhile; LeaveVT (DROPMASTER) lets the console commit and the DOS
transaction run; the DDX's exit restores the console through `lastclose`.

**P4.12a Acceptance (review 6).** Admission gates are functional, per phase:
a mode change shows the requested mode and the console draws in it; GL
renders and presents after it; panel power, backlight and DPMS switch;
repeated DOS and DDX sessions return to a working desktop; every fault above
ends contained within its bound. Comparisons of register values, PLL
dividers or pixels against upstream's are diagnostics in the host model and
the self-test report, never a gate (driver rule 1).

| Phase | Content | Functional gate (host model unless noted) |
| --- | --- | --- |
| P4a | P4.2 units compiled and linked; `DRIVER_MODESET`; upstream probe order with the display (`intel_modeset_init_noirq`, `intel_irq_install`, `intel_modeset_init_nogem`, `i915_gem_init`, `intel_modeset_init`); readout of pipes, planes, encoders, connectors, VBT, EDID over the GMBUS/GPIO model | per chip: the pipe mask, planes, encoder and connector sets of P4.3/P4.4; connectors report modes; an owner that does not lend the display binds as before |
| P4b | P4.1a internal clients; P4.10 leases; `intel_fbdev` console framebuffer and `fb_info`; P4.10a scanout record | master/console/DDX/GL sequences of P4.1a; reuse and rejection of the firmware framebuffer; PRESENT on the published scanout |
| P4c | P4.6a mode changes with rollback, DPMS, panel and backlight; P4.9 interrupts | mode changes incl. growth, a refused change keeps the previous mode, master exclusion; boards for the PLL/panel timing |
| P4d | P4.7a transaction, P4.8a removal and containment | pending GPU work, queued hotplug, firmware-modified GTT and engine state, rendering after return; busy clients, failed idle, partial probe, failed VBE takeover; boards and tester logs (no gen2/gen3 QEMU device) |
| P4e | overlay (Xv), the DDX as master | with fx-ddx-intel |

**P4.13 settled by the round-11 directive.** (1) bind once; (3) `intel_fbdev`
with `drm_fb_helper.c` for allocation and mapping, modes through the KMS
commit; (7) the module's own suspend and resume. Still open: (2) desktop 2D
while bound, (4) interrupt route or polled handler, (5) VBT without
`CONFIG_ACPI`, (6) the layer amendments (now also `linuxdrm_client_call` and
the module suspend/resume hook).

### 22.3 P4a: the display units linked, readout (implemented)

**Units** (`build.py DISPLAY`, 48, compiled unchanged from the pinned
archive; 144 files vendored with their header closure, 149 with 22.9's):
`display/intel_display.c`, `intel_modeset_setup.c`, `intel_modeset_verify.c`,
`intel_atomic.c`, `intel_atomic_plane.c`, `intel_crtc.c`,
`intel_crtc_state_dump.c`, `i9xx_plane.c`, `intel_sprite.c`, `intel_cursor.c`,
`intel_fb.c`, `intel_fb_pin.c`, `intel_frontbuffer.c`, `intel_plane_initial.c`,
`intel_dpll.c`, `intel_cdclk.c`, `intel_display_power.c`,
`intel_display_power_map.c`, `intel_display_power_well.c`,
`intel_fifo_underrun.c`, `intel_hotplug.c`, `intel_vga.c`, `intel_bios.c`,
`intel_gmbus.c`, `intel_quirks.c`, `intel_connector.c`, `intel_color.c`,
`intel_global_state.c`, `intel_bw.c`, `intel_lvds.c`, `intel_crt.c`,
`intel_dvo.c`, the six `dvo_*.c`, `intel_sdvo.c`, `intel_tv.c`,
`intel_panel.c`, `intel_backlight.c`, `intel_fbc.c`, `intel_pm.c`,
`i915_irq.c`, `i915_suspend.c`, `gem/i915_gem_phys.c`, `gem/i915_gem_pm.c`.
Against 21.4 P4.2: `intel_sprite.c`, `intel_crtc_state_dump.c` and
`intel_bw.c` are added (the plane checks, the state dump and the bandwidth
state run on every platform); `intel_fbdev.c` with `drm_fb_helper.c` joined
later in the round (22.9); `intel_overlay.c` (P4e) is not compiled yet. The
i686 object grows from 390 250 to 910 125 bytes of text with P4a and to
941 596 with 22.4, 22.5 and 22.9-22.10 (123 units; data 288, bss 11 440;
`stage_i915`, `tests/host/test_i915_port.py`); no FPU/SIMD instruction, no
frame over 4 KiB.

**What they reference in units not compiled** (`excluded_display.c`, 216
functions, classified by reading every call site): 133 EXCLUDED (a path of
another generation: reaching one faults the port), 70 ABSENT (a generic
path calls it and upstream returns at once on gen2/gen3; the condition is
cited at each) and 13 with upstream's body for the gen2/gen3 branch (the
panel power sequencer of a GMCH chip, predicates and table lookups, the
DBUF global state every platform records active pipes in). The host model
runs the probe, connector probing, load detection, mode sets and the
teardown on every admitted chip with a reached EXCLUDED stand-in as a
failure. The list is in `third_party/linux-i915-6.1.100/PATCHES.md`
(round 11).

**Probe and teardown** (`display.c`, `probe.c`): upstream's order,
`i915_driver_probe` 873-970: the software state of the early probe for
every bind; with the display lent, `intel_device_info_runtime_init`,
`intel_modeset_init_noirq`, `intel_irq_install`, `intel_modeset_init_nogem`,
then the GEM/GT steps of rounds 2-10 with `intel_init_clock_gating`,
`intel_modeset_init`, `drm_dev_register`, `intel_display_driver_register`,
`intel_power_domains_enable`; the teardown is `i915_driver_remove`'s order
(972-1001). Not called: `intel_detect_pch` (no PCH), `intel_setup_mchbar`
(when the firmware left MCHBAR disabled it allocates bus space and writes
the bridge's configuration, `i915_driver.c` 177-214; the mirror then reads
as the firmware left it), `intel_opregion_setup` (no ACPI),
`intel_dram_detect`, `intel_bw_init_hw` (display 9+). `i915_ggtt_enable_hw`
runs at upstream's place (`i915_driver_hw_probe` 638) since 22.10. A bind
without the display (the production platform until P4b) is a device
without display as upstream defines one; it runs as in rounds 1-10 (the 21
earlier scenarios pass unchanged).

**The display lease** (`i915_port.h`: `cfg.display`, `io.port_read`,
`io.port_write`, `io.rom`): every register of the BAR, the whole GTT (the
firmware's entries recorded at the bind and put back at the hand-back), the
VGA ports 0x3c0-0x3df, the video BIOS image. Upstream's own
`intel_plane_initial.c` takes the firmware plane over (the round 9-10
stand-in built from `cfg.scan_*` serves only the bind without display).

**Interrupts** (21.4 P4.9, decision 4 still open): polled. `intel_irq_install`
registers upstream's handler; the layer's action is the port's wrapper
(upstream's handler, then the breadcrumb signalling of rounds 2-10); `IER`
writes are dropped by the gate, so no line is asserted. A consequence seen
in the model: the DRM core's vblank count is as fresh as the last wait step
(a relative vblank wait can end early by the frames that passed unpolled).

**Upstream defects met.** (1) `i830_enable_pipe` before any CRTC exists
(`intel_power_domains_init_hw` on an 830M whose firmware left a pipe off)
waits through a NULL CRTC: one listed patch (`patches/0002`) plus an empty
CRTC list from the glue. (2) `intel_dvo_init` leaks the connector state when
no transmitter answers: suppressed by count in the host test, not patched.

**Layer changes** (listed for fx-gpuplat): `struct seq_file.private`,
`struct device.power.is_suspended` (fields upstream units read), and one
`struct pid` per process while referenced: `drm_master_check_perm`
(`drm_auth.c` 236-245) compares the pointers, and the layer made a new
object at every change of the calling client, so a former master (the DDX
at EnterVT) could not set the master again once another client had called
the layer. P4.1a's master sequences need it.

**Host evidence** (`tests/host/i915_port_test.c` `display-gen2`,
`display-gen3`, on `tests/host/i915_display_model.h`: pipes running from
their PLL's dot clock, PIPESTAT and ISR/IMR/IIR, the panel sequencer, GMBUS
with EDIDs, open-drain GPIO lines without a slave, VGA ports, a ROM with a
VBT), per chip, functional gates only:

| Chip | CRTCs | Connectors | Firmware output |
| --- | --- | --- | --- |
| 830M | 2 (both kept running, the "pipes" well; pipe B off at the bind: patch 0002) | VGA (no DDC answer on the bit-banged bus: load detection, a full mode set) | CRT, pipe A |
| 845G, 865G | 1 | VGA | CRT, pipe A |
| 855GM | 2 | VGA, LVDS | panel, pipe B (plane A); VBT from the ROM |
| 915G, E7221, 945G | 2 | VGA (945G: hotplug detection, then DDC) | CRT, pipe A; 915G: VBT from the ROM |
| 915GM, 945GM, 945GME | 2 | VGA, LVDS, TV | panel, pipe B; 945GM: VBT from the ROM |

For each: `DRIVER_MODESET`; the object counts through
`DRM_IOCTL_MODE_GETRESOURCES`; the firmware's 1024x768 mode and framebuffer
inherited on its pipe (`GETCRTC`, `GETFB`) with the picture intact; connected
outputs report modes (the monitor's EDID over GMBUS, the panel's fixed mode);
the first primary file is the master, drops and sets it again, a second file
may not; two relative vblank waits through the polled handler; a blit
through the engine; no `drm_err` line, no WARN, no fault; a clean removal
leaves every pipe, plane and port off (the 830M's pipes stay on, as
upstream) and the firmware's GTT entries back. The TV connector's forced
probe (a load detection) answers "unknown" while both pipes show the
console and runs on a free pipe in the hotplug scenario (22.10).

### 22.4 P4.1a and P4.10a: the internal present client, PRESENT on the committed scanout (implemented, module side)

**The client** (`present.c`). With the display lent, the present client is
`drm_client_init(&i915->drm, &p->present_client, "ciukios-present", ...)`
with `drm_client_register`; its unregister callback (`drm_client_release`)
runs at `drm_dev_unregister`. Its file is on `dev->filelist_internal`: not
counted in `open_count`, never the master, and not counted by
`linuxdrm_unbind`. Its requests are `i915_gem_create_ioctl`,
`i915_gem_pwrite_ioctl`, `i915_gem_execbuffer2_ioctl`, `i915_gem_wait_ioctl`,
`drm_gem_handle_create` and `drm_gem_handle_delete` called with that file;
their user pointers are kernel memory through `linuxdrm_call_user` (new
layer entry, listed for fx-gpuplat: `linuxdrm_call` with a user accessor in
force for the operation). On the window lease (no display) the round-9
ordinary file stays.

**PRESENT** (`i915_port_present_blt` with the display): one layer operation.
It holds `drm_master_internal_acquire` (`-EAGAIN` while a file is the
master), reads under the mode-setting locks the framebuffer the committed
primary plane of the active CRTC scans out (object, pitch, visible size of
the CRTC's mode, bytes per pixel, tiling, pipe), takes a framebuffer
reference, submits the X server's copy into it (the scan-line wait names
that pipe; the verifier admits the wait for the pipe and lines of the
running present, `ciuki_i915_present_scanout`), waits for it and drops the
references. The layer runs one operation at a time, so no commit can
replace the framebuffer while a present is in flight and no present can
start on a stale one: the drain of P4.10a is the operation boundary.
`-EAGAIN` also with no active CRTC and while the display is handed to the
firmware (22.5); `-EINVAL` when the client's pixel size is not the
framebuffer's.

**A consequence for the adapter (decision needed, 22.7-2).** The layer's
CiukiOS adapter opens every client on the primary minor
(`linuxdrm/adapter.c` 269: `linuxdrm_open(o->device, 0, 0, ...)`, pid 0). On
a mode provider the first such file is the DRM master (upstream
`drm_master_open`): console commits and PRESENT would then be refused for
as long as any GL program runs. Linux's GL clients are never masters (render
node, or a DRI2-authenticated file of the X server's). The host scenarios
open GL files on the render minor (`linuxdrm_open(dev, pid, 1, ...)`:
`DRIVER_RENDER`, every ioctl Mesa's clients use is `DRM_RENDER_ALLOW`).

**Host evidence** (`display-gen2`, `display-gen3`, all ten chips): no
character-device file open after the bind; a render-node GL file presents
64 rows into the inherited framebuffer (pixels compared in the model's
stolen memory, the rest of the firmware picture kept, the wait on the
firmware's pipe: B on the panel chips); a wrong pixel size refused; with a
primary file open (the master) `-EAGAIN`; after DROPMASTER presents again;
after SETMASTER refused again; after the master's close presents again;
three more GL sessions open, present and close; `files_open` 0 at the end;
the unbind is not held by the internal file.

### 22.5 P4.7a: the hand-over transaction (implemented, module side)

`i915_port_display_suspend` / `i915_port_display_resume` (`display.c`), each
one layer operation, in the order of 22.2's tables, calling upstream's
functions: `i915_gem_suspend`, `intel_power_domains_disable`,
`drm_kms_helper_poll_disable`, `intel_display_suspend`,
`intel_runtime_pm_disable_interrupts`, `intel_hpd_cancel_work`, the
encoders' `suspend` hooks, `intel_suspend_hw`, `i915_ggtt_suspend`,
`i915_save_display`, `intel_fbdev_set_suspend`, `i915_gem_suspend_late`,
`intel_uncore_suspend`, `intel_power_domains_suspend`; then the firmware's
GTT entries recorded at the bind are written back and `VGACNTRL`/`SR01` take
the values read before the module's first `intel_vga_disable`. The return:
`intel_uncore_resume_early`, `intel_gt_check_and_clear_faults`,
`intel_power_domains_resume`, `i915_ggtt_resume`, `i915_restore_display`,
`intel_pps_unlock_regs_wa`, `intel_runtime_pm_enable_interrupts`,
`drm_mode_config_reset`, `i915_gem_resume`, `intel_modeset_init_hw`,
`intel_init_clock_gating`, `intel_hpd_init`, `intel_display_resume`,
`intel_hpd_poll_disable`, `drm_kms_helper_poll_enable`,
`intel_fbdev_set_suspend`, `intel_power_domains_enable`. Refused with
`-EBUSY` while a file is the master. A failed `intel_display_suspend` puts
polling, power domains and GEM back and reports its error with the display
untouched. The return succeeds only when no saved state is left and the
CRTCs active before the hand-over are active again; otherwise `-EIO` (the
owner's containment, P4.8a). In between: PRESENT `-EAGAIN`, a new file
`-EBUSY` (the port's `open`; CiukiOS glue), and the owner's reservation
keeps client requests out (production wiring, open).

Completed later in the round (22.10): `i915_ggtt_enable_hw` at the return,
the refusal of every client request while the firmware has the display, and
the return's repetition after a failed GTT enable.

**Host evidence** (all ten chips, twice each): refused with a master; a
blit pending at `begin` is finished first; then every CRTC and plane off
(the 830M's pipes stay on), the firmware's 512 stolen entries back in the
GTT, `VGACNTRL` as at the bind, PRESENT and a new open refused; the model's
firmware session then enables the VGA plane with a 640x480 pipe A and its
own PLL, locks the panel registers, rewrites the ring registers and the
status page address and fills stolen memory; after `end`: the saved
1024x768 mode on its pipe with a framebuffer, the VGA plane off, the pending
blit's result, a new blit, a present with its pixels in the scanout, no
`drm_err`, no WARN, no fault. A second `end` answers `-EINVAL`.
Not covered by the model: a hotplug queued at `begin` (the cancel is
upstream's call), a failing restore.

### 22.6 State of the phases after round 11

| Phase | State |
| --- | --- |
| P4a | **Done on the host model** (22.3), ten chips. |
| P4b | **Module side done** (22.4, 22.9): internal present client, PRESENT on the committed scanout, upstream's fbdev console with its `fb_info` view, the display lease in the port's seam. **Open: the owner's side** (22.11): intel2d binds the module once and lends the display, the CiukiOS fbdev draws in the console's view, the adapter's render-node opens (22.7-2). Production still binds without the display. |
| P4c | **Module side done** (22.9): Display Properties mode changes with growth, refusal without change and rollback; the outputs' probe with their modes; DPMS; panel power and backlight; the TV load detection. **Open:** the interrupt route (decision 4), the owner's side (22.11), boards for PLL and panel timing. |
| P4d | **Module side done** (22.5, 22.10): the hand-over transaction with the GTT enable, the request gate, a hung engine at its start, hotplug across it; clean removal, a removal refused whole (open file, engine not idle), a failed bind unwound whole, a failed return contained by abandon. **Open: the owner's side** (22.11): the BIOS VM's mode set between the two calls, the reservation, the `vesa` take-over. |
| P4e | Open (overlay, the DDX as master, physical cursor objects) with fx-ddx-intel. |

### 22.7 Decisions needed (round 11)

1. **Patch 0002** (upstream `i830_enable_pipe` waits through a NULL CRTC
   when a pipe is off at the bind of an 830M): keep the listed patch, or do
   not admit the display on the 830M until an upstream fix exists.
2. **GL client files on a mode provider**: the adapter must not make a GL
   program the DRM master (22.4). Open them on the render minor when the
   module has `DRIVER_RENDER`, in the adapter (fx-gpuplat's file, all
   families) — recommended, upstream's model; or keep primary opens and drop
   the master after each open.
3. **The console mode selector** (implemented as proposed, 22.9): the
   connectors' `cmdline_mode` with upstream's fbdev reconfiguration and
   commit, instead of 22.2 P4.6a's own client that swaps the helper's
   framebuffer. Consequence to accept or not: a growth releases the old
   framebuffer before the new one is shown (upstream's `intel_fbdev_fini`),
   so the screen is off for that mode set, and a failure after the memory
   check comes back on a new framebuffer the owner repaints (the memory
   check makes that failure improbable: 22.9).
4. **Interrupts**: still polled. A routed line (the layer's interrupt
   service, `IER` written as upstream) removes the staleness of vblank
   counts between wait steps; it needs the owner's routed PCI line in
   `cfg`.
5. **Kernel text**: the module's object grows by about 538 KiB (390 250 to
   941 596 bytes) with the display and fbdev units; fx-kmod K2's family
   module carries it.
6. **Layer changes for fx-gpuplat**: `linuxdrm_call_user`; one `struct pid`
   per process; `seq_file.private`; `device.power.is_suspended`; a work item
   whose first lock is a mutex the waiter holds is postponed;
   `flush_workqueue` flushes its own queue; `ldrm_work_after_locks`. One
   request (22.11): a hold on a bound device (no open, ioctl, mapping fault
   or close dispatched until released), the part Linux's process freezer
   plays during a suspend.
7. **DMI**: no quirk table matches (no SMBIOS strings reach the module):
   upstream's DMI quirks for these chips (LVDS absent on some desktop
   boards, backlight inversion, spurious CRT detection) do not apply until a
   DMI service exists. Accept for the beta or provide `dmi_check_system`
   from the kernel's SMBIOS reader.
8. **A monitor plugged in later on a chip without CRT hotplug** (every chip
   but the 945 family): upstream 6.1.100 does not poll that connector
   (22.10, defect 2). Accept the rescan at Display Properties
   (`i915_port_output`), recommended; or have the owner call it
   periodically (CiukiOS behaviour upstream does not have); or patch
   upstream's poll initialisation (a listed patch).
9. **A failed bind keeps the firmware's picture** (22.10): the unwinding
   writes no display register, so the generic driver goes on with the
   inherited mode. The alternative is upstream's shutdown (every CRTC off)
   followed by the owner's VBE mode set, the same path as after a clean
   removal.
10. **The owner's side** (22.11) is a plan for review: it changes
    `core/display.c`'s mode ownership for this family and the CiukiOS
    fbdev's framebuffer during a session.

### 22.8 Evidence boundary

Host model only. No gen2/gen3 device exists in QEMU; everything above needs
boards or tester logs before it is called working on silicon: the PLL and
panel timing of every mode set, the polled handler's assumption that `IIR`
latches unmasked events with `IER` clear, GMBUS and bit-banged DDC timing,
the VBT of real video BIOS images (the model's has one block), stolen
memory and GTT contents after a real VBIOS mode set, the DOS return on
machines whose firmware reprograms `PGETBL_CTL` or `GMCH_CTRL`, backlight
control on panels in the legacy combination mode (the `LBPC` configuration
byte, which the gate refuses today), CRT hotplug on the 945 family, the TV
DAC's load detection.

### 22.9 P4b/P4c: the console, Display Properties, outputs, backlight (implemented, module side)

**Units.** `display/intel_fbdev.c` and `drivers/gpu/drm/drm_fb_helper.c`
(149 files vendored in all this round, 438 in the import), compiled
unchanged into the module's namespace; the second against upstream's
`include/linux/fb.h`. `fbdev.c` is the part of `drivers/video/fbdev/core`
the two units call, for a system without `/dev/fb` and fbcon:
`framebuffer_alloc`/`_release`, `register_framebuffer` (the one `fb_info`
becomes the port's console and gets fbcon's first `fb_set_par`,
`fbcon.c fbcon_init`), `unregister_framebuffer`, `fb_set_suspend`, the
colour-map arrays; the drawing and deferred-I/O entry points exist because
the helper's tables name them and report a fault if reached.

**The console** (`i915_port_console`): the framebuffer upstream's fbdev
registered: the firmware's when every active pipe fits in it and the
console's configuration fits in it too (`intel_fbdev_init_bios` 372-515,
`intelfb_create` 219-230), else a new object at the firmware's depth
(`preferred_bpp`, 486; 32 bpp when there was no firmware framebuffer, 543);
the view is `fb_info.screen_base`, the write-combined aperture mapping
`intelfb_create` made. Width and height are what every active output shows
(the smallest committed mode), the surface is the framebuffer.
`i915_port_console_blank` is the fbdev's `fb_blank` (DPMS through
`drm_client_modeset_dpms`). `lastclose` is upstream's
(`intel_fbdev_restore_mode`).

**Display Properties** (`i915_port_console_mode`; decision 22.7-3). The
requested size becomes the selected mode of every connected output that
reaches it, through the connector's `cmdline_mode` (what `video=WxH@R`
leaves; `drm_client_modeset.c drm_connector_pick_cmdline_mode` 162-232
honours it), after a forced probe of each (`fill_modes`). Then upstream's
own reconfiguration: `drm_fb_helper_hotplug_event` when the framebuffer is
large enough, else `intel_fbdev_fini`, `intel_fbdev_init` and
`intel_fbdev_initial_config_async` (a new framebuffer through
`intelfb_alloc`); the commit's result is
`drm_fb_helper_restore_fbdev_mode_unlocked`'s (the review's objection was to
`set_par`, which drops it). A fixed panel shows a smaller size the way the
DDX's scaled modes reach the kernel (`intel_output_panel_edid`,
`src/uxa/intel_display.c` 961-1004, then `drmModeSetCrtc`): its modeset
takes a CVT user mode of the selected size and `intel_lvds_compute_config`
scales it; after a later hotplug the module's registered client puts that
user mode back. The commits are a DRM client's
(`drm_client_modeset_commit`: `__drm_atomic_helper_set_config`, the function
behind SETCRTC).

Answers, each tested: `-EBUSY` while a file is the master, nothing touched;
`-EINVAL` when no connected output reaches the size, nothing touched;
`-ENOMEM` when the framebuffer must grow and the memory for the new one is
not there beside the current one, nothing touched: the memory is obtained
and given back before anything is reconfigured, the DDX's order
(`intel_xf86crtc_resize` 1551-1562 allocates the new front buffer and adds
its framebuffer first); any later failure rolls back: the previous
selection is put back the same way and committed, and the request answers
the failed attempt's error (`-ENODEV` when no console came up; upstream
drops the cause). Because a growth releases the old framebuffer first, a
rollback from there comes back on a new framebuffer the owner repaints, and
should that fail too there is no console until a later request succeeds
(the owner's containment case).

**Outputs** (`i915_port_output`): the index-th connector with a forced
probe (the module's detect and get_modes), its status and modes in the
layer's `linuxdrm_kms_output` records: Display Properties' list of modes
and its rescan. A status that changed fires upstream's delayed hotplug
event, which reconfigures the console.

**Backlight** (`i915_port_backlight`, `_set`): Linux's backlight class on
the device `intel_backlight.c` registers for the panel
(`backlight_device_set_brightness`, `actual_brightness`).

**Host evidence** (`display-gen2`, `display-gen3`, `display-biosfb`; ten
chips): the firmware framebuffer reused with its picture, drawn through the
view, blanked and unblanked with the panel's power and backlight, the
backlight level set and kept across DPMS, the console restored after a
master turned every CRTC off and exited; 800x600 in the same framebuffer
(the panel scales it) with PRESENT clipped to it; a size no output reaches
refused; a growth without the memory refused untouched; one whose pages
vanish after the check rolled back to 800x600 on a framebuffer of its own
with PRESENT following; the same with the pages gone for good leaving no
console until the next request; growth to 1280x1024 on a new framebuffer
with PRESENT following, and back; a firmware framebuffer too small for the
monitor's preferred mode released at the bind (945G: 800x600 firmware mode,
1024x768 monitor), PRESENT landing in the console's framebuffer and not in
the firmware's memory.

### 22.10 P4d and failure paths, completed on the module side (implemented)

**The return enables the GTT** (`resume_fn`): `i915_ggtt_enable_hw` first,
as `i915_drm_resume` 1312 (`intel-gtt.c intel_gmch_enable_gtt` 744-786:
`PGETBL_CTL` rewritten with the value saved at the probe, on gen2
`I830_GMCH_ENABLED` in the bridge's `I830_GMCH_CTRL`). The gate admits that
configuration word with exactly that bit added to what the register holds,
writes nothing when the bit is set, and needs the owner's configuration
write otherwise (`io.pci_write`, gen2 too with the display lease). Upstream
logs a failure and goes on; here the return stops with `-EIO`, nothing else
touched and the display still handed over, and may be called again (the
early half runs once). The same call runs at the bind, where upstream runs
it.

**No request runs under the firmware.** Linux suspends devices with every
process frozen (`kernel/power/suspend.c` 358-372, before
`dpm_suspend_start`, 508). Here the owner's reservation plays that part
(22.11); what arrives anyway is refused whole: a new file and every ioctl
of an open one `-EBUSY` (`device.c`: so a former master cannot set the
master again while DOS owns the display), PRESENT `-EAGAIN`, the console,
output and backlight requests `-ENODEV`; the polled interrupt service does
nothing. A mapping fault or a file's close cannot be refused by the module:
they are the reservation's (22.7-6).

**A hung engine at `begin`**: upstream's `i915_gem_suspend` waits its bound
and wedges the GT; the hand-over proceeds and the return restarts the
engine (no reset on gen2/gen3, whose reset clobbers the display).

**Hotplug.** An event queued when the hand-over begins commits nothing
under the firmware (`intel_hpd_cancel_work`, interrupts reset) and is
processed after the return (`intel_hpd_poll_disable`'s work runs
`drm_helper_hpd_irq_event`). PRESENT's pipe follows the committed state
through plug and unplug.

**A failed bind** after the hardware state readout is unwound whole and
writes no display register (decision 22.7-9): the pins, frontbuffer bits
and connector references the readout took are released
(`display.c release_inherited_state`), the deferred object frees run before
the memory regions go, the firmware's GTT entries return. **Containment**:
after a return that cannot succeed the owner revokes the lease and calls
`i915_port_abandon`: quarantined, every page retained, no register, VGA
port or GTT write afterwards, every later entry refused.

**Upstream defects met** (listed in `PATCHES.md`, none patched): (1)
`intel_dvo_init`'s connector-state leak (22.3); (2) connectors without a
hotplug pin are never polled (`intel_hotplug.c` 623-632) although their
drivers ask for it: a monitor plugged in later is found by a forced probe
(`i915_port_output`); (3) the probe's error path leaves plane pins and
connector references (`i915_driver.c` 944-948, "FIXME clean up the error
path"), released by the glue.

**A layer limit met**: a work item's wait steps run no other work item, so
a hotplug or poll work that commits three times in a row (the TV
connector's load detection, then the console) met `stall_checks`' 10 s wait
for a commit cleanup that was queued behind it. From inside a work item the
cleanup now runs where upstream queues it (the overlay's `queue_work` for
`system_highpri_wq`; upstream defers it only for latency).

**Host evidence**: `display-gen2`/`display-gen3` (two hand-overs per chip:
refused with a master, begun after its DROPMASTER; SETMASTER, a GL ioctl, a
new file, the console requests and 12 s of the polled service refused or
idle meanwhile; the firmware's session disables the page table; the GTT
enabled again, on gen2 through the owner's one configuration write; a
return on a page table that will not enable answers `-EIO` twice, then
succeeds; the former master takes the display back); `display-hotplug`
(855GM: found by the outputs' probe; 945GM: by the CRT hotplug interrupt
through the polled handler, the TV load detection on the free pipe, an
unplug queued across a hand-over of 30 s); `display-fail` (855GM and 915GM:
a bind refused its pages after the display stages, the next bind; a
hand-over begun with the engine hung; a removal with the engine not idle
refused whole; a failed return abandoned).

### 22.11 The owner's side: plan for review (no code this round)

What exists below the owner is 22.4, 22.5, 22.9 and 22.10's seam
(`i915_port.h`). The owner's side changes who sets this family's modes in
`core/display.c` and what the CiukiOS fbdev draws in during a session, so
it is written here first (contract-first rule) and not implemented.
Production binds the module without the display, as in rounds 1-10.

**O1 Lease** (`intel2d/driver.c`): with the display lent the owner maps the
whole MMADR BAR for the module (today writes reach `[0, 0x10000)`; the
display registers are at 0x5000-0x6fff, 0x30000, 0x60000-0x6ffff,
0x70000-0x72fff and on gen3 the MCHBAR mirror at 0x10000), lends every GTT
entry, the VGA ports 0x3c0-0x3df (`io.port_read`/`port_write`, through the
registry's port claim of the VGA device), the shadowed video BIOS image
(`io.rom`: the BIOS VM's copy at 0xC0000, its length from byte 2), the
gen2 configuration write of `I830_GMCH_ENABLED`, and on the chips in the
legacy backlight combination mode the GPU's `LBPC` byte (0xf4; refused
today). Its `live()` check drops the plane and pitch comparisons while the
display is lent (the module programs them).

**O2 Lifetime** (`intel2d/i915_platform.c`, as nouveau since fx-nv30 round
10; 22.2 P4.1a): one bind, at the device binding after the 2D owner's
activation, in the shared idle-priority worker, under an Automatic
Skip Driver session marker (`display_attempt_session`; RSKT `wrkc27_3.htm`
305). The 2D engine stays lent for the bound time; GL programs open and
close files only (`reserve`/`unreserve`). A bind that fails cleanly leaves
the generic driver on the inherited mode (22.10); one that was unwound or
lost is 22.2 P4.8a's containment.

**O3 The fbdev's framebuffer.** While bound the CiukiOS fbdev draws on the
CPU in the console's view (`i915_port_console`: pixels, pitch, size, pixel
layout). At the bind the view is normally the firmware framebuffer the
fbdev already uses (the same stolen pages through the aperture): nothing
changes. After a mode change, or when upstream released the firmware
framebuffer, the view is another range of the aperture: the fbdev's
`fb_device` is published again from the view (a display.c transaction of
the kind `display_mode_provider.publish` describes), with the registry's
lease of the aperture range it names.

**O4 Display Properties** (`core/display.c`): for this family the mode
owner is the module, not `vesa`: the list of modes comes from
`i915_port_output` (every connected output's modes), a change is
`i915_port_console_mode` inside the presenter's exclusive section (the
desktop stops drawing, the call, the view fetched again, the fbdev
republished, a full repaint), DPMS is `i915_port_console_blank`, the panel
backlight `i915_port_backlight_set`. `-EBUSY`, `-EINVAL` and `-ENOMEM`
leave the desktop as it was; any other error is followed by the view's
re-fetch and repaint; no view is the containment case.

**O5 DOS full screen** (DM6, `display_mode_provider` `begin`/`end`): the
reservation first (no request, mapping fault or close for the device is
dispatched until `end`: the hold of 22.7-6), `i915_port_display_suspend`,
the BIOS VM's INT 10h mode set and the DOS session, then
`i915_port_display_resume`, the view fetched again and the desktop
repainted. `-EBUSY` from `begin` (a DDX is the master) defers the
full-screen switch to its LeaveVT. `-EIO` from `end`: repeated once after
the BIOS VM's own mode set was repeated, then containment.

**O6 Containment and hand-back** (22.2 P4.8a): after a clean
`i915_port_destroy` the `vesa` owner sets the desktop mode through VBE and
intel2d activates on it as at boot; after `-EIO`, a lost lease or a failed
return: `i915_port_abandon`, the owner stays stopped, the display falls to
`vesa` only through a VBE mode set, and when that fails too the last
picture stays and the self-test record says so.

**O7 Evidence**: the production-platform harnesses
(`mesa_i915_kernel_test.c`, `gallium_i915_port_kernel.c`) with the display
model for O1-O3 and PRESENT; `core/display.c`'s host fixtures for O4-O6;
then boards or tester logs.

## 23. Round 12 ownership amendment (2026-11-26 21:47)

This section supersedes 22.9's destructive growth and O1-O6 above. Sources:
[Linux render nodes](https://docs.kernel.org/6.1/gpu/drm-uapi.html#render-nodes),
[workqueues](https://docs.kernel.org/6.1/core-api/workqueue.html),
[DRM clients](https://www.kernel.org/doc/html/v6.1/gpu/drm-client.html), and
[fbdev helpers](https://www.kernel.org/doc/html/v6.1/gpu/drm-kms-helpers.html).
The pinned 6.1.100 source, particularly intel_fbdev.c, drm_client_modeset.c,
drm_fb_helper.c and i915_driver.c, and the pinned Intel 2.21.15 DDX's
intel_display.c:1551-1603 are the implementation references. Online source
mirrors were unavailable; the vendored, hash-checked source supplies those
exact versions.

The reversible device hold rejects client open, ioctl (including GEM_CLOSE),
close, mmap, faults, VMA close and unbind before any callback, retaining
their resources. Owner calls remain possible to resume the device. Failure
before suspend releases the hold; failure after resume retains it until the
owner contains the device. GL files use render nodes where DRIVER_RENDER is
advertised (already present in the merged adapter). Work deferral happens
only before entry, through the explicit after-locks mark; callbacks are
never restarted. Built-in queues have separate identities.

P4.6a retains the previous framebuffer, aperture pin, mapping and modesets
until a candidate has been allocated, pinned, mapped and committed by an
internal DRM client. Failure returns explicit rollback error, view validity
and view generation, independently of errno. The helper adopts the candidate
only after success; its lastclose, hotplug and DPMS then use that framebuffer.

Device authority is the immutable PCI/BAR/GTT/VGA lease, separate from each
published console view. Publishing stops CPU drawing and drains PRESENT,
retains the old view until the new view is published, then requests repaint;
it does not stop or restart intel2d. The same exclusion surrounds polling,
hotplug, lastclose and explicit modesets. A DDX master suppresses console
drawing until the console client restores its view.

DOS entry acquires the device hold, suspends upstream, then relinquishes the
stopped VGA claims before the BIOS broker claims them. A master refusal
releases the hold before waiting for LeaveVT. Exit finishes the broker and
releases its claims before reacquiring the module's VGA authority and
resuming it. Entry abort follows the same return sequence. Resume exposes
whether firmware still owns the device; only the early GGTT-enable failure
is retryable. A later restore failure is contained, never sent to BIOS again.

Containment revokes authority and checks abandon's result. Software revocation
and retained DMA allocations do not prove idle. VESA takeover requires an
independent idle/reset proof; otherwise CPU drawing and firmware remain
blocked with all hardware resources retained.

Provider mode IDs are stable geometry/format entries for the bound device,
with refresh selected separately. Connected-output timings plus the DDX's
scaled panel sizes supply the inventory; the committed framebuffer supplies
pitch. Hotplug invalidates inventory without recycling IDs. VBE fallback IDs
are kept separately and are never interpreted as provider mode IDs.

### 23.1 Implemented owner and publication boundary

The idle activation worker calls `intel_i915_bind` once under the existing
ASD marker (`kms-i915`). The persistent port lends the whole GGTT and display
to upstream; render clients reserve files, not the device lifetime. The
provider is retained by the display binding, and core callbacks pin that
binding. The kernel exports the publication, reservation and immutable ROM
services the family module imports; no public SDK or syscall layout changes.

`linuxdrm_owner.operation_begin/end` encloses the outer thread operation,
including its deferred hotplug work and lastclose. It drains presentation,
excludes CPU drawing, obtains the current committed console, publishes its
physical aperture/pitch/layout/generation, then retires the previous view.
Interrupt handlers never enter these sleeping hooks. Master ownership blocks
drawing until upstream restores the console. Explicit mode/refresh changes,
DPMS, output probing, power and DOS transitions use the same serialization.

Patch 0003 includes a platform seam in the build copy of `intel_fbdev.c` so
the original allocator supplies the candidate's framebuffer, pins, iomap and
fb_info. The live helper identity survives adoption, keeping upstream's
hotplug/lastclose callbacks valid. Cleanup drops a framebuffer reference;
it must not use RMFB, which would disable a reused live framebuffer. A failed
commit rolls back on the retained live helper; failed rollback retains both
views and reports invalid view state until the owner revokes and contains it.
Regular `io_mapping_map_wc` failure returns NULL; only the atomic/local
single-page mapping path uses the layer's page-sized fault sink.

The real owner's device check validates PCI configuration, full MMIO/GTT and
VGA leases independently of fbdev address, geometry, handle and generation.
The gen2 GMCH-enable bit alone can vary during firmware return; changing the
stolen-memory configuration still invalidates device authority. Explicit
revocation invalidates the old 2D idle proof, preventing firmware takeover
beside an unproven module writer.

During DOS, fbdev withdraws its published aperture claim while retaining the
module's pinned view. Packed VBE modes use the separately saved firmware
aperture base. The broker's finish/abort releases its VGA and framebuffer
claims before the owner reacquires VGA and resumes. Power suspend/resume also
keeps this persistent provider and never passes a provider ID to VBE.

The mode inventory uses connected timings and the exact X server default
mode table already vendored for XDDX (the Intel DDX's scaled panel source).
It provides 16/32-bpp entries with stable IDs, exact connector refresh
selection, saved timing reapplication after hotplug, and committed pitch.

### 23.2 Host evidence and remaining qualification

The Round 12 report in `build/codex/i915-report.md` records the exact commands
and results. The module model covers ten chips, held client faults/close,
candidate allocation/mapping/commit failure, rollback failure and containment.
The production-owner harness covers one bind, repeated render sessions,
growth/shrink, master/lastclose, scaled panel inventory, DPMS, DOS abort and
early-retry versus late-containment return. The core/fbdev fixture covers
provider modes, asynchronous publication, drawing exclusion, power and packed
DOS restoration after the console moved. Shared-layer tests cover distinct
queues, flush snapshots/requeue and explicit deferral without callback replay.

These are host-model results, with LeakSanitizer and i386 H1 reruns assigned
to the lead outside the sandbox. They do not qualify routed IRQs, physical
panels/backlights/cursors, DMI quirks, the real Intel DDX or overlay. Existing
P4e and board/tester evidence remain open. No image, QEMU or hardware run was
performed by the implementer.

## 24. Round 13 publication and firmware exclusion corrections

The Round 12 review requires these corrections before its ownership claims
are complete. References: Linux 6.1 [GEM memory management](https://docs.kernel.org/6.1/gpu/drm-mm.html),
[kernel clients](https://www.kernel.org/doc/html/v6.1/gpu/drm-client.html),
and [KMS helpers](https://docs.kernel.org/6.1/gpu/drm-kms-helpers.html).
The exact pinned Linux 6.1.100 `gem/i915_gem_mman.c:497-550` revokes
installed CPU PTEs before GGTT/fence changes and requires the next access to
fault again. The Round 12 suspend/resume ordering remains unchanged.
The pinned Intel 2.21.15 `upstream/src/uxa/intel_display.c:1514-1605`
keeps the old front buffer until the replacement is committed. The online
exact-file mirrors were unavailable; these version-specific statements were
checked against the local pinned source.

The reversible hold must synchronously revoke existing client mappings
before returning success, retaining their VMAs and object references.
All cached-frame accessors must pass through `linuxdrm_map_pages`, including
when a cached frame already exists. Missing revocation support refuses the
hold before ownership moves. Release permits fresh faults, never restoration
of stale installed PTEs. The shared-layer implementation conservatively
revokes every client VMA of that device, including RAM-backed mappings.

An upstream hardware commit is only one part of a provider operation.
The outer operation's publication/retirement error must reach the caller;
containment remains mandatory and must prevent further success acknowledgments
or a firmware retry after the module has resumed. This applies to mode changes,
firmware entry/return, and the initial persistent bind.

Persistent-provider activation starts the display worker before publishing
the provider. Failure leaves the provider unregistered; repeated activation
uses the existing worker. Polling and mode-check timeout restoration then
operate on an otherwise idle desktop.

Hand-back snapshots the provider's separately saved `firmware_mode` before
stopping/unregistering the module. The recovery ladder consumes that firmware
ID even when the last published console has a device-local `0x8000+` ID.
Host regressions must demonstrate each review finding before its fix and
pass afterward; board/DDX qualification and the existing P4e work remain open.
## fx-gpugates: functional admission supersedes evidence holds

The owner's driver rule 1 and fx-gpugates supersede historical requirements in
this record to wait for a board, tester, qualified profile or pixel-reference
result. Implemented paths attempt bring-up on the running machine. Successful
command completion and safe ownership/restoration authorize use; bounded hangs,
bus faults and memory-containment failures quarantine the affected path for this
boot and keep unproved writers' resources retained. Attempts and fallback causes
are recorded. Comparisons and field reports remain diagnostics.

This amendment does not complete an absent port or invent a hardware capability.
Upstream chip tables describe programming differences, not tested-board lists;
explicit user settings and live resource/protocol checks still apply. See the
[source/decision record](../validation/fx-gpugates.md) and the family ledger in
`config/hardware-support.json` (implementation tiers are independent of report
status).

An ordinary desktop frame now queues an idle i915 bring-up worker; the first OPEN can run the same probe if it arrives first. QUERY is read-only and reports pending admission. Generation pins protect the module hand-over and take-back. A functional refusal is cached for that generation; an unproved stop loses the path for the boot. GEM submission/wait/readback failures and guard corruption still fail; colour values are logged diagnostics. Both Intel families retain the upstream device tables, with no board confirmation requirement.

## 25. Round 14: K2 integration

The module boundary follows `kernel-modules.md` KM14 and section 13.1:
`stage_i915` remains an input of `INTEL.CKM`, never a second built-in copy.
The integration's `I915_LINK=True` is retained. Kernel services reached by
the persistent KMS owner use `CKM_EXPORT`; module-local intel2d lease
functions are resolved within the family. The export/import audit must
reject undefined services and duplicate external definitions.

The fx-gpugates amendment applies to both transient and persistent owners.
Pixel/self-test comparisons remain diagnostic; submission, waits, guards,
lease validity and restoration failures decide admission. An unfinished
attempt record is diagnostic history, not a reason to refuse bring-up.
Persistent admission keeps the already bound module and serializes any
needed functional check with the DRM owner; it must never take the
transient load/unload path while DOS or a DDX owns scanout.

Round 13's synchronous client-PTE revocation and cached-frame fault gates,
publication/retirement error propagation, provider polling worker, and
saved firmware-mode recovery remain required. The native owner, display,
layer and admission regressions verify these alongside the K2 suites.
Primary-source semantics remain Linux 6.1
[kernel clients](https://www.kernel.org/doc/html/v6.1/gpu/drm-client.html)
and [KMS helpers](https://docs.kernel.org/6.1/gpu/drm-kms-helpers.html);
the pinned Linux 6.1.100 `drm_client.c:35-47` and
`gem/i915_gem_mman.c:497-550`, and Intel DDX 2.21.15
`upstream/src/uxa/intel_display.c:1514-1605` were checked locally.
No upstream source changes or new userspace ABI are needed for this merge.

K2 tracks initialized Linux devices for its unload scanner. The backlight
adapter must therefore pair `device_initialize` with `put_device`, freeing
the containing backlight only in its release callback. Direct `kfree` at
unregister leaves a freed device in that registry. The Linux 6.1
[device lifetime contract](https://docs.kernel.org/6.1/driver-api/infrastructure.html)
requires releasing the initialization reference even for an unregistered
device. The existing repeated gen2/gen3 display scenarios cover teardown
under ASan; no vendored Linux unit needs modification. The same audit found
the two embedded PCI devices also retained their initialization references.
Their final puts follow devres teardown, before the static port can be
reinitialized. Every clean model hand-back now requires zero references in
the shared layer's K2 scanner, covering devices and deferred callbacks.

## fx-intelops native DDX transport continuation

`intel_i915_ddx_services` lends the persistent provider to the one native
XDDX core through `linuxdrm/native_ddx.c`. The caller must supply complete
real VM callbacks and retain the existing display/DRM reservation. The
first native primary file is the display master; authenticated clients,
GEM CPU/GTT mappings, events and readiness use upstream DRM operations.
The existing console hooks exclude CPU drawing under the master and
republish the console on drop/lastclose. The native binding generation
survives scanout changes. Shutdown refuses native references before
module removal and preserves the transport if an unrelated render file
refuses removal. No reset, modesetting or firmware sequence changes.

Host models exercise the production transport on all ten chips with the
original libdrm-intel 2.4.33 library, plus a separate persistent-owner
lifecycle fixture. The shared core records aliases returned by GEM_MMAP
before their ioctl can complete; failed cleanup retains the correct file
and VMA. Source decisions, exact pinned file/line references and incomplete
kernel-VM/UXA/admission obligations are in the latest continuation of
[intel-ddx-port.md](intel-ddx-port.md). This does not close P4e or claim
operational Intel DDX admission. No upstream source or public ABI changes.

## fx-intelops Round 3 continuation: upstream DMI matching

The earlier section 22.7 no-SMBIOS/no-quirk item is superseded. The shared
Linux DRM layer compiles the original 6.1.100 DMI scanner/decoder/matcher
on a binding-owned firmware snapshot, and this module includes its exact
declarations instead of the former always-no-match functions. All original
i915 DMI quirk tables and callbacks are unchanged. The kernel supplies
checked firmware copies using existing direct mappings or a temporary
reserved read-only window. Failed snapshot allocation refuses probe;
quarantine retains the snapshot and safe removal releases it.

The host runs the original `intel_lvds.c` AOpen no-LVDS callback on 915GM,
then a nonmatching board with the same connected panel, repeated bindings
and display suspend/resume. Shared tests cover all identity fields, OEM
matching, devices/DIMMs, SMBIOS2/3, malformed input and allocation failure.
Sources, exact adaptations and lifetime evidence are recorded in the latest
[Intel DDX continuation](intel-ddx-port.md) and shared Linux import ledger.
The original OpRegion VBT/mailbox transport and operational UXA/DDX owner
remain incomplete; DMI matching alone does not close P4e or promote a tier.

## fx-intelops final round (2026-12-19): the ACPI OpRegion (supersedes P4.5's build without ACPI)

P4.5 proposed building i915 without `CONFIG_ACPI` because CiukiOS had no ACPI
interpreter. CiukiOS now has one (ACPICA in the acpi-power worker), so the
module is built as Linux builds it on these machines: `CONFIG_ACPI` and
`CONFIG_ACPI_VIDEO` on (i915 `Kconfig` 22-29, `select ACPI_VIDEO if ACPI`),
and `display/intel_opregion.c` and `display/intel_acpi.c` compiled whole and
unmodified (`Makefile` 263-265, `i915-$(CONFIG_ACPI)`). Sources, all Linux
v6.1.100 (`git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git`, tag
`v6.1.100`): `drivers/gpu/drm/i915/display/intel_opregion.c`,
`display/intel_acpi.c`, `i915_driver.c` 674/757/774/1200-1201/1356,
`i915_irq.c` (I915_ASLE_INTERRUPT, the PIPESTAT legacy BLC event,
`i915_enable_asle_pipestat`), `display/intel_backlight.c` 941-1010 and
231-237, `drivers/acpi/event.c` 25-50, `kernel/notifier.c` 22-94,
`drivers/acpi/video_detect.c` 795-874, `kernel/iomem.c` 71-160,
`include/acpi/video.h`; ACPI 6.5 Appendix B (video extensions: notify 0x80,
0x85-0x89; `https://uefi.org/specs/ACPI/6.5/Apx_B_Video_Extensions.html`).
The mailbox layout is the one upstream's `struct opregion_header`,
`opregion_acpi`, `opregion_swsci`, `opregion_asle` and `opregion_asle_ext`
declare (BUILD_BUG_ON-checked sizes); the Intel IGD OpRegion specification
itself was not re-read in this round.

What runs, at upstream's places:

1. `intel_opregion_setup` after `i915_ggtt_enable_hw` (probe.c; i915_driver.c
   674): ASLS (config FCh), memremap of 8 KiB (MEMREMAP_WB) through the shared
   layer's firmware memremap (the kernel maps it only inside one E820
   reserved/ACPI/NVS entry, never RAM), signature check, mailboxes, SWSCI
   setup, ARDY cleared, and the VBT from mailbox 4 or RVDA, which
   `intel_bios_init` then uses before the ROM image. P4.5's "VBT defaults on
   OpRegion-only machines" no longer applies.
2. `intel_opregion_register` from `intel_display_driver_register`: the ACPI
   video notifier, DIDL/CADL from the connectors' ACPI ids, CSTS 0, DRDY 1,
   TCHE BLC, ARDY 1. `intel_register_dsm_handler` after it (757).
3. The ASLE interrupt (polled or routed) schedules `asle_work`: backlight
   (served through `intel_backlight_set_acpi` unless the backlight type is
   native, upstream's rule), ALS/PWM/PFIT/rotation/button/convertible/dock/
   ISCT answers as upstream.
4. The firmware hand-over: `intel_opregion_suspend(PCI_D1)` after
   `i915_save_display` (ARDY 0, DRDY 0: the firmware serves its own requests
   while it has the display), `intel_opregion_resume` at the return.
   `intel_opregion_notify_adapter` needs HAS_DDI and does nothing on gen2/gen3.
5. `intel_opregion_unregister` from `intel_display_driver_unregister`, or at
   a failed probe's teardown (`ciuki_i915_display_opregion_fini`; Linux
   v6.1 leaks that mapping, later kernels added `intel_opregion_cleanup`).

Configuration writes: LBPC (F4h, one byte) is admitted with the display
lent (combination-mode backlight, `i9xx_set_backlight`), now also on gen2
(`i915_platform.c` passes the owner's `pci_write` for gen2, whose owner
already admits F4h). SWSCI (E8h) stays refused and logged: its GSSCIE bit
raises an SCI whose firmware method reads and writes the OpRegion through
AML SystemMemory accesses, which the kernel's ACPI runtime refuses
(`acpi/osl.c` AcpiCiukiMemoryWrite), and a refused access inside an event
method ends the OS's ACPI ownership (`acpi/events.c fw_power_poll`). With
the write refused, upstream's `swsci` waits its DSLP (50 ms when the
firmware leaves 0, at most 1500 ms) once and answers -ETIMEDOUT; SCIC keeps
its pending indicator, so later requests answer -EBUSY at once
(`swsci` 306-310): one DSLP per boot. Only the GBDA/SBCB capability queries
and the panel-type query use SWSCI on gen2/gen3; their failure leaves the
VBT panel type, upstream's fallback.

ACPI events: the kernel's ACPI video worker (`src/kernel/acpi/video.c`)
forwards every notification of the video bus (the device with `_DOS`/`_DOD`)
and of its outputs to the shared layer (`linuxdrm_acpi_event`, class
"video", the ACPI name), which runs the module's notifier in the owner's
context; i915's `intel_opregion_video_event` clears CSTS. The backlight type
comes from the layer's port of `video_detect.c` autodetection over the
kernel's facts (`fw_video_caps`: a `_BCL`/`_BCM` output, Windows 8 `_OSI`).

Host evidence: `tests/host/test_i915_port.py` scenario `display-opregion`
(915GM: NVS map and unmap, mailbox-4 VBT changing the connector set,
SWSCI refusal and DSLP, DIDL/CADL, ARDY/DRDY across the hand-over, ASLE
backlight ignored when native and served with ACPI video in combination
mode with LBPC, the notifier clearing CSTS, no/invalid/unmappable
OpRegion); `tests/host/test_linuxdrm.py` (layer chain, queue, memremap,
backlight type); `tests/host/test_linuxdrm_kernel.py` (kernel firmware map);
`tests/host/acpi/run.py` (video bus/output forwarding, facts).
Hardware (lead): a 915GM/945GM laptop log must show
`[i915] opregion version=… mboxes=… vbt=…`; brightness hotkeys while the
desktop owns the display; a DOS session and return (ARDY/DRDY restored).

Open, with the reason: (a) no ACPI companion is bound to the PCI device, so
`_DSM` (`intel_dsm_*`) and connector firmware nodes are not evaluated; (b)
`video_detect.c`'s DMI quirk table and `acpi_backlight=` are not ported;
(c) when the type is native, nothing in CiukiOS drives the registered
`intel_backlight` class device from hotkeys (Linux leaves that to user
space; `core/backlight.c` knows only the ACPI and ThinkPad methods), so on a
machine with an OpRegion ASLE mailbox but no ACPI `_BCL` the firmware's
brightness requests are acknowledged and ignored, where before the port left
ARDY 0 and the firmware handled the keys itself: a lead/owner decision
(a native method in `core/backlight.c` is an ABI and power-display contract
change); (d) SWSCI and AML access to the OpRegion need an ACPI-runtime grant
decision before GSSCIE can be admitted.

## fx-intelops round 2: the i915 ioctl table

The port's `i915_ioctls[]` (`src/kernel/drivers/video/intel2d/i915/device.c`)
had five NULL entries, which `drm_ioctl` answers `-EINVAL` ("no function"),
where Linux 6.1 has handlers (fx-drmrender finding). They now name upstream's
handlers with upstream's flags (`DRM_RENDER_ALLOW`), from four units compiled
whole and unmodified: `I915_REG_READ` (`i915_reg_read_ioctl`,
`drivers/gpu/drm/i915/i915_ioctl.c`), `I915_PERF_OPEN`, `I915_PERF_ADD_CONFIG`,
`I915_PERF_REMOVE_CONFIG` (`drivers/gpu/drm/i915/i915_perf.c`) and
`I915_QUERY` (`drivers/gpu/drm/i915/i915_query.c`, which reads the topology
of `drivers/gpu/drm/i915/gt/intel_sseu.c`). `i915_perf_init`/`_fini`/
`_register`/`_unregister` and the perf sysctl registration run at
`i915_driver.c`'s and `i915_module.c`'s places (probe.c, device.c). Answers
on gen2/gen3, as Linux 6.1 gives them: `REG_READ` `-EINVAL` (the whitelist
starts at graphics version 4), the PERF ioctls `-ENOTSUPP` (no OA unit below
Haswell: `perf->i915` stays NULL), `QUERY` engine info (RCS0) and memory
regions (system memory; stolen is private) with data, `-ENODEV` for
topology, perf configs, the hwconfig blob and geometry subslices; unknown
query ids `-EINVAL` per item. CiukiOS is built without `CONFIG_SYSCTL` and
`CONFIG_SYSFS`, whose header answers the overlay reproduces. Host scenario:
`ioctl-table` of `tests/host/test_i915_port.py` (855GM and 915GM, primary and
render files). Every change is listed in
`third_party/linux-i915-6.1.100/PATCHES.md` ("fx-intelops round 2
(2026-12-19)").

Sources (tag v6.1.100 of the stable tree, fetched from the
https://github.com/gregkh/linux mirror as
`https://raw.githubusercontent.com/gregkh/linux/v6.1.100/<path>`, blob ids
checked against the GitHub contents API): `drivers/gpu/drm/i915/i915_driver.c`
(table 1834-1894, `i915_driver_hw_probe` 574-702, `i915_driver_register`
725-761, `i915_driver_unregister` 767-791), `drivers/gpu/drm/i915/i915_module.c`
(`init_funcs` 50-75), `drivers/gpu/drm/i915/i915_ioctl.c`,
`drivers/gpu/drm/i915/i915_query.c`, `drivers/gpu/drm/i915/i915_perf.c`,
`drivers/gpu/drm/i915/gt/intel_sseu.c`, and for the overlay
`include/linux/bitmap.h`, `lib/bitmap.c`, `include/linux/hrtimer.h`,
`kernel/time/hrtimer.c`, `include/linux/poll.h`, `fs/anon_inodes.c`,
`lib/uuid.c`, `include/linux/kobject.h`, `include/linux/sysfs.h`,
`include/linux/sysctl.h`, `kernel/sysctl.c`.

## fx-intelops round 2: brightness, SWSCI, ACPI nodes and the owner stop

Lead decisions of round 2 (directive `fx-intelops`, "Round 2", its addendum
of 17:20 and addendum 2), as implemented.

**4a and addendum 2: the native backlight method.** Linux v6.1 on
pre-Windows 8 firmware (`drivers/acpi/video_detect.c`
`__acpi_video_get_backlight_type` 814-874, compiled whole in the shared
layer) answers ACPI video when an output has `_BCL` and `_BCM`, native when
a native driver asked and none has, vendor otherwise; `intel_backlight.c`
registers its class device only for native (958) and
`asle_set_backlight` then ignores the firmware's ASLE requests
(`intel_opregion.c` 470-474). The class is one shared copy of
`drivers/video/backlight/backlight.c` in the layer (`linuxdrm/backlight.c`,
`include/ciuki_linuxdrm_backlight.h`; record in
`third_party/linux-drm-6.1.100/PATCHES.md`), family-neutral: i915 links
`intel_backlight.c` to it unchanged, and the radeon and nouveau ports can
link their own backlight code (`radeon_backlight`, `nv40_bl_ops`) to the
same class. The layer publishes the oldest device of the bound module to
the kernel (`linuxdrm/kernel.c`) as `CIUKI_BACKLIGHT_NATIVE` (abi.h, value
3) in `core/backlight.c`, third after ACPI video and the ThinkPad NVRAM
level: an ACPI or ThinkPad registration replaces a registered NATIVE method
(`[backlight] method=... replaces native`); NATIVE replaces neither. Its
levels are 1..`max_brightness` in at most 16 even steps (`max*(i+1)/16`),
never 0, which switches some panels fully off (systemd v256
`src/backlight/backlight.c` `clamp_brightness` 339-347 restores a backlight
device to at least 1, by default 5 % of `max_brightness`, for that reason); a
0/1 device keeps both values. A SET (call 73) or a brightness key queues the
step's value to the layer (`linuxdrm_backlight_request`), which applies it
with `backlight_device_set_brightness` at the owner's next deferred-work
point with no layer lock held (the display watchdog's poll, woken by
`display_worker_wake`) and reports the value read back; past
`max_brightness` the answer is `-EINVAL` with the unchanged value. The
ACPI video bus's brightness notifications 85h-89h, when no ACPI backlight
output exists, step the NATIVE method by index (`backlight_hotkey`;
Linux's `acpi_video_device_notify` 1640-1662 reports them as
`KEY_BRIGHTNESS*` events that user space applies to the native device).

**4b: SWSCI.** The module's SWSCI word (E8h: `intel_opregion.c` `swsci`
315-325, SCISEL and GSSCIE) goes through the owner with the display lent;
`driver.c` admits a write that changes only bits 15 and 0. While the display
is lent, the ACPI runtime admits the firmware's IGD handlers' AML accesses
to the OpRegion (ASLS, config FCh, 8 KiB) and to the device's E4h-EBh
configuration dwords (`acpi_igd_grant`/`acpi_igd_revoke`,
`src/kernel/acpi/regions.c`); every other refusal stays.

**4c: probe order.** The kernel platform waits for the ACPI node inventory,
bounded at 15000 ms in 10 ms task sleeps, before the first display probe
(`ldk_acpi_settle`); an expired bound is recorded once
(`[linuxdrm] acpi nodes not settled after ... ms`) and the modules see an
empty namespace.

**5: _DSM and the DMI quirk table.** `video_detect.c` runs whole, with its
DMI quirk table matched by the layer's DMI services, over the kernel's ACPI
device nodes (`src/kernel/include/ciuki/acpi_nodes.h`); `intel_acpi.c`'s
`_DSM` evaluations (`intel_dsm_detect`'s `acpi_check_dsm` of
`intel_dsm_guid`, `intel_dsm_get_bios_data_funcs_supported` of
`intel_dsm_guid2`, both function 0, revision 1) and the connector fwnodes go
through the layer's PCI companions.

**Addendum 1: the 2D owner's stop with a render client.** Without the KMS
provider the module is loaded at a render client's OPEN and holds the
engine (`handed`); `runtime_stop` answered `-EBUSY` for it, which refused
every mode change while a client was open. It now calls
`intel_i915_owner_stop` (`i915_platform.c`), the sequence of
`nv2d/nouveau61_platform.c nv2d_nv61_owner_stop`: the DRM exclusion taken
(another holder: `-EBUSY`), a request at work refuses (`-EBUSY`, the mode
change retries as for any busy owner), the client's CLOSE under
`platform.stopping` (drm.c's unreserve unloads the module inside the
caller's presenter section, `module_unload` skips its own section, and
`end` takes the engine back stopped with `intel2d_i915_release`, the
take-back's proofs without the restart, `intel_engine_release`), then
`render3d_close`; a close that loses the port leaves it retained for the
boot. The KMS provider keeps `intel_i915_shutdown`.

Host evidence: `tests/host/test_linuxdrm.py` (`linuxdrm/backlight_test.c`),
`tests/host/test_linuxdrm_kernel.py` (the NATIVE publication), the core
service in `tests/host/backlight_test.c` (`scripts/test/host_kernel_tests.sh`),
`tests/host/test_i915_port.py` scenarios `display-opregion` (native: the
class device published, a request applied at the next poll, SWSCI answered
by a modelled firmware handler, both `_DSM`s) and `display-opregion-video`
(LCD0 with `_BCL`/`_BCM`: class device skipped, ASLE served, SWSCI
unanswered), `tests/host/test_i915_owner.py` scenario `owner-stop-client`,
`tests/host/acpi/run.py` (the grant).

Sources (tag v6.1.100 of the stable tree, the https://github.com/gregkh/linux
mirror): `drivers/video/backlight/backlight.c`, `include/linux/backlight.h`,
`drivers/acpi/video_detect.c`, `drivers/acpi/acpi_video.c`,
`drivers/gpu/drm/i915/display/intel_backlight.c`, `intel_opregion.c`,
`intel_acpi.c`; systemd v256 `src/backlight/backlight.c` (`clamp_brightness`,
`shall_clamp`);
Intel IGD OpRegion Specification 2.0 (mailbox 2, SWSCI).

## fx-intelops round 3 (2026-12-19): lead decisions on round 2, i810 version, UXA status

**Correction: the i810 DRM in Linux 6.1.** Round 2 said Linux 6.1 no longer
has the i810 DRM driver. It does: `drivers/gpu/drm/i810` is in stable
v6.1.100 and was removed in v6.3. The DRI1 server side uses that module, vendored at
`third_party/linux-dri1-drm/i810` and pinned to stable v6.1.100
(`UPSTREAM.json`).

**Brightness precedence (lead decision).** The kernel's brightness method
follows `__acpi_video_get_backlight_type` (`drivers/acpi/video_detect.c`
814-874) exactly: ACPI video when the firmware has a brightness output,
unless a native device exists on Windows 8+ firmware; then native
(`intel_backlight`); then the vendor method. On firmware without ACPI
brightness control the native device replaces the ThinkPad NVRAM level and
a ThinkPad registration is refused while it is registered, whichever comes
first, so the Control Panel slider (call 73) drives `intel_backlight` on
855GM ThinkPads. This replaces addendum 2's "third method after ThinkPad".
Code: `src/kernel/core/backlight.c` `prefers`; host evidence
`tests/host/backlight_test.c`; records in
`third_party/linux-drm-6.1.100/PATCHES.md` and
`third_party/linux-i915-6.1.100/PATCHES.md` (round 3).

**Shared backlight class (lead decision).** `linuxdrm/backlight.c` is platform
glue that restates `backlight.c` without sysfs, recorded as a CiukiOS
layer, not an upstream copy (`third_party/linux-drm-6.1.100/UPSTREAM.json`
`intelops_round3_backlight_class`, `PATCHES.md` round 3).

**Two differences from nouveau (accepted by the lead).** (1) A lost port at
the owner stop: `intel_i915_owner_stop` returns `-EIO`, so the 2D stop
fails, where nouveau61 returns 0 because its own 2D stop has already
stopped its engines; intel2d cannot prove that while the i915 module holds
the engine, which stays quarantined with the module. (2) Qualification
across an owner stop: the i915 platform keeps `qualified` (the next load
probes the module again in `i915_port_create`); nouveau61 clears its own.

**UXA/DRI2 (item 2), state at the end of round 3.** The whole UXA
`intel_drv.la` of the KMS configuration, libdrm's mode wrapper and
libdrm-intel compile at the kernel flags (`intelddx/uxa_build.py`,
`tests/host/test_intel_uxa.py`). The composition is not linked into
INTEL.CKM: 36 xorg-server 1.7.7 fb/mi entry points it calls are not in the
server yet (`docs/design/xddx.md`, round 3; `uxa_build.SERVER_GAP`). The
activation (PreInit/ScreenInit on the i915 module through
`linuxdrm/native_ddx.c`), intel2d's dispatch of the UXA solid/copy hooks,
the operational composition and admission (item 1) and the i810 DRI1
server side with GLX (item 3) come after that import. The ledger is
unchanged: 2D/OpenGL/Direct3D stay `partial`.

**Round 3 continuation (2026-12-19 23:40): the gap closed, items 1 and 3
still open.**

- The 36 entry points now come from the 1.7.7 fb/mi GC layer, generated
  from the pinned sources (`third_party/xorg-server-headers/ciuki/fbmi/`,
  deviations G1-G12 in its `PATCHES.md`; `docs/design/xddx.md`, "The 1.7.7
  fb/mi GC layer"). `uxa_build.SERVER_GAP` is empty and
  `composition_sources()` links the driver, libdrm-intel and the server's
  `FBMI` units. `tests/host/test_intel_uxa.py` checks the link set and runs
  the layer (73 checks) through the real `fbScreenInit`.
- Item 3: Linux v6.1.100 `drivers/gpu/drm/i810` is ported whole as a
  CiukiOS module unit (`src/kernel/drivers/video/i810/i810_drm/`; record in
  `docs/design/i810-drm-complete.md` and
  `third_party/linux-dri1-drm/i810/PATCHES.md`). Host evidence:
  `tests/host/test_i810_drm.py`. It is not staged in INTEL.CKM, and the
  xddx DRI1 screen is still the refusing `DRIScreenInit`, so there is no
  GLX on i810 yet.
- Item 1: UXA activation on the i915 KMS provider, the INTEL.CKM owner, the
  Mesa/WGL composition and admission are still open. The ledger stays
  `partial` for 2D, OpenGL and Direct3D, because no host evidence yet shows
  the operational path.

## fx-intelops round 4 (2026-12-20): the X server as DRM master, GL through it

**The provider's X server.** The persistent KMS provider starts
xf86-video-intel 2.21.15 UXA at the bind (`intel2d/i915_uxa.inc`; the
driver side in `docs/design/intel-ddx-port.md`, round 4). While the server
is the master, the platform's `present_bo` and `present_window_bo` hand a
client's frame to the server's DRI2 copy (`uxa_present_frame` ->
`intel_uxa_present` -> `I830DRI2CopyRegion`). Before, the module's own blit
did the copy (P4, round 9).

**Verifier change (supersedes the "only for the present client's file"
rule of P4 above).** The server's batches carry `I830DRI2CopyRegion`'s
scan-line wait. `MI_LOAD_SCAN_LINES_INCL` and `MI_WAIT_FOR_EVENT` are now
also admitted from the file that committed the scanout while it is the
master (`ciuki_i915_server_client`). Its pipes and visible lines are
recorded by `i915_port_scanout` and forgotten at LeaveVT and close
(`i915_port_server_clear`). The loads must name a pipe the server scans out
and lines inside that pipe's mode. The wait must be on the same pipe's
window event, after two loads. Each wait needs its own pair, for the
present client too. Every other client keeps the refusal. Record:
`third_party/linux-i915-6.1.100/PATCHES.md`, round 4.

**Flink names.** A held object's temporary handle on the owner's present
file stays until the server's copy is done (`i915_port_flink_put`). Linux
drops a name with the object's last handle (`drm_gem.c` 182-191, 218-219).

**GL on the owner (item 2).** Gen2 host evidence:
`tests/host/test_intel_uxa.py` `test_mesa_wgl_on_uxa`. WGL drives classic
Mesa 7.11.2 i915 with libdrm 2.4.33 through the i915 wire into drm.c, the
layer's adapter and the platform, with UXA as master on the 855GM model.
The run covers 7 full-screen presents, 2 window presents with 2 boxes each,
and the single-buffer flushes, each the server's copy with its scan-line
wait. All are checked on the scanned-out X-tiled front. 24 verified
batches, 0 refused, shutdown balanced. The run found an upstream
libdrm-intel 2.4.33 defect: `drm_intel_gem_bo_clear_relocs` kept the
cleared relocations' fences in the count, so UXA's two batch objects
exhausted the fences and every copy fell back to the CPU. It is fixed by
the libdrm 2.4.41 backport recorded in `third_party/libdrm-intel/PATCHES.md`.
Gen3 (Gallium i915, family 14) on the owner has no host evidence yet: the
X side is ILP32 and the host Gallium build is x86-64. So
`config/hardware-support.json` does not move this round.

## fx-intelops round 5 (2026-12-20): gen3 Gallium i915 on the UXA owner

**Host evidence.** `tests/host/test_intel_uxa.py` `test_gallium_wgl_on_uxa`
(scenario `uxa-wgl-gen3`, 945GM model, device 27a2): opengl32's module
selection loads the host-i686 build of `ciukigl-i915.dll`
(`docs/design/gpu-platform-complete.md` 7.6) once; WGL drives Gallium Mesa
21.3.9 i915 with libdrm 2.4.110 libdrm_intel through the module's libdrm
personality into drm.c, the layer's adapter and the platform, with
xf86-video-intel 2.21.15 UXA as master. 7 full-screen presents and 2 window
presents (2 boxes each) are the server's DRI2 copy, checked on the
scanned-out X-tiled front; 35 verified batches, 0 refused; the client's 3
GTT maps end; shutdown balanced. The gen2 twin (`test_mesa_wgl_on_uxa`,
855GM) runs the same client.

**Defects found and fixed.**

- *The gen3 reply.* `i915_platform.c layout` answered gen3 with the classic
  layout's `aperture_pitch`, and `sdk/mesa/device.c bo_device_open` refuses
  a buffer-object family's reply that names a plane, heap or aperture
  image, so no gen3 context through opengl32 could open a device (the
  earlier e2e test drove the module without `device.c`). Gen3's reply is
  now the buffer-object layout of every Gallium owner (`vmwgfx_owner.c`,
  `nouveau61_platform.c`, `radeon2d/kms_owner.c`); the E7221 keeps the
  classic layout. `tests/host/gallium_i915_port_kernel.c` asserts it.
- *Z16.* Gallium i915 has no 16-bit depth buffer (Mesa 21.3.9
  `src/gallium/drivers/i915/i915_screen.c` `depth_supported`: "XXX why
  not? PIPE_FORMAT_Z16_UNORM"), and both upstream frontends offer only the
  depths a screen supports (`frontends/dri/dri_screen.c` 196-218,
  `frontends/wgl/stw_pixelformat.c` 277-296). The gen3 QUERY/OPEN now
  refuses D16; the classic gen2/E7221 client keeps it (Mesa 7.11.2
  `intel_screen.c` 447-451). WineD3D's format enumeration therefore sees
  only the D24 formats on gen3 (`w32_gl_caps_format`, asserted by the test).
- *The swap's PRESENT.* opengl32 followed every Gallium swap with a
  dispatcher PRESENT that the adapter refuses for an owner without a
  `present` hook, so `SwapBuffers` returned FALSE: the frontend's
  `cm_flipped` (`docs/design/gpu-platform-complete.md` 7.3).

**Open (closed in round 6 by R5-2).** A single-buffered request on gen3 took gdi32's D16
single-buffered format and gets no hardware context: gdi32 ranks formats by
the render3d caps, which DRM-served families do not answer, and its
single-buffered formats carry D16 only. Lead decision in the round-5 report.
`config/hardware-support.json` (through `scripts/hwledger.py`): the gen2 and
gen3 OpenGL bases name this host evidence and its gap, tiers stay
`partial`; host evidence entries for 8086:3582 (works) and 8086:27a2
(partial).

## fx-intelops round 6 (2026-12-20): lead decisions R5-1..R5-5, i810 DRI1 live

Lead decisions on the round-5 report, recorded:

- **R5-1** `cm_flipped` for every Gallium family: accepted
  (`docs/design/gpu-platform-complete.md` 7.3).
- **R5-2** gdi32 ranks its pixel formats through the family's DRM QUERY when
  the render3d caps rank none, and offers single-buffered twins of its
  double-buffered formats (`sdk/win32/gdi32/pixelformat.c` indices 11-16,
  `render3d.c gdi_render3d_drm_rank`), as a Windows ICD reports its own
  formats (DescribePixelFormat) and Mesa's WGL frontend lists both buffer
  modes for every supported depth (`stw_pixelformat.c` 277-296). The round-5
  gap closes: a single-buffered D24 request on gen3 takes the accelerated
  single-buffered D24S8 format and renders through the Gallium module
  (`mesa_i915_uxa_wgl_client.c`, both families now run the single-buffered
  present); D16 formats are not accelerated on gen3. Without stencil in the
  QUERY, a 24-bit depth format is ranked only with 8 stencil bits: Mesa
  7.11.2's classic i915 (gen2, E7221) has no Z24 without stencil
  (`intel_screen.c` 710-760) and its loader now refuses such a visual
  (`sdk/mesa/drivers/i915/i915.c`; upstream `intelCreateBuffer` 424 aborted
  the process). Every suite's format count is 16 (gdi32, opengl32 engine and
  kernel replay, the D3D gate, Quake III, the `win32_gl` probe controller).
- **R5-3** `xf86ValidateModes` follows xorg-server 1.7.7 with pitch lists
  (`docs/design/xddx.md` "Round 6"); the Cirrus, MGA, S3 ViRGE and Trident
  mode suites were rerun.
- **R5-4** Radeon UMS DRI1 stays gated by `GlxSetVisualConfigs`: accepted.
- **R5-5** xf86-video-nouveau keeps `xddx_kms_open_master`: accepted.

i810 with DRI1 (item C, item D): `i810_dri.c` is in the i810 DDX recipe
(`intelddx/build.py`, not yet an INTEL.CKM input) with `HAVE_DRI1`; the built-in `dri` module loads at server start;
`drmAvailable` resolves while it is loaded; the X server is the live DRI1
master of the module; `intel_ddx_dri_screen` reads the DDX's
`I810DRIRec` as glxdri.c's probe does and `intelddx/owner.c` publishes it
(`i810_drm_owner_publish`); the end-to-end host test runs DDX
`DRIScreenInit` → provider/ci810 → `I810_INIT` → publication → the Mesa
module transport (`i810_mesa_module_open`, back-buffer upload, `DRM_I810_SWAP`)
→ pixels on the front. Details: `docs/design/i810-drm-complete.md`
section 11. `xf86DisableUnusedFunctions` ends with `xf86_crtc_notify`
(xf86Crtc.c 2844-2845).
