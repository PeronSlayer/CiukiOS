# S3 ViRGE 3D: pre-implementation source and integration audit (f7-32)

Research attempt: 2026-10-26 (`date` checked on the workstation).
Directive: [f7-32](../directives/f7-32-s3-virge.md), with the binding
[f7-20 family model, sections A–G](f7-3d-acceleration-contract.md).

**Status: blocked at the source gate; this is not a completed register
programming design or a hardware qualification record.** No 3D register
encodings, backend, fake ViRGE engine or capability claims have been added.
The existing descriptor remains `R3D_NOT_IMPLEMENTED`. The design below
distinguishes repository facts, requirements already fixed by the directive,
and questions that require the unavailable primary-source bytes.

## Source acquisition and provenance

The required destination is `build/downloads/f7-sources/virge/`. The initial
worktree's `build/downloads` symlink targeted a read-only directory outside
the sandbox. It was replaced with a directory local to this worktree; no
shared download was changed. Each of the following four independent `curl`
attempts failed with exit 6 (host name resolution). No downloaded bytes are
present and no independently calculated source SHA-256 is available.

| Required primary source | Expected SHA-256 supplied by the directive | Read/verification status |
| --- | --- | --- |
| [S3 ViRGE databook, August 1996](https://vgamuseum.info/images/doc/s3/virge.pdf) | `9178eb4f908b709c34e7245c048c99413741ab42a8605cc03b92d4ad0318d34f` | Not downloaded or independently hashed. The web reader rejects the 10,698,405-byte PDF as too large. |
| [Preliminary 86c325 databook](https://vgamuseum.info/images/doc/s3/old/86c325_virge_manual_preliminary.pdf) | Not specified | Not downloaded; web reader also cannot retrieve it. |
| [MesaLib 6.5.3 archive](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz) | `4818e4bad10155dcf0507c5290aec38e21aa029a260fd272754baddf23a06caf` | Archive index accessible on the web; archive bytes unavailable. |
| [X.Org xf86-video-s3virge 1.11.1 archive](https://www.x.org/releases/individual/driver/xf86-video-s3virge-1.11.1.tar.bz2) | Must be calculated from the download | Archive bytes unavailable. Version selected for acquisition, not yet a verified pin. |

Attempts to read upstream Mesa/X.Org raw source through freedesktop.org's
web interfaces also failed. Searches of the shared source cache found Mesa
7.7 and 7.11.2, neither providing the required pinned `s3v` source tree.
No ViRGE programming document was located in the worktree's `third_party/`
file inventory. The proprietary driver pack must be checked by the lead if
it exists elsewhere; no proprietary material was copied or redistributed.

The read-only Windows 98 Resource Kit was consulted at
`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc24_3.htm:202–212`
(Display Driver Overview). Its DIB-engine/minidriver fallback description
supports retaining the generic software path while family acceleration is
unavailable. It is not a source for S3d registers. The text remains outside
the tracked tree.

## Exact device scope and current behavior

The authoritative match table is
`src/kernel/drivers/video/s3virge/engine.c:101–105`, with the identity predicate
at lines 22–26: vendor `5333`, display class `03`, and exactly these devices.
The names below follow the directive; per-chip 3D limits remain unverified.

| PCI ID | Family/revision group | 3D limit established in this work |
| --- | --- | --- |
| `5333:5631` | ViRGE | None |
| `5333:883d` | ViRGE/VX | None |
| `5333:8a01` | ViRGE/DX or GX | None; the shared ID does not establish revision equivalence |
| `5333:8a10` | ViRGE/GX2 | None |
| `5333:8c01` | ViRGE/MX | None |
| `5333:8c03` | ViRGE/MX+ | None |

`engine.c:19–21` records potential one-unit/256-size research metadata,
not application capabilities. Neither those values nor the original-chip
databook establish the later revisions' supported limits.

The current 2D mode predicate (`engine.c:28–35`) accepts RGB565 only, with
an eight-byte-aligned pitch. `firmware()` (lines 36–50) verifies the firmware
mode, pitch, linear framebuffer, zero panning and STREAMS exclusion. Retain
these restrictions. Do not add XRGB8888 scanout as a side effect of 3D work.

The 2D path already has revision-dependent FIFO handling
(`engine.c:51–58`), bounded waits (`s3legacy/engine.c:34–60`), and CPU-safe
idle/drain tracking (`s3legacy/engine.c:61–84`). These facts identify the
existing owner to reuse; they do not establish that a 2D FIFO reservation
alone is sufficient for a particular 3D register transaction.

The MMIO mapping is owned at framebuffer physical base plus `0x1000000`,
size `0x10000` (`s3legacy/platform.c:75–94`). The cursor page is separately
claimed below the 4 MiB ceiling (lines 95–107). A new heap cannot reuse
scanout or that cursor page. `s3legacy/private.h:88–112` generates the
registration/start/record adapters. An owner-specific 3D record callback
and stop/loss callback will be needed; generic code must remain name-free.

## Design requirements fixed before the register audit

The implementation must follow `render3d_backend` in `render3d.h:160` and
reuse service-owned contexts, canonical shadows, generation/ordinal fences,
resource pinning and texture eviction (`render3d.c:145–180,250–280,370–409`).
Do not copy those services into the family driver. `render3d_native_init()`
in `render3d_native.c:9–27` already selects the bound descriptor and falls
back when the owner cannot attach.

Use CPU MMIO submission only. No DMA, bus mastering, clocks, PLL, memory
controller, scanout, panning or STREAMS writes are authorized. Do not infer
S3d command words, plane formats or interpolation arithmetic from Savage's
BCI packets: Savage supplies ownership/qualification structure only.

Allocate guarded, page-aligned color, D16 and texture storage exclusively
inside a registry-claimed disjoint heap. Exclude every live reservation
page-wise, including cursor/firmware regions and scanout. Require at least
256 KiB for textures. Reuse canonical ARGB8888 RAM shadows; a potential
RGB565 engine target needs explicit conversion to the existing XRGB8888
color lease. Choosing RGB565 conversion versus mode-limited admission
requires the source audit below. There is no framebuffer-format backend
callback in the current `render3d_backend`; f7-12 is not present here.

Save every touched register before emission and restore it after a proven
idle on every recoverable path. Never replay a partially submitted draw.
On timeout/dead MMIO/guard corruption/failed restoration, close admission,
quarantine both rendering domains and retain claims and the durable marker
where restoration cannot be proved. An unsafe fault is not permission to
blindly write saved state into a possibly executing engine.

Whole-context fallback belongs at the adapter boundary as well as the
backend predicate. At `render3d.c:383–396` AUTO selects software for a refused
submission; that alone is not proof of a permanently latched native context.
The GL adapter has its own software transition (`opengl32/backend.c:155`).
Verify both clients with the new backend rather than assuming parity.

## Pending register and revision audit (required before implementation)

The following are research destinations specified by the directive, **not
citations to pages or source lines read and verified in this work**. Complete
an exact register/bit mask/access/trigger/save-and-restore table from the
downloaded bytes before adding any encoder or hardware write.

| Audit | Required databook sections/pages | Upstream files requiring exact file:line citations |
| --- | --- | --- |
| Old/new MMIO, FIFO status and 2D/3D interlock | §15.1; §15.6.2; Appendix B.4 (B-18) | X.Org `regs3v.h`, `s3v_accel.c`, `s3v_driver.c`; Mesa `s3v_macros.h`, `s3v_inithw.c` |
| Triangle edge setup, coverage, winding, triggering and parameter fixed-point widths | §15.4.5, §15.4.5.2 (15-23), §19.4 (19-24 onwards) | `s3v_regs.h`, `s3v_tris.c`, `s3virgetri.h`, `s3v_tritmp.h` |
| D16 addressing, compare functions, write mask and interpolation | §15.4.6 (15-25), §19.4 | `s3v_regs.h`, `s3v_state.c` |
| Texture dimensions by silicon/revision, formats, addressing, perspective and bilinear precision | §15.4.8 (15-26), §15.4.8.1 (15-27), §19.4; revision documents | `s3v_tex.c`, `s3v_texmem.c`, `s3v_texstate.c`, `s3v_context.c`, `s3v_xmesa.c`; X.Org revision handling |
| Flat/Gouraud, alpha test, blend factors and fog | §15.4.8, §19.4 | `s3v_state.c`, `s3v_regs.h` |
| Safe register restoration, command/autoexecute hazards and fence/idle proof | §15.6.2, §19.4 | `s3v_macros.h`, `s3v_inithw.c`; X.Org engine sync paths |
| DMA (research only; never emitted) | §23 | No DMA implementation authorized |

Unknown alpha-test/blend/mipmap/fog semantics must cause validation refusal.
Do not advertise the directive's broad engine feature summary until exact
encodings and the implemented, qualified subset agree. One texture unit
cannot execute a two-stage request: refuse before emission and latch the
whole context to software. Mipmap filters not explicitly implemented and
qualified must likewise refuse.

## Qualification and precision requirements

No positive qualifier is implemented. The existing synchronous owner
`record` hook is the applicable integration point in this checkout:
`savage3d_owner.c:211–328` runs the current diagnostic; f7-13's background
orchestration is absent. The lead must adapt this when that work merges.

Prerequisites before the first write: verified source pins, exact detected
identity/revision, supported framebuffer mode, presenter generation pin,
claimed heap/mappings, durable writable marker store and a fresh
`3d-s3virge` marker. A retained marker refuses without emitting anything.
Qualification resets on every boot and mode generation.

1. **Q1 minimum:** guarded target at most 64×64, Gouraud, texture, D16,
   clear, and copy into an owned linear resource. Check coverage, quadrants,
   guards and restoration independently. Enforce the contract's ±2 Gouraud
   channel/±1 D16 bounds; do not silently widen them for RGB565.
2. **Q2 mode size:** deterministic clear/draw/perspective/copy scenes at the
   current mode, independent restore and bounded readback chunks. A Q1 pass
   must not imply a Q2 pass.
3. **Q3 precision:** test every admitted subset of the existing 23-phase
   sampling envelope. Explicitly refuse two stages and unsupported mip,
   blend, alpha and repeat states. Establish sample-space and filter-weight
   bounds from sources, parameterize undocumented precision in the host
   model, and measure it on real hardware. RGB565 quantization can exceed
   ±2 in expanded eight-bit channels; conversion alone does not prove the
   required color/interpolation envelope.
4. **Q4 admission:** activate only the current boot/mode's passed features,
   texture-pool size and pixel-work bound. Native GL and opengl32 must see
   the same qualified snapshot. Without real-chip Q1–Q4 evidence, hardware
   capabilities remain zero.

The independent fake engine must decode the exact emitted register stream,
not call the production scalar renderer as its hardware implementation.
Compare it against `render3d_scalar.c`; fuzz registers, validator, extents,
FIFO starvation, dead MMIO, frozen clocks and every restore/fault path.
Verify success, pre-write refusal, timeout and guard-fault containment.
Test all admitted depth/blend/alpha/sampling states, the 63 minimum feature
flag combinations, guarded texture upload/eviction and stale generations.

H1 must use the actual production GL/provider/wire path with this fake
engine and report GPU/CPU draws/fragments and refusals. Savage H1 results
are not ViRGE evidence. Quake III's two-stage/lightmap, mip, stencil and
unsupported shader states imply extensive software use; no percentage or
performance claim is established. The directive's expectation remains
demo-class scenes, not Quake III-class acceleration.

## Risks and release gate

Unverified revision equivalence, RGB565 precision/lease conversion, unknown
fixed-point and coverage behavior, FIFO/interlock hazards, incomplete
restoration knowledge, small VRAM capacity and absent real hardware block
admission. The primary-source acquisition failure blocks code, not merely
publication: guessing a register model and testing it against itself would
not satisfy f7-32.

After source acquisition and implementation, an owner with a matched card
must first run the host suites, then use the lead's canonical image and
record its SHA-256, detected PCI ID/revision, mode/VRAM inventory, serial
capture and disk logs. Boot with `3d=probe` only once the implemented marker
and bounded restore paths have passed host tests. Require explicit Q1–Q4
pass/restoration records and a cleared `3d-s3virge` marker before claiming
hardware admission. An interrupted/failed probe must retain its marker and
block the next boot's probe until an administrator reviews and clears it.
No such trial is possible with the current unimplemented backend; QEMU is
not a substitute for ViRGE silicon.
