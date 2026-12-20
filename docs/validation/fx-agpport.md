# fx-agpport: AGP GART from Linux agpgart, Mesa Savage AGP texture heap, one frame in flight

Directive: [fx-agpport](../directives/fx-agpport.md). Worktree `wt/agpport`,
2026-11-17. Host evidence only: no QEMU, image build or hardware run. The
lead runs the canonical build and the trial-machine evidence listed in
section 8. Predecessor: [fx-savage16](fx-savage16.md).

## 1. Sources

- **Linux stable v6.1.100**, pinned in `third_party/linux-agpgart`
  (`SHA256SUMS` = original bytes, `UPSTREAM.json`, per-file `NOTICE.txt`):
  - agpgart core: [backend.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/char/agp/backend.c?h=v6.1.100),
    [generic.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/char/agp/generic.c?h=v6.1.100),
    [isoch.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/char/agp/isoch.c?h=v6.1.100),
    [agp.h](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/char/agp/agp.h?h=v6.1.100);
  - chipset backends of the baseline: [intel-agp.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/char/agp/intel-agp.c?h=v6.1.100)
    and `intel-agp.h` (440LX/BX/GX, i815, 830M(P), i845 and relatives),
    [intel-gtt.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/char/agp/intel-gtt.c?h=v6.1.100)
    (called first by every Intel probe), [via-agp.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/char/agp/via-agp.c?h=v6.1.100)
    (KT266/KT333 `8367_0`), [nvidia-agp.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/char/agp/nvidia-agp.c?h=v6.1.100)
    (nForce2, listed in `docs/design/hardware-baseline.md`);
  - the DRM AGP layer: [drm_agpsupport.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/drm_agpsupport.c?h=v6.1.100);
  - headers: `include/linux/{agp_backend,agpgart,pci_ids}.h`,
    `include/uapi/linux/{agpgart,pci_regs}.h`, `include/drm/intel-gtt.h`,
    [arch/x86/include/asm/agp.h](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/arch/x86/include/asm/agp.h?h=v6.1.100)
    (`flush_agp_cache()` is `wbinvd()`, GATT pages from `__get_free_pages`);
  - PCI core behaviour copied by the glue (not vendored):
    [drivers/pci/pci.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/pci/pci.c?h=v6.1.100)
    `__pci_find_next_cap_ttl` and `__pci_set_master`, `pci-driver.c`
    `pci_match_one_device`, `probe.c` `__pci_read_base`, `setup-res.c`
    `pci_enable_resources`, `arch/x86/pci/common.c` `pcibios_set_master`.
  - Same Linux version as the already pinned Savage DRM
    (`third_party/linux-savage-drm`), whose `savage_bci.c` savage_do_init_bci
    takes `agp_textures` from `init->agp_textures_offset` and whose
    `savage_state.c` savage_verify_texaddr bounds AGP texture addresses
    (location bit 0) to that map; `savage_driver_load` calls `pci_set_master`.
- **xf86-video-savage 2.3.9** (`third_party/xf86-video-savage-2.3.9/upstream/src`):
  - `savage_driver.c`: `IsPCI = (pci_device_get_agp_info(...) == NULL)`
    (line 1472), `AgpDMA = !IsPCI`, "DMA is not supported on SuperSavages"
    clears `CommandDMA` and `VertexDMA` (1598-1602), `agpMode =
    SAVAGE_DEFAULT_AGP_MODE` (1, `savage_driver.h`), `agpSize = 16` MiB;
  - `savage_dri.c`: `SAVAGESetAgpMode` (`drmAgpGetMode & ~SAVAGE_AGP_MODE_MASK`
    `| SAVAGE_AGP_1X_MODE`, `drmAgpEnable`), `SAVAGEDRIAgpInit`
    (`drmAgpAcquire`, `drmAgpAlloc(size, 0)`, `drmAgpBind(handle, 0)`;
    without command DMA, vertex DMA or AGPforXv the texture map starts at
    offset 0 and takes the whole allocation), `SAVAGEDRIKernelInit`
    (`dma_type = AgpDMA ? SAVAGE_DMA_AGP : SAVAGE_DMA_PCI`,
    `agp_textures_offset = agpTextures.handle`), `SAVAGEDRIFinishScreenInit`
    (`logAgpTextureGranularity = max(mylog2(size / SAVAGE_NR_TEX_REGIONS), 16)`,
    `agpTextureSize` truncated to it).
- **Mesa 7.11.2** savage (`third_party/mesa-7.11.2/src/mesa/drivers/dri/savage`):
  `savage_xmesa.c` savageInitDriver maps `agpTextureHandle` into
  `texVirtual[SAVAGE_AGP_HEAP]`, `textureOffset[SAVAGE_AGP_HEAP] =
  agpTextureHandle`; the `texture_heaps` option defaults to all heaps;
  `savagetex.c` savageUploadTexImages places objects with
  `driAllocateTexture` over both heaps and ORs location bit 0 for
  `SAVAGE_AGP_HEAP`; `savageioctl.c` savageSwapBuffers (440-474) is the
  swap throttle of Part B.
- AGP capability layout (status/command offsets and fields) as the vendored
  `include/uapi/linux/pci_regs.h` (`PCI_CAP_ID_AGP`, `PCI_AGP_STATUS`,
  `PCI_AGP_COMMAND`) and `drivers/char/agp/agp.h` (`AGPSTAT_*`) define it,
  and the chipset datasheets already cited in `hardware-baseline.md`. They
  were used to build the host models only; every register write is the
  upstream driver's.

## 2. What is ported

| Upstream | Use in CiukiOS | Change |
| --- | --- | --- |
| backend.c, generic.c, isoch.c, agp.h | complete agpgart core: bridge registration, GATT, scratch page, memory allocation, bind/unbind, `agp_generic_enable`, AGP 3.5 isochronous setup | none |
| intel-agp.c, intel-agp.h | Intel probe, `intel_830mp_driver` (trial laptop), `intel_generic_driver` (440BX/ZX), `intel_815_driver`, `intel_845_driver` and the rest of the table | none |
| intel-gtt.c | `intel_gmch_probe`, called first by `agp_intel_probe` | none |
| via-agp.c | VIA KT266 class and the rest of the table | none |
| nvidia-agp.c | nForce/nForce2, IORR MSRs | one hunk, below |
| drm_agpsupport.c | `drm_legacy_agp_init/acquire/info/enable/alloc/bind/unbind/free/release/clear` | none |
| asm/agp.h and the listed headers | as included | none |

**The one upstream change** (`nvidia-agp.c`, `#ifdef CIUKI_AGP_PORT`):
`nvidia_tlbflush` loops on the chipset write-back bit forever after its own
3 s warning. CiukiOS treats a write-back that never completes as a device
fault: the hunk calls `ciuki_agp_bug("nforce_wbc_timeout")` and leaves the
loop; the seam then refuses the bind and disables AGP ("never a hang").

**Not ported:** `frontend.c`/`compat_ioctl.c` (the `/dev/agpgart` user
interface: CiukiOS gives no process an AGP mapping or ioctl), and the chipset
backends outside the baseline (ali, amd-k7, amd64, efficeon, i460, sis,
sworks, uninorth, alpha, parisc, hp). `ati-agp.c` is ported since
2026-12-19 (amendment at the end of this file).

## 3. Platform glue and decisions

Files: `src/kernel/drivers/agp/include/` (Linux service headers, one-line
`<linux/...>`/`<asm/...>`/`<drm/...>` headers over `ciuki_linux.h`),
`src/kernel/drivers/agp/linux_port.c` (services and seam),
`src/kernel/drivers/agp/build.py` (one relocatable object that exports only
`ciuki_agp_*`, as `fs/fatresize`), `src/kernel/drivers/agpgart.c` (kernel
platform), `src/kernel/include/ciuki/agp.h` (seam, weak).

1. **Cache coherence.** Linux makes the GATT and AGP pages uncached in its
   direct map (`set_memory_uc`, `set_pages_array_uc`). CiukiOS refuses mixed
   cache aliases of RAM (`vmm_cache_alias_ok`) and keeps its permanent direct
   map write-back, so those calls are recorded no-ops and coherence is kept
   by writing the CPU caches back before the device can read: `wbinvd()`
   (the x86 `flush_agp_cache()`), which upstream already calls at every
   first bind. The glue adds two publication points: (a) before every PCI
   configuration write that follows a GATT write, because every backend
   hands the table to its bridge through configuration cycles (ATTBASE in
   `configure`, AGPCTRL/GARTCTRL in `tlb_flush`, the nForce write-back
   control); (b) after every kernel CPU write into bound pages
   (`ciuki_agp_write`). On the Pentium III-M CLFLUSH does not exist; the
   kernel's FPU/SIMD audit stays clean (no CLFLUSH in the port). The host
   model keeps a device view of RAM updated only by the write-back; a
   mutation that removes (a) fails the 830MP scenario at the ATTBASE write.
2. **Which devices the Linux probes see.** Every PCI function of the
   CiukiOS inventory except display functions other than the requester. So
   `intel_gmch_probe` cannot take an integrated i81x/830M/845G device that
   `drivers/video/i810` owns (`find_gmch` finds nothing) and the Intel probe
   falls through to its AGP-bridge table, as upstream does on an AGP card.
3. **A PCI card never starts AGP** (`requester_not_agp`), as the DDX's
   `IsPCI` test.
4. **BAR resources.** CiukiOS enumerates without sizing. The AGP code reads
   only the aperture start; its end matters only to intel-agp.c's "BIOS
   forgot" test (`!start && end`). An unassigned host-bridge aperture BAR is
   sized (`__pci_read_base`, decode left on as for `mmio_always_on` host
   bridges) so that test takes its protective path; assigned BARs are never
   written. `pci_assign_resource` fails (no CiukiOS PCI resource allocator):
   the bridge is left alone.
5. **Bring-up is lazy and once per boot**, on the first Mesa client of an
   AGP Savage (the DDX runs SAVAGEDRIAgpInit once per server). Module inits
   run in `drivers/char/agp/Makefile` order. After the upstream probe the
   glue checks the aperture (assigned, page aligned, below 4 GiB) and claims
   it in the resource registry (`agp-aperture`); a conflict removes the
   bridge through the driver's own `cleanup` (previous aperture size, NBXCFG
   bit 9 cleared on Intel). Any failure disables AGP for the boot with
   `[agp] disabled reason=...`; it never retries and never blocks.
6. **Per-client heap.** The DDX allocates once per server; CiukiOS gives each
   Mesa client its own zeroed 16 MiB allocation, bound at aperture offset 0
   and freed after the idle proof of its close, as the private VRAM heap
   (no texture bytes of a previous process are visible). A runtime engine
   fault with an AGP heap bound disables AGP for later clients
   (`ciuki_agp_disable("savage_fault")`); the bound pages stay until a close
   proves the engine idle (the scratch page backs every unbound entry).
7. **The AGP handle is the aperture address**, as Savage DRM hands Mesa
   (`agpTextureHandle` = the `_DRM_AGP` map offset). It is a GPU address, not
   a CPU capability: clients cannot map it, `mesa_drm.c` (Linux
   savage_verify_texaddr plus the CiukiOS full-footprint check) binds every
   texture address with location bit 0 to the client's own map, and only
   the kernel copies into its pages (`CIUKI_DRM_AGP_TEXTURE`). The ABI
   comment of `struct ciuki_drm_info` states this.
8. **Uploads.** The kernel proves the engine idle first (`savage3d_mesa_sync`,
   as for card textures; Mesa itself waits before uploading at DRM 2.2),
   copies into the bound pages and writes the caches back. No MMIO and no
   drawing claim are involved.
9. **Command and vertex DMA stay off**, as upstream on SuperSavage
   (savage_driver.c). `dma_type` is `SAVAGE_DMA_AGP` when the heap exists,
   as SAVAGEDRIKernelInit sets it; with `cmd_dma` absent the pinned DRM keeps
   its fake-DMA PIO path, which the owner submits.
10. **Mesa client.** `sdk/mesa/drivers/savage/savage.c` fills the
    SAVAGEDRIRec AGP fields exactly as SAVAGEDRIFinishScreenInit and leaves
    `texture_heaps` at the upstream default (card heap, then AGP) when an AGP
    heap exists; `dri_platform.c` drmMap returns the RAM image of the AGP map
    for its handle; `cm_texture_update` uploads an object from whichever heap
    holds it. No Mesa upstream file changed.

## 3a. Runtime switches (lead request 2026-11-17)

The trial machine cannot verify AGP or the overlap before the package is
built. The project rule is that hardware-path changes are verified on the
trial machine before they are active. So both are runtime switches, never a
build variant:

- **Where.** `C:\SYSTEM\SETTINGS\display3d.cfg`, read at boot by
  `system_settings_load` with the other machine settings (`performance.cfg`,
  `trial.cfg`, native-layout folder rules). It is its own file because
  `trial.cfg` refuses foreign keys (the netlog precedent).
- **Grammar.** That of `trial.cfg`:
  - `agp=0|1` and `present_overlap=0|1`;
  - `#`/`;` comments and CRLF are allowed;
  - an unknown key or another value makes the whole file invalid;
  - both default to 0.
- **Boot record.** `[settings] display3d agp= present_overlap= source=default|display3d.cfg|invalid`.
- **Writing it.** Administrators write the file through the SYSTEM setting
  service: `CIUKI_SYSTEM_SETTING_DISPLAY3D` (11), validated with the boot
  parser. Over SSH that is
  `ciuki-update display3d [agp=0|1] [present_overlap=0|1]`, documented in
  `docs/build-and-run.md`.
- **`agp=0`.** `savage_agp_screen` logs `[agp] switch agp=0 (...)` and
  returns before any agpgart call, so no bridge register is read or written.
  The client info has no AGP heap, `mesa_drm` sees a zero AGP map (BCI_INIT
  `dma_type` 0, AGP texture addresses refused) and the Mesa adapter forces
  the card heap as before. Owner test variant 73 asserts that not one seam
  call happens.
- **`present_overlap=0`.**
  - The presentation takes the synchronous branch: drain, claim, plane
    guards, `scanout_checked` with the front-buffer guards after the copy.
  - The ring keeps its old deadline rule (a batch inherits the oldest pending
    deadline, no renewal; `savage2d.drm_overlap` off).
  - `drm_visible` is never set, so hang classification is unchanged.
  - `present_switch_off3d` asserts all of this.
- **Switch state in the records.** Besides `[settings]`:
  - `[agp] switch agp=` once at the first Mesa open;
  - `[3d] mesa heaps ... agp=<state> agp_switch=<0|1> present_overlap=<0|1>`
    at every open.

## 4. Records

- `[agp] bridge vendor= device= driver= aperture= aperture_mb= gatt= entries= mode= version= max_pages= requester=`
- `[agp] enable requested= bridge_command= device_command= rate= sba= fw=`
  (the AGP command registers read back after `agp_generic_enable`);
- `[agp] alloc handle= bytes= pages= current_pages=`,
  `[agp] bind handle= pg_start= pages= bus= binds= unbinds= flushes= pinned=`,
  `[agp] unbind ... pinned=`, `[agp] free handle= current_pages= pinned=`
  (fx-gq3b: `pinned=` counts the pages pinned for the device, see section 10);
- `[agp] error op= error=`, `[agp] disabled reason=`;
- `[agp] linux: ...`: upstream printk/dev_* messages (for example
  "Intel 830M Chipset", "AGP aperture is 256M @ 0x...", "putting AGP V2
  device into 1x mode");
- `[3d] mesa agp screen mode= aperture= aperture_bytes= bridge=`;
- `[3d] mesa heaps width= height= color= depth= card_bytes= agp_bytes= agp_texture= agp=on|<reason>`
  (one per Mesa open: the two texture heaps Mesa gets at that mode);
- `[3d] mesa agp close handle= upload_bytes= error=`.

Expected heaps per mode on the trial layout (card heap from fx-savage16;
AGP heap 16 MiB at every mode when the bridge comes up):

| Mode | Z | Card heap | AGP heap | Quake III textures (~11 MB at 32-bit) |
| --- | --- | --- | --- | --- |
| 512x384x16 | D16 | 13922304 | 16777216 | fit in either |
| 640x480x32 | D24 | 10579968 | 16777216 | fit (card + AGP) |
| 800x600x32 | D24 | 7737344 | 16777216 | fit (card + AGP), no eviction |
| 1024x768x32 | D24 | 2912256 | 16777216 | fit (mostly AGP), no thrash |

## 5. Part B: presentation with one frame in flight

### Cause

`savage3d_mesa_present` began with `savage3d_mesa_sync`: the whole Mesa
ring was drained, the shared 2D state given back, then the front-to-scanout
copy ran as synchronous packets. The CPU returned from every presentation
only after frame N and its copy had completed (fx-savage16 trial records:
`present_us` 110-520 ms per second at 800x600x32 with `bound=gpu`).

### Sequence (Mesa 7.11.2 savageSwapBuffers, savageioctl.c 440-474)

Upstream waits only for the previous swap's event (460-461), queues
SAVAGE_CMD_SWAP in the stream (463-469) and emits a new event without
waiting ("limit the lag to one frame", 471-473); Linux savage_state.c
savage_dispatch_swap (877) writes that copy into the same ordered stream.
CiukiOS's lease presentation is a second copy (private front to scanout)
and now follows the same sequence:

1. lease, generation and format proof (`scanout_valid`) before any wait;
2. wait for the previous presentation copy's ticket only
   (`present_ticket`), with the ring's deadline and hang containment;
3. at that proven point sample the guard pages of every plane (an overrun
   is caught at most one frame later; whole pages stay checked at open and
   close). A violation drains the ring, restores the shared state and then
   quarantines, the end state of the old synchronous path;
4. queue the write mask, the border fill when the mode is smaller than the
   framebuffer, and the X.Org EXA copy (the words scanout_checked and
   copy_resource sent) into the same Mesa ring, behind the frame's own SWAP:
   the engine executes in order, so SWAP N+1 cannot touch the front buffer
   before copy N;
5. remember the ticket and return.

CPU transfers (card and AGP textures), close, lease loss and the idle hold
still synchronize. Two transport rules changed with it
(`docs/design/savage-async-submission.md`, new section): a batch's 500 ms
bound runs from its own queueing and is renewed for the new oldest batch
when progress is observed (the old chaining to the oldest batch's deadline
declared a false timeout 500 ms into any overlapped GPU-bound run); and
`savage2d.drm_visible` widens a hang's target to the scanout while a copy is
unproven, so the offscreen-only proof is never claimed for it.

### Timed model (tests/host/savage_cob_test.c `overlap_model`)

Production `owner.c` with the COB on the fx-savagecob timed bus/GPU model,
one Quake III-sized frame (23,114 words in eight flushes), Mesa's lastSwap
wait, 4 ms of other system work, a 1.5 ms screen copy (model input).
Model figures, not hardware measurements.

| Mix (GPU / CPU a frame) | Old frame | New frame | fps old to new | Gain | `present_us` old to new |
| --- | --- | --- | --- | --- | --- |
| gpu-bound (90 / 10 ms) | 98.3 ms | 93.0 ms | 10.1 to 10.7 | +5.7% | 74.0 to 1.5 ms |
| trial-like (45 / 20 ms) | 54.6 ms | 48.0 ms | 18.3 to 20.8 | +13.7% | 20.2 to 1.5 ms |
| balanced (30 / 30 ms) | 49.9 ms | 44.3 ms | 20.0 to 22.5 | +12.5% | 5.6 to 0.006 ms |
| cpu-bound (3 / 60 ms) | 77.4 ms | 74.3 ms | 12.9 to 13.4 | +4.1% | 3.0 to 0.006 ms |

In the GPU-bound mixes the frame time becomes the GPU's own time; the wait
moves from the presentation to Mesa's lastSwap wait (`event_wait_us`).
Expected on the trial machine where `[3d] gpu` shows `bound=gpu`: about
5-14% more frames per second, and the game thread no longer blocked for the
frame's GPU time. The AGP heap adds its own gain at 800x600x32 and
1024x768x32, where the card heap thrashed (no figure: texture eviction cost
is not in the model).

New record field: `[3d] gpu ... inflight=<0|1>` (last field).

## 6. Tests

- `tests/host/test_agpgart.py` (`agp_test.c`, ASan+UBSan; `--ubsan`):
  - upstream bytes against `SHA256SUMS`, only `nvidia-agp.c` differs and it
    carries `CIUKI_AGP_PORT`;
  - 16 scenarios on modelled bridges: 830MP + SuperSavage (probe through
    intel-gtt then `intel_830mp_driver`, `intel_830mp_configure` writes in
    order, 64K-entry GATT in device-visible memory before ATTBASE, IGD never
    touched, enable at 1x with SBA written to bridge and card,
    `pci_set_master` and latency timer, 16 MiB bind with `intel_8xx_tlbflush`,
    texture round trip seen by the device through the GATT, upstream
    double/overlapping bind refusals, unbind to scratch, free, cleanup);
    440BX (`intel_configure`, `intel_tlbflush`, no SBA on the card); i815
    (ATTBASE reserved bits kept); i845; VIA KT266 (`via_configure`, entries
    without mask, `via_tlbflush`, `via_cleanup`); nForce2 (secondary
    functions, APBASE/APLIMIT/ATTBASE directories, IORR1 + SYSCFG, write-back
    flush); nForce2 with a stuck write-back (bounded, bind refused, AGP
    disabled); unknown bridge (no write at all); unknown aperture size;
    GATT allocation failure at every size; scratch page failure; unassigned
    aperture BAR; registry conflict (bridge cleaned up); PCI requester; no
    platform; runtime fault. Every scenario checks no page or heap leak and
    that a disabled AGP is never retried;
  - the port and its platform compiled with the kernel's i686 flags,
    combined: only `ciuki_agp_*` exported, undefined symbols limited to
    `memcpy`, `memset`, `strlen`, the stack protector and the weak platform
    getter; no x87/MMX/SSE or CLFLUSH.
- `tests/host/mesa_savage_test.c` `agp_heap_frame` (`test_mesa_savage.py`):
  the complete Mesa driver with a 256 KiB card heap and a 16 MiB AGP heap: a
  512-square texture lands in SAVAGE_AGP_HEAP (`texAddr e0000003`), is
  uploaded from the AGP map's RAM image, draws and swaps through the Linux
  verifier; BCI_INIT without or with another AGP map, AGP footprints past or
  below the map, AGP addresses on a client without a heap, unaligned maps
  are refused. **Fails on the old code**: with the pre-fx-agpport
  `mesa_drm.c` the first AGP assertion fails (checked by swapping in the HEAD
  file). The existing Q3 frame now asserts card-only placement without AGP.
- `tests/host/savage3d_owner_test.c` variant 74 (`test_render3d.py`
  `test_owner`): the eight variant-73 modes with a recording AGP seam:
  SAVAGEDRIAgpInit order once per boot (bring-up, pci_set_master, acquire,
  info, enable at `0x1f000211`), per-client alloc and bind, `[3d] mesa heaps`
  with both heaps, AGP upload only after the engine is idle, bounded
  offsets, read back, free at close. Every other variant runs with AGP
  absent (`agp=no_bridge`, AGP transfers refused).
- Part B: `tests/host/savage3d_async.inc` `present_overlap3d`
  (`test_mesa_async`; fails 20 checks on the old presentation body),
  `savage_cob_test.c` `overlap_model`, `mesa_perf_records_test.c`
  (`inflight=`).
- Switches:
  - `agp_test switches`: the `display3d.cfg` parser, defaults and invalid files;
  - owner variants 73 (both off, no seam call), 74 (both on) and 75 (`agp=1`
    with no bridge);
  - `present_switch_off3d`: the synchronous presentation and the old deadline
    chaining;
  - `system_services_test.c`: `DISPLAY3D` is for administrators only and is
    validated;
  - `g30b_runtime_test.c`: the fourth machine setting read at boot.
- ABI: `ciuki_drm_info` grows `agp_texture`, `agp_texture_bytes` (80 bytes),
  `CIUKI_DRM_AGP_TEXTURE` 5, `CIUKI_SYSTEM_SETTING_DISPLAY3D` 11; oracle rows in `abi_layout_test.c`;
  `docs/developer-api.md` regenerated.

Suite results: see `build/codex/fx-agpport-report.md`.

## 7. Integration notes for the lead

- `scripts/build_kernel.py` builds `drivers/agp/build.py` into
  `agpgart_linux.o`; `drivers/agpgart.c` is picked up by the `drivers/*.c`
  glob. `scripts/build_image.py` installs the AGPGART notice, GPL text,
  UPSTREAM.json and SHA256SUMS under `/system/licenses`.
- `docs/validation/fx-agpport-partb.md` (the Part B working notes) is merged
  here.

## 8. Hardware evidence still needed (trial machine)

**First, with both switches at their default (off):**

- `[settings] display3d agp=0 present_overlap=0 source=default`;
- `[agp] switch agp=0`;
- `[3d] mesa heaps ... agp=switch_off agp_switch=0 present_overlap=0`;
- no other `[agp]` record;
- everything as on the previous image.

**Then turn on one switch at a time with
`ciuki-update display3d agp=1` or `present_overlap=1`, then `reboot`, and
check `[settings] display3d ... source=display3d.cfg`.**

Quake III, serial capture or BOOT.LOG:

1. Bridge detection at the first Mesa open:
   `[agp] linux: info 0000:00:00.0: Intel 830M Chipset`,
   `[agp] linux: ... AGP aperture is <n>M @ 0x<base>`,
   `[agp] bridge vendor=8086 device=3575 driver=intel-agp aperture=<base> aperture_mb=<n> gatt=<phys> entries=<n> mode=<status> version=2.0 ...requester=5333:8c2e`.
   No `[agp] disabled`.
2. Enable: `[agp] enable requested=<bridge status with rate 1> bridge_command=<x> device_command=<x> rate=1x`
   with bit 8 (AGP enable) set in both commands, and `[3d] mesa agp screen mode=...`.
3. Binds: one `[agp] alloc ... bytes=16777216 pages=4096` and one
   `[agp] bind ... pg_start=0 pages=4096 bus=<base>` per Mesa client, the
   matching `[agp] free` and `[3d] mesa agp close ... error=0` at exit;
   `binds=` equal to `unbinds=` after the game closes.
4. Texture heaps per mode: `[3d] mesa heaps ... card_bytes=<as section 4> agp_bytes=16777216 agp=on`.
5. Textures from AGP actually drawn: no `[3d] mesa control_error`, `rejected=0`;
   `[3d] mesa frame=60 ... screen=` non-zero; no garbage or black textures
   on walls (visual), at 1024x768x32 in particular.
6. Eviction gone: after level load `[3d] queue ... upload_bytes=` near 0 per
   second at 800x600x32 and 1024x768x32 (was non-zero).
7. Frame rate per mode: `[3d] second frames=` at 512x384x16, 640x480x32,
   800x600x32, 1024x768x16, 1024x768x32; `[3d] gpu ... bound= inflight=1`.
8. Part B: `[3d] driver ... present_us=` a few ms per second (was
   110-520 ms); `[3d] control ... event_wait_us=` rises accordingly; none of
   `[accel] savage quarantined reason=event_timeout|fifo_timeout|render3d_poll_limit`,
   `[3d] engine_hang gate=runtime`, `[accel] savage lockup` over several
   minutes.

## 9. Risks

- AGP on silicon is new: the Savage fetching textures over AGP 1x through
  the 830MP GART has no CiukiOS evidence. A wrong aperture or GART state
  shows as wrong texels or an engine hang; the hang path quarantines and
  disables AGP for later clients, but the game in progress ends.
- Coherence relies on `wbinvd` at the two publication points; a missed CPU
  write path into bound pages would show stale texels (only
  `ciuki_agp_write` writes them today).
- 16 MiB of RAM per Mesa client in the kernel, plus a 16 MiB RAM image in the
  client process.
- Part B: guard samples now read VRAM while the engine may be drawing;
  overruns are detected one frame later; hangs are declared up to 500 ms
  after the last observed progress.
- The nForce2, VIA, i815, i845 and 440BX paths are host-modelled only.

## 10. fx-gq3b amendment: device-read pages are pinned

Record written 2026-11-21 (fx-gq3b, [validation record](fx-gq3b.md)). Linux
keeps every page the bridge can fetch reserved: the GATT pages
(`agp_generic_create_gatt_table`, `SetPageReserved`, generic.c 931), the
scratch page and every allocated page (`agp_generic_alloc_page`,
`get_page`, generic.c 1227), released only by `agp_generic_free_gatt_table`
and `agp_generic_destroy_page`. The port's pages were ordinary MM_DMA pages:
nothing stopped another path (a stale double free of a recycled frame) from
freeing one while the GATT still named it. The seam now pins, through the
optional platform hooks `pin_pages`/`unpin_pages` (kernel: the page
descriptor pin that `pmm_free` refuses with a panic record):

- the GATT and the scratch page from bring-up to `ciuki_agp_shutdown`;
- a client's pages from `ciuki_agp_drm_bind` to its unbind (after the
  scratch entries and the TLB flush) or its free (before
  `drm_legacy_agp_free`, which unbinds and frees in one call; the owner
  calls it only after its idle proof, `savage3d_owner.c` `mesa_close`).

Host test: `agp_test gpu-pins` (fails on the previous seam at the first GATT
pin check) and the model's `m_free_pages`, which now refuses a pinned page
in every scenario. Expected T23 record with the Quake III client:
`[agp] bind handle=1 ... pinned=4161` (64 GATT + 1 scratch + 4096).


## Amendment 2026-11-25 (fx-legacydrm round 6): the integrated i810/i815 GTT

Decision record and sources: `docs/design/mesa-drm-port.md` L.12.5 (lead decision
R6-1 pending in the fx-legacydrm round-6 report). Item 2 above (the integrated
device hidden from `find_gmch`) still holds for every other requester. An
integrated i810/i815 graphics device may now be the requester itself, as the
Linux i810 DRM takes its ring, buffers and planes from agpgart memory bound by
`intel-gtt.c`'s `i81x_gtt_driver`:

- its display owner first calls `ciuki_agp_i81x_range(first, entries)`: the GTT
  entries agpgart may clear and bind (after the firmware framebuffer's last
  entry, before the 2D owner's private pages); without it the bring-up stops
  with `[agp] disabled reason=i81x_range_missing`;
- the device has no AGP capability: `agp_intel_probe` takes the 82810/82815 host
  bridge and `intel_gmch_probe` finds the device through `find_gmch`;
- four `CIUKI_AGP_PORT` hunks in `intel-gtt.c`: `i810_setup` keeps the
  firmware's live table (no new table, no PGETBL_CTL write; a disabled table is
  refused with `[agp] i81x refused pgetbl_ctl=...`, after which upstream tries the
  bridge as a plain AGP bridge and stops with `reason=no_bridge` before any write),
  `i810_cleanup` neither clears PGETBL_CTL nor frees the table, the first insert
  clears only the owned range (`[agp] i81x clear first=... entries=...`), and
  `intel_gtt_teardown_scratch_page` clears its pointer: an upstream double free
  contained (removing the fake AGP bridge runs `intel_gtt_cleanup` from
  `agp_backend_cleanup` and then `intel_gmch_remove`, which frees the scratch page
  again; found by the fixture's page accounting at shutdown);
- the aperture is the device's own GMADR, already the display owner's: no
  `agp-aperture` claim; the firmware table is never pinned or freed; the AGP
  command readback of `ciuki_agp_drm_enable` does not apply (no AGP registers);
- a bind (`ciuki_agp_drm_bind`, `ciuki_agp_user_bind`) outside the owned range is
  refused before agpgart writes anything (`[agp] error op=bind_range`).

New log line: `[agp] i81x firmware gtt=<phys> owned_first=<n> owned_entries=<n>`.
Host evidence: `tests/host/agp_test.c` scenarios `i810`, `i810-no-range`,
`i810-gtt-off` (PGETBL_CTL and every firmware/2D entry kept through bring-up,
binds and shutdown; only the owned range cleared to the scratch page and bound
with `i810_write_entry`; out-of-range binds refused). Real i810/i815 evidence is
still needed; no consumer calls it yet (the i810 asynchronous ring of L.12.5).

## Amendment 2026-12-19 (fx-radeonops row 4): ati-agp for the Radeon IGP host bridges

Recorded after `date -Is` returned `2026-12-19T23:42:04+01:00`. The lead's
row 4 decision admits the RS100/RS200/RS300 Radeon IGPs and asks for the GART
on their host bridge as upstream does. Linux 6.1.100
[`drivers/char/agp/ati-agp.c`](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/drivers/char/agp/ati-agp.c)
(SHA-256 `408cd8152a448664581b5b03f77eb65b9a13155d3d7c4da780d735a23c201819`)
is vendored unmodified in `third_party/linux-agpgart` (SHA256SUMS,
UPSTREAM.json, NOTICE.txt) and linked in the Makefile order
([Makefile](https://raw.githubusercontent.com/gregkh/linux/v6.1.100/drivers/char/agp/Makefile):
after the core, before intel-agp): `build.py` UPSTREAM and the module table of
`linux_port.c` (`agp_ati_init` after `agp_init`, `agp_ati_cleanup` before
`agp_exit`). It serves the IGP 320/340/345/7000/9000/9100 host bridges of the
`ati_agp_pci_table`.

Glue changes:

1. **Publication before MMIO writes.** The ATI bridge reads its two-level
   GATT (a page directory with one entry per 4 MiB naming a GATT page) from
   RAM and is told about it through BAR1 registers, not configuration
   cycles: `ATI_GART_BASE` (0x04) at `configure`, `ATI_GART_CACHE_CNTRL`
   (0x0c) at every `tlb_flush`. Decision 1's publication point (a) is
   extended to writes into a mapped bridge window: `writel`/`writew`/`writeb`
   call `ciuki_agp_note_write` before the store, which publishes pending
   GATT writes (`wbinvd`) when the target lies inside a window the glue
   mapped. The host test removes that publication by mutation and fails at
   the flush (`CACHE_CNTRL` written while the device view of the entry is
   stale).
2. **Pinning.** `pin_bridge` pins the directory page and every GATT page the
   directory names (up to 512 pages; `gatt_entries / 1024` tables from
   `gart_bus_addr >> 22`), as it pins the single-level tables of the other
   backends; unpin releases them.
3. **Service headers.** `kcalloc`, `__get_free_page` and `free_page` in
   `ciuki_linux.h`, and a `<linux/string.h>` shim; no upstream byte changes.

On i686 the GATT entries are `unsigned long` (4 bytes), so the ATI host
scenario runs only in the `-m32` build of `tests/host/test_agpgart.py`
(`ILP32_ONLY`); the LP64 build skips it. Scenario `ati-igp`
(`tests/host/agp_test.c`): an RS200 host bridge 1002:cab2 (BAR0 64 MiB
aperture, BAR1 registers, AGP capability 0xa0, APSIZE 0x2), its P2P bridge
and an IGP 1002:4337 behind it; checks the chipset name, the aperture and
16384 entries, the APSIZE (0x3) and IG_AGPMODE (0x20000) writes,
`FEATURE_ID` 0x60000, `GART_BASE` = the directory's physical address, every
entry the scratch page, 18 pinned pages, a bind at 4 MiB followed by
`CACHE_CNTRL` = 1 with the entry already visible to the device, the unbind
back to scratch and the APSIZE restored at cleanup.

Hardware evidence still needed: an RS200/RS300 board with an AGP IGP (the
bridge's aperture, the GATT read through BAR1 and the TLB flush on the real
chipset).

Review r2 changes (2026-12-20, fx-radeonops):
- Item 1 is split in two hooks: `writel`/`writew`/`writeb` ask
  `ciuki_agp_is_window` before the store (a window target publishes, as
  above) and call `ciuki_agp_note_write` after the store only for a
  non-window target, which marks the GATT dirty. Marking before the store
  let a publish in between clear the mark while the store was still to
  come.
- Item 2 counts the level-2 tables from
  `A_SIZE_LVL2(agp_bridge->current_size)->num_entries / 1024`, the bridge's
  whole table, instead of `agp_num_entries()` (which subtracts
  `agp_memory_reserved`).
- The glue's `ioremap` refuses a window below 1 MiB, empty or past 4 GiB;
  the kernel platform (`agpgart.c` `platform_ioremap`) also refuses one over
  an E820 RAM entry. A BIOS that left BAR1 unassigned makes `ati_configure`
  fail with -ENOMEM before any store (scenario `ati-igp-no-bar1`).
- Hardware evidence to add: a discrete AGP Radeon in the AGP slot of an
  RS100/RS200/RS250/RS300 board now uses the ati-agp GART, as on Linux.
