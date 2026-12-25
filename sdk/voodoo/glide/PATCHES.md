# Glide3x and Glide2x sst1/cvg — changes to upstream (fx-voodoo12 rounds 2-4)

## fx-tdfxfin Part 13: sst1 write-region lock and retired operands (2026-12-21)

The pin and the vendored files/hashes are unchanged.

| Patch | Change in this part |
| --- | --- |
| 0003, 0007 | Regenerated. sst1 `grLfbWriteRegion` brackets its own `grLfbLock`/`grLfbUnlock` with `ciuki_glide_lfb_region(1)`/`(0)`, and the lock hooks receive `ciuki_glide_lfb_in_region()` where they received 0: the region's lock is marked as cvg's `fifoLfbP` marks the region paths of patches 0004/0008. Its pointer never reaches the application, so the glue does not count the lock and keeps its stores buffered as records in program order instead of one RECORDS call per store (about 150k for a full-screen region before, review r1 finding 18). While an application lock is held, the stores go out once at the region's end, before the application's next trapped access. The notices carry "revised 2026-12-21" and name Part 13. |

The glue's `grLfbUnlock` hook also asks the kernel for the first trapped
operand it retired during the lock (`CM_VOODOO_LFB_CHECK`, voodoo_wire.h):
under the Windows 98 rule of `ciuki/user_trap.h` an operand the owner
refuses is dropped (a load reads 0) and the program keeps running, and the
session reports the failure at the unlock (review r1 finding 4).
`tests/host/voodoo_glide_test.c` `scenario_locks` items 13 and 14 cover
both changes.

## fx-tdfxfin Part 11: trapped returned-pointer LFB (2026-12-21)

The original pin remains 2f226f0f9225ce8ee83e6a4a7042981e719d19ee and the
vendored files/hashes are unchanged. `grLfbLock` hands the application
Glide's own `lfb_ptr`; on CiukiOS that pointer now addresses the board
window's LFB range, which the module leaves reserved without access and the
session registers with the kernel (`CM_VOODOO_LFB_TRAP`). Every load and
store the application makes there faults, and the kernel executes the
faulting instruction on the board one exact operand at a time in the
processor's order (`src/kernel/include/ciuki/user_trap.h`,
`src/kernel/vm/user_trap.c`, `voodoo_owner_lfb_operand`). The glue's RAM
window, its baselines, sentinels and final-value comparison are removed.

| Patch | Change in this part |
| --- | --- |
| 0003, 0004, 0007, 0008 | Regenerated: the refusal hook `ciuki_glide_lfb_allowed` is gone (upstream decides every lock); the lock/unlock hooks only tell the glue that a lock begins and ends, so it sends everything Glide produced before the pointer is used and, while a lock is held, sends each Glide store at once. The notices carry "revised 2026-12-21". |
| 0010, 0011 | Removed. The upstream CVG behaviour returns: Glide3 refuses an application's raw read lock of the third colour buffer, Glide2 grants it, and `grLfbReadRegion` applies its own tile correction (`swapP`) to what the hardware returns. The kernel's own `CM_VOODOO_READ_BUFFER` keeps its separate correction for the window copies. |

Glide's own LFB accesses through the store seam are exact too: a store is
an LFB RECORD of its width (an odd width or alignment is one
`CM_VOODOO_LFB_ACCESS`), a load is one `CM_VOODOO_LFB_ACCESS` after the
stream before it reached the board. Upstream reads the region path through
plain dereferences in places (sst1 `glfb.c:953`); those fault and execute
as the application's do. A pointer used after `grLfbUnlock` (outside
Glide's contract, Glide 3.0 Reference Manual, `grLfbUnlock`) still reaches
the board in instruction order but is not ordered against Glide stores
buffered after the unlock. Sources, the executor's coverage and the
instructions it does not execute are recorded in
`docs/design/f7-family-3dfx-voodoo.md`, Part 11.

## fx-tdfxfin Part 10: private copied access boundary

No additional vendor-byte or generated-view change. The kernel's private
LFB access request retains individual admitted transactions and snapshots
both original protected origins. Its existing record/packet verifier now
checks actual participating physical rows. Native actual-init adapters and
binding fixtures cover the boundary; the game's returned-pointer window
still uses final-value comparison. No exact pointer-interception claim is
made. Sources and implementation details are recorded in
`docs/design/tdfx-ddx-port.md`, Part 10.

## fx-tdfxfin Part 9: real monitor reports and triple-color copies (2026-12-21)

The original pin remains 2f226f0f9225ce8ee83e6a4a7042981e719d19ee.
The original vendored files/hashes are unchanged. Each new generated view
has the dated notice required by the GLIDE license, section 3.2(d).

| Patch | Original file | Adaptation |
| --- | --- | --- |
| 0009 | glide2x/sst1/glide/src/gsst.c | Under CIUKI_GLIDE_SEAM, allow the original triple-buffer caller to reach the original selector/video/storage and corrected copied reads, then cache the actual owned counts (including overrides). Other platform builds retain the original branch. |
| 0010 | glide3x/cvg/glide3/src/glfb.c (after 0004) | Removed in Part 11 (the upstream refusal and region correction return). |
| 0011 | glide2x/cvg/glide/src/glfb.c (after 0008) | Removed in Part 11. |
| 0012 | glide3x/sst1/glide3/src/gsst.c | Cache the actual owned counts after the complete original video entry. |
| 0013 | glide3x/cvg/glide3/src/gsst.c | Cache actual owned counts and initialize the original physical-buffer bookkeeping from the completed display selector rather than assuming color 0 is displayed. |
| 0014 | glide2x/cvg/glide/src/gsst.c | Apply the same actual-count and completed-selector adaptation for Glide 2. |

Platform `init_sst1.c` forwards actual color/auxiliary counts instead of
discarding them. `init_cvg.c` reports each logical board's actual original
monitor result and DAC. OPEN normalizes the selected physical endpoint to
logical zero before any client command, so the complete original Glide
caller uses the connected master while its ring/LFB virtual window and
single owner session remain coherent. Only the original monitor result
(or its original user override) can select a peer. No extra peer RAM is
committed; both PCI domains remain independently reserved.

The private count/selector accessors report the completed OPEN result. Triple
swaps can remain pending after engine idle (SST-1 specification, sections
5.1, 5.24 and 6.22). OPEN and copied reads therefore poll the actual pending
counter with the existing deadline/read cap, checking both participating
display selectors. A failed completion loses the session and returns the
relay; an unresolved pair retains both claims. No ring command is inserted
before the new session's ring cursor is published.

Native fixtures link all four actual init adapters to the owner, test
monitor combinations, overrides and disabled SLI, triple storage and the
physical third-color read inversion, and audit raw kernel/client symbols.
All four complete original Glide session fixtures also compile/link a triple
open, six clear/swap/read cycles, raw read lock and close; their i386
execution remains an external gate, distinct from the native adapter tests.
Complete original Glide/fxMesa i386 sessions still require the lead rerun.
Arbitrary returned-pointer events remain incomplete; no exactness or
lane-completion claim follows from corrected region/read-lock contents.

## fx-tdfxfin Part 8: paired discovery and video results (2026-12-21)

The pinned original files and existing patch hunks are unchanged. Platform
init adapters expose the physical pair discovered by the kernel: CVG has
two distinct virtual board identities, and SST-1's logical init device
reports SLI. The reservation grows to 32 MiB of virtual address space;
only the existing 6 MiB master ring/LFB range is committed. Slave FIFO
loads cross the same seam and receive the completed all-die reader result.
No process hardware mapping or new committed peer RAM is introduced.

OPEN_VIDEO executes both original video entries and paired setup as one
owner transaction. CVG's second original video caller supplies the same
raw input through PAIR_VIDEO, which compares every input byte against
the owned copy and consumes that peer's actual result after an idle proof.
The original SLI caller uses PAIR_READY and validates both identities;
it no longer returns an unconditional false. Query and OPEN now transport
all 164 literal setting names from the original initialization closure,
including process/registry overrides during first discovery. CVG receives
the actual original tile count rather than inferring it from a packed
buffer spacing. Native four-client adapters and paired owner fixtures
cover these paths; full i386 GL/game sessions require the lead rerun.

Optional monitor-master selection, SST-1 triple-buffer storage and the
other open obligations in the Part 8 report remain incomplete. The
returned-pointer LFB mechanism still compares final values; no exact
access-event claim is added.

## fx-tdfxfin Part 6: original video callers (2026-12-21)

`init_sst1.c`/`init_cvg.c` now serialize raw resolution/refresh ordinals
and every field of the original alternate-timing types. `glue.c` copies
all 75 original video setting names (generated from the same pinned
Glide3x video units), resolved through the existing environment/registry/
file precedence, plus the original INI text. The private OPEN_VIDEO
request reaches the complete original kernel entries. Client timing
normalizers are removed. CFG-only files are forwarded without selecting a
custom DAC. Native four-client, kernel binding and complete module/DLL
build fixtures cover this platform bridge; no additional upstream patch
or vendored-byte change. See `third_party/glide3x/ciuki/PATCHES.md` Part 6
for lifetime, validation and the remaining code obligations.

## fx-tdfxfin Part 5: original scalar/RGB gamma callers (2026-12-21)

`init_sst1.c` and `init_cvg.c` now forward application gamma entry points
through the private copied `CM_VOODOO_GAMMA_VALUE` request. Complete original
Gamma/GammaRGB bodies already retained in the kernel perform their original
arithmetic and override policy (same pinned gamma.c files as below).
`glue.c` resolves and copies the original process/registry/file strings,
keeps their original first-use lifetime across session reopen, and imports
the actual loaded control points for partial table updates. SST-1 RGB does
not consume scalar's settings cache. No client gamma approximation or
handwritten override policy remains. Record bounds/nonfinite inputs are
checked independently in the kernel. The private wire header is never
installed; the installed SDK and mandatory module exports are unchanged.
Native four-client fixtures cover the actual adapters/transport/owner;
existing target compiler/DLL and kernel no-FPU audits remain in force.
No additional upstream patch, vendored byte or source license changes.

## fx-tdfxfin Part 2: select the configured client before DAC detection

Front attach now uses the private `CM_VOODOO_IDENTITY` request, which reads
only the binding's recorded PCI identity. It loads no DLL or custom file
and performs no hardware access in DllMain. The first export still loads
the matching original Glide client, whose existing INI discovery and
copied QUERY_INI/OPEN_INI path then detect/program the DAC.

OpenGL preselection similarly loads the matching chip module from identity
first. Its private `glCiukiVoodooQuery` procedure uses the module's actual
INI-aware Glide query before publishing adapter memory. Temporary parser,
binding and RAM-window resources are retired; a live context is not rebound.
The mandatory module export table and public SDK are unchanged. This
supersedes the missing-custom-only-preselection statements below; exact
LFB access events and the remaining whole-source initialization stay open.

The Mesa 6.2.1 module recipe compiles these private glue units as C17 on
host and PE, retaining GNU C99 for upstream Glide. This supplies the C11
`max_align_t` required by the original-parser adapter. A compile/link-only
registry-fixture gate runs for both chips even when i386 adapter execution
is skipped; live-session query preservation is checked by the full runtime
registry fixtures outside the sandbox.

Continuation 11 compiles both complete original non-Linux parser variants
and the complete DAC interpreter/search through
[`third_party/glide3x/ciuki/PATCHES.md`](../../../third_party/glide3x/ciuki/PATCHES.md).
The recipe adds `ini.c` to all four clients; it supplies the file setting
fallback after the process environment/CVG registry. For original SST-1
units only, `environment_sst1.h` redirects `getenv` after the CRT's real
declaration, preserving PE import/calling conventions. The source seam
patches below and all original bytes remain unchanged. Production custom
DAC bring-up remains an explicit integration gap, not a successful stub.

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
| `0003-sst1-lfb-window.patch` | `glide3x/sst1/glide3/src/glfb.c` `grLfbLock`, `grLfbUnlock`, `grLfbWriteRegion` | `grLfbLock` calls `ciuki_glide_lfb_locked` with its result; `grLfbUnlock` calls `ciuki_glide_lfb_unlock` (Part 11: no refusal hook). Part 13: `grLfbWriteRegion` marks its own lock (`ciuki_glide_lfb_region`), which the hooks pass as their `fifo_path`, as 0004 passes `fifoLfbP`. | `grLfbLock` hands the application `gc->lfb_ptr`, which it reads and writes with plain loads and stores, not through the macros (Mesa's `drivers/glide/fxddspan.c` spans, `fxdd.c`). Part 11: those accesses fault in the reserved LFB range and the kernel executes them on the board; the hooks only order Glide's own stores around the lock. |
| `0004-cvg-lfb-window.patch` | `glide3x/cvg/glide3/src/glfb.c` `grLfbLock`, `grLfbUnlock` | The same; the hooks also receive `fifoLfbP` (the command-FIFO path of `grLfbWriteRegion`/`grLfbReadRegion`), whose locks Glide uses internally and the glue does not count. | As 0003. |
| `0005-g2-sst1-store-seam.patch` (2026-11-26, round 3) | `glide2x/sst1/incsrc/sst.h:1043-1047` | As 0001 on the Glide2x sst1 tree. | Glide 2 API for Glide games (`glide2x.dll`): the same board access. |
| `0006-g2-cvg-store-seam.patch` (round 3) | `glide2x/cvg/incsrc/fxhal.h:110-116` | As 0002 on the Glide2x cvg tree. | As 0005. |
| `0007-g2-sst1-lfb-window.patch` (round 3) | `glide2x/sst1/glide/src/glfb.c` `grLfbLock`, `grLfbUnlock`, `grLfbWriteRegion` | As 0003. | As 0003. |
| `0008-g2-cvg-lfb-window.patch` (round 3) | `glide2x/cvg/glide/src/glfb.c` `grLfbLock`, `grLfbUnlock` | As 0004 (with `fifoLfbP`). | As 0003. |

Patches 0005-0008 carry the dated notice of 2026-11-26 (round 3) in the changed copies; the Glide2x files are vendored from
the same commit (`third_party/glide3x/glide2x`, hashes in `SHA256SUMS`).

The first two patches are the change the fx-voodoo12 contract lists ("Seam, verifier and replayer");
the LFB window hooks are the route for the one store path that does not use the macros (see "Store
paths" below).

## Store paths of Glide3x sst1/cvg and how each is routed

Continuation 12: files with original custom DAC programs retain their
immutable source text in the client cache. Before board detection or OPEN,
the actual glue sends the private copied QUERY_INI/OPEN_INI record. The
kernel parses it independently and executes the original complete DAC
transactions (`third_party/glide3x/ciuki/PATCHES.md`). Ordinary files
containing only settings keep the established QUERY/OPEN path. This adds
no new hunk to the original client sources and no process MMIO mapping.
The front/capability probe still detects through ordinary QUERY before
the per-chip client loads; a DAC that requires the custom program even
for detection still needs that selection path connected.

| Path (upstream) | sst1 | cvg | Route |
| --- | --- | --- | --- |
| Register stores: `GR_SET`/`GR_SETF`/`GR_SET16` (`fxglide.h`) | `SET` to `hw->reg` | `STORE_FIFO*` packet 1/4 into the ring | sst1: RECORDS; cvg: ring → PACKETS |
| Triangle setup (`gxdraw.c`, `gdraw.c`, `gstrip.c`, `distrip.c`; C setup, `USE_X86` unset) | `GR_SETF` to vertex registers | `TRI_*` packet 3 into the ring | as above |
| Texture download (`gtexdl.c`, cvg `xtexdl.c`) | `GR_SET` to `tex_ptr` space | `LINEAR_WRITE_*` packet 5 (texture port) | sst1: RECORDS (texture space); cvg: PACKETS |
| Packer-bug workaround (sst1 `fxglide.h:1243-1290` `PACKER_WORKAROUND`, address from `disst.c:124-126`) | `GR_SET` of 0 to texture space with TMU select 3, LOD 1 (no TMU decodes it) | none | RECORDS; the verifier accepts exactly this select-3 texture store (`voodoo_verify.c` `check_tex`) |
| Swap-pending bookkeeping (cvg `gglide.c:1019-1031`) | — | a "naked" `SET(hw->swapbufferCMD)` beside the FIFO packet, so that status counts the pending swap | absorbed by the glue (it answers status with no swap pending); the swap is the packet |
| Command-FIFO wrap (cvg `fifo.c` `_FifoMakeRoom`) | — | `SET` of the jump header at the ring end | consumed by the kernel verifier (Glide's final local jump); the next read of `cmdFifoReadPtr` answers the jump's position, then the ring start (`fifo.c:574-620` counts a lap only when the pointer moves backwards) |
| `grLfbWriteRegion` (`glfb.c`) | `GR_SET`/`GR_SET16` through the lock pointer | packet 5 (3D LFB) with `fifoLfbP` | sst1: exact LFB records from the seam; cvg: PACKETS |
| `grLfbLock` pointer, application stores (`fxddspan.c`, `fxdd.c`) | plain stores | plain stores | Part 11: page fault in the reserved LFB range, executed by the kernel (`user_trap.c`), one exact operand each |
| `grLfbLock` pointer, loads, and `grLfbReadRegion` (`glfb.c`, raw loads; cvg's read lock under `fifoLfbP` too) | plain loads | plain loads | Part 11: the same trapped execution (seam `GET`s: `CM_VOODOO_LFB_ACCESS`) |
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

## Round 3 (2026-11-26): every LFB lock type, Glide2x, the game DLLs

- **LFB locks** (`glue.c`, "write-lock baselines"): every lock Glide accepts is reproduced through the window copy path.
  A write lock's window starts as a baseline; the units that differ from it are sent as LFB records with the lock's
  `lfbMode`, so the board converts them as it converts the application's stores. Raw stores: the baseline is the store
  the board turns into the pixel it holds (exact for 565, 888, 8888, the depth halves and ZA16; for 555/1555 colours a
  pixel whose 6-bit green has unequal top and bottom bits has no such store, and the nearest one is used: an
  application store of exactly that value is not sent and the pixel stays one green step away). Pixel-pipeline stores:
  per-lock pseudo-random sentinels (a written unit equal to its sentinel is missed: 2^-16 per pixel for 16-bit formats,
  2^-32 for 32-bit formats), or the chroma key when keying is on and the format can express it (exact: such a store
  fails the chroma test). The only refusal: a second lock held at the same time on another buffer or origin (Glide
  gives both the same pointer). The verifier (`voodoo_verify.c` `check_lfb`) refuses LFB stores that would reach the
  aux buffer when the session has none (depth formats, alpha with alpha planes, pipeline `ZAWRMASK`) and pipeline
  stores with an fbzMode draw buffer other than front/back.
- **Glide2x builds** (`recipe.py` chips `g2-sst1`, `g2-cvg`): the upstream `Makefile.linux` objects and `CDEFS`
  (USE_X86 unset), the same glue; `init_sst1.c` supplies Glide2x sst1's `cpudtect.asm` routines (`_cpu_detect_asm`,
  `single/double_precision_asm`) in C, `init_cvg.c` the `pciLinearRangeSetPermission` that Glide2x cvg's `grHints`
  calls, and the Glide2x `sst1InitCmdFifo` prototype.
- **Game DLLs** (`dll.py`, `dll.c`, `front.c`, `pe_crt.c`, `platform_dll.h`): `glide3x-voodoo1.dll`,
  `glide3x-voodoo2.dll`, `glide2x-voodoo1.dll`, `glide2x-voodoo2.dll` (FX_CALL `__stdcall`, the API exported under the
  decorated names MSVC gives 3dfx's `Makefile.win32` builds, e.g. `_grDrawTriangle@12`), and the front DLLs
  `glide3x.dll`/`glide2x.dll` that load the build of the board `CM_VOODOO_QUERY` names at the first call.
  Without a board the front refuses `DLL_PROCESS_ATTACH` (fx-hlupd12u): `LoadLibrary("glide2x")` fails and so does a
  module importing it, as on a Windows 9x machine where no 3dfx kit was installed (`docs/validation/fx-hlupd12u.md`).
- **Environment** (`glue.c` `cm_voodoo_glide_getenv`, `init_cvg.c`): cvg's `sst1InitGetenv` order (environment, then
  `HKLM\Software\3Dfx Interactive\Voodoo2\Glide`, then `...\Voodoo2`; `parse.c:1100-1145`), the refresh
  selection of `sst1InitFindVideoTimingStruct` with `SSTV2_SCREENREZ`, `SSTV2_SCREENREFRESH` and `SSTV2_REFRESH_<res>`
  (`video.c:1021-1245`) before the OPEN, and `SSTV2_*GAMMA` through the same order. Voodoo Graphics' init library has
  no registry path; its glue stays environment-only.
- **Window copy** (round 4, 2026-11-26; `window.c`, `window.h`, `dll.c`, `dll.py`; no upstream file changed): a
  session the kernel runs without the pass-through relay (refused at `grSstWinOpen`, revoked by the desktop, or
  released by the program) has each frame copied into the game's window after `grBufferSwap`: the front buffer
  through `CM_VOODOO_READ_BUFFER`, widened from RGB565 as Mesa's `xm_api.c` `FXgetImage`, stretched over the client
  area with gdi32 `StretchDIBits`. The per-chip DLLs export `grSstWinOpen`, `grBufferSwap` and `grSstWinClose` as
  module-definition aliases of `cg_window_*` wrappers that call Glide's own function (`dll.py` `WRAPPED`); a NULL
  `hWnd` is the active window, as Glide defines it (`glide3x/sst1/init/init.c:416-419`, `glide3x/h5/glide3/src/
  gsst.c:1449`). The relay is asked for again when the window is activated and the program's own last request was
  the board's output (Windows 9x: `grSstControl(GR_CONTROL_ACTIVATE)` / `grEnable(GR_PASSTHRU)` on activation). The
  glue's `cm_voodoo_glide_flush` now also refreshes the relay state (`CM_VOODOO_QUERY`), so the OpenGL modules see a
  revoke too.
