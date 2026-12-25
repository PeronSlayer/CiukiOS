# Mesa UniChrome port validation

Tracks [fx-mesaunichrome](../directives/fx-mesaunichrome.md) using the
[shared port contract](../design/mesa-drm-port.md), without a second PCI owner.
The full-Linux-module mandate remains incomplete: AGP ring and IRQ/event paths
are still unported.

**Update 2026-11-25 (fx-viadrm):** the AGP ring, IRQ/vblank/events, PCI DMA
blit and XvMC futex paths are now compiled whole as a device module with host
evidence; owner wiring and board admission remain open. See
[fx-viadrm](fx-viadrm.md) and [the module contract](../design/via-drm-complete.md).
The `via_dri1.c` line numbers in the table below are those of the
fx-mesaunichrome revision; the current hunk list (four fix guards renamed to
`CIUKI_VIA_FIXES`, one guarded `VIA_IRQ_GLOBAL`, later lines shifted by four)
is `third_party/linux-dri1-drm/via/PATCHES.md`.

## Primary sources and platform decisions

- [Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/):
  use all eleven units from the original driver Makefile and the shared
  classic core. The supplied archive matches SHA-256
  `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`.
- [Mesa 8.0 release notes](https://docs.mesa3d.org/relnotes/8.0.html): the DRI1
  driver was removed in 8.0; a current driver cannot replace this source.
- [Linux stable v6.1.100 VIA module](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/via/via_dri1.c?h=v6.1.100)
  and [UAPI](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/include/uapi/drm/via_drm.h?h=v6.1.100):
  retain the original hazard tables, parser and verifier. Linux permits
  device-wide local destinations; Ciuki must additionally bind all local
  render, depth, texture and 2D accesses to private extents before emission.
- [UniChrome project hardware identities](https://unichrome.sourceforge.net/):
  the upstream project identifies the four PCI classes used by these host
  profiles; this does not qualify their raster or timing behaviour.
- [X.Org OpenChrome register header](https://cgit.freedesktop.org/openchrome/xf86-video-openchrome/tree/src/via_3d_reg.h):
  use the original Mesa and Linux headers as register authorities. Exact
  Linux and X.Org online fetches failed through the browsing proxy; the
  supplied pinned originals are the byte authority, not an online comparison.

The existing owner exposes synchronous bounded PCI transport and private VRAM,
not client mappings. DRI MMIO polling and framebuffer allocations therefore
cross a copied platform boundary. PCI completion must be proved by the owner,
and invalid streams must emit no prefix. AGP/DMA and IRQ admission require an
existing qualified owner transport; retaining upstream source alone does not
qualify those paths.

## Upstream modifications

All 27 files in the original DRI directory are present; all eleven C units from
its original Makefile compile. Mesa's manifest records their original hashes.
All three supplied Linux original hashes match `SHA256SUMS`. The tables below
list every changed hunk against those originals, by its first changed new line.
Other files in the newly vendored directories are byte-identical to upstream.

| File and new line | Platform reason |
| --- | --- |
| `third_party/linux-dri1-drm/via/via_dri1.c:32`; `third_party/linux-dri1-drm/via/via_dri1.c:48`; `third_party/linux-dri1-drm/via/via_dri1.c:97`; `third_party/linux-dri1-drm/via/via_dri1.c:452`; `third_party/linux-dri1-drm/via/via_dri1.c:500`; `third_party/linux-dri1-drm/via/via_dri1.c:673`; `third_party/linux-dri1-drm/via/via_dri1.c:698`; `third_party/linux-dri1-drm/via/via_dri1.c:1000`; `third_party/linux-dri1-drm/via/via_dri1.c:1153`; `third_party/linux-dri1-drm/via/via_dri1.c:1264`; `third_party/linux-dri1-drm/via/via_dri1.c:1285`; `third_party/linux-dri1-drm/via/via_dri1.c:1368`; `third_party/linux-dri1-drm/via/via_dri1.c:1554`; `third_party/linux-dri1-drm/via/via_dri1.c:2642`; `third_party/linux-dri1-drm/via/via_dri1.c:2662`; `third_party/linux-dri1-drm/via/via_dri1.c:2698`; `third_party/linux-dri1-drm/via/via_dri1.c:2796`; `third_party/linux-dri1-drm/via/via_dri1.c:3202`; `third_party/linux-dri1-drm/via/via_dri1.c:3227`; `third_party/linux-dri1-drm/via/via_dri1.c:3692` | Conditional Ciuki types/lifecycle boundary; original verifier/PCI parser/VRAM manager compiled. Fix short hazard-sequence array, zero-width primitive non-progress and truncated header1 reads; emit inline stipple bitmaps by verified length, and bound video-header6 counts before multiplication. AGP/IRQ/video DMA remain original Linux source, not admitted platform paths. |
| `third_party/linux-dri1-drm/via/via_drm.h:27`; `third_party/linux-dri1-drm/via/via_drm.h:29` | Use private kernel-port types instead of Linux drm.h; userspace UAPI unchanged. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_3d_reg.h:687`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_3d_reg.h:748` | Unsigned high-byte subaddresses/subtypes for defined bit-31 packing under UBSan. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_context.c:58`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_context.c:285`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_context.c:497`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_context.c:505`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_context.c:522` | Private front attachment binding and unsigned depth-clear masks. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_fb.c:33`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_fb.c:38`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_fb.c:47`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_fb.c:55`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_fb.c:71`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_fb.c:138`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_fb.c:196` | Fixed private attachments; copied allocation/free controls replace Linux ioctl and mappings. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_ioctl.c:43`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_ioctl.c:148`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_ioctl.c:151`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_ioctl.c:212`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_ioctl.c:409`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_ioctl.c:419`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_ioctl.c:914` | Copied idle/breadcrumb proof, platform scheduler hook, missing SDK header removal and unsigned command/clear shifts. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_render.c:43` | Include the original via_drmclient.h buffer-size declarations (absent in upstream includes). |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_screen.c:25`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_screen.c:45`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_screen.c:167` | Private static-archive DRI entry names, original buffer-count declarations and exclusion of client AGP base mappings. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_span.c:33`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_span.c:157`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_span.c:165` | Synchronize copied shadows only on actual swrast span entry/finish; account software spans. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_tex.c:49` | Exact GLuint texture-format callback ABI for function-type sanitization. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_tex.c:40`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_tex.c:910` | fx-i740 round 8 (2026-11-29): `viaFreeTextureImageData` frees an image without driver texture memory through the core's `_mesa_free_texture_image_data` (declared in `main/teximage.h`). Upstream only nulled `Data`, leaking every image the core stored for paths the driver does not hook (`glTexImage3D` -> `_mesa_store_teximage3d`: WineD3D's 1x1x1 dummy volume, 4 B per device under LeakSanitizer in `tests/host/win32/d3d9/build.py --driver unichrome --sanitize`). The driver was dropped after Mesa 7.11 (Mesa 8.0 release notes: DRI drivers without DRI2 removed), so no upstream fix exists. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_tex.c:388`; `third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_tex.c:397` | fx-chromefin Part 17 (2026-12-22, review r8 finding 3): memory-safety fix of upstream code. `viaSwapOutWork` added `s->size` to `done` after `viaMoveTexBuffers(vmesa, &s, 1, VIA_MEM_SYSTEM)` had freed `s` (`via_free_texture` -> `via_do_free_texture` -> `FREE(t)`, at once here because breadcrumbs are synchronous): a 4-byte read of freed memory, AddressSanitizer heap-use-after-free whenever eviction moves a buffer. The size is saved before the move (`GLuint moved`). The function is identical in the pristine `MesaLib-7.11.2.tar.bz2` (`via_tex.c` SHA-256 `aee039b70bd224a6291f76f07a2803ab214a58c208010861c0a56a3f631c2f83`); the driver was dropped after Mesa 7.11 (Mesa 8.0 release notes), so no upstream fix exists. Test: `tests/host/mesa_unichrome_wgl_test.c` `composed_case` (eviction under ASan). Also recorded in `third_party/mesa-7.11.2/UNICHROME-PATCHES.md`. |

## Owner and copied-device boundary

Private family ID 2 registers the adapter and the existing owner's DRM module.
The shared recipe and registries receive declarative source/include/registration
entries only. The shared libdrm personality, WGL bridge and DRM dispatcher are
unchanged. Native installed libGL retains the provider described in the shared
contract; this static library is linked into WGL and SDK clients.

The module uses the actual Linux `via_verify_command_stream`, hazard tables,
`via_parse_command_stream`, PCI dispatcher and `via_mem_alloc`/`via_mem_free`.
Private Linux compatibility supplies serialized allocation, intrusive lists,
positive reusable IDR keys and uncoloured best-fit 16-byte ranges. See the
[Linux range-allocator specification](https://docs.kernel.org/gpu/drm-mm.html#drm-mm-range-allocator).
Both allocation metadata and command staging use the existing service allocator.
There is no added texture-count ceiling. A 512-object allocation/reuse fixture
and a fragmented best-fit case cover the compatibility layer.

The verifier and parser stage register/value pairs before the owner sees them.
Rejected tails and footprint failures emit no prefix and roll back verifier
state. Destination, depth, texture levels and 2D footprints must fit their
private regions. System/AGP texture locations, video/scanout programming and
unowned MMIO cannot pass. Linux's accepted state image is replayed from its
hazard tables before each delta, because the qualified owner restores its HC
baseline after every request. Unknown initial state is zeroed. No fire command
is synthesized. The vertices-only delta test resets mock hardware state first.

The existing owner retains entry/idle/deadline checks, HC baseline and 2D bank
restoration, offscreen self-check and quarantine. Whole guard pages protect
front/back/depth/texture and synchronization storage. Retirement uses a fresh
bounded idle proof on the serialized worker and can run after qualification or
drawing admission was revoked; failed idle/guard proof retains resources.
The private heap intersects the owner's claimed UMA heap with the shared
copied-shadow contract's existing 32 MiB end. The owner keeps its full measured
reservation; no memory limit, UMA decoder or global reservation is changed.
The production-owner fixture uses a 64 MiB address space to cover that boundary.

The adapter binds fixed private attachments, returns RAM for the original DRI
mapping hook, uses copied controls instead of framebuffer/MMIO access and
reports synchronous owner-proved completion to the original breadcrumb code.
Texture residency records are shared by contexts on one device. Only changed
RAM texture objects upload; shared residency lists are rehomed before a context
is destroyed. Span hooks synchronize attachments only when Mesa actually enters
swrast. Page flipping remains off: only authenticated PRESENT addresses the
visible framebuffer. D24 uses the upstream driver's interleaved D24/S8 visual;
the current qualified owner admits 32-bit colour with D16 or D24/S8.

Original notices and hashes ship in the normal license inventory. No public
ABI or installed SDK header changed; no ABI-oracle/API-reference update is
required by this diff.

## Evidence and unfinished mandate

Eight UBSan real-core replays cover PCI IDs 3122, 7205, 3108 and 3118 with both
D16 and D24/S8. The independent packet decoder checks both blend pairs, LEQUAL,
512-square/8-square images, both texture units, LINEAR, REPEAT/CLAMP and the
MODULATE equation. Each replay has zero software spans/fallback and seventeen
malformed-stream/footprint refusals, followed by a state-restoration delta and literal inline-stipple replay.
A further 5,000 valid-GL mutations, literal bitmaps and hostile video-count
streams per profile (40,000 total) exercise parser progress, bounds and rejection
atomicity under UBSan.
Production WGL covers ten frames, 1,048,832 initial texture-upload bytes and no
later unchanged uploads, context sharing/destruction, front/single buffering,
lease generation and permanent fallback-provider behaviour.

The SDK links all 311 translation units into ELF32 without undefined symbols
or duplicate strong definitions against SDK archives. Canonical i686 kernel
objects are also audited with nm, including both VIA and Savage verifier units.
The production PE OpenGL DLL builds and passes its unchanged opcode/import
checks. Existing Mesa/Savage/WGL/DRM and native-node UBSan fixtures pass.
Exact commands, actual statuses and scope limits are in
`build/codex/fx-mesaunichrome-report.md`.

Default ASan/UBSan fixtures reach their functional assertions, then LeakSanitizer
fails because ptrace is prohibited by this sandbox. Leak detection has not been
disabled; a clean leak result is still required outside the sandbox.

**The complete-Linux-module mandate is not finished.** The Ciuki branch does not
port or admit Linux's AGP ring, hardware IRQ/vblank/event waits, video DMA or
XvMC futex paths. Their full original source remains in the Linux branch.
`via_initialize` requires a qualified AGP mapping and pause-reader address;
`via_hook_segment` manages that GPU ring; the IRQ handler owns interrupt 0x200,
DMA completion queues and vblank counters. The existing Ciuki owner exposes
synchronous PCI submission and no AGP or IRQ ownership contract. A lead decision
must supply that interface/acceptance contract or explicitly amend the scope.
There is no claim that retained source is a completed platform port. Canonical
image/acceptance/hardware and real Windows runtime validation remain with the
lead. No QEMU, systemd scope, image build, commit or diary edit was performed.

## Lead integration notes (2026-11-14): teardown leak

- Upstream Mesa 7.11.2 leak, fixed in the glue without changing upstream files:
  `viaCreateContext` calls `_math_matrix_ctr(&vmesa->ViewportMatrix)`
  (`third_party/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_context.c:623`), but
  `viaDestroyContext` (`via_context.c:680`) frees `vmesa` without
  `_math_matrix_dtr`
  ([mesa-7.11.2 tag](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_context.c)).
  LeakSanitizer reported one 64-byte block per context. `unichrome_loader_destroy`
  copies the matrix descriptor before the original `DestroyContext` and frees it
  afterwards. Upstream's own create-failure paths after line 623 (`FREE(vmesa)` at
  lines 630 and 643) still drop that block; the glue cannot reach them without
  editing upstream, and they run only when context creation fails. The UniChrome
  classic driver was removed in Mesa 8.0; no later upstream fix exists.
- The default-policy LeakSanitizer runs of `test_mesa_unichrome.py` (all eight
  chipset/depth runs) and `test_mesa_unichrome_wgl.py` are the regression: both
  fail on the previous glue.

## fx-viadrm (2026-11-25): the unfinished mandate above

The paths this record listed as retained source — `via_initialize`,
`via_hook_segment` and the rest of the AGP ring, the IRQ handler with its
vblank counters and DMA completion queues, video DMA and the XvMC futex —
are compiled and exercised by `tests/host/test_via_drm.py` against a VIA
hardware model. The PIO path described here is unchanged and remains the
fallback and the PCICMD implementation; it gained a footprint dry run
(`uc_mesa_check`/`uc_mesa_settle`) and a state prologue (`uc_mesa_prologue`)
that the ring path uses. The owner/AGP/IRQ interface decision this record
asked for is now specified in contract section 4 and 11; its kernel wiring
and board qualification are still open ([fx-viadrm](fx-viadrm.md)).

