# Intel 810/815 3D backend (f7-21)

Research checked 2026-10-26 before implementation. This is an implementation
record for [the directive](../directives/f7-21-intel-i810.md), including explicit
unclosed gates; it is not silicon qualification or a completed F7 claim.

## Sources and reproducibility

No upstream executable code is imported. `M` below is Mesa 7.11.2,
`src/mesa/drivers/dri/i810/`, from the lead's read-only cache.

| Primary source | SHA-256 of downloaded bytes |
| --- | --- |
| [MesaLib-7.11.2.tar.bz2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2) | `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` |
| [Linux v6.1 i810_dma.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/i810/i810_dma.c) | `e66daad89a05fc8d3ad9b3c5da7ae7c180dd302b2d617a54ebb595141a94d0ce` |
| [Linux v6.1 i810_drv.h](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/i810/i810_drv.h) | `dc444d39670488aeea11e280b2edfdcbb2c6bd43e8b0e4745ab33048da73aa83` |
| [Linux v6.1 i810_drm.h](https://github.com/torvalds/linux/blob/v6.1/include/uapi/drm/i810_drm.h) | `3b46b5c9e943420bcdf2683d65f6feec81555bc89a1a710d1bf6dc527edab3c2` |

Linux files are saved under `build/downloads/f7-sources/linux-6.1-i810/`.
The GitHub connector retrieved these exact tagged files after shell DNS and web
raw-file retrieval failed. The X.Org
[2.21.15 release archive](https://www.x.org/releases/individual/driver/xf86-video-intel-2.21.15.tar.bz2)
could not be retrieved; no hash or review of its contents is claimed. Public
Intel PRM 298026-001 R retrieval also failed. These remain research items.
The upstream [X.Org manual](https://cgit.freedesktop.org/xorg/driver/xf86-video-intel/tree/man/intel.man?id=7538be3315b8683b05e8f6b22023baadcc0bc4da)
independently documents DRI only at depth 16 on i810/i815. Its contents were
checked online; the release archive and allocation code remain unavailable.
The read-only driver pack's `Driver/D/815.inf:3-4,24-26` describes a chipset
INF, not GPU programming documentation. No relevant GPU manual was found in
that pack. No private file is copied or redistributed. Windows 98 Resource Kit
chapter 24, `wrkc24_3.htm` (Display Driver Overview), and chapter 26,
`wrkc26_5.htm:19-27` support capability-based acceleration and software recovery;
they do not supply register recipes.

## Chips and pipeline

The existing 2D table remains authoritative: vendor 8086, devices 7121 (810),
7123 (810-DC100), 7125 (810E), 1132 (815). No i830 or later register inference.
`M/i810context.c:236-253` specifies two units, nominal 2048x2048 textures, no
3D/cube/rectangle textures. Ciuki's canonical resource ceiling is 1024.
Triangle setup consumes XYZW, packed diffuse ARGB, and up to two ST pairs;
transform, lighting and clipping remain on the CPU.

The crucial format difference from Savage is real: `M/i810_3d_reg.h:596-604`
offers only indexed/555/565 destinations; `M/i810state.c:30-44` and
`M/i810span.c:59-112` implement RGB565 and D16. There is no destination alpha
or hardware stencil. `M/i810texstate.c:48-85` selects RGB565, ARGB1555,
ARGB4444, AY88 and indexed formats; there is no ARGB8888 texture format.
Native canonical ARGB8888 cannot silently become RGB565. The shared GL
provider currently explicitly rejects `rgb565` attachments and queries
ARGB8888 (`sdk/win32/gdi32/render3d.c:30-35,85-88`).

Depth supports all eight comparisons and a separate write enable. Blend is
ADD with slot-specific factors, without a destination alpha channel. Alpha
reference has reserved low bits (`M/i810state.c:48-77` masks to fc). Fog is
vertex fog; the native draw record has no fog input, so GL fog stays software.
Two sequential combiners can express MODULATE, REPLACE, ADD and DECAL with
format-specific alpha preservation. Mip levels share one power-of-two pitch,
minimum 32 bytes; they are stacked vertically, not tightly packed
(`M/i810texstate.c:102-139`). Nearest, bilinear and mip filter packet fields
exist; their precision/LOD equivalence is an independent admission gate.
`M/i810tex.c:97-150` distinguishes i815 true mip interpolation from earlier
i810 mip dithering. TRILINEAR plans therefore refuse on 7121/7123/7125;
the i815 packet is not emitted for those chips.

## Packet provenance

All line numbers below refer to the exact pinned sources, not this repository's
packet model. No physical owner emits these packets until the layout and
precision gates below are closed.

| Packet / field | Source file:line |
| --- | --- |
| Destination and Z bases, pitch encodings | `M/i810_3d_reg.h:551-590`; Linux `i810_dma.c:524-556` |
| Destination RGB565, drawing rectangle | `M/i810_3d_reg.h:76-91,596-604` |
| Depth compare, shading, cull | `M/i810_3d_reg.h:96-137` |
| Boolean enables and write masks | `M/i810_3d_reg.h:142-180`; `M/i810state.c:845-898` |
| Alpha reference/compare | `M/i810_3d_reg.h:195-212` |
| Blend selectors | `M/i810_3d_reg.h:217-244` |
| RGB/alpha combiners, three stage slots | `M/i810_3d_reg.h:256-345`; `M/i810texstate.c:697-742` |
| Map info/base, pitch, log2 dimensions | `M/i810_3d_reg.h:411-450`; `M/i810texstate.c:102-139` |
| LOD/filter/wrap/normalized coordinates | `M/i810_3d_reg.h:358-409,454-490` |
| Chip-specific true trilinear vs mip dithering | `M/i810tex.c:97-150` |
| Vertex layout and format | `M/i810_3d_reg.h:494-530` |
| Triangle list opcode/length | Linux `i810_drv.h:230`; `i810_drm.h:258-266`; `i810_dma.c:735-740` |
| Pixelization and scissor disable | `M/i810_3d_reg.h:24-51`; `M/i810state.c:900-910` |
| Antialias and stipple disable | `M/i810_3d_reg.h:606-626`; `M/i810state.c:913-931` |
| Half-pixel XY bias, Z divided by 65535 | `M/i810context.h:223-224`; `M/i810state.c:675-689` |
| Cache flush and completion report | Linux `i810_drv.h:175-182`; `i810_dma.c:837-853` |
| Low ring register offsets and 8-byte guard | Linux `i810_drv.h:190-214`; `i810_dma.c:837-853` |
| Tiling fence register fields (research only) | `M/server/i810_reg.h:357-382` |

## Ownership and admission gates

Linux submits 3D to LP_RING at 2030h. The existing 2D driver uses IRING at
2040h. Reusing that high ring for 3D without proof is prohibited. The intended
owner must serialize presenter then engine, prove both rings idle, claim and
pin disjoint backing, save the disabled low-ring registers and every borrowed
PTE/fence, publish CPU cache writes, submit the low ring, flush/prove completion,
and restore/read back on every completed path. An unproved writer retains all
backing, mappings and claims and quarantines the existing 2D owner. No reset.
Deadlines and a frozen-clock observation cap must span the whole submission;
per-packet progress must not renew the watchdog.

The existing 17 private 2D pages are not a 3D heap. Extra GTT pages need
independent allocation, pin, complete-table alias checks, registry exclusion,
and saved-PTE restoration, following the 2D ownership proof. Aperture capacity
is not available VRAM. Neither the source-backed tiling fields alone nor a
linear fake engine establishes how the actual render buffer is addressed.
The X.Org allocation/fence recipe or Intel PRM is required before installing
this production heap. The implemented owner diagnostic therefore refuses
before claims, PTE changes, ring writes or allocation. It never treats a host
test as a boot qualification.

The encoder uses guarded resources: one page before and after every physical
payload; power-of-two 512/1024/2048-byte native color/depth rows and canonical
linear presentation shadows. Textures use the separate immutable service pool;
generic render3d retains fence-based pinning and LRU eviction. Resource ranges,
pitch, canonical byte counts, texture shape, overlap and all state are checked
before serialization. A failed encoder call does not modify its output.
The output, receipt and texture destination must also be disjoint from their
input records and shadows, with checked pointer ranges and alignment. A
serializer must not mutate its own still-unread vertices or resource metadata.

The next physical qualification must have a durable device-keyed attempt,
then (1) minimum guarded flat/Gouraud/texture/depth/copy scene, (2) full-mode
coverage/list/guard scene, (3) independent precision/sampling/alpha/mip tests,
and finally restoration and durable marker clearing. f7-13 is absent from this
base; use the current owner hook and let the lead adapt it after integration.
The current hook only reports the blocked gate; none of these hardware phases
is reported as passing.

## Precision, Quake III and completion boundary

The existing contract's two-channel/one-depth envelope is preserved. RGB565
alone loses up to seven red/blue levels on encode/decode, and all destination
alpha. ARGB4444 textures can lose fifteen levels per channel. This must not be
hidden by quantizing the scalar oracle, broadening its tolerance, or assigning
ARGB8888 capability to the hardware. There is no public ABI change here.

The host packet model can study RGB565 error and the state set, but it cannot
authorize ARGB8888 GL acceleration. A lead decision is required: retain strict
fallback, or specify a distinct RGB565 native/GL attachment contract and its
precision policy. The current descriptor stays NOT_IMPLEMENTED: a packet
planner and rejecting backend placeholder are compiled, with zero qualified
hardware capabilities; AUTO uses scalar, HARDWARE_REQUIRED refuses. It is not
labelled as an implemented backend awaiting only a physical probe.

Quake III requires two-stage base/lightmaps, mip filtering, perspective,
depth/blend/alpha and ordered passes. The serializer covers source-backed
state; unsupported alpha precision, destination-alpha semantics, stencil,
fog and unqualified sampling remain software. A packet replay is not the H1
GL replay. H1 through an admitted backend, the production GTT/low-ring owner,
positive boot phases and silicon evidence remain required before closure.
An H1 replay through the unqualified family is separately useful refusal
evidence: it must retain the software pixels and report zero GPU draws,
fragments and writes. It cannot qualify the packet model or replace the
positive H1 gate.

Risks are GTT/tiling alias containment, global WB cache publication cost,
low/high ring arbitration, hidden precision loss, absent destination alpha,
CPU readback cost and watchdog budgets, and no available physical card or
matching QEMU device. No throughput or hardware-support claim follows from
host packet tests.
