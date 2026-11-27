# Mesa MGA and DRM port

## Primary sources and platform decisions

The [directive](../directives/fx-mesamga.md) and the [shared port contract](../design/mesa-drm-port.md)
require the complete Mesa driver, the upstream command verifier and one existing display owner.

- [Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/): the supplied archive matches
  SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`.
  All 31 MGA directory files are retained; original hashes are in `MGA-UPSTREAM.json`.
- [Linux stable v6.1.100 MGA](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/mga?h=v6.1.100):
  supplied originals are pinned in `third_party/linux-dri1-drm/mga/SHA256SUMS`.
  Keep context/texture/pipe emission and clear/swap/vertex submission together; the Linux
  PCI/AGP registration cannot create another device owner. The fixed-width Ciuki channel
  replaces Linux userspace pointers and the 32/64 compat ioctl layer.
- [Matrox G200 specification](https://old.vgamuseum.info/images/stories/doc/matrox/mga-g200_spec.pdf),
  [Matrox G400 specification](https://old.vgamuseum.info/images/stories/doc/matrox/mga-g400_spec.pdf)
  and [X.Org MGA source releases](https://www.x.org/releases/individual/driver/):
  WARP consumes microcode and secondary vertex DMA, unlike the existing host trapezoid path.
  The same Matrox owner must serialize WARP initialization, DMA completion and 2D restoration.
- [linux-firmware WHENCE](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/tree/WHENCE)
  identifies both WARP blobs as redistributable MIT firmware, with `LICENSE.mga`.
  Retain binary ihex records, align each pipe to 256 bytes, require exactly eight G200 or
  sixteen G400 pipes and page-round the total as `mga_warp.c` does.

The upstream verifier's device-wide trust is insufficient for private heaps. Validate full
texture footprints, private targets, clip boxes and vertex lengths before running the original
emitters. Stage output before any hardware write so malformed tails emit no prefix.

The archive and X.Org indexes were reachable online. Exact Linux stable and firmware source
URLs were rejected by the browsing proxy; the supplied pinned originals are the byte authority.
No successful online byte comparison is claimed.

## Upstream modification inventory

Every changed non-generated upstream hunk is listed below by its new starting line.
The complete original per-file hashes remain in the vendor manifests.

| File and new hunk starting lines | Reason |
| --- | --- |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mgacontext.h:44` | Unsigned register-field shifts preserve bit patterns without signed-shift UB. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mgaioctl.c:34` | Replace an undeclared native sched_yield dependency with the private platform yield adapter. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mgaspan.c:171`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mgaspan.c:179`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mgaspan.c:187` | Synchronize framebuffer RAM shadows only on actual software span entry/exit and count those spans. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mgatex.c:163` | Use the exact GLuint texture-format callback prototype required by Mesa core (UBSan). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mgatexmem.c:159`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mgatexmem.c:163`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mgatexmem.c:172` | Pad the final ILOAD payload in its private DMA shadow without reading beyond a small GL image. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mga_xmesa.c:424`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mga_xmesa.c:500`, `third_party/mesa-7.11.2/src/mesa/drivers/dri/mga/mga_xmesa.c:752` | Use the exact texture-destruction callback prototype and D16 renderbuffer element size. |
| `third_party/linux-dri1-drm/mga/mga_dma.c:38`, `third_party/linux-dri1-drm/mga/mga_dma.c:40`, `third_party/linux-dri1-drm/mga/mga_dma.c:217`, `third_party/linux-dri1-drm/mga/mga_dma.c:1172` | Retain original idle/reset/flush/wrap code; exclude Linux PCI/AGP allocation, registration and fd lifecycle. |
| `third_party/linux-dri1-drm/mga/mga_drm.h:38`, `third_party/linux-dri1-drm/mga/mga_drm.h:40` | Private kernel types replace Linux drm.h; provide the fixed-field anonymous-group macro for SDK/PE headers. |
| `third_party/linux-dri1-drm/mga/mga_drv.h:34`, `third_party/linux-dri1-drm/mga/mga_drv.h:50`, `third_party/linux-dri1-drm/mga/mga_drv.h:97`, `third_party/linux-dri1-drm/mga/mga_drv.h:221`, `third_party/linux-dri1-drm/mga/mga_drv.h:235`, `third_party/linux-dri1-drm/mga/mga_drv.h:359`, `third_party/linux-dri1-drm/mga/mga_drv.h:468`, `third_party/linux-dri1-drm/mga/mga_drv.h:536` | Private Linux compatibility declarations, namespaced execution callbacks and unsigned bit-31/selector shifts. |
| `third_party/linux-dri1-drm/mga/mga_state.c:1004`, `third_party/linux-dri1-drm/mga/mga_state.c:1101` | Retain all original verification/emission/clear/swap/vertex/indices/iload/blit functions; exclude the Linux ioctl table, raw-pointer GETPARAM and IRQ-fence entry points. |
| `third_party/linux-dri1-drm/mga/mga_warp.c:30`, `third_party/linux-dri1-drm/mga/mga_warp.c:35` | Replace Linux firmware/platform includes with the private pinned ihex firmware personality; installation and initialization algorithms are unchanged. |

## Owner and protocol boundary

Private family ID 2 selects the adapter; G200 is chip class 1 and the owner's
G400/G450/G550 identities use chip class 2, as the upstream Mesa release expects.
The existing Matrox backend nominates the module. No new PCI probe, BAR mapping,
mode-setter, WGL chip branch, public SDK API or public ABI record is introduced.

The optional RAM buffer map in the shared libdrm personality is declarative.
Families without one still get NULL from drmMapBufs without invoking their control
callback. This preserves Savage's initial optional-DMA discovery. The MGA adapter
explicitly clears the unused AGP mapping pointer before context creation (upstream
uses malloc and leaves that optional field uninitialized when no AGP heap exists). It
owns four 64 KiB client RAM shadows and copies only the buffer used by a command.
SAREA, scalar arguments and payloads use a checked pointer-free envelope. GETPARAM
is local loader metadata; Linux fd authentication, bootstrap/reset ioctls, PCI/AGP
lifecycle and IRQ handlers cannot create a second owner. Fences are logical
completions of already synchronous owner submissions.

The full original state verifier and emitters handle clear, swap, vertex, setup-DMA
indices, ILOAD and private blits. Setup indices are relative offsets in the copied
payload, relocated only in a kernel staging allocation. Neither original offsets
nor responses expose the owner's bus addresses. Private footprint checks additionally
bind every target, texture mip origin/pitch, clip and finite vertex to its extents.
Nonempty draws require an explicit private clip; an empty clip cannot reuse
restored 2D scissor state. The first pipe sentinel is outside the valid pipe range
without the old multitexture bit, so an unproven previous pipe cannot trigger the
upstream G400 transition flush before private context setup. The owner also sets
private destination/depth/clipping defaults before starting a primary stream.
An invalid request emits no prefix. Different color/depth element sizes use the
original clear dispatcher once per pixel format, preserving WGL D16 with 32-bit color.

Matrox's specification, pages 3-168/169 and 4-12/14, explicitly forbids direct CPU
writes to SECADDRESS/SECEND. The unchanged original packets therefore execute from
an owner-pinned **primary DMA buffer**, never by replaying secondary-register MMIO.
The owner reserves 28 contiguous pages (32 KiB WARP, 64 KiB vertices and 16 KiB
primary packets), charges and pins them, disables PRIMPTR status-DMA writes,
initializes WARP through the original mga_warp_init, and enables/restores only the
existing PCI owner's 16-bit command word. It uses the original Linux idle mask
(ENDPRDMASTS set, DWGENGSTS and SOFTRAP clear), with a bounded wait. A pending DMA
flag prevents the older 2D-only idle proof from releasing RAM or VRAM. Timeouts keep
the pins, module, client, owner claims and heap in quarantine. Normal completion
suspends WARP, restores the qualified 2D state and retires the command's DMA authority.

Four private VRAM extents have full-page guards; OPEN scrubs their accessible
contents. Transfers are bounded, framebuffer rows honor their own color/depth
pitches, and only authenticated PRESENT can copy the private front buffer to scanout.
Retirement checks guards after idle proof even when drawing admission is revoked.
The shared lease/process/token/generation/exclusive-heap dispatcher is unchanged.

For shared GL contexts, upstream's per-context texture heaps are retired while
their callbacks are alive. Real GL objects are swapped out and adopted by a surviving
context before the old heap is destroyed. Their CPU images and DriverData survive;
peer state is invalidated so the next bind uploads them again. The final context's
heaps are also retired before upstream frees glCtx: its heap-placeholder destructor
otherwise dereferences glCtx after free (ASan). Mesa retains ownership of GL object
and CPU-image destruction. Software spans synchronize
linear MGA framebuffer shadows through the existing common attachment-copy bridge.
Normal tested Q3 frames enter no software spans.

## Evidence boundary

Host fixtures run real Mesa and the complete MGA driver through the actual verifier
into independent packet decoding. They cover both chip classes, required Q3 states,
32-bit color with D16/D24 and 16-bit color with D16, small texture padding, mipmaps,
private setup indices/blits, bad tails, ownership,
shared textures surviving the uploading context, and primary-DMA owner retirement.
The packet mocks are not silicon raster, timing, mode-switch or performance evidence.

The implementation report lists exact commands and outcomes. LeakSanitizer remains
enabled in ASan runs: this managed sandbox prevents its ptrace operation at exit.
A sanitizer exit caused by that restriction is not reported as leak-clean evidence.
The lead must rerun those checks outside the sandbox and supply canonical build,
acceptance and G200/G400-class hardware evidence. No image, QEMU or systemd scope
was run by the implementer.

## Lead integration notes (2026-11-14): archive symbol audit

- After the five-family merge the shared ASan archive has 368 objects, each with
  one common (`C`) `___asan_globals_registered` guard emitted by AddressSanitizer
  for instrumented globals. Common symbols are merged by the linker, and the Mesa
  sources build with clang's default `-fno-common`, so no program symbol is common.
  `test_mesa_mga.py` now skips only common symbols in the sanitizer namespaces
  (`___asan_`, `__asan_`, `__odr_asan`); every other strong definition is still
  rejected when duplicated.

## Amendment 2026-11-25 (fx-legacydrm round 6): the retained primary DMA

Decision record and sources: `docs/design/mesa-drm-port.md` L.12.2. A Mesa client's
requests now append to a primary ring kept running between requests
(`matrox/mesa_dma.c`: the original `mga_dma.c` flush, wrap and freelist compiled
over the real MMIO, guard `CIUKI_MGA_DRM_FREELIST` in
`third_party/linux-dri1-drm/mga/PATCHES.md`); VERTEX, INDICES and ILOAD data go to
four 64 KiB DMA buffers of the original freelist aged by the primary head. The
claim is parked between requests and released by the display worker's poll after
20 ms (or a mode change), by PRESENT, transfers, guards, close and another
client's open. A Mesa glFinish waits for its own fence's SOFTRAP (a contained
upstream gap: `mga_driver_fence_wait` answers one fence early). New log lines:
`[3d] matrox-mesa ring start result=<errno>`, `[3d] matrox-mesa release
result=<errno>`. Real G200/G400 evidence is still needed.
