# Mesa Savage port validation

This implements [fx-mesasavage](../directives/fx-mesasavage.md). Original sources
are pinned by `third_party/mesa-7.11.2/UPSTREAM.json` and
`third_party/linux-savage-drm/SHA256SUMS`. The build report
`build/codex/fx-mesasavage-report.md` records exact commands and results.

## Primary sources and resulting decisions

Round 2 (`fx-mesafix`) decisions: force the new verifier's first scissor
emission because its software cache has no hardware provenance; retain the
original Linux clip emitter unchanged. Retirement reads the private guards only
after idle proof on the serialized display worker, without normal drawing
admission or raster qualification. Attachment aliases use 4096-byte rows for
16-bit storage and 8192 for 32-bit storage, as the existing owner and original
Mesa `savage_xmesa.c` aperture setup require. Restore the archive's fatal
submission, allocation and event error branches verbatim: Mesa's command and
vertex allocators assume a returning flush freed space. No kernel panic is
involved. Provider selection is fixed at the first WGL bind so fallback objects
and matrices cannot be discarded by a later lease. A single-buffer WGL swap
finishes/presents the front attachment without calling the driver's back copy,
consistent with [Microsoft SwapBuffers](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-swapbuffers).
The Mesa archive index and Microsoft documentation were read online again;
exact Linux kernel.org and stable-maintainer mirror fetches were unavailable
through the browsing proxy. Pinned local originals remain the byte authority.
DRM OPEN now uses the existing service counter's preincrement convention:
zero denotes a fresh service, its first allocated handle is one, and exhausted
counters are rejected. The real-owner regression exposed the previous
zero-counter rejection, which fixtures had hidden by seeding the counter.

- [Mesa 7.11.2 release](https://archive.mesa3d.org/older-versions/7.x/7.11.2/): keep the complete Savage directory and original classic/GLSL source lists, templates and builtin profiles. There are eight Savage C translation units; this release has no separate `savage_init.c`. Initialization is in `savage_xmesa.c`.
- [Mesa 8.0 removal record](https://docs.mesa3d.org/relnotes/8.0.html): confirms that the DRI1 Savage driver disappeared in 8.0.
- [Linux stable v6.1.100 state verifier](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_state.c?h=v6.1.100), [BCI engine](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_bci.c?h=v6.1.100), [UAPI](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/include/uapi/drm/savage_drm.h?h=v6.1.100): local supplied originals match every pinned hash. Internet fetches of the exact Linux files were blocked by the browsing proxy; no claim of online byte verification is made. The original register masks, texture-address checks, fake-DMA PIO allocator and event aging are retained. Linux lifecycle/AGP/DMA setup is excluded because the existing Ciuki owner remains authoritative.

The original Linux DRI trust model permits device-wide framebuffer targets.
Ciuki binds all render, depth and texture extents to an authenticated exclusive
heap. An additional preflight checks full texture footprints, finite vertices,
index bounds, clips and private target descriptors. Original verifier output
is staged transactionally: an invalid tail emits no valid prefix.

## Upstream Mesa modifications (every changed hunk)

Original bytes are available from the pinned archive. References below identify
every non-generated changed hunk in the vendored tree.

| File and new line | Platform reason |
| --- | --- |
| `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:20`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:56`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:62`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:78`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:85`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:95`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:97`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:112`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:189`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:196`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:198`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:237`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:252`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/generate_builtins.py:260` | Mechanical Python 3 text I/O, print, dictionary and subprocess conversion; generated IR/profiles still use the original compiler. |
| `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:4`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:58`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:63`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:65`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:68`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:72`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:74`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:76`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:80`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:82`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:85`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:87`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:92`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:94`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:98`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:100`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:102`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:106`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:108`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:110`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:119`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:123`, `third_party/mesa-7.11.2/src/glsl/builtins/tools/texture_builtins.py:549` | Mechanical Python 3 print conversion for reproducible original builtins. |
| `third_party/mesa-7.11.2/src/mesa/drivers/common/driverfuncs.c:66`, `third_party/mesa-7.11.2/src/mesa/drivers/common/driverfuncs.c:95` | Exact GLuint callback prototype around the original mesa_format chooser (UBSan function-type check). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/common/dri_util.c:44` | Use unsigned int instead of a nonstandard uint typedef absent from SDK headers. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_3d_reg.h:705` | Cast the alpha byte to unsigned before shifting into bit 31 (UBSan). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_xmesa.c:287`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_xmesa.c:368`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_xmesa.c:404`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_xmesa.c:614`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_xmesa.c:627`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_xmesa.c:640`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_xmesa.c:651`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_xmesa.c:663` | Exact texture-destruction callback prototype; deterministic five-plane RAM alias spacing replaces the fixed 16 MiB MMIO-aperture spacing. Original 80 MiB layout gives the same offsets. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagespan.c:234`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagespan.c:237`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagespan.c:245` | Synchronize copied attachment shadows only at actual swrast span start/finish; count software span entry. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagetex.c:279`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagetex.c:310`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagetex.c:434`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagetex.c:651`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagetex.c:1067`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagetex.c:1831` | Unsigned bit-31 dirty/alpha shifts, exact texture-format callback return type and a dirty-object upload notification after original texture tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagestate.c:1285` | fx-hlstep (2026-12-05): `savageEmitOldRegs` saves `regs.texAddr` where `oldRegs.texAddr` holds the forced-emit marker `0xffffffff` of `savageUpdateRegister_s4`/`_s3d`. The marker was saved as the state of a lost context when the command buffer filled during the register update, and the DRM refuses it (`savage_verify_texaddr`, reserved bits), which ends the program (`docs/validation/fx-hlstep.md`). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagetris.c:396` | fx-hldecal (owner decision 2026-12-06): `DEPTH_SCALE` is `1.0` instead of `imesa->depth_scale`. The constant polygon offset unit is one depth step (OpenGL 1.1 §3.5.5), and `t_dd_tritmp.h` multiplies `OffsetUnits` by `DEPTH_SCALE` after `_MRD` already scaled it (Mesa b755a2d9, 2007; 0c1e96e6 fixed only the slope term), so Half-Life's decals (`glPolygonOffset(1, ±4)`) landed at +0.000 steps from their wall and flickered. Same value as radeon, r200 and tdfx (`docs/validation/fx-hldecal.md`). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagetex.c:2074` | fx-gtamenu2 (2026-12-21): `savageDeleteTexture` frees the per-level dirty-tile vectors of an object that is not resident (swapped out or never uploaded). Upstream `driDestroyTextureObject` (`common/texmem.c:327-341`) calls the heap destroy hook `savageDestroyTexObj`, which owns those frees, only when the object holds a `memBlock`, so every deleted non-resident texture leaked them; LeakSanitizer found 612 bytes in 9 objects in the managed-texture dictionary fixture (`tests/host/win32/d3d9/rwconv.c`). Savage was removed in Mesa 8.0, so there is no later upstream fix. |
| `third_party/mesa-7.11.2/src/mesa/main/colormac.h:175`, `third_party/mesa-7.11.2/src/mesa/main/colormac.h:178` | Unsigned alpha shifts in packed colors (UBSan). |
| `third_party/mesa-7.11.2/src/mesa/main/compiler.h:63` | Clang/MSVC target uses the CRT fixed-width typedefs rather than conflicting handwritten ones. |
| `third_party/mesa-7.11.2/src/mapi/glapi/glapi_getproc.c:63` | fx-q3mesa2: `get_static_proc` accepts the unmangled `gl` names that Mesa's own remap table (`main/remap.c`, `remap_helper.h`) passes. The static build defines `USE_MGL_NAMESPACE` with `IN_DRI_DRIVER`; upstream compared `n + 1` only, so all 521 remap entries failed (`Mesa warning: failed to remap index 0..520`) and every non-ABI entry point (`glLockArraysEXT`, `glUnlockArraysEXT`, point parameters, compressed textures, buffer objects, `glBlendFuncSeparate`, ...) was a silent no-op although its extension was advertised. |
| `third_party/mesa-7.11.2/src/mesa/main/querymatrix.c:39`, `third_party/mesa-7.11.2/src/mesa/main/querymatrix.c:73` | Use Ciuki/newlib fpclassify and avoid the legacy MSVC-only classification branch under Clang. |
| `third_party/mesa-7.11.2/src/mesa/vbo/vbo_exec_draw.c:248` | Unsigned bit-31 vertex-attribute mask (UBSan). |

### Build configuration: Mesa's thread support in the PE profile (fx-glfast, 2026-12-06)

No hunk of the vendored tree changes. The PE (opengl32.dll) profile now builds Mesa 7.11.2 with its
own thread support, as the native and host profiles always did (`docs/validation/fx-glfast.md`
section 5):

| Item | Change |
| --- | --- |
| `sdk/mesa/build.py` `compile_flags(pe=True)` | adds `-DPTHREADS`: `src/mapi/mapi/u_thread.h` PTHREADS, `u_current.c` thread-specific current context and dispatch (single-thread fast path kept), `src/mapi/glapi/glapi_x86.S` PTHREADS stubs, `glapi_priv.h` `DISPATCH_FUNCTION_SIZE` 32. `-U_WIN32`/`-UWIN32` stay: upstream's WIN32 thread variant is not selected |
| `sdk/mesa/compat-pe/threads/pthread.h` (new, platform glue) | the `<pthread.h>` upstream includes under PTHREADS: thread id and thread-specific data from the TEB (`fs:0x24`; `glReserved1` slots at `fs:0xb68`), 4-byte bookkeeping mutexes (the WGL front end admits one thread at a time, as before), `pthread_once` as a flag |
| `sdk/mesa/pe_threads.c` (platform glue, compiled by `sdk/mesa/build.py` for the classic PE profile only; `pe_runtime.c`, which the historical Mesa 6.5.3 modules also compile, is unchanged) | `pthread_key_create`, `pthread_getspecific`, `pthread_setspecific`; `x86_get_dispatch`, the COFF name of the `_x86_get_dispatch` that `glapi_x86.S` lines 70 and 83 call without `GLNAME` (defined with `GLNAME` at line 134: the same symbol on ELF only), with upstream's body |

## Linux and declaration-header modifications

| File and new line | Platform reason |
| --- | --- |
| `third_party/linux-savage-drm/savage_bci.c:26`, `third_party/linux-savage-drm/savage_bci.c:37`, `third_party/linux-savage-drm/savage_bci.c:47`, `third_party/linux-savage-drm/savage_bci.c:49`, `third_party/linux-savage-drm/savage_bci.c:221`, `third_party/linux-savage-drm/savage_bci.c:336`, `third_party/linux-savage-drm/savage_bci.c:437`, `third_party/linux-savage-drm/savage_bci.c:521`, `third_party/linux-savage-drm/savage_bci.c:560`, `third_party/linux-savage-drm/savage_bci.c:942`, `third_party/linux-savage-drm/savage_bci.c:994`, `third_party/linux-savage-drm/savage_bci.c:1099` | Exclude Linux lifecycle, AGP and real-DMA paths; retain original event and fake-DMA PIO algorithms. Existing qualified Ciuki owner submits the staged output. |
| `third_party/linux-savage-drm/savage_drv.h:29`, `third_party/linux-savage-drm/savage_drv.h:31`, `third_party/linux-savage-drm/savage_drv.h:33`, `third_party/linux-savage-drm/savage_drv.h:39`, `third_party/linux-savage-drm/savage_drv.h:141`, `third_party/linux-savage-drm/savage_drv.h:501`, `third_party/linux-savage-drm/savage_drv.h:506`, `third_party/linux-savage-drm/savage_drv.h:515`, `third_party/linux-savage-drm/savage_drv.h:528` | Private compatibility types, port pointer, staged BCI output and logical completed-event read; normal Linux branch retained. |
| `third_party/linux-savage-drm/savage_drm.h:29`, `third_party/linux-savage-drm/savage_drm.h:31` | The private kernel-port types replace drm.h; original userspace UAPI layout is unchanged. |
| `third_party/linux-savage-drm/savage_state.c:26`, `third_party/linux-savage-drm/savage_state.c:34`, `third_party/linux-savage-drm/savage_state.c:888`, `third_party/linux-savage-drm/savage_state.c:897`, `third_party/linux-savage-drm/savage_state.c:903` | Private offscreen swap explicitly specifies both front destination and back source bitmap descriptors; no implicit global/visible destination. fx-q3swap (2026-11-14, T23 86da3c02 black screen): the first form, `SRC_PBD_COLOR_NEW|DEST_PBD_NEW` (0x4bcc0cc0), loaded the single PBD twice, so the front buffer never received a frame; the swap is now the X.Org EXA copy (xf86-video-savage 2.3.9 `savage_exa.c` SavagePrepareCopy/SavageCopy): `SET_REGISTERS(0xE2,4)` front offset/descriptor (PBD destination), back offset/descriptor (SBD source), then `RECT|DEST_PBD|SRC_SBD_COLOR` ROP 0xCC (0x4bcc0900), sent as one 9-word packet (`savage2d.c` `mesa_packet_size`). |
| `third_party/linux-savage-drm/savage_state.c:242`, `third_party/linux-savage-drm/savage_state.c:509`, `third_party/linux-savage-drm/savage_state.c:769` | fx-q3cpu round 4 (2026-11-21): three `#ifdef CIUKI_DRM_PORT` calls into the port's own checks, each after upstream's checks of the command and before its words are emitted: `ciuki_savage_state` after `savage_verify_state_s4` in `savage_dispatch_state` (palette address inside the client's texture heap, the register mirror), `ciuki_savage_draw` after the vertex-range check of `savage_dispatch_vb_prim` and after the stride check of `savage_dispatch_vb_idx` (destination/depth/texture footprints inside the client's heap, indices strictly below the vertex count, finite vertices inside the 4096 range). They replace the separate preflight pass that duplicated upstream's walk; `src/kernel/drivers/video/s3savage/mesa_drm.c` defines them, and redefines `DMA_FLUSH` after including `savage_bci.c` (glue, no upstream line) so that the ioctl's last flush is fenced and `savage_dma_alloc`'s continues the stream (`docs/validation/fx-q3cpu.md` section 10). |
| `third_party/linux-savage-drm/savage_state.c:1002`, `third_party/linux-savage-drm/savage_state.c:1136`, `third_party/linux-savage-drm/savage_state.c:1182` | fx-hlstep (2026-12-05), diagnostic only: `ciuki_savage_command` notes the command header being dispatched for the refusal record (`mesa_drm.h mesa_drm_refusal`); no check and no emitted word changes (`third_party/linux-savage-drm/PATCHES.md` item 7). |
| `third_party/libdrm-headers/drm.h:39` | Private Ciuki target fixed-width typedefs and ioctl encodings; Linux host tests use the original Linux typedefs. No libdrm runtime or Linux mmap/authentication is linked. |

`src/glsl/builtin_function.cpp` is generated from the original GLSL compiler,
builtin IR and profiles by `sdk/mesa/generate_builtins.py`; it is not a hand
implementation or a stub. Wine headers are unmodified and hashed in their
manifest. Per-file notices and license texts are retained and included in
the normal image license inventory.

`savageioctl.c` is restored byte-for-byte to the pinned Mesa archive, including
all fatal submission/allocation/event branches. A fresh archive comparison
confirms that every remaining changed Mesa file/hunk appears in the inventory
above. No Linux vendor file changed during Round 2.

## Deviations from upstream driver behaviour

Changes of behaviour that are not changes to an upstream file: the upstream sources are compiled as listed above,
and the platform glue programs the hardware differently from upstream in the points below. Each needs the owner's
permission (driver rule 3).

| Deviation | Upstream | CiukiOS | Permission and record |
| --- | --- | --- | --- |
| **Write-combining mapping of the BCI command window** (fx-bciwc) | Linux v6.1.100 `savage_bci.c` `savage_driver_firstopen` maps the MMIO range, BCI window included, `_DRM_REGISTERS` (uncached; 641-643) and keeps write-combining MTRRs off it ("Don't make MMIO write-cobining!", 600-601); xf86-video-savage 2.3.9 maps it `VIDMEM_MMIO` (`savage_driver.c` 3039-3052). `savage_fake_dma_flush` writes one uncached word at a time (549-551) | On a machine that passes a word-order qualification inside the 3D probe, the faked-DMA feed writes the whole CPU write-combining buffer lines of each burst through a second, write-combining mapping of the first 64 KiB of the window (PAT, or a WC MTRR over exactly that range: the only method on the Intel PAT-erratum CPUs, family 6 model < 15, as Linux v6.1 `intel.c`), one line at a time, each followed by Linux's `wmb()` fence with interrupts off; the rest of a burst, the 2D words and every register keep the uncached mapping. Same words, same order, same offsets. Uncached as upstream when the qualification fails, hangs or was left unfinished by an earlier boot, when the machine has no such mapping, for the rest of a boot and the next boots after a runtime hang or engine fault on that path (round 2), and with the boot option `bciwc=0` | Owner decision 2026-12-06 11:25 (directive `fx-bciwc`). Sources, ordering argument, tests and open risks: `docs/validation/fx-bciwc.md`. Code: `src/kernel/drivers/video/s3savage/bci_wc.h`, `owner.c` `hw_write_bci_wc` / `savage2d_bciwc_qualify`, `savage3d_owner.c` `bciwc_step`, `src/kernel/core/vmm.c` `vmm_alias_device_wc` |

## Platform boundary

- `sdk/mesa/build.py` selects the original classic/GLSL lists and all eight
  Savage C units. Native SDK, host and PE use the same static core. The PE
  build uses the existing Wine CRT declarations, private constructor/exit
  callbacks and C99 adapters for exports absent from msvcrt. The import list
  is checked against pinned Wine 10.0 declarations. TinyGL CRT symbols use
  a separate namespace, avoiding mixed-allocator frees.
- [Intel opcode specification update, erratum 010](https://www.intel.com/content/dam/www/public/us/en/documents/specification-updates/8th-gen-core-family-spec-update.pdf) documents the BSF/TZCNT prefix alias. Clang spells some baseline i686 bit scans as `rep bsfl`. The PE
  recipe removes only these redundant prefixes from compiler assembly. An
  actual BMI mnemonic still fails the unchanged instruction allowlist.
  PE jump tables are disabled so their embedded absolute-address data cannot
  be mistaken for code by the final DLL instruction audit. Both object and
  final DLL audits remain mandatory; SIMD remains in the existing dispatched
  worker only.
- The shared `dri_platform.c` owns libdrm symbols and fake-fd registration once; families supply command, mapping metadata and version callbacks.
  The static loader substitutes RAM shadows for the five linear aperture
  aliases. Original tiling and texture heap/LRU work stay in Savage. Only
  dirty texture objects upload. Actual software span access performs bounded
  attachment synchronization; normal Q3 draws and swaps do no attachment
  readback. Driver submission/event/allocation failures terminate the client
  as upstream requires; failed flushes never return to the buffer allocators.
- `src/kernel/drivers/video/drm/` owns exclusive heap reservation and
  process/lease/token/generation/handle checks. Native `/dev/dri/card0` and
  Win32 `W32_RENDER3D` share the copied wire dispatcher on the display worker.
  Native byte I/O is rejected. No mapping or DMA authority is exported.
- The Savage module adds full-footprint texture checks (including upstream
  dMax), finite/coordinate/index bounds and transactional output staging
  around the complete original Linux verifier. Staging is charged to the
  existing renderer memory ledger. Private targets have full-page guards.
- The existing Savage owner handles PIO FIFO windows, idle/event fences,
  clock/power sequencing, shared-state restoration, hang recovery and
  quarantine. Qualification is required for the requested color/depth mode.
  Only authenticated PRESENT reaches the visible framebuffer.
- The WGL bridge forwards exact cdecl Mesa prototypes behind the existing
  stdcall exports (TinyGL has a signed internal GLenum, Mesa uses unsigned).
  It retains the old provider when Mesa cannot be admitted initially. Mesa
  contexts share one device and the original shared GL/DRI texture state.
  Unbinding flushes and clears the Mesa current context. Front-buffer flush
  and single-buffer defaults follow Mesa; double-buffer swap uses its blit.
  Provider selection is permanent after the first bind, including failure to
  acquire a lease. Single-buffer swap never copies the unused back attachment.

## Validation boundary and integration limits

The host fixtures prove command/state coverage and rejection, ownership and
accounting; their FIFO/DRM mocks do not prove raster precision or T23 timing.
The lead must run the canonical build and hardware/acceptance evidence. No
QEMU, image build or systemd scope is run by the implementer.

A Mesa context is bound to one lease generation, geometry and color/depth
format. A changed lease or geometry fails binding/presentation explicitly;
it does not silently rebuild the GL context and lose application state.
The existing provider still handles windows that have no delegated display
lease. AGP, real vertex DMA, PCI ownership and chip nomination remain outside
this port's admission. See [reuse boundaries](../design/mesa-drm-port.md).

## Device gamma capability

[Microsoft GetDeviceGammaRamp](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getdevicegammaramp)
defines success for drivers with downloadable hardware ramps.
[Quake III's original gamma probe](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_gamma.c)
uses that result to select its gamma path. The existing GDI software presenter
can apply a lease ramp during its CPU copy. The direct Mesa GPU path cannot
apply that ramp without a new qualified DAC path or a full-frame CPU readback.
It therefore unregisters software gamma and uses the private GDI blocker seam
while active. Get/SetDeviceGammaRamp return FALSE for that route, including
when another software presenter is registered. This avoids accepting a ramp
that would be ignored and preserves normal application capability fallback.
No DAC/scanout programming or per-frame CPU readback is introduced. The old
provider retains its existing gamma capability after Mesa closes.

The shared DRI configuration personality parses each driver's compiled XML
option defaults, independent of chip-specific option names. Savage's adapter
then explicitly forces PIO and the local heap. This keeps libdrm exports,
fake-fd allocation and schema-default handling shared when another DRI family
is added; its adapter does not duplicate those global symbols.

## Final host evidence

The SDK link comprises 298 translation units and has no undefined or duplicate
strong external symbols against the installed SDK archives. The eleven kernel
port objects also have no duplicate external definitions. Real Mesa Q3-state
replay passes twelve hostile-request rejections and 65,540 event completions
across the original 16-bit wrap. The production WGL fixture records ten GPU
frames, zero software spans/fallback draws, and 1,050,624 initial texture-upload
bytes with no upload on the following nine unchanged frames. The native device
node fixture passes with zero remaining descriptors, pins, pages or fixture
allocations. Eight focused render3d regressions and all existing Savage-family
cases pass. The ABI oracle passes 4,239 layout checks; API documentation is
regenerated.

Default ASan runs reach the focused functional assertions, then fail at
LeakSanitizer teardown because the sandbox prohibits ptrace. Leak detection
was not disabled; completed leak checks remain necessary outside this sandbox.
An earlier full-filesystem fixture attempt also finds an unchanged host
alignment defect in `src/kernel/proc/clock.c:151`. The focused device-node test
does not claim coverage of that unrelated matrix.

Target stack-usage records cover 6,558 functions with no dynamic-frame records.
The largest single frame is 327,980 bytes in `_swrast_CopyPixels`; this census
does not establish whole-call-chain stack high-water. No memory/stack limit was
changed. The report records exact commands, remaining broad regressions, DLL
hashes and the lead's canonical-image/acceptance/T23 validation requirements.

## Lead integration notes (2026-11-14)

- Per-chip Mesa glue moved to `sdk/mesa/drivers/savage/` (`savage.c`, `savage_wire.c`);
  `sdk/mesa/` stays chip-independent and is on the include path; the DM12 driver-name policy
  lists `sdk/mesa/drivers/` as per-chip code.
- Upstream Mesa 7.11.2 leak, fixed in the glue without changing upstream files:
  `savageCreateContext` fills `imesa->optionCache` with `driParseConfigFiles`, but
  `savageDestroyContext` (savage_xmesa.c) never calls `driDestroyOptionCache`; LeakSanitizer
  reported 40 bytes per context outside the implementer's sandbox. `savage_loader_destroy`
  now releases that cache before `DestroyContext`.

## fx-q3mesa2 (2026-11-14): Quake III on the trial hardware, image 943cc342

Hardware report: frames visible after fx-q3swap; menu 15-20 fps, in-game very
slow, full-screen backgrounds (level-shot of the loading screen, menu
background) not drawn. Sources read: Mesa 7.11.2 `savageioctl.c`
(`savageFlushCmdBufLocked`, `savageSwapBuffers`, `FLUSH_BATCH`), `savagetex.c`
(`savageUploadTexImages` 1040-1050, `savageTimestampTextures` 1733-1748),
`savage_xmesa.c` (`savageGetLock` 824-890, fast-path version check 498),
`savagestate.c` (`savageDDScissor`), Linux v6.1 `savage_state.c`
(`savage_emit_clip_rect_s4`, `savage_dispatch_state`), Quake III 1.32
`tr_backend.c`/`tr_shade.c`/`tr_image.c`/`tr_sky.c` for the call sequences of
the host scenes.

Findings (host reproduction through the production WGL front end,
`tests/host/mesa_wgl_test.c` `q3_2d` and `q3_world`):

| Finding | Evidence | Change |
| --- | --- | --- |
| One command buffer **and** one event per texture change | With Savage DRM 2.4 reported, `savageTimestampTextures` runs `FLUSH_BATCH` + `savageEmitEvent` whenever the bound texture changes: 78 Quake 2D draws produced 81 kernel submissions; each submission is a save/power-on/fenced stream/restore transaction of the PIO owner. | The loader reports Savage DRM 2.2.0 (`sdk/mesa/drivers/savage/savage.c`): Mesa's own pre-2.3 path, no texture-heap event aging, uploads flush and wait idle (`savagetex.c:1045-1049`), ELTS and the fast path stay. Same scene: 13 submissions for three frames; in-game scene 4 per steady frame. |
| Register deltas across submissions | Mesa emits only changed registers; the kernel hands the engine back to 2D after every submission (shared registers restored, MM48C24 back to the firmware value) and presents with a 2D blit. The qualified render3d path always wrote the whole S4 block per job. `ctxOwner=0` in the loader was meant to force a re-emission but was never read: the lock was never contended, so `savageGetLock` never ran. | The loader leaves the lock word not owned after each command; unchanged `LOCK_HARDWARE` takes `savageGetLock`, sets `lostContext` and the next command buffer starts with the complete register block (`9617001e` + `96030037`), as on Linux after another DRM client. `mesa_drm.c` invalidates the Linux DRAWCTRL0/1 cache per command buffer so the scissor pair is written again too. The mock counts draws that rely on an earlier submission's registers (`delta_draws`): zero. |
| Remap table dead in the mangled static build | see the `glapi_getproc.c` row above | upstream one-line change |
| 10240 uncached VRAM reads per presentation | `mesa_present` checked all eight guard pages completely before every frame, `scanout` two more | per frame the sampled check of `guards_sample` (16 words per page); complete pages at open and close |

The undrawn full-screen elements were not reproduced on the host: with the
image's code every Quake 2D draw (level-shot RGB 256/512, detail, font, HUD)
reaches the mock with a populated texture and the expected state. What the
host shows is that those draws reached the chip as register deltas after a
3D power cycle, which no qualified sequence on this chip ever did; the
complete-state change removes that difference. The kernel records below
decide it on the next hardware run.

Fallback census, upstream `SAVAGE_FALLBACK_*` bits and Quake III:

| Bit | Upstream trigger | Quake III |
| --- | --- | --- |
| 0x001 TEXTURE | 3D/cube texture or texture border on a unit; Savage3D only: `GL_BLEND` env, different S/T wrap | never: 2D textures without border; SuperSavage uses the `_s4` paths |
| 0x002 DRAW_BUFFER | `GL_FRONT_AND_BACK`, `GL_NONE`, more than one colour buffer | `GL_BACK` (default `r_drawBuffer`) |
| 0x004 READ_BUFFER | unused by 7.11.2 | - |
| 0x008 COLORMASK | some but not all channels masked | all or none |
| 0x010 SPECULAR | unused by 7.11.2 | - |
| 0x020 LOGICOP | colour logic op other than COPY | not used |
| 0x040 STENCIL | stencil enabled without hardware stencil (16-bit depth) | D24S8 visual: hardware stencil; stencil test off unless `cg_shadows 2` |
| 0x080 RENDERMODE | `GL_SELECT`/`GL_FEEDBACK` | not used |
| 0x100 BLEND_EQ | blend equation other than ADD | not used |
| 0x200 NORAST | driconf `no_rast` | default false |
| 0x400 PROJ_TEXTURE | 4-component texture coordinates on unit 1, or on unit 0 with unit 1 enabled | 2-component arrays only |

No driver option has to change for Quake III: defaults (`texture_depth`
follows the 32-bit screen, `float_depth` false, `enable_fastpath` true) plus
the loader's existing `enable_vdma=0`, `texture_heaps=1`. Maximum texture
size is 512 (`GL_MAX_TEXTURE_SIZE`); Quake resamples larger images itself.
The host gate (`q3_world`) asserts, for sky (depth range 1..1, strips),
multitexture lightmaps with MODULATE/ADD/DECAL/REPLACE, eleven blend pairs,
three alpha tests, depth EQUAL passes, polygon offset marks, fog and dlight
passes, RGB5/RGBA4 textures, portal clip plane, weapon depth range, HUD and
console: fallback mask 0, zero software spans, zero rejected submissions,
at most 8 submissions per steady frame.

Host build: `sdk/mesa/build.py` adds `-fno-sanitize=shift,pointer-overflow`
to the sanitized tier only; unchanged upstream `vbo_exec_array.c:462`
(`1 << 31`) and `t_draw.c:361` (`ADD_POINTERS` on a null buffer base) are
reached by every `glDrawElements` with client arrays, a path the earlier
fixtures (immediate mode only) never entered.

Kernel log records added (all rate-limited): `[3d] mesa open ...`;
`[3d] mesa frame=N front= back= screen= submissions= words= draws= rejected=
control_errors= error=` on frames 1, 2, 60, every 600th and on a failed
presentation; `[3d] mesa control_error count= command= flags= bytes= error=`
for the first refused control and every 1024th; `[3d] mesa close frames=
submissions= words= draws= rejected= ... scanouts=`. opengl32 writes
`[gl] mesa frame= submissions= draws= software_spans= command_bytes=
vertex_bytes= upload_bytes= fallback=` for frames 1, 60 and every 600th
without `CIUKI_GL_CENSUS` (figures of that one frame).
- Shared archive folders (2026-11-14): the family tests share
  `build/host/mesa-savage-sanitize` and other per-family folders. `sdk/mesa/build.py`
  takes an exclusive `flock` on `<folder>/.build.lock` for the whole build, reuses an
  object only when its full command signature and dependency times match (so an
  object built with other sanitizer or target flags is recompiled), and renames a
  freshly written archive into place, so a concurrent link never reads a partial
  `libmesa-savage.a`.

## Proposed upstream modifications awaiting the owner (fx-q3dm17, 2026-12-07)

Not applied. Each one needs the owner's approval before any upstream line changes.

| File and line | Proposed change | Reason |
| --- | --- | --- |
| `third_party/linux-savage-drm/savage_state.c:818-821` (`savage_dispatch_vb_idx`, unreordered case) | Copy each run of consecutive indices with one `DMA_COPY` when `vb_stride == vtx_size`, as `savage_dispatch_vb_prim` already does for a whole range (`savage_state.c:549`). The emitted words are the same. | On boot 147 q3dm17 the verifier copies about 17k vertices a frame one `memcpy` each (`DMA_COPY`, `savage_drv.h:556`). The gain depends on Quake III's index run lengths; a trace should come first (`docs/validation/fx-q3dm17.md` P1). |
