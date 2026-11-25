# Glide3x sst1/cvg — changes to upstream (fx-voodoo12 round 2)

Source: sezero/glide commit `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`, vendored byte for byte in
`third_party/glide3x` (hashes in `third_party/glide3x/SHA256SUMS`, provenance in
`third_party/glide3x/UPSTREAM.json`). No vendored byte differs from upstream.

The CiukiOS Voodoo Graphics (121a:0001) and Voodoo2 (121a:0002) GL modules link Glide3x sst1 and cvg
as clients of the kernel owner of the board (`docs/design/f7-family-3dfx-voodoo.md`, "fx-voodoo12",
owner decision 1 of 2026-11-25: a CiukiOS seam in Glide3x's store macros plus a kernel
verifier/replayer). The listed changes below are unified diffs in `patches/`, applied exactly
(`patch --fuzz=0`) by `recipe.py` (`PATCHES`, `patched()`) to copies in
`build/external/glide3x-ciuki/`, which the builds compile instead of the vendored files (the
convention of `sdk/gallium/build.py` and `third_party/mesa-21.3.9/PATCHES.md`).

## Licence notice (GLIDE General Public License, section 3.2)

Section 3.2(d) of the 3DFX GLIDE Source Code General Public License (`third_party/glide3x/LICENSE`)
reads: "You must cause the modified files of the Derivative Work to carry prominent notices stating
that you changed the files and the date of any change." Every patch therefore inserts, as the first
lines of the modified file, a notice naming the change, its date (2026-11-25) and this list. The
other conditions of 3.2 are kept: the copyright notices and the licence text stay intact
(3.2(a)-(c)), the derivative work is under the same licence at no charge (3.2(e)), and the GLIDE
trademark is not used for it (3.2(f)). The glue files in this directory are CiukiOS code (MIT) that
calls Glide; they are not modified Glide files.

## Changes to upstream files

| Patch | File | Change | Why |
| --- | --- | --- | --- |
| `0001-sst1-store-seam.patch` | `glide3x/sst1/incsrc/sst.h:1042-1047` | Under `CIUKI_GLIDE_SEAM`, `GET`, `GET16`, `SET`, `SET16`, `SETF` become `CIUKI_GLIDE_GET/SET/SETF` (`ciuki_glide_seam.h`): calls into the glue with the lvalue's address and size. Without the define the upstream macros are unchanged. | Glide sst1 writes registers, LFB and texture space of the board directly through these macros (`fxglide.h` `GR_SET`/`GR_GET`, `gtexdl.c`, `glfb.c`); on CiukiOS the board belongs to the kernel, which verifies every store (`voodoo_verify.h`). |
| `0002-cvg-store-seam.patch` | `glide3x/cvg/incsrc/fxhal.h:110-116` | The same for `GET8`, `GET16`, `GET`, `SET8`, `SET16`, `SET`, `SETF`. | Glide cvg writes its command-FIFO packets (`fxglide.h` `REG_GROUP_*`, `STORE_FIFO*`, `TRI_*`, `FIFO_LINEAR_WRITE_*`, `fifo.c` wrap jump) and reads the read pointer and status through these macros. |
| `0003-sst1-lfb-window.patch` | `glide3x/sst1/glide3/src/glfb.c` `grLfbLock`, `grLfbUnlock` | `grLfbLock` calls `ciuki_glide_lfb_allowed` before any register write (a refusal returns `FXFALSE`) and `ciuki_glide_lfb_locked` with its result; `grLfbUnlock` calls `ciuki_glide_lfb_unlock`. | `grLfbLock` hands the application `gc->lfb_ptr`, which it reads and writes with plain loads and stores, not through the macros (Mesa's `drivers/glide/fxddspan.c` spans, `fxdd.c`). The glue keeps that pointer's memory equal to the locked buffer (read back through the kernel) and sends the stores made through it as verified LFB records. |
| `0004-cvg-lfb-window.patch` | `glide3x/cvg/glide3/src/glfb.c` `grLfbLock`, `grLfbUnlock` | The same; the hooks also receive `fifoLfbP` (the command-FIFO path of `grLfbWriteRegion`/`grLfbReadRegion`): its write locks store packets and are ignored, its read lock reads the window. | As 0003. |

The first two patches are the change the fx-voodoo12 contract lists ("Seam, verifier and replayer");
the LFB window hooks are the route for the one store path that does not use the macros (see "Store
paths" below).

## Store paths of Glide3x sst1/cvg and how each is routed

| Path (upstream) | sst1 | cvg | Route |
| --- | --- | --- | --- |
| Register stores: `GR_SET`/`GR_SETF`/`GR_SET16` (`fxglide.h`) | `SET` to `hw->reg` | `STORE_FIFO*` packet 1/4 into the ring | sst1: RECORDS; cvg: ring → PACKETS |
| Triangle setup (`gxdraw.c`, `gdraw.c`, `gstrip.c`, `distrip.c`; C setup, `USE_X86` unset) | `GR_SETF` to vertex registers | `TRI_*` packet 3 into the ring | as above |
| Texture download (`gtexdl.c`, cvg `xtexdl.c`) | `GR_SET` to `tex_ptr` space | `LINEAR_WRITE_*` packet 5 (texture port) | sst1: RECORDS (texture space); cvg: PACKETS |
| Packer-bug workaround (sst1 `fxglide.h:1243-1290` `PACKER_WORKAROUND`, address from `disst.c:124-126`) | `GR_SET` of 0 to texture space with TMU select 3, LOD 1 (no TMU decodes it) | none | RECORDS; the verifier accepts exactly this select-3 texture store (`voodoo_verify.c` `check_tex`) |
| Swap-pending bookkeeping (cvg `gglide.c:1019-1031`) | — | a "naked" `SET(hw->swapbufferCMD)` beside the FIFO packet, so that status counts the pending swap | absorbed by the glue (it answers status with no swap pending); the swap is the packet |
| Command-FIFO wrap (cvg `fifo.c` `_FifoMakeRoom`) | — | `SET` of the jump header at the ring end | consumed by the kernel verifier (Glide's final local jump); the next read of `cmdFifoReadPtr` answers the jump's position, then the ring start (`fifo.c:574-620` counts a lap only when the pointer moves backwards) |
| `grLfbWriteRegion` (`glfb.c`) | `GR_SET`/`GR_SET16` through the lock pointer | packet 5 (3D LFB) with `fifoLfbP` | sst1: exact LFB records from the seam; cvg: PACKETS |
| `grLfbLock` pointer, application stores (`fxddspan.c`, `fxdd.c`) | plain stores | plain stores | LFB window comparison → LFB RECORDS (0003/0004) |
| `grLfbLock` pointer, loads, and `grLfbReadRegion` (`glfb.c`, raw loads; cvg's read lock under `fifoLfbP` too) | plain loads | plain loads | window filled by `CM_VOODOO_READ_BUFFER` |
| Register loads `GR_GET`/`GET` (status, `vRetrace`, `hvRetrace`, `cmdFifoReadPtr`, `cmdFifoDepth`, `cmdFifoHoles`, statistics counters) | `GET` | `GET` | answered by the glue (`glue.c` `register_load`) |
| Splash and shameless plug (`gsplash.c`, `gbanner.c`) | the paths above | the paths above | as above (`FX_GLIDE_NO_SPLASH` set in the host tests) |
| Init library stores (`sst1/init`, `cvg/init`: `ISET`/`IGET`, PCI configuration) | not compiled | not compiled | the kernel owner's sequences, reached by `QUERY`/`OPEN`/`RELAY`/`GAMMA`/`IDLE`/`CLOSE` (`init_sst1.c`, `init_cvg.c`) |

Every other access to the board window faults: the module reserves the 16 MiB window with only the
cvg ring (2-4 MiB) and the LFB window (4-6 MiB) accessible (`glue.h`), and the host tests map it
that way.

## Build-time adaptations (outside the vendored bytes)

- `recipe.py`: the object lists and `CDEFS` of both `Makefile.linux` (cross-checked by `check()`),
  `-D__linux__` on every target (as the h5 recipe), `CIUKI_GLIDE_SEAM` and `CIUKI_GLIDE_<CHIP>`.
- `generated/<chip>/fxinline.h`: the header `fxgasm -inline` prints, as offsetof/sizeof
  expressions.
- `platform.h`: force-included; removes `_MSC_VER` and defines `__unix__` so the PE build keeps
  Glide's cdecl gcc paths (as `sdk/mesa/drivers/tdfx/glide_platform.h`).
- Not compiled: `sst1/init/{init,vgdrvr}.c`, `sst1/init/initvg/*.c`, `cvg/init/*.c` except
  `gdebug.c`, `swlibs/newpci/pcilib/*.c` (replaced by `init_sst1.c`, `init_cvg.c`).
