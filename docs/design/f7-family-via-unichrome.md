# VIA Unichrome 3D: source audit and pre-submission boundary

Research date: 2026-10-26 (`date -Is`, before writing). Directive:
[f7-30](../directives/f7-30-via-unichrome.md); binding requirements:
[family model, sections A–G](f7-3d-acceleration-contract.md#f7-20-amendment-per-family-backend-model-and-family-plan-2026-10-26).

**Implementation status: incomplete, no hardware submission or qualification.**
The pure layout, packet fixtures and restricted command verifier can be tested
without programming a device. They are preparation for the backend, not a
qualified backend. The registration remains `R3D_NOT_IMPLEMENTED`, without a
backend factory. Hardware capability snapshots remain zero. No test result in
this document authorizes changing that status.

## Sources and reproducibility

The following source files were read, not inferred from the family name.
Research downloads are untracked under `build/downloads/f7-sources/`. Mesa is
the existing read-only lead download; the other files were fetched through
the GitHub read API because shell networking cannot resolve hosts here.
The NetBSD OpenChrome snapshot is the **same pinned mirror already audited
by the 2D import**, not a newly substituted donor. New primary X.Org archive
downloads and the libdrm cross-check were unavailable through the available
network path; this limitation must be closed before runtime enablement.

| Source | SHA-256 (exact file/archive bytes) |
| --- | --- |
| [MesaLib-7.11.2.tar.bz2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2) | `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` |
| Mesa 7.11.2 `unichrome/via_context.c` | `e27ed0512fa9fc94c8e623fa806a02a8f1077c7dca64be04d70c09d12a16d4d9` |
| Mesa 7.11.2 `unichrome/via_tex.c` | `aee039b70bd224a6291f76f07a2803ab214a58c208010861c0a56a3f631c2f83` |
| [Linux v6.1 via_dri1.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/via/via_dri1.c) | `a771a2993492494c09bf611a286711efd4df5111d9b1d1096202f4f7f78271c1` |
| [Linux v6.1 via_3d_reg.h](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/via/via_3d_reg.h) | `3a15988e861069e1052abd4ab4dde428d7ed5efb257da316715ab6db04bf2c64` |
| [Linux v6.12 accel.c](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/via/accel.c) | `30b1253f933a8820305db71d02d402e328c32acbf25337656fa75c0d1f4108c1` |
| [OpenChrome via_3d.c, NetBSD pin](https://github.com/NetBSD/xsrc/blob/947c2727683984b334ebe249fd981dad3e7a2f44/external/mit/xf86-video-openchrome/dist/src/via_3d.c) | `391ba3e986c031447580d7d4f70e15c02a9ecdef461f451274a04274ae59ed46` |
| [OpenChrome via_exa.c, same pin](https://github.com/NetBSD/xsrc/blob/947c2727683984b334ebe249fd981dad3e7a2f44/external/mit/xf86-video-openchrome/dist/src/via_exa.c) | `c67a146c670fcd7b2f1fef8ea06e161ba56438004c0f2841fb072b37ad6d838b` |
| [OpenChrome via_ums.c, same pin](https://github.com/NetBSD/xsrc/blob/947c2727683984b334ebe249fd981dad3e7a2f44/external/mit/xf86-video-openchrome/dist/src/via_ums.c) | `d21eb9ac3dc9776daff5a48dfea2fc89bea74b852633e0282fa61f845114ecab` |
| [OpenChrome via_dri.c, same pin](https://github.com/NetBSD/xsrc/blob/947c2727683984b334ebe249fd981dad3e7a2f44/external/mit/xf86-video-openchrome/dist/src/via_dri.c) | `184d507bf4b91d03d8a8d3617cd3f9dfab0217b1827a63bc71e8e934512632d5` |

Paths below with prefix `Mesa:` are relative to
`Mesa-7.11.2/src/mesa/drivers/dri/unichrome/`. `DRM:` denotes the pinned
Linux v6.1 `via_dri1.c`, which contains the verifier and PCI parser together
(there is no separate `via_verifier.c` at that tag).
`libdrm-2.4.15.tar.gz` is specified by the directive as
`6aa54bacb581f3d4fda6d9a0153446a61f238f5b57b3f9714f1346916bdb373d`;
that value is **not a locally verified download hash**.

The read-only vendor pack contains VIA display INF material (`cleviagr.inf`)
but no identifiable Unichrome register programming manual in the inspected
documentation. No vendor material was copied. Windows 98 Resource Kit
`wrkc28_8.htm:84–94` describes the generic/minidriver split and problems
caused by assuming unsupported acceleration; `wrkc26_5.htm:12–29` documents
disabling acceleration. These support preserving software fallback, not
inventing hardware restore semantics.

## Matched silicon and potential features

The existing `unichrome/driver.c` table is authoritative. Mesa's chip tags
are `Mesa:via_context.h:48–53`, in the following order. Mapping to those
names follows the existing Linux-backed 2D match table; it does not add PCI
IDs or qualify revisions.

| PCI ID | 2D chip name | Mesa chip class |
| --- | --- | --- |
| 1106:3122 | CLE266 | VIA_CLE266 |
| 1106:7205 | KM400 | VIA_KM400 |
| 1106:3108 | K8M800 | VIA_K8M800 |
| 1106:3118 | PM800/CN400 | VIA_PM800 |

Triangle setup consumes float X/Y/Z/[W], packed diffuse/[specular] colour,
and [S/T] for one or two units. Mesa declares the vertex attribute order in
`via_tris.c:747–800`, triangle primitive/shading/cycle in `:930–969`;
`via_3d_reg.h:177–232` defines the A/B masks. Lighting, transforms and
clipping remain CPU work. Potential state includes Gouraud/flat, depth
comparison and write mask, additive blend with source/destination factors,
alpha test, vertex fog and multitexture. The blend equation fallback is
explicit in `via_state.c:537–557`; the state emission is `:84–188` and
texture state emission `:191–500`. Fog tables and texture palettes are
rejected by DRM (`:1065–1089`) and are not planned here.

Potential texture formats include ARGB8888, RGB565, ARGB4444, L8, A8;
Mesa maps them in `via_tex.c:444–478`. Canonical resource shadows are
ARGB8888; the initial pure layout uses that format exclusively. D16 is the
initial planned depth format. Mesa emits 16/24/32 depth and stencil state
in `via_state.c:96–139`, but no D24S8/D32 feature is implemented or claimed.

**512 maximum, two potential units:** `via_context.c:556–563` sets ten
levels by default, eleven with `excess_mipmap`. Crucially,
`via_tex.c:501–506` says the engine supports only **ten** levels and drops
higher levels under that option. Thus 1024 is not evidence of an eleven-level
hardware chain. Do not advertise it without an explicit, qualified
resource/LOD policy. Width/height exponent fields alone are insufficient.

## Register and packet audit for the pure helpers

These are encodings in RAM only. There is no MMIO write function in the
new code. Values outside the implemented subset are refused.

| Encoding | Source |
| --- | --- |
| H2 `0xf210f110`; selector NotTex=1, Tex=2, CmdVdata=0; subtype in bits 24–31 | `Mesa:via_3d_reg.h:30–50,1617`; `DRM:1024–1058` |
| HEnable subaddress 00, depth enable/write, texture enable, alpha write (always on in the fixture) | `Mesa:via_3d_reg.h:236–258`; `via_state.c:90–93,1234–1246` |
| D16 base low/high/type, compare 10/11/12/15 | `Mesa:via_3d_reg.h:262–310`; `via_state.c:119–139` |
| Destination base low/high/format 40/41/42, ARGB8888 and local pitch | `Mesa:via_3d_reg.h:611–635`; `via_ioctl.c:771–775` |
| Clip TB/LR 70/71 and zero XY offset 7c | `Mesa:via_3d_reg.h:137–174`; `via_ioctl.c:757–775` |
| Colour write mask and ROP 43/44 | `Mesa:via_3d_reg.h:614–650`; `via_state.c:92–93` |
| Texture level low bases 00–09, packed high bytes 20–23, pitch exponents 2b–34, dimensions 4b/4c/51/52, level range 77, local ARGB8888 format 7b | `Mesa:via_3d_reg.h:691–813,884–895,972–1010`; `via_tex.c:543–607` |
| Texture general 00, unit-count bit 3 | `Mesa:via_3d_reg.h:763`; `via_state.c:191–205`; `DRM:908–910` |
| Triangle B `ec007400`, A `ee021000`, end/fire `ee121300`; four words/vertex X/Y/Z/diffuse, seven with W/S/T | A/B fields `Mesa:via_3d_reg.h:177–232`; emission `via_tris.c:747–809,930–969`; `DRM:915–1010` |

The helper's untextured triangle uses B=`ec007400` (X/Y/Z/diffuse,
**four** words per vertex); a textured packet adds W/S/T. Integer-to-IEEE
conversion must round ties to even without kernel floating point. Normalized
depth conversion and projective coordinate conventions still require a
pixel oracle before a renderer can be admitted.

## Verifier rules and stricter local rules

All verification is side-effect free and starts from empty state on **each
stream**. It never trusts state inherited from a prior job. Results are
published only on complete success. Parsing consumes a bounded number of
words (at most the upstream 60000-byte PCI buffer limit, `DRM:89`).

| Rule | Upstream basis | Local restriction |
| --- | --- | --- |
| H2 state machine, selector-specific whitelists | `DRM:511–624,1019–1120,1355–1430` | Only H2; reject H1/video/Auto/palettes/AGP regulator, unknown selectors and empty groups |
| Nontexture subaddresses | `DRM:511–559` | Only the documented fixture state; reject every other subaddress even when upstream allows it |
| Split colour/depth address and memory location | `DRM:784–815` | Require low/high/format together, exact owner surface offset/pitch, full extent inside the claimed heap; D16/local only |
| Texture low bases, packed high bytes, pitches, dimensions, levels, location | `DRM:817–903` | Require each active level in local ARGB8888, exponent pitch >=32, POT <=512, all rows inside its exact owner resource; no AGP/system/palettes |
| Unit count | `DRM:908–910` | Two at most, explicit general selector required for textured vertices |
| Primitive B/A, vertex width, terminal fire | `DRM:915–1010` | Independent triangles only, exactly three finite bounded vertices; no lists/strips, missing/doubled fire or ambiguous vertex/header words |
| Verify all bytes before dispatch | `DRM:3144–3164` | No dispatcher exists yet; verification is not authorization to emit |

Upstream only checks AGP texture bounds in `finish_current_sequence`
(`DRM:681–736`); it does **not** prove local VRAM ownership. Porting that
routine unchanged would permit writes to scanout. The local verifier must
match colour/depth/texture **resource extents**, including tails, pitch,
clip and nonoverlap, in addition to a disjoint heap. No per-client physical
address is part of the native API.

## Shared owner, heap, transport and the restore blocker

The 2D driver measures UMA from the northbridge and intersects it with boot
VRAM. A future owner must snapshot the registry, exclude scanout, the 2D
scratch lease, the upper cursor/firmware reserve, and every live MMIO page.
The pure planner takes these already measured inputs and returns a disjoint
page-aligned heap candidate; it is **not a registry claim**. Guard pages
surround every allocation, texture pool >=256 KiB. Surface pitches are
aligned to 32 bytes; canonical texture pitch is power-of-two, minimum 32
bytes (`Mesa:via_tex.c:674–690`); each mip is independent and guard-free
padding is zeroed before upload. LRU eviction and canonical shadows must
use the existing service rather than a second allocator.

PCI dispatch writes the verified selector to 043c and data to
0440+(burst&63), without bus mastering (`DRM:1123–1163,3144–3164`).
It is not a host ring, and copied command RAM must not be handed to DMA.
Before and after submission both engines must drain. OpenChrome
`via_exa.c:478–509` waits for positive queue-empty then busy mask 83 to clear,
as the current 2D owner does. Any implementation must add elapsed-time and
read-count bounds, dead-MMIO detection and the worker watchdog. CPU-fed
PCI performance and silicon precision remain unmeasured. The shared
generation/sequence/ordinal receipts, not a hardware tag alone, are fences.

**Unresolved pre-write requirement:** `Mesa:via_3d_reg.h:34–63` describes
the transmission setter/space as writes and exposes only engine/FIFO/error
status reads. `DRM:1123–1163` is write-only dispatch. OpenChrome restores
software command-buffer ownership flags (`via_3d.c:518–525,531–544`), not
readback of every prior HC state word. No audited source establishes that
reading 0440 returns the selected HC register. Treating it as readback would
invent programming and falsely prove restoration.

Before runtime code, the lead must obtain a source-backed save/readback
method, or amend the contract to define exclusive 3D ownership and a known
state handoff/reset policy. The implementer cannot waive section B.4.
Accordingly there is no owner attachment, marker write, probe engine write,
automatic qualification or positive hardware capability in this change.
The required marker remains `3d-unichrome` plus detected PCI vendor/device;
it must precede the first write and clear only after proven restoration.

## Qualification and admission plan (not implemented evidence)

The checked-out Savage uses its current `record` hook, not the f7-13 worker.
When the restore issue is resolved, use the common budgeted worker if then
merged; otherwise provide an owner hook for the lead to adapt. Presenter and
engine locks cover engine operations only. Restoration failure, guard damage
or uncertain idle quarantines both domains and retains claims and marker.
Budget refusal with proven idle/restoration must leave healthy 2D usable.

* Q1: <=64x64 colour+D16, clear, Gouraud, local textured triangle, copy to
  owned linear memory. Compare coverage/quadrants/guards, colour +/-2 and
  depth +/-1. Restore independently on success, refusal, timeout and fault.
* Q2: current mode-sized clear/textured/projective/copy scenes, chunked
  readback and independent restoration. No qualification transferable to
  another mode or generation.
* Q3: the 23 f7-11 phases for filter fractions, LOD, two stages, alpha/blend,
  REPEAT and large UV. Use the shared 1/16-texel sample-space envelope and
  colour/depth tolerances without relaxing them. Unsupported features stay
  absent. Do not mark all phases passed after a single triangle.
* Q4: exact framebuffer format, work bound, complete pre-emission state
  validation, texture budget and whole-context software latch. Native GL
  and opengl32 receive the same qualified capability snapshot.

Quake III needs >=256 textures, D16 LESS/LEQUAL/write mask, REPEAT,
perspective, mip filtering, two stages (or a software context), alpha test,
ONE/ONE, SRC_ALPHA/INV_SRC_ALPHA and DST_COLOR/ZERO blending. None of these
is admitted in this change. The requested H1 fake-engine replay with positive
GPU counts and differential raster tests remains pending; scalar fallback
evidence alone cannot stand in for it.

## Risks and owner hardware procedure

Risks are write-only restore, UMA ownership/reserves, per-revision precision,
MMIO throughput, local-address validation and mip truncation. No VIA silicon
is available here and QEMU emulates none. After the remaining implementation
and review, the lead builds one canonical image and records its SHA-256.
On a matching board, capture PCI ID/revision, measured UMA, mode/format,
registry heap/reservations and serial logs; confirm no retained marker; request
the explicit `3d=probe` path. Preserve phase time/error/guard records, verify
marker clearing after restore, and only then record admission. Reboot and
confirm qualification is repeated, test retained-marker refusal, mode
revocation and watchdog/fault recovery without touching scanout. Until the
implementation and restore prerequisite are closed this is a procedure for
future qualification, **not an instruction to enable the present image**.


## f7-unify2 integration audit

Rechecked Linux v6.1 `via_dri1.c:1017-1089,1431-1465,3136-3175` and
Mesa 7.11.2 `via_context.c:556-563` / `via_tex.c:501-506` against the
read-only lead copies. The stream is verified before PCI dispatch; the
hardware chain is truncated to ten mip levels. The integration retains
NOT_IMPLEMENTED, no backend factory and zero hardware caps, places the
status row and contract section between SiS and VMware in directive order,
and keeps both the 2D and pure 3D host tests in the kernel runner. There is
no raster backend/H1 implementation to nominate in the GL family table.
No register sequence, public ABI or qualification claim is added.

The lead's D-F2 decision in the [f7-32 amendment](../directives/f7-32-s3-virge.md)
now permits re-emitting a driver's shadowed baseline when it proves exclusive
ownership of write-only 3D state, followed by a mandatory 2D self-check on
every probe path. This supplies the policy route requested in the earlier
restore-blocker discussion; proving that ownership and implementing the
baseline, interlock and self-check remain future work. It does not qualify
the present RAM-only helpers or change NOT_IMPLEMENTED.
