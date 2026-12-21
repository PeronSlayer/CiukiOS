# Mesa i810 port validation

This implements [fx-mesai810](../directives/fx-mesai810.md) using the
[shared port contract](../design/mesa-drm-port.md).

## Primary research and platform decisions

- [Mesa 7.11.2 release archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/):
  the supplied tarball matches the directive SHA-256. Preserve the complete
  24-file i810 directory, including all eleven C translation units. Original
  file hashes are in `third_party/mesa-7.11.2/I810-SHA256SUMS`.
- [Linux stable v6.1.100 i810 DMA/state verifier](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/i810/i810_dma.c?h=v6.1.100)
  and [UAPI](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/include/uapi/drm/i810_drm.h?h=v6.1.100):
  pinned local originals are authoritative; exact upstream web fetches failed.
  Retain original context, texture, destination, clear, swap and vertex emitters.
  Replace Linux PCI/AGP/mmap lifecycle with existing owner callbacks, like the
  first family port. Stage all output before submission. Private checks reject
  invalid state rather than relying on Linux's silent state dropping. Inline
  the verified vertex batch into the staged ring; no client DMA or mmap rights.
- [XFree86 DRI hardware notes](https://www.xfree86.org/current/DRI10.html) and
  [X.Org i810 register header](https://cgit.freedesktop.org/xorg/driver/xf86-video-intel/tree/src/legacy/i810/i810_reg.h):
  use the original driver's RGB565/depth16 modes and two texture units.
  The vendored Mesa `i810_3d_reg.h` documents the register fields and PRM pages.
  Keep GL state generation, filtering, blending, mip layouts and texture LRU
  entirely upstream. Namespaced DRI exports allow static coexistence.
- Existing `i8103d_owner.c` reserves BIOS-backed GTT storage after scanout,
  with 81920 bytes for its borrowed ring/status and a separate private heap.
  Plan guarded linear attachments/textures exclusively in that private heap;
  retain all owner backing checks, idle/restoration and quarantine behavior.
  No memory limit or reservation is increased. QUERY must remain read-only.

The implementation report records exact host commands and limitations. The
lead owns canonical build, acceptance, and silicon qualification. Host packet
checks cannot establish raster precision or timing.

## Register and loader details

The read-only X.Org 2.21.15 archive was also inspected locally:
`i810_dri.c:49-63,100-111,732-733` assigns pitch encodings 0/1/2/3 to
512/1024/2048/4096-byte rows, matching Linux's destination/depth initialization.
This resolves a conflicting 4 KiB constant in Mesa's old register header.
The archive hash is `7d5a140f82a72fd1cbc8a664d66c3d4eca47ee240ca4927b8a98d7af6f65d6fc`;
[original release](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2).
Linux's emitters use the original byte-width 2D clear/copy packets. Attachments
use private linear GTT extents with fences disabled, rather than allocating
new backing or inheriting the X server's device-wide tiled buffers. Hardware
must validate that layout; host packets cannot establish silicon behavior.

The Resource Kit's local `wrkc24_3.htm:202-212` and `wrkc26_5.htm:12-27` were
read without copying any media. They describe minidriver/DIB fallback and
acceleration refusal, not register programming. The existing owner qualification
and containment policy remains authoritative.

The private family ID is **2**. No public SDK header or `ciuki/abi.h` changes.
Shared recipe/driver registry/kernel source and license tables receive only
family registration entries; common DRM and WGL dispatch remain unchanged.
The complete upstream directory has eleven C units and 24 files. Kernel code
includes the original Linux verifier/emitters, and excludes Linux PCI, AGP,
mmap, overlay, pageflip and hardware DMA lifecycle from admission, as the
shared framework contract requires. Those original module paths remain in
source. Software texture LRU, state generation, TNL and raster fallbacks stay
in the original Mesa driver. A private 4 KiB RAM vertex buffer replaces client
mmap; verified upstream batch contents are inlined into the staged ring.

All context fields are checked before output reaches the owner. Active map
selectors, map/control IDs, pitch, full mip footprint, private destination,
D16 format, geometry, clip rectangles and finite vertices are checked before
calling upstream emitters. Each transaction re-emits active state because the
owner restores shared state between requests. A legal zero-box draw re-emits the
last accepted scissor (initially the full drawable), preserving the DRI cached
clip optimization across owner restoration. Empty/cull-only requests emit nothing.

The owner initializes only its existing heap with bounded 2D fills, preserves
ring/status guards and restores borrowed registers. All private attachments
and textures have full-page guards. Transfers copy tight rows through the
owner's bounded accessors. Authenticated PRESENT copies to scanout using a
GPU blit in RGB565 modes. A 32-bit desktop uses a bounded RGB565 expansion and
copy at presentation only. This is a presentation limitation, not software GL
spans; normal tested Q3 draws and swaps do no attachment transfer/readback.
The lead must measure that path's 20 ms deadline on hardware.

The DRI loader sets both depth bit count and `haveDepthBuffer`, so clears reach
D16 storage. It frees upstream's otherwise leaked aligned DMA descriptors.
One shared texture heap and stable swapped-list head outlive their creator
context; callbacks are retargeted to a live context. Native creation with a
share argument and WGL's later share operation use the same heap lifetime.
These fixes remain in the family adapter.

## Complete upstream modification inventory

Each entry lists a changed range's first new line, relative to the original
pinned source. No unlisted upstream source is modified. Generated shared Mesa
core remains unchanged by this port.

| File:line | Platform reason |
| --- | --- |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810_3d_reg.h:5` | Self-contained relative register include; unsigned bit-31 dimension constant (UBSan). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810_3d_reg.h:444` | Self-contained relative register include; unsigned bit-31 dimension constant (UBSan). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810context.c:67` | Namespace DRI metadata for static coexistence; exact texture-destruction callback prototype (UBSan). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810context.c:165` | Namespace DRI metadata for static coexistence; exact texture-destruction callback prototype (UBSan). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810context.c:227` | Namespace DRI metadata for static coexistence; exact texture-destruction callback prototype (UBSan). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810ioctl.c:16` | Family-local command-none personality; no Linux ioctl fd. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810ioctl.c:33` | Family-local command-none personality; no Linux ioctl fd. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810ioctl.c:181` | Family-local command-none personality; no Linux ioctl fd. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810ioctl.c:220` | Family-local command-none personality; no Linux ioctl fd. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810ioctl.c:267` | Family-local command-none personality; no Linux ioctl fd. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810ioctl.c:274` | Family-local command-none personality; no Linux ioctl fd. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810ioctl.c:283` | Family-local command-none personality; no Linux ioctl fd. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810ioctl.c:292` | Family-local command-none personality; no Linux ioctl fd. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810ioctl.c:299` | Family-local command-none personality; no Linux ioctl fd. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810ioctl.c:500` | Family-local command-none personality; no Linux ioctl fd. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810screen.c:44` | Family-local RAM mapping callback and namespaced DRI API/extension registration. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810screen.c:210` | Family-local RAM mapping callback and namespaced DRI API/extension registration. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810screen.c:223` | Family-local RAM mapping callback and namespaced DRI API/extension registration. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810screen.c:237` | Family-local RAM mapping callback and namespaced DRI API/extension registration. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810screen.c:340` | Family-local RAM mapping callback and namespaced DRI API/extension registration. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810screen.c:358` | Family-local RAM mapping callback and namespaced DRI API/extension registration. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810span.c:12` | Copied span synchronization/cost hooks; match depth span functions to Mesa renderbuffer format. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810span.c:91` | Copied span synchronization/cost hooks; match depth span functions to Mesa renderbuffer format. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810span.c:98` | Copied span synchronization/cost hooks; match depth span functions to Mesa renderbuffer format. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810span.c:121` | Copied span synchronization/cost hooks; match depth span functions to Mesa renderbuffer format. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810span.c:124` | Copied span synchronization/cost hooks; match depth span functions to Mesa renderbuffer format. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810span.c:133` | Copied span synchronization/cost hooks; match depth span functions to Mesa renderbuffer format. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810tex.c:439` | Exact GLuint texture-format callback prototype (UBSan). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810texmem.c:40` | Upload notification only for dirty texture objects after upstream packing. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810texmem.c:183` | Upload notification only for dirty texture objects after upstream packing. |
| `third_party/linux-dri1-drm/i810/i810_dma.c:33` | Exclude Linux lifecycle; unsigned class masks (UBSan); explicit private-front clear destination. |
| `third_party/linux-dri1-drm/i810/i810_dma.c:46` | Exclude Linux lifecycle; unsigned class masks (UBSan); explicit private-front clear destination. |
| `third_party/linux-dri1-drm/i810/i810_dma.c:55` | Exclude Linux lifecycle; unsigned class masks (UBSan); explicit private-front clear destination. |
| `third_party/linux-dri1-drm/i810/i810_dma.c:455` | Exclude Linux lifecycle; unsigned class masks (UBSan); explicit private-front clear destination. |
| `third_party/linux-dri1-drm/i810/i810_dma.c:482` | Exclude Linux lifecycle; unsigned class masks (UBSan); explicit private-front clear destination. |
| `third_party/linux-dri1-drm/i810/i810_dma.c:513` | Exclude Linux lifecycle; unsigned class masks (UBSan); explicit private-front clear destination. |
| `third_party/linux-dri1-drm/i810/i810_dma.c:640` | Exclude Linux lifecycle; unsigned class masks (UBSan); explicit private-front clear destination. |
| `third_party/linux-dri1-drm/i810/i810_dma.c:796` | Exclude Linux lifecycle; unsigned class masks (UBSan); explicit private-front clear destination. |
| `third_party/linux-dri1-drm/i810/i810_dma.c:1275` | Exclude Linux lifecycle; unsigned class masks (UBSan); explicit private-front clear destination. |
| `third_party/linux-dri1-drm/i810/i810_dma.c:828` | QWord pad after the flip's FRONTBUFFER_INFO (whole-module build only; see `i810/PATCHES.md`). |
| `third_party/linux-dri1-drm/i810/i810_drm.h:5` | Kernel-port clip declaration without Linux drm.h; original UAPI layout unchanged. |
| `third_party/linux-dri1-drm/i810/i810_drm.h:7` | Kernel-port clip declaration without Linux drm.h; original UAPI layout unchanged. |
| `third_party/linux-dri1-drm/i810/i810_drv.h:35` | Private platform declarations and verifier back-pointer; original types/register constants retained. |
| `third_party/linux-dri1-drm/i810/i810_drv.h:39` | Private platform declarations and verifier back-pointer; original types/register constants retained. |
| `third_party/linux-dri1-drm/i810/i810_drv.h:86` | Private platform declarations and verifier back-pointer; original types/register constants retained. |


## Host evidence and remaining qualification

The report at `build/codex/fx-mesai810-report.md` records exact commands and
exit status. Real Mesa Q3 state replay, fourteen hostile requests, cached
scissors, creator-independent shared textures, explicit depth spans and the
actual low-ring owner paths pass under UBSan. Production WGL passes ten Q3
frames with two textures, 524544 initial upload bytes and zero software spans
or attachment-transfer calls. Existing Savage, common DRM, WGL and native-node
UBSan suites pass. Native SDK links with no undefined or duplicate strong
symbols; all 311 units compile for PE. Eighteen combined kernel objects have
no duplicate strong externals or kernel FP/SIMD instructions. DM12 passes.

Default ASan runs reach the functional assertions and fail at LeakSanitizer
teardown because this sandbox forbids ptrace. Leak detection stays enabled;
completed leak checks remain necessary outside the sandbox. The optional ABI
section reaches all 4239 layout assertions before the same teardown failure;
the separate uniqueness check passes 108 devctl commands. No public header
changed and API-reference regeneration is not required.

The lead retains canonical-image, acceptance and physical qualification.
Linear private extents, 16-bit GPU presentation, 32-bit conversion, deadline
and raster precision remain hardware evidence. The report also records two
separate shared-code findings (Mesa PBO pointer arithmetic and sibling visual
presence flags) for lead assignment.

## Lead integration notes (2026-11-14): teardown leak

- Upstream Mesa 7.11.2 leak, fixed in the glue without changing upstream files:
  `i810CreateContext` calls `_math_matrix_ctr(&imesa->ViewportMatrix)`
  (`third_party/mesa-7.11.2/src/mesa/drivers/dri/i810/i810context.c:317`), which
  allocates 64 aligned bytes, but `i810DestroyContext` (`i810context.c:338`) frees
  `imesa` without `_math_matrix_dtr`
  ([mesa-7.11.2 tag](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-7.11.2/src/mesa/drivers/dri/i810/i810context.c)).
  LeakSanitizer reported one 64-byte block per context. `destroy` in
  `sdk/mesa/drivers/i810/i810.c` copies the matrix descriptor before the original
  `DestroyContext` and calls `_math_matrix_dtr` on the copy afterwards, so no
  upstream teardown code sees freed storage. The i810 classic driver was removed in
  Mesa 8.0; no later upstream fix exists.
- The default-policy LeakSanitizer runs of `test_mesa_i810.py` and
  `test_mesa_i810_wgl.py` are the regression: both fail on the previous glue.
