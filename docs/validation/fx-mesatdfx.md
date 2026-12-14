# Mesa tdfx port validation (3dfx Banshee, Voodoo3, Voodoo4/5)

Directive fx-gap61 (`docs/directives/fx-gap61.md`, in git history) group G5, AGENTS.md driver
method rule 3: the complete Mesa driver of the family and its complete Linux
DRM module, ported whole on the shared core built for the Savage
([mesa-drm-port.md](../design/mesa-drm-port.md)); CiukiOS writes only the
platform glue. Pattern: [fx-mesar128](fx-mesar128.md), [fx-mesamga](fx-mesamga.md).
Group record: [fx-gap61-gpufam](fx-gap61-gpufam.md). Written 2026-11-20.

## Primary sources

| Component | Pin | Source | Record |
| --- | --- | --- | --- |
| Mesa tdfx classic DRI driver (33 files) | Mesa 7.11.2, archive SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` | [archive.mesa3d.org 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/) | `third_party/mesa-7.11.2/TDFX-SHA256SUMS`, `UPSTREAM.json` |
| Glide 3 (glide3x h5 tree and swlibs) | sezero/glide `2f226f0f9225ce8ee83e6a4a7042981e719d19ee` | [github.com/sezero/glide](https://github.com/sezero/glide), fork of [the 3dfx Glide open source release](https://sourceforge.net/projects/glide/) | `third_party/glide3x/SHA256SUMS`, `UPSTREAM.json`, `NOTICE.txt` |
| Linux tdfx DRM module | Linux v6.2 | [drivers/gpu/drm/tdfx?h=v6.2](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm/tdfx?h=v6.2) | `third_party/linux-dri1-drm/tdfx/SHA256SUMS`, `UPSTREAM.json`, `NOTICE.txt` |
| X.Org tdfx DDX (FIFO sequences) | xf86-video-tdfx 1.5.0, tarball SHA-256 `2f4580e1f66901dd578d6e1f73df8150fd4b8480eb0c9653d4c5d8e0f8e78561` | [x.org individual drivers](https://www.x.org/releases/individual/driver/) | cited per sequence below |

Version facts checked on 2026-11-20:

- Mesa 7.11.2 is the last release with the classic tdfx DRI driver;
  [Mesa 8.0](https://docs.mesa3d.org/relnotes/8.0.html) removed the DRI1 drivers.
  The vendored directory is byte-identical to the archive except the hunks listed below.
- The Linux tdfx module was last shipped in v6.2: `raw.githubusercontent.com/torvalds/linux/v6.2/drivers/gpu/drm/tdfx/tdfx_drv.c`
  is served, the v6.3 path returns 404. `tdfx_drv.c`, `tdfx_drv.h`, `Makefile` and
  `include/drm/drm_pciids.h` were fetched from the v6.2 tag; the two driver
  files are also byte-identical to the stable v6.1.100 copy pinned for the other DRI1 modules.
- Mesa tdfx is a Glide client (`tdfx_context.c` `tdfxInitGlide` dlopens
  `libglide3-v3.so` or `libglide3-v5.so`). The Glide3x **h5** tree drives
  Banshee, Voodoo3 and VSA-100 (glide3x README); the build is
  `glide3x/h5/glide3/src/Makefile.linux` with `DRI=1`, `USE_X86` and
  `TEXUS2` unset. `sdk/mesa/drivers/tdfx/recipe.py` checks its object list and
  CDEFS against that Makefile at every build.
- The Linux module has no ioctls and no command checker: it is a
  `DRIVER_LEGACY` registration (driver record `tdfx` 1.0.0 20010216) plus
  `tdfx_PCI_IDS` (0x121a: 0003 Banshee, 0004 Velocity, 0005 Voodoo3, 0007/0009/000b VSA-100).
  Under DRI1 the client mapped the registers and wrote the command FIFO itself
  (`glide3x/h5/minihwc/linhwc.c`, `TDFXSAREAPriv.fifoPtr/fifoRead`).
- Register and packet authority: 3dfx's own headers in the Glide tree
  (`h3regs.h` SstRegs/SstGRegs/SstCRegs, `h3defs.h`, `h3gdefs.h` SSTCP_*),
  as Linux and X.Org use them.

## Architecture

```
application -> opengl32 WGL -> shared Mesa core -> Mesa tdfx (unchanged logic)
  -> Glide3x h5 DRI (static, dlsym table in glue.c) -> SET_SWIZZLEHACK seam (glue.c)
  -> RAM register model + RAM command ring  --CM_TDFX_SUBMIT-->  kernel
  -> tdfx DRM (mesa_owner.c; admission by the Linux tdfx_PCI_IDS)
  -> command-FIFO verifier (mesa_drm.c) -> transport (mesa_transport.c, DDX sequences)
  -> qualified tdfx owner (mesa_platform.c over tdfx3d_owner.c / tdfx engine)
```

1. **Glide stays whole in the client.** It is compiled with its own
   `SET_SWIZZLEHACK=1` option (`fxcmd.h`, `fxhal.h`), so every register and
   FIFO access goes through `swizzleRead32/swizzleWrite32`. `glue.c`
   implements them: the register map `grDRIOpen` receives is a RAM model;
   FIFO words land in a RAM ring inside the client's framebuffer image; a
   read of the read pointer, depth, hole count or status, or a ring wrap,
   sends the written range (`cm_glide_flush`) and the kernel completes it
   before replying, so reads report an idle chip whose read pointer reached
   the write pointer. No register or VRAM mapping exists in the process.
2. **Two Linux platform files are replaced, as the pcilib porting interface
   intends** (`fxnt.c`, `fxw32.c`, `fxdpmi2.c` are the other per-OS variants):
   `swlibs/newpci/pcilib/fxlinux.c` (`/dev/3dfx`, iopl) and
   `swlibs/fxmisc/linutil.c` (terminal input of Glide test programs). The
   glue's pcilib procedures refuse port I/O, physical mapping and MSR access.
3. **Static linking.** `tdfxInitGlide`'s `dlopen/dlsym` resolve through
   `compat/dlfcn.h` to a table of the static Glide entry points. Thirteen
   entries are glue wrappers with Mesa's exact types: `grSstWinOpen/
   WinClose/SelectContext` (Mesa keeps `GrContext_t` as its FxU32, so it
   receives a small handle), `grDRIPosition` (libdrm clip rect layout), the
   two K&R-declared `grDRIInvalidateAll/ResetSAREA`, the four LFB entries
   lock/unlock/read/write (keep the LFB image coherent, item 6) and the
   three Napalm per-TMU extensions whose `tmu` Mesa declares FxU32 and
   Glide `GrChipID_t`. Same width on i686; UBSan's function check found them.
4. **One Glide board per process.** Glide keeps one process-wide board
   (`_GlideRoot`, `hInfo` initialised once), as a DRI1 client had one
   screen: every context of a device shares one `__DRIscreen` and one
   board; a second device in the same process is refused. Host tests run
   each chip in its own process.
5. **Kernel verifier, not a Linux algorithm.** `mesa_drm.c` is the
   MMIO/DMA boundary the Linux module never had. It decodes every packet
   Glide h5 emits (types 0, 1, 3, 4, 5; 2, 6 and 7 are refused), keeps a
   per-client FBI/TMU0/TMU1/2D shadow, and admits a stream only if every
   draw (packet 3, triangleCMD/ftriangleCMD/fastfillCMD/sDrawTriCMD/
   sBeginTriCMD) has: colour buffer = the client's linear front or tiled
   back, aux = its tiled depth, `fbzMode` with `SST_ENRECTCLIP`, both clip
   rectangles inside the drawable, the render format of the visual, the Y
   origin of the drawable, no SLI/AA, and every enabled TMU's mip footprint
   (`ditex.c _grTexCalcBaseAddress` semantics, 8/16/32-bit, TSPLIT, TBIG on
   Napalm; tiled, compressed and multibase textures refused) inside the
   texture extent. 2D: only the SRCCOPY screen-to-screen blit from the
   client's back or front to its front (`gglide.c grDRIBufferSwap`) and the
   2D NOP; packet 5 only to LFB space inside the texture extent or front.
   Status/interrupt/statistics/reserved/trexInit registers are refused;
   `swapbufferCMD`, `leftDesktopBuf`, overlay/pending-swap registers and the
   `fbiStencilFail` counter are dropped (the scanout is the kernel's). The
   wrap jump must be the last packet and target the ring start. Invalid
   streams submit nothing and leave the shadow unchanged. Each submission is
   preceded by a kernel prologue re-emitting the client's whole 3D state and
   the 2D destination (its front buffer, as X's `dstBaseAddr` under DRI1).
6. **LFB access.** Mesa's spans and pixel paths address Glide's LFB
   pointers directly. The LFB image of front/back/aux is downloaded through
   the shared device's linear aliases (`device.c` spans, `mesa_owner.c`
   `transfer`, tiled back/aux addressed with `tdfx_tile_address`, Glide's
   128 x 32 tiles) only after the chip may have written, and uploaded before
   the next submission when a write lock was taken.
   Lane decision 5 (merge round): the transfer is restricted to the locked
   buffer. `cm_display.span_planes(opaque, write, planes)` (shared
   `sdk/mesa/device.c`, plane mask: front 1, back 2, depth 4) moves only the
   named planes; `tdfx.c` keeps one valid bit and one dirty bit per plane and
   maps Glide's buffer argument (front 0, back 1, aux/depth/alpha 2) to the
   mask. `tests/host/mesa_tdfx_test.c` counts the bytes the owner callback
   moves by plane during DrawPixels/ReadPixels on the back buffer and asserts
   zero front and depth traffic (the whole-device copy moved all three).
7. **Transport.** `mesa_transport.c` replays verified words through command
   FIFO 0 placed in the client's ring at `heap_first`, using the DDX
   sequences of xf86-video-tdfx 1.5.0 `src/tdfx_priv.c`: `InstallFifo`
   (baseAddr, bump, read pointer, aMin/aMax, depth, holeCount, the Banshee
   or Voodoo3/5 threshold, baseSize with `SST_EN_CMDFIFO`),
   `TDFXSendNOPFifo2D/3D` after each chunk, `TDFXSyncFifo` (read pointer
   past the NOPs, depth 0, three non-busy STATUS reads; double read of the
   read pointer as `GetReadPtr`) and `TDFXShutdownFifo`. Register offsets
   from `src/tdfx_priv.h`. The Y origin of `miscInit0` (linhwc.c
   `hwcInitVideo`) and the 2D owner's registers are saved and restored
   around every submission. No `TDFXResetFifo` (a 2 s reset): a timeout or
   bus error leaves the ring owned by the chip and the owner is quarantined.
   No AGP, bus mastering or interrupts.
8. **Layout.** `mesa_owner.c` `tdfx_mesa_layout` places, inside the owner's
   exclusive heap: the 128 KiB ring, a guard page, the linear front
   (32-byte pitch), a guard page, the texture extent, then Glide's tiled
   back and aux buffers and their LFB view (`linhwc.c calcBufferStride/
   calcBufferSize/calculateLfbStride`). 32-bit colour with 24-bit depth is
   admitted only on VSA-100 (Napalm); Banshee and Voodoo3 render RGB565/Z16.
9. **PRESENT** is the same 2D SRCCOPY blit, generated by the kernel, from
   the client's front to the leased desktop (`vidDesktopStartAddr`, owner pitch).
10. **PE and SDK targets.** Glide is compiled in its Linux DRI configuration
    on every target. `glide_platform.h` (force-included into Glide units and
    `glue.c`) removes `_MSC_VER` and defines `__unix__` on the PE target:
    otherwise `3dfx.h`/`fxdll.h` select `__stdcall` entry points that Mesa's
    cdecl pointers cannot call, and MSVC `__asm` fences. `compat-pe/sys/times.h`
    and `sys/param.h` map `fxos.c`'s `times()`/`HZ` to msvcrt `clock()`
    (the file's own WIN32 branch uses `clock()`); `getpid` on PE is msvcrt
    `_getpid` (linhwc.c `procHandle`, debug only).

## Upstream modifications

Zero-context hunks against the originals in the SHA256SUMS records. No
state-by-state reimplementation was added; the Linux module is unchanged.

| File and line | Reason |
| --- | --- |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx/tdfx_tex.c:762` | `tdfxChooseTextureFormat` returns `GLuint` as `dd.h:198` declares (r128 precedent); upstream's `gl_format` is a function-type mismatch under UBSan. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx/tdfx_span.c:1353` | Upstream bug: `driNewRenderbuffer` (`drirenderbuffer.c`) sets `InternalFormat` to the base format (`GL_RGB` for the 16-bit visual), so the test for `GL_RGBA` installed no colour spans on Banshee/Voodoo3 (NULL `PutRow`, crash in swrast `DrawPixels`). The test now accepts `_BaseFormat` RGBA or RGB. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx/tdfx_span.c:1369` | Same bug for depth: `InternalFormat` is `GL_DEPTH_COMPONENT`, never `..._COMPONENT16/24`; dispatch on `Format` (`MESA_FORMAT_Z16`/`Z24_S8`), as `r128_span.c:473-486`. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx/tdfx_span.c:1378` | Same bug for stencil (`GL_STENCIL_INDEX` vs `GL_STENCIL_INDEX8_EXT`); dispatch on `MESA_FORMAT_S8`. |
| `third_party/glide3x/glide3x/h5/glide3/src/gglide.c:20` | Dated change notice required by the 3dfx GLIDE General Public License section 3.2(d). |
| `third_party/glide3x/glide3x/h5/glide3/src/gglide.c:3153` | Upstream out-of-bounds: `_grBufferNumPending` loops from `MAX_BUFF_PENDING` over `bufferSwaps[MAX_BUFF_PENDING]` (`fxglide.h:1709`); starts at `MAX_BUFF_PENDING - 1`. Not fixed at the pinned upstream head. |
| `third_party/glide3x/glide3x/h5/glide3/src/gglide.c:3165` | Same loop, wrapped read pointer case. |
| `third_party/glide3x/glide3x/h5/glide3/src/gglide.c:3177` | Same loop, read pointer behind case. |
| `third_party/glide3x/glide3x/h5/glide3/src/gpci.c:20-23,28` | fx-tdfxall (2026-11-25): dated change notice required by the 3dfx GLIDE General Public License section 3.2(d). |
| `third_party/glide3x/glide3x/h5/glide3/src/gpci.c:1079` | fx-tdfxall: `_grSstDetectResources` tries `hwcInit(0x121a, 0x7)` after 0x9. Upstream probes only 0x9, 0x5 and 0x3 (original `gpci.c:1068-1070`), although `IS_NAPALM` (`minihwc.h:520-524`, `fxhal.h` 6..15, "H4+ 6-9") classifies 0x7 as VSA-100; the DDX (`tdfx.h:81`) and the Linux module (`drm_pciids.h:766`) list it. Identity only: 0x7 then runs Glide's unchanged Napalm programming. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx/tdfx_context.h:190` | fx-tdfxall: the fallback `PCI_CHIP_VOODOO4` is 0x0007, the DDX's value (`tdfx.h:81`), instead of a duplicate of `PCI_CHIP_VOODOO5` 0x0009; `TDFX_IS_NAPALM` now covers both. 0x0009 is unchanged. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx/tdfx_context.c:815` | fx-tdfxall: `tdfxInitGlide` accepts `PCI_CHIP_VOODOO4` with `PCI_CHIP_VOODOO5` (the v5 Glide library); upstream answered 0x0007, which its DDX passes as the DRI device ID (`tdfx_dri.c:300-302`), with "unrecognized 3dfx deviceID". |
| `third_party/glide3x/glide3x/h5/glide3/src/gpci.c:24-27` | fx-tdfxold (2026-11-25): dated change notice (licence section 3.2(d)) for the 0x4 probe. |
| `third_party/glide3x/glide3x/h5/glide3/src/gpci.c:1081` | fx-tdfxold: `_grSstDetectResources` also tries `hwcInit(0x121a, 0x4)` after 0x5. 0x4 is `SST_DEVICE_ID_H4` "Avenger low speed" (`fxhal.h:49`), which the same function's board switch already drives as two-TMU Voodoo3 silicon (`gpci.c:1172-1179`; `GR_HARDWARE` "Voodoo3", `diget.c:906-908`); the DDX lists it as `PCI_CHIP_VELOCITY`, card type `Voodoo3_Unknown` (`tdfx.h:79`, `tdfx_driver.c:157`) and the Linux module (`drm_pciids.h`) as a tdfx ID. Identity only. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx/tdfx_context.h:193-195` | fx-tdfxold: `PCI_CHIP_VELOCITY` 0x0004, the DDX's value (`tdfx.h:79`), in its own `#ifndef` block. `TDFX_IS_BANSHEE` (0x0003 only) and `TDFX_IS_NAPALM` are unchanged, so 0004 keeps two texture units and 9 levels, as Glide's `SST_DEVICE_ID_H4`. |
| `third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx/tdfx_context.c:811` | fx-tdfxold: `tdfxInitGlide` selects the Banshee/Voodoo3 library for `PCI_CHIP_VELOCITY`; upstream answered the DDX's DRI device ID 0x0004 with "unrecognized 3dfx deviceID". |

The three fx-tdfxall hunks and the fx-tdfxold hunks (0x4 probe, `PCI_CHIP_VELOCITY`) are identity-only and a lead decision
([fx-tdfxall](fx-tdfxall.md), [fx-tdfxold](fx-tdfxold.md)): without them a 0007 (or 0004) board keeps the f7-28
reduced backend and Mesa contexts use the software provider, which is the
upstream behaviour.

Not compiled (replaced by glue with the same exported functions):
`third_party/glide3x/swlibs/newpci/pcilib/fxlinux.c`, `swlibs/fxmisc/linutil.c`.
Generated files supplied statically (`sdk/mesa/drivers/tdfx/generated/`):
`fxinline.h` (the `offsetof` expressions `fxgasm.c` prints) and `fxbldno.h`
(the Makefile's `BUILD_NUMBER` 40404).

## Upstream leaks fixed in the glue (no upstream change)

DRI1 left these to process exit; a WGL process creates and destroys contexts.
`sdk/mesa/drivers/tdfx/tdfx.c`:

- `tdfxDestroyContext` never frees `Glide.State`, `Fog.Table`, the six
  vertex layouts (`tdfx_context.c:358,520,524`) or its option cache
  (`r128DestroyContext` calls `driDestroyOptionCache`). `retire_context` frees them.
- `tdfxDestroyContext` clears `glCtx->DriverCtx` before `_mesa_destroy_context`,
  so `tdfxDeleteTexture` skips `_mesa_delete_texture_object` for the proxy and
  default textures and for deleted textures still bound to a unit. The glue
  unbinds every unit while the driver context is live (Mesa's own
  `_mesa_reference_texobj` logic with an explicit context, so texture memory
  returns to the share group's heap through the original `tdfxDeleteTexture`)
  and its `DeleteTexture` hook deletes what remains afterwards.
- `tdfxTexImage1D/2D` allocate a `tdfxMipMapLevel` in every image's
  `DriverData` (`tdfx_tex.c:1337,1601`) and nothing frees it; the hook frees
  them when the texture object is deleted (a run-time leak for programs that
  create and delete textures).

Upstream limitation kept: `tdfxDDReadBuffer` is empty (`tdfx_state.c:1057`,
`/* XXX ??? */`): reads follow the draw buffer. `glReadBuffer(GL_FRONT)` while
drawing to `GL_BACK` reads the back buffer with the front pitch, as on Linux.

## Verification boundary

`tests/host/test_mesa_tdfx.py` (Linux module id table and version, layouts
for Banshee/Voodoo3/VSA-100 up to 1600x1200x32, transport chunking/NOPs/
restoration/busy/stall against an independent chip model, hostile verifier
streams, then the real Mesa tdfx + Glide chain on all four chip/depth
combinations: Q3 blend/depth/multitexture states, 10 GPU frames, swap and
PRESENT blits executed by the model, DrawPixels/ReadPixels through the LFB
image and the tiled transfer) and `tests/host/test_mesa_tdfx_wgl.py`
(production WGL front end, shared contexts with retirement, the Half-Life
`hw.dll` H1 harness `mesa_hlgl.inc` on Voodoo3 16 bpp, VSA-100 32 and 16 bpp
and Banshee 16 bpp: hardware path, zero fallback, zero software spans, no
rejected submission, software provider when unqualified). Both run under
ASan/UBSan/LSan and the independent UBSan tier. The chip model executes 2D
blits, packet-5 writes with byte-disable masks and register writes; it does
not rasterize. Host evidence is not raster, timing, mode or hardware
qualification. Exact commands and results: `build/codex/mesatdfx-report.md`.

Open: the 2D engine is still the Haiku-derived `tdfx/engine.c`; porting the
xf86-video-tdfx 1.5.0 DDX (mode setting, XAA 2D, cursor, DPMS) onto
`drivers/video/xddx` as the S3 ViRGE and Savage ports did is a separate item.
