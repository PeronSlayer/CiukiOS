# fx-mesanv: NVIDIA NV04-NV2x 3D port (Mesa nouveau_vieux + libdrm_nouveau + Linux nouveau DRM)

**Current continuation:** [fx-nvvieux](fx-nvvieux.md) adds upstream
VBIOS/clock/GPIO/I2C and fault containment. Its directive supersedes the
historical requirement to wait for a tester/physical probe in this record.
The shared native/PE client now automatically checks a disposable GL context
and WGL falls back to software on failure. Round 5 implements client-bound
kernel provisional admission/PRESENT gating and the durable session attempt
with boot-wide refusal, removing the separate probe prerequisite. Whole-platform
paths and K2 integration remain open. Round 6 adds the original v3.3 TTM
AGP backend through listed lifetime wrappers and a private shared-service
bridge; requester/aperture binding remains production integration work.

Directive: fx-gap61 (`docs/directives/fx-gap61.md`, in git history) group G5 (GPU families),
method [fx-areas](../directives/fx-areas.md) and AGENTS.md driver method
rule 3 (owner decision 2026-11-14): the complete Mesa driver of the chip and
its complete Linux DRM module, ported whole on the shared Mesa core and DRM
layer of the Savage, Rage 128, Radeon, Matrox, SiS and i810 ports
([mesa-drm-port.md](../design/mesa-drm-port.md)); CiukiOS writes only the
platform glue and lists every change to upstream code.

Family: RIVA TNT/TNT2/Vanta (NV04/NV05), GeForce 256 (NV10), GeForce2
(NV11/NV15), GeForce4 MX (NV17/NV18), GeForce3 (NV20), GeForce4 Ti
(NV25/NV28), the exact candidates of `nv2d/matches.h` listed in
[f7-family-nvidia-nv04-nv20.md](../design/f7-family-nvidia-nv04-nv20.md).

**State on 2026-11-20 05:00 (stage 2):** the complete family port exists
and is proven on the host. Client half (stage 1): Mesa 7.11.2 nouveau_vieux
and libdrm 2.4.33 libdrm_nouveau. Kernel half (stage 2): the Linux v3.3
nouveau DRM units of the NV04-NV2x 3D path, TTM and the DRM GEM core,
unchanged, on the nv2d owner, by the owner's decision below. On hardware the
DRM driver is admitted only after this boot's hardware probe (no NVIDIA board
has run it yet), so every machine keeps software 3D until one does.

## Owner decision 2026-11-20 01:32

Recorded as given: port **unchanged** every Linux v3.3 nouveau unit the 3D
path uses, with TTM, on the existing nv2d owner; leave out modesetting,
VBIOS execution and power management (**owner-approved exception to driver
rule 3**); write the plan for the complete module (KMS/VBIOS/PM,
xf86-video-nouveau 2D, DOS VGA hand-off) for when real NVIDIA hardware
exists: [nouveau-complete-module-plan.md](../design/nouveau-complete-module-plan.md).
Lead decisions of the same assignment: Linux v3.3 (the tarball of
`build/downloads/mesanv`); command buffers in VRAM first; one current
context per process; NV04 software methods and NV10/NV17 context restore
from the port; swap/present through the 2D engine; H1 GL harness;
self-test check; every change to upstream listed.

## Per-row table (before / after this lane)

| Row | Before | After | Evidence |
| --- | --- | --- | --- |
| NVIDIA TNT-GeForce4 hardware 3D ([os-feature-inventory.md](../design/os-feature-inventory.md) F7 ledger) | missing: software-only (f7-26), port not started | **done (host)**: complete Mesa 7.11.2 nouveau_vieux + libdrm 2.4.33 (stage 1) and the unchanged Linux v3.3 nouveau DRM/TTM/GEM units of the 3D path on the nv2d owner (stage 2), DRM driver 10, admission behind the hardware probe of `display.3d_qualification`; display, VBIOS and power management excluded by the owner's exception (plan written); hardware proof pending (no board) | `test_nouveau_port.py` (+ `--mesa`, `--ubsan`), `test_mesa_nouveau_wgl_kernel.py`, `test_nv2d.py`, `test_selftest.py`, stage-1 tests |

## Primary sources and version decisions

| Component | Version | Source and hash | Why this version |
| --- | --- | --- | --- |
| Mesa classic `nouveau_vieux` (NV04/NV10/NV20 drivers) | 7.11.2 | [MesaLib-7.11.2.tar.bz2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2), SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` (the archive already pinned) | The shared core is 7.11.2; `configure.ac:28` requires `LIBDRM_NOUVEAU_REQUIRED=0.6`. Later nouveau_vieux releases (Mesa 8.0+, from upstream commit `2e47d01c` "switch to libdrm_nouveau-2.0", 2012-04-14) need a newer Mesa core and the libdrm_nouveau 2.x API. All 63 files of `src/mesa/drivers/dri/nouveau` are vendored; the build takes `DRIVER_SOURCES` from its `Makefile`. |
| libdrm_nouveau | libdrm 2.4.33 (libdrm_nouveau 0.6 API) | [libdrm-2.4.33.tar.bz2](https://dri.freedesktop.org/libdrm/libdrm-2.4.33.tar.bz2), SHA-256 `2d7b9d94ada0e3a6ede6243509883df2ded01c2983e24322759a366283898fea`, released 2012-03-28 | The last release before the libdrm_nouveau 2.x rewrite (2.4.34). Its `nouveau/` differs from 2.4.27 (contemporary of Mesa 7.11.2, SHA-256 `ea6b04dd...`) only by one grobj-unbind fix. `third_party/libdrm-nouveau/` holds `nouveau/` (sources from `libdrm_nouveau_la_SOURCES`) and `include/drm/nouveau_drm.h`, unchanged (`SHA256SUMS`, `NOTICE.txt`, `UPSTREAM.json`). |
| Linux nouveau DRM (kernel ABI) | **v3.3** (pre-rewrite nouveau, DRM 0.0.16) | [linux-3.3.tar.xz](https://cdn.kernel.org/pub/linux/kernel/v3.x/linux-3.3.tar.xz), SHA-256 `355df2085626cdf0083c4bc0fe3017419034b6db5cce6f437ae8234a5e90b40c` (matches kernel.org `sha256sums.asc`), released 2012-03-18 | `nouveau_drv.h:37` `DRIVER_PATCHLEVEL 16`, the only 0.x patchlevel `nouveau_device_open_existing` accepts. Every record of libdrm 2.4.33 `nouveau_drm.h` is identical to Linux v3.3 `include/drm/nouveau_drm.h` (the diff is three unused GETPARAM numbers, `TILE_COMP` and the ioctl macros). v3.3 is the contemporary of libdrm 2.4.33 and precedes the 3.7 nvkm rewrite (the cached Linux 6.1 keeps ABI16 only as a compatibility layer). Vendored in stage 2 (`third_party/linux-nouveau-3.3/`, below). |
| 2D (DDX) | X.Org `xf86-video-nv` pin `0b6619fe` (existing `nv2d` owner) | [nv2d/README.md](../../src/kernel/drivers/video/nv2d/README.md) | The DRI2 swap copy and present belong to the kernel stage. |
| Windows 98 behaviour | Resource Kit | `build/rskt/wrkc12_1.htm:22` (Direct3D supports the adapter's 3D functionality), `wrkc30_3.htm:426-436` (OS-owned AGP/GART setup) | Same model as the other families: the OS owns the adapter, applications reach its 3D through the API. |

### Every change to upstream code

| File and line | Change | Reason |
| --- | --- | --- |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/nouveau/nouveau_array.c`, `nouveau_render_t.c` | Backport of upstream Mesa commit [`4aa1ac5f`](https://gitlab.freedesktop.org/mesa/mesa/-/commit/4aa1ac5fe94b5696095229ee3568bf4fa7cfed95) "dri/nouveau: don't use nested functions" (2012-03-06, in Mesa 8.0), applied byte for byte from the stored `NOUVEAU-4aa1ac5f.patch` (SHA-256 `60da90b9f5f505c5daaf0f90319c3dbf81bd2bb7364400c0a3eccc52a635b29e`) | Mesa 7.11.2 uses GCC nested functions (`auto void f(...)`), which clang, the only CiukiOS toolchain, rejects (`illegal storage class on function`). |
| `nouveau_texture.c:147` | `nouveau_choose_tex_format` returns `GLuint` instead of `gl_format` | The exact `ChooseTextureFormat` prototype of Mesa core `dd.h:198` (UBSan function-type check), the same one-line change as the Savage, MGA, i810 and Radeon ports. |

`NOUVEAU-SHA256SUMS` and `UPSTREAM.json` keep the original 7.11.2 hashes;
`test_mesa_nouveau.py` verifies every other file byte for byte, that the
patch reverts cleanly, and that restoring line 147 gives the original hash.
No libdrm file is changed.

## Platform glue (client)

Files: `sdk/mesa/drivers/nouveau/` (`nouveau.c`, `wire.c`, `wire.h`,
`platform.h`, `recipe.py`), the registry entry in `sdk/mesa/drivers.c`
(driver id 8) and the family recipe in `sdk/mesa/build.py`.

1. **DRI2 loader instead of the X server.** nouveau_vieux is a DRI2 driver
   (`nouveau_screen.c` `InitScreen2`, `driDRI2Extension`). The glue builds the
   `__DRIscreen` with a static `__DRIdri2LoaderExtension`: `getBuffers` and
   `getBuffersWithFormat` hand out the three buffers the kernel creates at
   OPEN, by flink name (front 1, back 2, depth 3) with the kernel's pitches,
   as DRI2GetBuffers does; the driver opens them with its own
   `nouveau_bo_handle_ref`. A swap is `glFlush` then a copied SWAP request
   (Mesa 7.11.2 `src/glx/dri2_glx.c` `dri2SwapBuffers`); the WGL front end
   then presents as for every family. One DRI screen (one GEM handle space)
   per device; every context has its own channel and drawable.
2. **libdrm personality.** `drmCommandWrite/WriteRead` reach the shared
   `dri_platform.c` registration (version 0.0.16); every `DRM_NOUVEAU_*`
   record travels verbatim; `drmIoctl` (GEM_CLOSE/FLINK/OPEN), `mmap`,
   `munmap` and the unused `drmOpen/drmClose/drmCreateContext/
   drmDestroyContext` are bound by `platform.h`, forced only into the nouveau
   and libdrm_nouveau units. The pointer-bearing GEM_PUSHBUF record is
   flattened (header, buffers, push, relocs, each naturally aligned; the
   kernel writes back suffixes, available sizes and presumed offsets).
3. **No client mapping of VRAM or GART.** `mmap` of a GEM object returns a
   private RAM shadow read from the kernel object. Blocks the client changed
   go to the kernel at `GEM_CPU_FINI` and before every `GEM_PUSHBUF` that
   lists the object; `GEM_CPU_PREP` of an object the GPU may have written
   (a write domain in a submission, or a DRI2 buffer) reads it back after the
   kernel's wait. The block holding the jump word Linux v3.3 may rewrite at
   `offset+length-8` of a pushed range is marked unknown and sent again.
4. **Upstream defects contained in the glue, upstream untouched.**
   - `nv04_context_destroy` frees the 3D objects with `nouveau_grobj_free`,
     which fires the ring; `nv04_channel_flush_notify` then re-emits TEX_OBJ
     state through `nv04_context_engine` on the freed (NULL) object. The glue
     clears `flush_notify` before `DestroyContext`, as libdrm's own
     `nouveau_channel_free` does before its final flush.
   - Teardown leaks (LeakSanitizer): the TNL vertex store of
     `swtnl_init`/`nv04_render_init` (`_tnl_free_vertices` is never called),
     the BO references `vbo_bind_vertices` keeps in `render->attrs[]` and
     `render->ib` (`vbo_destroy` is empty), and the hierarchical-Z BO of
     `setup_hierz_buffer` (NV17+/NV20). Released by the glue before
     `DestroyBuffer`/`DestroyContext` (0.3-0.8 MB per context: 290,400 B on NV04, 387,200 B on NV1x, 774,400 B on NV2x).
   - libdrm 0.6 keeps one pending validation entry per BO, and the flush
     callback re-emits every bound BO after each submission, so a texture of
     a share group stays pending on one channel while another channel emits
     it: libdrm computes an index into the wrong list (seen as `bo_index
     0xcccccc03`, then a crash in `nouveau_pushbuf_bo_unref`). The glue keeps
     only the current context's BOs pending: switching away flushes the
     outgoing context's vertices, submits its ring with the re-emission
     suppressed, and calls the driver's own `flush_notify` when it is current
     again. Limitation: two contexts of one share group current at the same
     time on two threads are not covered.
   - `nouveau_vbo_t.c:312-321` copies client arrays from
     `ADD_POINTERS(nouveau_bufferobj_sys(obj), array->Ptr)`, a null base plus
     the client address; clang folds that null-based arithmetic to a null
     source (UBSan nonnull-argument report on NV10). The nouveau units build
     with `-fno-delete-null-pointer-checks`, as the Linux kernel does.
   - libdrm `nouveau_pushbuf_init_call` sends GEM_PUSHBUF with only `channel`
     and `nr_push=0` set; Linux v3.3 never reads the rest then (`goto
     out_next`), so the glue sends no arrays for it (found by the
     UBSan-only tier, where the stack is not zero).
5. **Display formats.** Exactly `nouveau_get_configs`: RGB565, XRGB8888 and
   ARGB8888 with Z16, Z24 or Z24S8 (stencil only with Z24, alpha only with
   32-bit colour); 64-byte pitches; read-only (capability) contexts are not
   created on the device.

## Host evidence

The kernel side of these tests is `tests/host/mesa_nouveau_mock.h`, a test
oracle (not a port) that answers as Linux v3.3 does: GETPARAM
(`nouveau_state.c`), CHANNEL_ALLOC with the NvM2MF/NvSw subchannels and the
GART pushbuf domain of `nouveau_vram_pushbuf=0` (`nouveau_channel.c`),
per-channel object namespaces with exactly the classes Linux registers for
the chipset (`nv04_graph.c`, `nv10_graph.c`, `nv20_graph.c` `*_graph_create`;
anything else is `-EPERM`), GEM new/info/flink/open/close, presumed-offset
validation and `nouveau_gem_pushbuf_reloc_apply`, the jump/return suffixes
of `nouveau_gem_ioctl_pushbuf` (`< 0x25`: jump; `>= 0x25`: return). Every
pushed range is decoded as the PFIFO DMA fetcher reads it (method headers,
subchannel binds to allocated objects, object arguments of bind methods,
the suffix at its end). Every third submission moves the buffers (TTM
eviction), so relocations and libdrm's presumed-offset update run.

| Command | Result |
| --- | --- |
| `nice -n 19 python3 tests/host/test_mesa_nouveau.py` | exit 0: upstream hashes and the two listed changes; for NV04, NV05, NV10, NV11, NV15, NV17, NV18, NV20, NV25, NV28 in XRGB8888/Z24S8 and RGB565/Z16, plus XRGB8888/Z16 on NV04/NV10/NV20: context through the original screen/context code, five frames (smooth strips, two-unit modulate, blending, alpha test, fog, lines, stencil, `glDrawElements`), `glTexSubImage2D`, `glReadPixels` read-back, no GL error, no software-rasterization fallback, draw methods on the chip's 3D class (0x55, 0x56, 0x96, 0x99, 0x97, 0x597), 68-290 relocations after 18-51 moves; share group (two channels, one DRI screen, the texture survives the peer); wire bounds; display refusals; ASan/UBSan/LSan clean |
| `nice -n 19 python3 tests/host/test_mesa_nouveau.py --ubsan` | exit 0, same 28 PASS lines (independent UBSan tier) |
| `nice -n 19 python3 tests/host/test_mesa_nouveau_wgl.py` | exit 0: production WGL front end, `sdk/mesa/device.c`, `cm_nouveau_wire_control`, `drm.c` dispatch, a test DRM driver 10 over the stand-in: 10 GPU frames (DRI2 swap + present), BO read-back, `wglShareLists` peer on the same device, close; single-buffer front flush presents without a back copy; software provider without qualification; ASan/UBSan/LSan clean |
| `nice -n 19 python3 tests/host/test_mesa_nouveau_wgl.py --ubsan` | exit 0 |
| `nice -n 19 python3 tests/host/test_mesa_sdk.py --sdk <CiukiOS SDK>` | exit 0: final ELF32 link of the whole library with nouveau, zero undefined symbols, no duplicate strong externals; largest nouveau frame 712 bytes (`nouveau_context_init`), glue 196 bytes |
| `python3 -c "from scripts.win32 import opengl32; opengl32.build('build/codex/mesanv-pe')"` | exit 0: PE `opengl32.dll` with the nouveau and libdrm units; every Mesa CRT import in the Wine msvcrt allowlist; i686 instruction audit of every object |
| `test_mesa_r128.py`, `test_mesa_r128_wgl.py`, `test_mesa_radeon_wgl.py`, `test_mesa_wgl.py` | exit 0 (shared library and registry unchanged for the other families) |

## Stage 2: the Linux v3.3 nouveau DRM on the nv2d owner

### Sources

| Component | Version and hash | Use |
| --- | --- | --- |
| Linux nouveau DRM, TTM, DRM GEM core | [linux-3.3.tar.xz](https://cdn.kernel.org/pub/linux/kernel/v3.x/linux-3.3.tar.xz), SHA-256 `355df2085626cdf0083c4bc0fe3017419034b6db5cce6f437ae8234a5e90b40c` | 91 files vendored byte for byte in `third_party/linux-nouveau-3.3/` (`SHA256SUMS`, `NOTICE.txt` with every file's own notice, `UPSTREAM.json`, `COPYING`): nouveau `nouveau_drv.c state channel mem object irq notifier sgdma dma util bo fence gem ttm ramht mm`, `nv04_timer nv04_mc nv04_fb nv10_fb nv04_fifo nv10_fifo nv04_graph nv10_graph nv20_graph nv04_instmem` and the nouveau headers; TTM `ttm_bo ttm_bo_util ttm_bo_manager ttm_tt ttm_memory ttm_page_alloc ttm_module`; `drm_gem.c drm_mm.c drm_hashtab.c drm_global.c`; `lib/rbtree.c`; the `include/drm` and `include/linux/rbtree.h` headers they include |
| xf86-video-nouveau | 1.0.1, cached tarball SHA-256 `0b27a3bbbd97e71fb2248864b5c6c769f844d5e6bbb21351baa54f36a5f839f1` | the server-side DRI2 copy: `nv_accel_common.c` `NVAccelInitNull/ContextSurfaces/Rop/ImagePattern/ImageBlit`, `nv04_exa.c` `NV04EXAPrepareCopy`/`NV04EXACopy` (GXcopy, SRCCOPY), `nv_dma.h` object handles |
| envytools | [hw/fifo/dma-pusher](https://envytools.readthedocs.io/en/latest/hw/fifo/dma-pusher.html), [hw/fifo/puller](https://envytools.readthedocs.io/en/latest/hw/fifo/puller.html) | the host model's pusher (method headers, old jump, NV1A+ call/return, USER DMA_PUT/GET) and software-engine CACHE_ERROR; "on NV4 the DMA object has to be located in PCI or AGP memory" matches the v3.3 NV04 push-buffer ctxdma over PCI (`nouveau_channel.c`). The NV4 VRAM/PRAMIN and PGRAPH interrupt pages are stubs ("write me"), so those behaviours follow the v3.3 code the port runs |
| Windows 98 behaviour | Resource Kit `wrkc12_1.htm:22`, `wrkc30_3.htm:426-436` | as stage 1: the OS owns the adapter; applications reach its 3D through the API |

### Decisions and how they are implemented

1. **Unchanged units over a service header.** `nv2d/mesa/include/ciuki_nouveau_linux.h`
   (Linux kernel services) and `ciuki_nouveau_drm.h` (the `drmP.h` records
   the units touch; the GEM reference helpers are copied from v3.3 `drmP.h`
   1557-1631) with one-line `<linux/...>` shims. `port.c` implements them and
   the DRM-core entry points outside the vendored units with the v3.3
   semantics named next to each (`drm_pci_init` + the PCI probe,
   `drm_get_pci_dev`/`drm_put_dev`, `drm_irq_install`, idr, kobject, work
   queues, pages, ioremap). `excluded.c` holds the excluded units' entry
   points with their original prototypes (the ones the NV04-NV2x path reaches
   return what lets the original code continue, each stated). `build.py`
   links everything into one object exporting only `nv_mesa_*`
   (41 units, needs only `memcpy memset strncmp` and the stack protector).
2. **Module lifecycle as on Linux.** `nv_mesa_create` calls the TTM and
   nouveau `module_init` functions; `nouveau_init` → `drm_pci_init` →
   `nouveau_pci_probe` → `drm_get_pci_dev` → `nouveau_load` →
   `nouveau_card_init`; destroy runs `module_exit` (`nouveau_unload`,
   `ttm_exit`). DRM files follow v3.3 `drm_open_helper`/`drm_release`; every
   request runs the original handler of `nouveau_ioctls[]` or `drm_gem.c`
   with `drm_ioctl`'s checks (flags `DRM_AUTH/DRM_MASTER/DRM_ROOT_ONLY`,
   `_IOC_SIZE` record size): the client's SETPARAM is refused (`-EACCES`) as
   Linux refuses a non-master.
3. **Interrupts without a line.** `NV03_PMC_INTR_EN_0` writes are forced to 0
   (the card never asserts INTA); every wait point (schedule, delays, wait
   queues, `jiffies` reads in busy waits, end of each request) reads
   `NV03_PMC_INTR_0` and calls the original `nouveau_irq_handler`. This runs
   the NV04 software methods (`nv04_graph.c` `NVOBJ_MTHD` handlers through
   `nv04_graph_isr`), the NV04/NV1x software context switches
   (`nv04/nv10_graph_context_switch`, which include the NV10/NV17
   FIFO-injected vertex-buffer restore), the PFIFO software methods
   (`nouveau_fifo_swmthd`: NvSw binds, the NV04 fence method 0x150) and the
   NV17 LMA methods. NV2x switch in hardware.
4. **Command buffers in VRAM** (lead decision): module parameter
   `nouveau_vram_pushbuf=1` (Linux `nouveau.vram_pushbuf=1`), so
   CHANNEL_ALLOC reports VRAM push buffers and the client's libdrm allocates
   them there; NV04 still fetches them over PCI (the v3.3 "NV04 cmdbuf
   hack"), so bus mastering is on while the port is loaded. TT objects use
   the v3.3 PCI GART (`nouveau_sgdma.c`, 64 MiB aperture).
5. **The owner's VRAM stays the owner's.** `nouveau_mem.c` alone is built
   with `-Dttm_bo_init_mm=ciuki_nv_ttm_bo_init_mm`: when TTM's VRAM manager
   exists (before Linux allocates anything), the port pins GEM objects over
   `[0, heap_first)` (the scanout, which the server names for PRESENT) and
   `[heap_end, fb_available)`, using TTM's best fit with one hole each time.
   Linux's own `vga_ram`, push buffers and fences and all client objects
   fall inside the exclusive heap. Linux's top 512 KiB of instance memory
   holds nv2d's 128 KiB tail; nv2d is stopped while nouveau runs (6).
6. **Hand-off to and from nv2d.** begin: nv2d's own stop path (idle,
   cursor hidden, inactive; the desktop draws in software meanwhile); end,
   after `nouveau_unload`: nv2d's setup and DM9 comparison again
   (`fbdev_accel_probe`), quarantine on failure.
7. **DRI2 server side.** A second DRM file plays the X server: it creates
   the front/back/depth GEM objects and flinks them (names 1, 2, 3 of
   `wire.h`), opens its own channel and, with the original GROBJ/NOTIFIER
   ioctls, the xf86-video-nouveau objects (NV01 null, context surfaces 2D
   0x42/0x62, ROP, pattern, image blit 0x5f/0x9f with FLIP_SET_READ on
   NV11+). SWAP (back → front) and PRESENT (front → leased scanout) are
   `NV04EXAPrepareCopy`/`NV04EXACopy` submitted through the original
   GEM_PUSHBUF with LOW relocations and the suffix protocol of libdrm 2.4.33.
   The DDX's MISC subchannel (1) is DRM 0.0.16's NvSw subchannel (the
   kernel's fences use it), so ROP and pattern use subchannel 5.
8. **One current context per process** (lead decision): unchanged from the
   stage-1 client glue; the kernel serves one client file per open.
9. **Admission.** The nv2d family descriptor names a DRM-only backend
   (`render3d_nouveau_backend`, no native features). It attaches only after
   this boot's hardware probe passed for the current generation; the probe
   runs inside the existing self-test check `display.3d_qualification` when
   nv2d drives an NV04-NV2x board (load, a DRI2 swap through the 2D engine,
   unload, nv2d set up and compared again; records `[3d] nouveau-mesa probe
   load|result`). Elsewhere the check is unchanged.
10. **H1 GL harness.** H1 (`tests/host/win32/gl/kernel_engine.c`) drives a
    family's native render3d encoder; NVIDIA has none and rule 3 excludes
    writing one, so the production path is proven with the WGL front end
    over the real driver instead (`test_mesa_nouveau_wgl_kernel.py`).
    Decision needed below.

### Every change to upstream code

None. All 91 Linux files match `SHA256SUMS` (checked by
`test_nouveau_port.py`). Glue-side items for upstream behaviour:

| Upstream behaviour | Where | Containment |
| --- | --- | --- |
| `nouveau_gem_pushbuf_reloc_apply` checks `bo_index > nr_buffers` (and `reloc_bo_index`): an index equal to `nr_buffers` reads one entry past the copied list | `nouveau_gem.c` | `device.c` refuses such relocations (`-EINVAL`) before the call; for a CONTROL_REF (fx-q3cpu round 5, `docs/validation/fx-q3cpu.md` 11.1) `port.c` makes the same check on the one copy `u_memcpya` takes from the caller and the call returns `-EINVAL` |
| `ttm_page_pool_fill_locked` counts the old pool list instead of the new pages when an allocation fails inside a fill, corrupting the pool count (ASan found the overflow) | `ttm_page_alloc.c` | contract in `nv_mesa.h`: the owner reserves DMA pages for the whole `ram_budget`, so TTM's own accounting stops first; `mesa_platform.c` reserves 8 MiB contiguous at begin |
| `nouveau_mem_vram_init` does not drop its TTM global references when it fails, so `nouveau_card_init`'s unwind leaves them (BUG in `drm_global_release`) | `nouveau_mem.c`/`nouveau_state.c` | `nv_mesa_create` refuses an impossible heap before the load; a VRAM size that disagrees with the owner's unloads normally |
| `dev_priv->apertures` is handed to fbcon (freed by `framebuffer_release`) | `nouveau_state.c` | fbcon is excluded; `device.c` frees it at unload |
| `kmalloc(0)` returns `ZERO_SIZE_PTR` (zero relocations) | mm/slab | `port.c` returns and ignores it as Linux |
| TTM asks for write-combined TT pages when it evicts a write-combined VRAM object | `ttm_bo.c` | the PCI GART is snooped on x86: the attribute request succeeds, pages stay cached |
| TTM swaps objects to their shmem file under memory pressure | `ttm_tt.c` | no swap: `shmem_read_mapping_page` fails, the object stays resident |
| GNU C defines `1 << 31` (`NV_RAMHT_CONTEXT_VALID`) | several | host UBSan `shift-base` is off for upstream units only |

### Platform boundary

- Port: `src/kernel/drivers/video/nv2d/mesa/` (`build.py`, `include/`,
  `port.c`, `port.h`, `excluded.c`, `device.c`, `nv_mesa.h`), linked by
  `scripts/build_kernel.py` as `nouveau_drm.o`.
- Owner: `nv2d/mesa_owner.c`/`.h` (DRM driver 10: OPEN/QUERY, CLOSE,
  CONTROL with the wire header checked by `nv_mesa_wire`, PRESENT and
  PRESENT_PLANE(front), POLL; TRANSFER refused), `nv2d/mesa_platform.c`
  (services, page reservation, bus mastering, hand-off, backend, probe),
  `nv2d/adapter.c` (`nv2d_mesa_view/stop/restart/heap`, descriptor).
- Self-test: `src/kernel/core/selftest_checks.c` `display.3d_qualification`.
- Kernel log: `[3d] nouveau-mesa begin|end|probe|declined`, Linux errors as
  `[3d] nouveau-mesa linux ...`.

### Host evidence (stage 2)

The kernel side runs on `tests/host/nouveau_gpu_model.h`, a test model of an
NV04-NV2x adapter (registers, PTIMER, PFB sizing, RAMIN, PFIFO pusher and
puller with RAMHT/RAMFC, ctxdma decoding of linear and PCI page-table
objects, PGRAPH interrupts with the trapped (class, method) pairs generated
from the vendored `NVOBJ_MTHD` lines, M2MF and 2D blit execution).

| Command | Result |
| --- | --- |
| `nice -n 19 python3 tests/host/test_nouveau_port.py --mesa` | hashes; i686 kernel object (41 units, exports only `nv_mesa_*`); per chipset NV04, NV05, NV10, NV11, NV15, NV17, NV18, NV20, NV25, NV28: original load and unload with nothing left allocated, scanout bytes untouched outside PRESENT, getparam, refusals, client channel and objects, M2MF copy checked byte for byte, NV04 trapped methods, NV04/NV1x context switches (19-44 per run), TTM evictions through the kernel's M2MF (31-51) with contents checked after the moves, SWAP and PRESENT checked pixel for pixel; then the complete Mesa nouveau_vieux end to end on every chipset in XRGB8888/Z24S8 and RGB565/Z16 plus XRGB8888/Z16 on NV04/NV10/NV20 (no GL error, no fallback, draws on the chip's 3D class, 5 swaps as 2D blits, read-back). ASan/UBSan/LSan |
| `nice -n 19 python3 tests/host/test_nouveau_port.py --ubsan --mesa` | the same, UBSan tier |
| `nice -n 19 python3 tests/host/test_mesa_nouveau_wgl_kernel.py` (and `--ubsan`) | production WGL front end → `drm.c` → DRM driver 10 → port on the NV11 model: 10 frames (20 blits, the scanout changed), read-back, share group, single-buffer front flush (one blit, no back copy), software provider without qualification |
| `nice -n 19 python3 -m unittest tests.host.test_nv2d` | 5 tests OK (descriptor now the unqualified DRM-only backend; software caps and refusals unchanged) |
| `nice -n 19 python3 -m unittest tests.host.test_selftest` | 13 tests OK |

### What remains

- **Hardware.** No NVIDIA board has run the probe: `[3d] nouveau-mesa probe
  result=0` on one NV04/NV05, one NV1x and one NV2x board (self-test boot),
  then GL programs with `begin/end` records and the desktop's 2D back
  afterwards. Until then no machine admits the driver.
- The excluded units (display, VBIOS, PM, AGP) per the plan.
- Share groups rendering on two threads at once (stage-1 limitation of the
  libdrm 0.6 containment).
- The 2D hand-off's interaction with fbdev while nv2d is stopped is code
  review only (no hardware).

### Lead decisions (recorded at the merge, 2026-11-20)

1. The WGL production test (`test_mesa_nouveau_wgl.py`, `test_mesa_nouveau_wgl_kernel.py`)
   counts as NVIDIA's GL harness; no H1 variant over DRM providers is built.
2. The inventory row status is **done (host)**; hardware proof stays pending
   until a board runs the probe.
3. The probe stays inside `display.3d_qualification`; no separate probe.
4. 8 MiB of pinned pages per open GL client is accepted for the 1998-2004
   baseline.

### Merge with the integration branch (beta-img53L)

The integration branch added Mach64 (DRM/Mesa driver id 8) and 3dfx (id 9) to
the same registries. Nouveau moved from id 8 to the next free id, **10**
(`CM_NOUVEAU_DRIVER_ID` in `sdk/mesa/drivers/nouveau/wire.h`,
`NV_MESA_DRIVER_ID` in `nv2d/mesa_owner.h`); one dispatch entry per family in
`sdk/mesa/drivers.c`, family recipes `r128, radeon, tdfx, mach64, nouveau`.

## Amendment: the DOS hand-off (fx-nv30 round 6, 2026-11-25)

Lead decision (directive fx-nv30, "Round 6"): the v3.3 port adopts the
owner-stop/restore contract of the other 3D owners instead of refusing a
mode change while a client is open. Design and evidence:
`docs/design/f7-family-nvidia-nv30.md` section 18.1-18.2. In short:

- `mesa_platform.c` `nv2d_mesa_owner_stop` is the lent engines' owner stop
  (`adapter.c` `nv2d_mesa_lend`). Under nv2d's stop (presenter held) it ends
  the generation's qualification, closes the open client as its CLOSE does
  (`nv_mesa_destroy`) under the service's DRM exclusion with no request at
  work, closes the render3d service and gives the engines back; nv2d's stop
  proves PFIFO/PGRAPH stopped. A request at work, a held exclusion or the
  probe keeps the refusal (`-EBUSY`); a lost port is not called again (bus
  mastering off, everything retained).
- Decision 6 above ("end, after `nouveau_unload`: nv2d's setup and DM9
  comparison again") still holds for a normal CLOSE; inside the owner stop
  the take-back is the mode set's 2D start.
- The VRAM heap claim (`nouveau-heap`) now lives from `begin` to the clean
  `end` instead of the whole boot: a later, larger mode's framebuffer never
  conflicts with it.
- Restore: a fresh probe in the new generation. Lead decision 3 above keeps
  the probe inside `display.3d_qualification`; whether the probe may also
  run once on the first OPEN of a new generation is a decision the fx-nv30
  round-6 report asks for.
- Host evidence: `tests/host/test_mesa_lock.py` (Nouveau: `handoff`,
  `handoff_refused`, `handoff_lost` and six mutants), `tests/host/test_nv2d.py`
  (adapter: lend with owner stops, per-load heap claim). Kernel log:
  `[3d] nouveau-mesa stop result=... lost=... service=...`, `stop refused=...`.
