# fx-gap61 G5: complete GPU-family ports (Mesa + Linux DRM)

Directive: fx-gap61 (`docs/directives/fx-gap61.md`, in git history) group G5, method
[fx-areas](../directives/fx-areas.md) and AGENTS.md driver method rule 3:
each family gets the complete Mesa driver of its chip and its complete
Linux DRM module, ported whole on the shared core and DRM layer built for
the Savage ([mesa-drm-port.md](../design/mesa-drm-port.md)); CiukiOS writes
only platform glue and lists every change to upstream code.

Order of work (real-hardware relevance for the 1998-2004 baseline of
[hardware-baseline.md](../design/hardware-baseline.md)): Intel i810/815,
ATI Rage 128, Radeon R100/R200, Matrox G200/G400, 3dfx Voodoo3/VSA-100,
SiS300, Mach64, VIA Unichrome, Intel gen2, VMware SVGA3D, NVIDIA.

## Per-family table (before / after this lane)

"Before" is the F7 ledger of [os-feature-inventory.md](../design/os-feature-inventory.md)
on 2026-11-19 (integ10 candidates); "after" is the state on this branch.
Host evidence was re-run in this worktree on 2026-11-19 (numbers in
`build/codex/fx-gap61-gpufam-report.md`).

| Family | Before | After | Upstream port and records | Host evidence |
| --- | --- | --- | --- | --- |
| Intel i810/815 | partial: unqualified RGB565/D16 candidate | done (host) | Mesa 7.11.2 i810 + Linux v6.1.100 i810 DRM, [fx-mesai810](fx-mesai810.md) (complete before this lane) | `test_mesa_i810.py`, `test_mesa_i810_wgl.py` PASS |
| ATI Rage 128 | partial: production descriptor NOT_IMPLEMENTED | done (host) | Mesa 7.11.2 r128 + Linux v6.1.100 r128 DRM with CCE microcode and private PCI GART, [fx-mesar128](fx-mesar128.md) | `test_mesa_r128.py`, `test_mesa_r128_wgl.py` PASS |
| **ATI Radeon R100/R200** | partial: MMIO candidate, no hardware admission | **done (host), this lane** | Mesa 7.11.2 radeon **and** r200 + Linux v4.4 DRI1 radeon module (CP microcode, private PCI GART), below | `test_mesa_radeon.py`, `test_mesa_radeon_wgl.py` PASS (ASan/UBSan/LSan and UBSan tiers) |
| Matrox G200/G400 | partial: source limits and silicon gates | done (host) | Mesa 7.11.2 mga + Linux v6.1.100 mga DRM with WARP microcode, [fx-mesamga](fx-mesamga.md) | `test_mesa_mga.py`, `test_mesa_mga_wgl.py` PASS |
| 3dfx Voodoo3/VSA-100 | partial: reduced single-chip candidate | done (host), lane mesatdfx | Mesa 7.11.2 tdfx + Glide3x h5 DRI (sezero 2f226f0f) + Linux v6.2 tdfx DRM, command-FIFO verifier and xf86-video-tdfx 1.5.0 FIFO transport, [fx-mesatdfx](fx-mesatdfx.md); 2D DDX port still open | `test_mesa_tdfx.py`, `test_mesa_tdfx_wgl.py` PASS (ASan/UBSan/LSan and UBSan tiers) |
| SiS300 | partial: two-unit candidate | done (host) | Mesa 7.11.2 sis + Linux v6.1.100 sis DRM, [fx-mesasis](fx-mesasis.md); this lane fixed its owner fixture (below) | `test_mesa_sis.py`, `test_mesa_sis_wgl.py` PASS |
| **Mach64 Rage Pro/Mobility** | partial: reduced texture/state candidate | **done (host), fx-mesamach64** | Mesa 7.11.2 mach64 + the drm.git mach64 module (libdrm-2.4.14 `ac71f0849928`, never merged into Linux mainline) compiled unchanged, pseudo-DMA (MMIO) mode, [fx-mesamach64](fx-mesamach64.md) | `test_mesa_mach64.py`, `test_mesa_mach64_wgl.py` PASS (ASan/UBSan/LSan and UBSan tiers) |
| VIA Unichrome | partial: CPU-fed candidate | partial | Mesa 7.11.2 unichrome + Linux v6.1.100 via DRM, [fx-mesaunichrome](fx-mesaunichrome.md); AGP ring and IRQ paths still unported (its own record) | `test_mesa_unichrome.py`, `test_mesa_unichrome_wgl.py` PASS |
| Intel gen2 (i830-i865) | partial: restricted candidate | partial (not started here) | needs Mesa 7.11.2 classic i915 (i830 code paths) and the Linux i915 module | none new |
| VMware SVGA3D | partial: lifecycle gates | partial (not started here) | needs Gallium svga (Mesa 7.11.2) and Linux vmwgfx | none new |
| NVIDIA TNT-GeForce4 | missing hardware 3D | done (host), fx-mesanv stage 2 | Mesa 7.11.2 nouveau_vieux + libdrm 2.4.33 libdrm_nouveau on the shared core, and the unchanged Linux v3.3 nouveau DRM units of the 3D path with TTM and the GEM core on the nv2d owner (DRM driver 10); display, VBIOS and power management excluded by the owner's exception of 2026-11-20 01:32 ([plan](../design/nouveau-complete-module-plan.md)); admission after the hardware probe of `display.3d_qualification`, [fx-mesanv](fx-mesanv.md) | `test_nouveau_port.py --mesa` (and `--ubsan`), `test_mesa_nouveau_wgl_kernel.py`, stage-1 tests PASS; no board has run the probe |

SiS fixture: fx-deskaccel (57da710cd) added `input_status` to `struct sis_io`
and updated `sis_display_test.c`, but `tests/host/mesa_sis_owner_test.c`
kept a positional initializer without it, so `test_mesa_sis.py` failed to
compile under `-Werror` on the integration head. The initializer now names
the eighth member (`NULL`); the owner test does not use retrace.

## Radeon R100/R200: sources and decisions

- [Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/) (archive
  SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`,
  the one already pinned): the complete `src/mesa/drivers/dri/radeon` (R100,
  67 entries) and `src/mesa/drivers/dri/r200` (69 entries) directories are
  vendored unchanged except the two lines listed below; original hashes are in
  `third_party/mesa-7.11.2/RADEON-SHA256SUMS` and `UPSTREAM.json`. 7.11.2 is the
  last release whose radeon/r200 drivers still have the DRI1 (legacy
  buffer-object and command-stream) path; [Mesa 8.0](https://docs.mesa3d.org/relnotes/8.0.html)
  removed DRI1 support.
- Linux DRI1 radeon module from [Linux v4.4](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm/radeon?h=v4.4),
  the last release with the UMS paths (`radeon_cp.c`, `radeon_state.c`,
  `radeon_mem.c`, `radeon_irq.c`, `drm_buffer.[ch]`; removed in v4.5), with
  `include/uapi/drm/radeon_drm.h`, `radeon_family.h`, `r300_reg.h`,
  `drivers/gpu/drm/ati_pcigart.c`, `include/drm/ati_pcigart.h` and
  `include/drm/drm_pciids.h` (family and flags per PCI id).
  Fetched from the torvalds/linux v4.4 tree on 2026-11-19; `SHA256SUMS` in
  `third_party/linux-dri1-drm/radeon`. **Every Linux file is compiled
  unchanged.**
- CP microcode `radeon/R100_cp.bin` and `radeon/R200_cp.bin` from
  [linux-firmware](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/tree/radeon),
  MIT (`WHENCE.radeon` is the verbatim radeon section); identical to the
  lead's f7-sources cache of 2026-10-26. Installed as
  `C:/System/firmware/R100_cp.bin` and `R200_cp.bin`.
- X.Org DDX behaviour mirrored by the glue: `xf86-video-ati` 6.14.6
  `RADEONDRIKernelInit`/`RADEONDRIGartHeapInit` (cached in f7-sources) set
  `RADEON_SETPARAM_NEW_MEMMAP`, then `DRM_RADEON_CP_INIT` with `is_pci` (the
  DDX's ForcePCIMode, also used on AGP boards), and initialise the GART heap
  at offset 0 of the GART texture map.

### Decisions

1. **Unmodified Linux over a service header.** As the agpgart and HID ports,
   the Linux files include private `<drm/...>`/`<linux/...>` headers
   (`src/kernel/drivers/video/radeon2d/mesa/include/ciuki_radeon_linux.h`).
   `DRM_READ32`/`DRM_WRITE32` dispatch through the map's port: a private
   register file for the verifier, the owner's bounded MMIO for the
   transport. User copies check registered windows (the copied wire record and
   the glue's result records) and fault like an unmapped user address.
   `kmalloc` uses the owner allocator (a per-control arena only for
   `drm_buffer`). One relocatable object exports only `radeon_mesa_*`
   (`mesa/build.py`, linked by `scripts/build_kernel.py` like drivers/agp).
2. **Two instances of the same original code.** The verifier runs the
   original `radeon_driver_load`, `radeon_driver_firstopen`,
   `radeon_master_create`, `radeon_driver_open`, SETPARAM NEW_MEMMAP,
   `radeon_cp_init` and `radeon_mem_init_heap` on the register file (it never
   loads microcode: an empty firmware record); every client ioctl then runs
   through the original static handler (`radeon_cp_cmdbuf`, `_clear`, `_swap`,
   `_texture`, `_stipple`, `_getparam`, `_setparam`, `radeon_mem_alloc/free`,
   `radeon_irq_emit/wait`) into a 256 KiB staging ring. The transport runs the
   same lifecycle on the hardware with a 1 MiB private coherent GART
   (ring 64 KiB, read-pointer/scratch page, one 64 KiB DMA buffer, client heap
   768 KiB) and replays the staged words with the original ring macros
   (`BEGIN_RING`/`OUT_RING_TABLE`/`COMMIT_RING`, `radeon_wait_ring`), then
   `radeon_do_cp_idle`. An invalid tail submits no prefix; a ring wrap inside
   one control is detected and refused.
3. **CP only during a submission.** The shared 2D owner refuses to draw while
   `CP_CSQ_CNTL` is non-zero (radeon2d `before_draw`), so the transport uses
   the original `radeon_do_cp_start`/`radeon_do_cp_stop` around each
   submission, as the r128 port does with its CCE. The platform saves and
   restores the 2D owner's registers (pitch/offset, scissors, GUI master,
   write mask, RB3D_CNTL, RB2D_DSTCACHE_MODE, SURFACE_CNTL) around every CP
   use; the transport restores what Linux leaves changed (MC_AGP_LOCATION,
   AGP_COMMAND, BUS_CNTL, GEN_INT_CNTL, surface registers). PCI bus mastering
   (Linux `pci_set_master`) is enabled only while a client is open.
4. **Private extents through the original checks.** After the original
   init derived every pitch/offset word from the real memory map, the
   verifier narrows `fb_location/fb_size` to the client's exclusive VRAM heap
   and `gart_vm_start/gart_size` to the client GART heap, so the original
   `radeon_check_and_fixup_offset` admits only those (vertex, index and
   texture addresses). Writes are bound by an added policy pass that walks the
   command buffer exactly as `radeon_cp_cmdbuf` does (headers and the original
   `packet[]` table): colour offset must be the client's front or back
   buffer, depth offset its depth buffer, both pitches its own,
   `R200_RB3D_DEPTHXY_OFFSET` zero; client 2D blit packets
   (`CNTL_HOSTDATA_BLT/PAINT_MULTI/BITBLT_MULTI`), `DMA_DISCARD`, zero-count
   scalar/vector packets and more than one cliprect are refused; the original
   clip emitter bounds unclipped draws by the drawable. Texture uploads must
   stay inside the texture extent; SETPARAM is limited to FB_LOCATION;
   ALLOC/FREE to the GART region; FLIP, INDIRECT, VERTEX(2), INDICES, CP_* and
   surfaces are refused (Mesa 7.11.2 DRI1 does not use them).
5. **PRESENT is the original swap.** `radeon_mesa_present` runs
   `radeon_cp_dispatch_swap` with the private front buffer as its "back" and
   the leased scanout (VRAM offset 0, 64-byte pitch units; other pitches are
   refused at OPEN) as its "front".
6. **Synchronous ages.** Every accepted submission has completed before the
   control returns, so the verifier sets the scratch registers to the ages the
   original dispatchers emitted (frame, dispatch, clear, software interrupt);
   the adapter publishes them in the SAREA and the register/status images
   Mesa reads (`legacy_get_current_age` reads GUI_SCRATCH_REG3).
7. **Both Mesa drivers in one library.** The R100 and R200 Makefiles compile
   the same byte-identical `RADEON_COMMON_SOURCES` and `CS_SOURCES`; only
   `radeon_screen.c` and `radeon_span.c` depend on `RADEON_R100/R200`. The
   recipe compiles the shared units once from `radeon/` and the R200 units
   from `r200/`, namespacing the five clashing R200 externals in
   `r200_platform.h` (`driDriverAPI`, `__driDriverExtensions`,
   `__driConfigOptions`, `radeonDestroyBuffer`, `radeonInitSpanFuncs`). The
   adapter picks the R200 API for ids in Mesa's `r200_pci_ids.h`.
8. **One DRI screen per device.** Legacy buffer-object handles are per
   manager (`radeon_bo_legacy.c`); contexts of one share group on separate
   screens would alias relocations. As all DRI1 clients of an X screen did,
   every context of a device shares one `__DRIscreen` (and its manager). The
   host WGL test caught the aliasing with a shared texture.
9. **GART coherence without client mappings.** The client GART heap is a RAM
   image; the buffer-object manager's map/unmap are wrapped to record exposed
   GART ranges, and before every command buffer the 4 KiB blocks that differ
   from the kernel's copy are sent with `CM_RADEON_GART_WRITE`. Texture data
   travels inline in `DRM_RADEON_TEXTURE` (sliced to 64 KiB, one DMA buffer
   per call; the transport copies the whole aged DMA buffer because
   `radeon_cp_discard_buffer` clears `buf->used`).
10. **Software spans.** A static front/back/depth buffer mapped by swrast is
    read from VRAM on its first map and written back on its last unmap (raw
    bytes; Mesa's own tiling code addresses them; ddx 4.5, so R100 TCL chips
    use Mesa's tiled-depth addressing as upstream).
11. **GPU blits off.** Mesa 7.11.2 `r100_blit`/`r200_blit` emit raw type-0
    packets that the DRI1 command-buffer protocol does not carry (the
    original verifier refuses them and the client would exit); the adapter
    clears `vtbl.blit`, so CopyTexSubImage and ReadPixels use Mesa's own
    meta/software paths.

### Every change to upstream code

| File and line | Reason |
| --- | --- |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/radeon/radeon_texture.h:49`, `radeon_texture.c:351` and the byte-identical `r200/` copies | `radeonChooseTextureFormat_mesa` returns `GLuint`, the exact `ChooseTextureFormat` callback prototype of Mesa core `dd.h` (UBSan function-type check), as the mga, i810 and Savage ports did. |

No Linux, firmware or other Mesa file is changed. Glue-side items (not
upstream changes) for the target personalities: `sdk/mesa/compat/sys/ioctl.h`
is an empty header (`radeon_bo_legacy.c` includes it, the CiukiOS SDK and Wine
CRT headers lack it, and every request goes through the static libdrm
personality); `r200_platform.h` declares the BSD `uint` that
`r200_texstate.c` uses (SDK and PE only; glibc has it); `platform.h` and
`r200_platform.h` route `sched_yield` (common/vblank.h `DO_USLEEP`, absent
from the SDK libc) to the runtime yield as the mga adapter does;
`sdk/mesa/pe_runtime.c` and `compat-pe/unistd.h` add `getpagesize` (4096) for
the PE personality; the adapter supplies the DRI1 loader's
`__DRIsystemTimeExtension` (`radeonSwapBuffers` reads it), and closes three
upstream teardown leaks LeakSanitizer found without editing upstream files:
the colour/depth renderbuffer references `radeon_draw_buffer` takes
(`radeon_common.c:787`), R100 `TexGenMatrix[]/tmpmat[]`
(`radeon_context.c:356`), R200 `tmpmat` and the "never" state atoms
`radeon_destroy_atom_list` skips (`r200_glue.c`).

### Platform boundary

- Kernel: `src/kernel/drivers/video/radeon2d/mesa/` (port), `mesa_owner.c`
  (shared DRM dispatcher registration, driver id 7), `mesa_platform.c`
  (owner glue: MMIO, coherent pages, firmware, PCI bus master, 2D register
  restoration, quarantine). The radeon backend nominates the DRM driver and
  keeps the existing background qualification (`3d=probe`) as the gate, like
  the Savage port; `radeon3d_owner_heap` shares the qualified heap claim and
  mapping (nothing is claimed twice). Only R100/R200 families with a PCI
  GART are admitted (no IGP GART, PCIe or R300+).
- Client: `sdk/mesa/drivers/radeon/` (`radeon.c`, `wire.c`, `wire.h`,
  `platform.h`, `r200_platform.h`, `r200_glue.c`, `recipe.py`).
- Kernel log records: `[3d] radeon-mesa prepare`, `begin`, `release`, `lost`.

## Host evidence

- `tests/host/test_mesa_radeon.py`: transport on a register model (original
  microcode, PCI GART, ring, per-submission CP start/idle/stop, DMA/GART
  copies, ring wrap, register restoration, timeout retention), verifier
  chained to the transport, the complete Mesa R100 (software-TCL RV100, TCL
  RV200 32/16-bit) and R200 (R200 32-bit, RV280 16-bit) drivers replayed
  through the original verifier into an independent CP decoder with hostile
  records, and the canonical kernel object (13 `radeon_mesa_*` exports only).
- `tests/host/test_mesa_radeon_wgl.py`: the production WGL front end over the
  shared device adapter, `drm.c` and `mesa_owner.c`, R100 and R200: 10 GPU
  frames presented through the original swap, resident textures, span reads,
  one screen for a share group, release, and the software provider without
  qualification.
- Both run under ASan/UBSan with leak detection and the `--ubsan` tier.
- `tests/host/test_mesa_sdk.py` (CiukiOS SDK static link of the whole Mesa
  library with R100/R200: zero undefined symbols, no duplicate externals) and
  the PE opengl32.dll recipe of `scripts/win32/opengl32.py` (Mesa CRT imports
  all within the Wine msvcrt allowlist; i686 instruction audit of every
  radeon/r200 object) pass.

## What still needs QEMU or hardware evidence

QEMU's `ati-vga` models a Rage 128 Pro and an RV100 2D engine without the CP,
so the 3D path needs a real R100/R200 board (Radeon 7000/7200/7500/8500/9000/
9200 or Mobility M6/M7/M9) booted with `3d=probe`:

- `[3d] probe result=... ` qualified for the board (existing radeon3d gate);
- `[3d] radeon-mesa begin pci=.... family=.. r200=.. result=0 ... master=1`
  when a GL program opens the device (result must be 0);
- frames on screen in an OpenGL program (Quake III or the Graphics Demo) and
  `[3d] radeon-mesa release result=0` on exit, with no `radeon-mesa lost`
  record and the desktop's 2D acceleration still active afterwards;
- an AGP board and a PCI board (forced PCI GART on AGP is the DDX default
  path but needs confirmation), and one R200-class board (R200 microcode).
