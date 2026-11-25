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
