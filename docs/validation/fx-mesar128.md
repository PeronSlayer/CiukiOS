# Mesa r128 port validation

## Primary sources and decisions

The source authority is the pinned [Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
(SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`),
and the supplied [Linux stable v6.1.100 r128/ATI GART files](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/r128?h=v6.1.100).
Original hashes and notices are retained. All 28 r128 Mesa files and the eight
requested Linux files are present; the 64-bit compat unit is excluded.
The ATI/XFree86 register header in Mesa's `server/r128_reg.h` is the register
source; the [X.Org archive index](https://www.x.org/releases/individual/driver/)
was consulted. The shared contract is [mesa-drm-port.md](../design/mesa-drm-port.md).

ATI's [RAGE 128 Software Development Manual](https://edbatalha.info/compaq-n610c/sdk-g04000_rage_128_software_development_guide_aug99_1403388320.pdf),
sections 2.6.6 and 6.6.2, supplies the GART-table alignment, PCI-forcing fields,
mode-8 FIFO partition, and AGP-relative vertex addresses. Consequently ring
addresses include Linux's `R128_AGP_OFFSET`, while vertex/indirect addresses
are private offsets in the pinned GART allocation. GART disable sets bit 0.
The [Linux SG-buffer allocator](https://linux.googlesource.com/linux/kernel/git/tj/cgroup/+/refs/heads/review-cgroup-btrfs-metadata/drivers/gpu/drm/drm_bufs.c)
corroborates the AGP-relative SG offsets. Only supplied originals are byte
verified: exact stable/X.Org source fetches failed through the browser proxy;
the archive indexes, ATI manual and indexed upstream source excerpts were readable.
No private Resource Kit text or manual copy is redistributed.

## Phase 2 transport

The lead decision at the end of [fx-mesar128](../directives/fx-mesar128.md)
supersedes phase 1's PCI-GART exclusion. `mesa_cce.c` compiles the original
`ati_pcigart.c` and `r128_cce.c` init/start/idle/stop/reset algorithms, with
private kernel allocation/map/MMIO helpers. All external transport symbols
are namespaced separately from the transactional verifier and Savage.
Linux fd allocation, AGP allocation, vblank/IRQ extensions and raw user DMA
ioctls are not exposed. Original Linux registration/IRQ sources remain vendored.

The existing display owner supplies the sole PCI identity and MMIO access.
Its private extension claims only unused VRAM after scanout and before the
cursor, with registry conflict checks. It loads the exact packaged firmware,
uses a 256 KiB ring, a 4 KiB prefetch/read-pointer page, a 16 KiB copied vertex
buffer, and the original 32 KiB GART table. Table and data allocations use
contiguous physical runs, checked supervisor mappings, `MM_DMA` ownership and
live pin tokens. A conservative 1 MiB resident charge covers transport, verifier and client
staging; compile-time size bounds verify the two major allocations. No RAM
ceiling changes. No user value is converted to a physical address. Unused GART
entries remain zero. Coherent x86 stores are ordered before MMIO publication.

Mode 8 admits both memory vertex walking and indirect buffers. The early-chip
32-dword ring-end mirror is maintained in the reserved page. PCI forcing and
aperture routing are installed while mastering is disabled, then restored after
bounded completion and stop. True byte MMIO preserves the upstream PLL access
width. CCE returns to NONPM4 after each completed submission; 2D shared registers
are restored before the worker returns. Ring head plus PM4/GUI/cache idle prove
completion before staging reuse. Authoritative dispatch counters follow that
synchronous fence. The existing 2D sync/CPU-fallback path also checks the CCE
fence before declaring framebuffer memory safe.

Idle/write/guard failures close admission and retain live DMA/heap resources.
A later successful drain permits retirement; no pending DMA is reset and then
freed on an assumed proof. Mode stop refuses a live DRM client or retained
transport. Pin tokens and mappings are released only after completion, stop,
master-disable and guard proof. The existing owner's quarantine policy remains.

## Mesa and attachment boundary

The private family ID is 2. The shared recipe compiles all eleven original
r128 C units plus two adapter units, alongside the common core and Savage
(311 units total). Shared production files receive recipe/registration/payload
hooks only. The public ABI and SDK headers are unchanged.

Copied SAREA/vertex controls pass complete preflight before the original Linux
emitter runs into staging RAM. Color/depth/texture targets, full mip/blit
footprints, clips, vertex formats, finite positions and indices are bounded.
Every submission re-emits complete state; invalid tails publish no prefix.
Page flips, arbitrary indirect commands, AGP/palette textures and Linux DMA
ioctls remain rejected. Only authenticated PRESENT can target visible scanout.

The kernel's packed attachment transfers reuse the original tiled-depth span
emitters and a guarded private linear scratch row. CPU code never invents an
ATI tile-address formula. The original Mesa depth/stencil/color templates use
the shared device's copied linear aliases. Flush and idle precede download;
finish uploads the modified aliases. D16 and D24S8 preserve native value widths
and stencil bytes. Visual availability flags are initialized so hardware depth
and stencil clears are actually selected. Required Quake III states still take
zero software spans; real DrawPixels/ReadPixels fallbacks are tested separately.

The additional Savage-family fixture now provides its missing mode-set stub,
matching its existing out-of-scope mode-provider stubs. No Savage runtime code
was changed. The Savage Mesa adapter also omits `haveDepthBuffer`/
`haveStencilBuffer` in its visual initializer; lead review should audit that
separate existing issue. Its mandated regression suites remain part of the report.

## Upstream modifications

Each row identifies the start of one changed upstream-source hunk (zero context),
relative to the exact originals in the import manifests/archive. License notices
and original hashes are preserved. No state-by-state GL compiler was added.

| File and new line | Platform reason |
| --- | --- |
| `third_party/mesa-7.11.2/src/mesa/main/image.c:1185` | Integer address calculation supports the original PBO-relative offsets without null-pointer arithmetic. |
| `third_party/mesa-7.11.2/src/mesa/main/image.c:1188` | Integer address calculation supports the original PBO-relative offsets without null-pointer arithmetic. |
| `third_party/mesa-7.11.2/src/mesa/main/image.c:1219` | Integer address calculation supports the original PBO-relative offsets without null-pointer arithmetic. |
| `third_party/mesa-7.11.2/src/mesa/main/image.c:1223` | Integer address calculation supports the original PBO-relative offsets without null-pointer arithmetic. |
| `third_party/mesa-7.11.2/src/mesa/main/pbo.c:81` | Represent PBO/client size sentinels by integer-to-pointer conversion rather than null-pointer arithmetic. |
| `third_party/mesa-7.11.2/src/mesa/main/pbo.c:84` | Represent PBO/client size sentinels by integer-to-pointer conversion rather than null-pointer arithmetic. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/common/spantmp2.h:271` | Unsigned high pixel byte shifts for UBSan in real software color spans. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/common/spantmp2.h:384` | Unsigned high pixel byte shifts for UBSan in real software color spans. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_context.c:101` | Exact texture-destructor callback type for UBSan; the upstream destructor is unchanged. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_context.c:178` | Exact texture-destructor callback type for UBSan; the upstream destructor is unchanged. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_screen.c:307` | D16 storage uses two bytes independently of the color-buffer format. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:44` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:49` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:58` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:89` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:94` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:105` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:110` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:113` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:437` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:446` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:456` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_span.c:480` | Map the original span templates to copied linear attachment aliases, synchronize after flush/idle, count spans and match D16 value type. Kernel depth copies retain ATI tiling. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_state.c:424` | Unsigned stencil-byte packing for UBSan; original bit patterns and state compiler are unchanged. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_state.c:515` | Unsigned stencil-byte packing for UBSan; original bit patterns and state compiler are unchanged. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_tex.c:175` | Texture-format callback return type matches the Mesa ABI. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_tex.h:65` | Unsigned alpha-byte shift for UBSan. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:314` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:347` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:400` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:452` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:508` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:579` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:772` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:898` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:946` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:1011` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:1039` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:1257` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/server/r128_reg.h:1260` | Unsigned bit-31 register constants for UBSan; original bit patterns. |
| `third_party/linux-dri1-drm/r128/ati_pcigart.c:34` | Private kernel compatibility declarations replace Linux includes; original GART table/page algorithm is unchanged. |
| `third_party/linux-dri1-drm/r128/ati_pcigart.c:42` | Private kernel compatibility declarations replace Linux includes; original GART table/page algorithm is unchanged. |
| `third_party/linux-dri1-drm/r128/ati_pcigart.h:5` | Private kernel compatibility types replace the Linux legacy include. |
| `third_party/linux-dri1-drm/r128/ati_pcigart.h:7` | Private kernel compatibility types replace the Linux legacy include. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:32` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:47` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:57` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:135` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:150` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:155` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:180` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:189` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:207` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:379` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:783` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_cce.c:964` | Compile original CCE lifecycle for the private hardware personality, retain original firmware sequence, bind the owner pointer, propagate cache-flush failure and exclude Linux DMA-fd allocation wrappers. |
| `third_party/linux-dri1-drm/r128/r128_drv.h:38` | Private compatibility types, owner MMIO callbacks (including true byte PLL writes), namespaced hardware personality and unsigned register constants. |
| `third_party/linux-dri1-drm/r128/r128_drv.h:50` | Private compatibility types, owner MMIO callbacks (including true byte PLL writes), namespaced hardware personality and unsigned register constants. |
| `third_party/linux-dri1-drm/r128/r128_drv.h:94` | Private compatibility types, owner MMIO callbacks (including true byte PLL writes), namespaced hardware personality and unsigned register constants. |
| `third_party/linux-dri1-drm/r128/r128_drv.h:249` | Private compatibility types, owner MMIO callbacks (including true byte PLL writes), namespaced hardware personality and unsigned register constants. |
| `third_party/linux-dri1-drm/r128/r128_drv.h:268` | Private compatibility types, owner MMIO callbacks (including true byte PLL writes), namespaced hardware personality and unsigned register constants. |
| `third_party/linux-dri1-drm/r128/r128_drv.h:280` | Private compatibility types, owner MMIO callbacks (including true byte PLL writes), namespaced hardware personality and unsigned register constants. |
| `third_party/linux-dri1-drm/r128/r128_drv.h:324` | Private compatibility types, owner MMIO callbacks (including true byte PLL writes), namespaced hardware personality and unsigned register constants. |
| `third_party/linux-dri1-drm/r128/r128_drv.h:334` | Private compatibility types, owner MMIO callbacks (including true byte PLL writes), namespaced hardware personality and unsigned register constants. |
| `third_party/linux-dri1-drm/r128/r128_drv.h:415` | Private compatibility types, owner MMIO callbacks (including true byte PLL writes), namespaced hardware personality and unsigned register constants. |
| `third_party/linux-dri1-drm/r128/r128_drv.h:429` | Private compatibility types, owner MMIO callbacks (including true byte PLL writes), namespaced hardware personality and unsigned register constants. |
| `third_party/linux-dri1-drm/r128/r128_state.c:31` | Private kernel compatibility declarations; exclude Linux close/PCI GETPARAM/ioctl registration. Original state and depth-span emitters are unchanged. |
| `third_party/linux-dri1-drm/r128/r128_state.c:40` | Private kernel compatibility declarations; exclude Linux close/PCI GETPARAM/ioctl registration. Original state and depth-span emitters are unchanged. |
| `third_party/linux-dri1-drm/r128/r128_state.c:1584` | Private kernel compatibility declarations; exclude Linux close/PCI GETPARAM/ioctl registration. Original state and depth-span emitters are unchanged. |
| `third_party/linux-dri1-drm/r128/r128_state.c:1646` | Private kernel compatibility declarations; exclude Linux close/PCI GETPARAM/ioctl registration. Original state and depth-span emitters are unchanged. |
| `third_party/linux-dri1-drm/r128/r128_drm.h:36` | Private compatibility declarations replace Linux drm.h; copied UAPI layouts are unchanged. |
| `third_party/linux-dri1-drm/r128/r128_drm.h:38` | Private compatibility declarations replace Linux drm.h; copied UAPI layouts are unchanged. |

## Verification boundary

The real core/driver tests replay emitted PM4 through the actual verifier and
an independent packet decoder. They cover the required blend/depth/texture/
multitexture states, real GART-relative DMA offsets, hostile tails/indices,
leases/process/generation binding, guarded retirement and zero ordinary spans.
The separate production-platform fixture exercises PFNs, pin tokens, registry
claims, firmware setup, state restoration, quarantine and deferred release.
The CCE fixture tests original GART population, mode selection, ring wrap,
mirrored prefetch words, bounded stalls and allocation failure.

Exact command results and sanitizer limitations are in
`build/codex/fx-mesar128-report.md`. Host evidence is not raster, hardware timing,
mode/power-transition or hardware qualification. The lead supplies canonical
build, acceptance and real-chip validation. No guest/image build runs here.

## Lead integration notes (2026-11-14): shared-group texture heaps

- Upstream Mesa 7.11.2 leak, fixed in the glue without changing upstream files:
  `r128CreateContext` creates texture heaps per context
  (`third_party/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_context.c:168`), but
  `r128DestroyContext` (`r128_context.c:282`) destroys them only when
  `Shared->RefCount == 1`
  ([mesa-7.11.2 tag](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-7.11.2/src/mesa/drivers/dri/r128/r128_context.c)).
  A context leaving a live share group loses its heap, memory manager and the
  `driTexturesGone` placeholders (LeakSanitizer: 13 allocations, 2,080 bytes).
  Worse, shared texture objects resident in that heap keep a `driTextureObject`
  whose heap names the freed context, so a later delete calls
  `r128DestroyTexObj` on freed driver state and the survivor never re-uploads.
- Calling `driDestroyTextureHeap` alone is wrong for a live group: it clears the
  shared objects' `DriverData`, which `r128NewTextureObject` allocates once and the
  r128 texture paths dereference without a check. `retire_shared_heaps` in
  `sdk/mesa/drivers/r128/r128.c` follows the MGA adapter's retirement
  (`sdk/mesa/drivers/mga/mga.c`, same upstream pattern in `mga_xmesa.c:660`) using
  only texmem's own primitives (`texmem.c`): while the closing context is alive it
  flushes the current group context, swaps out resident GL objects
  (`driSwapOutTextureObject`), destroys placeholders (`driDestroyTextureObject`),
  unbinds every group context's `CurrentTexObj` as `r128DestroyTexObj` would
  (a swapped-out object has no memory block, so a later delete would not clear
  it), moves the swapped list to a surviving context, destroys the now-empty heaps
  and sets `_NEW_TEXTURE` in each survivor's `NewGLState` so
  `r128UpdateTextureState` rebinds and uploads again. The last context of a group
  keeps upstream's own release path. The r128 classic driver was removed in Mesa
  8.0; no later upstream fix exists.
- Regression: `tests/host/mesa_r128_test.c` uploads a texture from the share
  partner, destroys the partner and draws it from the survivor, asserting a new
  upload, no fallback/software span and no GL error. On the previous glue the
  upload assertion fails; the default LeakSanitizer runs of `test_mesa_r128.py`
  and `test_mesa_r128_wgl.py` also fail there.
