# fx-mesanv: NVIDIA NV04-NV2x 3D port (Mesa nouveau_vieux + libdrm_nouveau + Linux nouveau DRM)

Directive: [fx-gap61](../directives/fx-gap61.md) group G5 (GPU families),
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

**State on 2026-11-20 (this lane): the client half is complete and proven on
the host; the kernel nouveau DRM port is not started.** The family therefore
keeps software 3D (f7-26) and its inventory row is unchanged.

## Per-row table (before / after this lane)

| Row | Before | After | Evidence |
| --- | --- | --- | --- |
| NVIDIA TNT-GeForce4 hardware 3D ([os-feature-inventory.md](../design/os-feature-inventory.md) F7 ledger) | missing: software-only (f7-26), port not started | **partial (not "done (host)")**: complete Mesa 7.11.2 nouveau_vieux + libdrm 2.4.33 libdrm_nouveau built into the shared Mesa library (native SDK and PE `opengl32.dll`), CiukiOS DRI2/libdrm personality, WGL front end; kernel nouveau DRM not ported, so no hardware admission | `test_mesa_nouveau.py`, `test_mesa_nouveau_wgl.py` (ASan/UBSan/LSan and `--ubsan`), `test_mesa_sdk.py`, PE recipe |

## Primary sources and version decisions

| Component | Version | Source and hash | Why this version |
| --- | --- | --- | --- |
| Mesa classic `nouveau_vieux` (NV04/NV10/NV20 drivers) | 7.11.2 | [MesaLib-7.11.2.tar.bz2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2), SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` (the archive already pinned) | The shared core is 7.11.2; `configure.ac:28` requires `LIBDRM_NOUVEAU_REQUIRED=0.6`. Later nouveau_vieux releases (Mesa 8.0+, from upstream commit `2e47d01c` "switch to libdrm_nouveau-2.0", 2012-04-14) need a newer Mesa core and the libdrm_nouveau 2.x API. All 63 files of `src/mesa/drivers/dri/nouveau` are vendored; the build takes `DRIVER_SOURCES` from its `Makefile`. |
| libdrm_nouveau | libdrm 2.4.33 (libdrm_nouveau 0.6 API) | [libdrm-2.4.33.tar.bz2](https://dri.freedesktop.org/libdrm/libdrm-2.4.33.tar.bz2), SHA-256 `2d7b9d94ada0e3a6ede6243509883df2ded01c2983e24322759a366283898fea`, released 2012-03-28 | The last release before the libdrm_nouveau 2.x rewrite (2.4.34). Its `nouveau/` differs from 2.4.27 (contemporary of Mesa 7.11.2, SHA-256 `ea6b04dd...`) only by one grobj-unbind fix. `third_party/libdrm-nouveau/` holds `nouveau/` (sources from `libdrm_nouveau_la_SOURCES`) and `include/drm/nouveau_drm.h`, unchanged (`SHA256SUMS`, `NOTICE.txt`, `UPSTREAM.json`). |
| Linux nouveau DRM (kernel ABI) | **v3.3** (pre-rewrite nouveau, DRM 0.0.16) | [linux-3.3.tar.xz](https://cdn.kernel.org/pub/linux/kernel/v3.x/linux-3.3.tar.xz), SHA-256 `355df2085626cdf0083c4bc0fe3017419034b6db5cce6f437ae8234a5e90b40c` (matches kernel.org `sha256sums.asc`), released 2012-03-18 | `nouveau_drv.h:37` `DRIVER_PATCHLEVEL 16`, the only 0.x patchlevel `nouveau_device_open_existing` accepts. Every record of libdrm 2.4.33 `nouveau_drm.h` is identical to Linux v3.3 `include/drm/nouveau_drm.h` (the diff is three unused GETPARAM numbers, `TILE_COMP` and the ioctl macros). v3.3 is the contemporary of libdrm 2.4.33 and precedes the 3.7 nvkm rewrite (the cached Linux 6.1 keeps ABI16 only as a compatibility layer). Not vendored yet: it is needed by the kernel stage (below). |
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
| `nice -n 19 python3 tests/host/test_mesa_nouveau_wgl.py` | exit 0: production WGL front end, `sdk/mesa/device.c`, `cm_nouveau_wire_control`, `drm.c` dispatch, a test DRM driver 8 over the stand-in: 10 GPU frames (DRI2 swap + present), BO read-back, `wglShareLists` peer on the same device, close; single-buffer front flush presents without a back copy; software provider without qualification; ASan/UBSan/LSan clean |
| `nice -n 19 python3 tests/host/test_mesa_nouveau_wgl.py --ubsan` | exit 0 |
| `nice -n 19 python3 tests/host/test_mesa_sdk.py --sdk <CiukiOS SDK>` | exit 0: final ELF32 link of the whole library with nouveau, zero undefined symbols, no duplicate strong externals; largest nouveau frame 712 bytes (`nouveau_context_init`), glue 196 bytes |
| `python3 -c "from scripts.win32 import opengl32; opengl32.build('build/codex/mesanv-pe')"` | exit 0: PE `opengl32.dll` with the nouveau and libdrm units; every Mesa CRT import in the Wine msvcrt allowlist; i686 instruction audit of every object |
| `test_mesa_r128.py`, `test_mesa_r128_wgl.py`, `test_mesa_radeon_wgl.py`, `test_mesa_wgl.py` | exit 0 (shared library and registry unchanged for the other families) |

## What remains for the family (kernel stage)

1. **The Linux v3.3 nouveau DRM, ported whole on the nv2d owner** (verifier
   on a register file and transport on the hardware, as the Radeon port):
   the units the NV04-NV2x 3D path executes are `nouveau_drv.c`,
   `nouveau_state.c` (engine tables, GETPARAM), `nouveau_channel.c`,
   `nouveau_object.c`, `nouveau_ramht.c`, `nouveau_notifier.c`,
   `nouveau_gem.c`, `nouveau_bo.c`, `nouveau_fence.c`, `nouveau_dma.c`,
   `nouveau_mem.c`, `nouveau_mm.c`, `nouveau_sgdma.c`, `nouveau_irq.c`,
   `nv04_fifo.c`, `nv10_fifo.c`, `nv04_graph.c`, `nv10_graph.c`,
   `nv20_graph.c`, `nv04_instmem.c`, `nv04_fb.c`, `nv10_fb.c`, `nv04_mc.c`,
   `nv04_timer.c` (about 15,200 lines with `nouveau_drv.h`) plus TTM
   (`drivers/gpu/drm/ttm`, about 7,500 lines), `drm_gem.c` and `drm_mm.c`.
   The NV04 PGRAPH interrupt handler emulates bind/operation methods in
   software (`nv04_graph.c` NVOBJ_MTHD; the stand-in counted 4 per NV04
   context) and NV10/NV17 need the FIFO-injected context restore
   (`nv10_graph.c:814-939`): both come with the port, not with the 2D owner.
2. **SWAP and PRESENT**: the back-to-front copy and the copy to the leased
   scanout with the existing X.Org `nv` 2D engine of the owner.
3. **H1 GL harness** (`tests/host/win32/gl/kernel_engine.c`) and the
   fx-area-selftest runtime check: both need the kernel backend.
4. Inventory row: unchanged until the whole family is done (host).

## Decisions needed

1. **Kernel source version**: Linux v3.3 (native DRM 0.0.16, pre-nvkm,
   contemporary of libdrm 2.4.33; recommended) or the cached Linux v6.1
   (nvkm with the ABI16 compatibility layer, several times larger).
2. **Scope of "complete Linux DRM module" for a KMS driver**: nouveau has no
   UMS mode. Its modesetting, VBIOS script interpreter (`nouveau_bios.c`,
   6,503 lines), connectors, i2c, backlight and power management would take
   the display from the VBE/nv2d owner. Recommended: port every unit of the
   3D path unchanged (list above) and leave the display/BIOS/PM units out,
   recorded as an exception the owner approves, as the Radeon port kept
   only the DRI1 paths.
3. **Pushbuffer placement**: GART (Linux default `nouveau_vram_pushbuf=0`,
   needs the PCI GART of `nouveau_sgdma.c` and bus mastering while a client
   is open) or VRAM (`nouveau_vram_pushbuf=1`, a Linux module option; no
   host DMA for commands). Recommended: VRAM first, GART with the sgdma port.
4. **Share groups across threads**: the libdrm 0.6 single pending entry per
   BO (above) is contained for one current context per process; concurrent
   rendering of one share group on two threads needs either serialising the
   group in the WGL front end or the libdrm_nouveau 2.x design (Mesa 8.0+).
