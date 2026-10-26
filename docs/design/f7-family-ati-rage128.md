# ATI Rage 128 family 3D backend (f7-23)

Design recorded after `date -Is`: 2026-10-26T17:04:49+01:00.
This is a host implementation, not hardware qualification. Publication of a
hardware capability requires a successful qualification on this boot, for this
framebuffer generation. No PCI probing is added to the generic renderer.

## Sources and provenance

The Mesa archive is read-only in the lead's downloads and linked from this
worktree's `build/downloads/f7-sources/mesa-7.11.2`. All other research downloads
are private to this worktree. No upstream C implementation is compiled in.

| Source | Primary URL | SHA-256 |
| --- | --- | --- |
| Mesa 7.11.2 | https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2 | 57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357 |
| Linux v6.1 r128_drv.h | https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/r128/r128_drv.h | cebff8cd9d781c898b1d3b7e22fffce386a78c3d871d8d9dcef79850249d64f4 |
| Linux v6.1 r128_cce.c | https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/r128/r128_cce.c | 1d86cb143ca6f425110765d0de2ee230e02b1fa45352d6f4a700b6dedf75ff3c |
| Linux v6.1 r128_state.c | https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/r128/r128_state.c | 2dfce1719d9e0100a2c79823b9b787c6ca01f5179db26e8389b75eb7babce522 |
| Linux v6.1 r128_drm.h | https://github.com/torvalds/linux/blob/v6.1/include/uapi/drm/r128_drm.h | 539b252462091d968cd575830063e84c39820de135de3949c5bc463a08b4b9e5 |
| Linux v2.6.12 r128_cce.c | https://github.com/torvalds/linux/blob/v2.6.12/drivers/char/drm/r128_cce.c | 66f2195086dba2ceaffdf30874996720af66f4cd8d40dbfb13fc6514fe1a33c0 |
| Linux v2.6.12 ati_pcigart.c | https://github.com/torvalds/linux/blob/v2.6.12/drivers/char/drm/ati_pcigart.c | 370aec1a85068d797c34dd75e9caacd3e36814fa96ebaf2cd091b46829741e91 |

Linux files were retrieved through the GitHub connector at the pinned tag;
shell DNS is unavailable. The X.Org 6.13.0 release index was checked at
https://www.x.org/releases/individual/driver/ and the archive and official cgit
and GitLab sources were attempted, but their content was inaccessible. Do not
claim an X.Org source audit or archive hash until those bytes are available.
The Mesa `server/r128_reg.h` is the ATI/X.Org register reference shipped with
that pinned release. Existing 2D provenance remains in `rage128/import.json`.
The read-only Windows driver pack was inventoried: its text files contain no
Rage 128 programming manual; no proprietary bytes are copied. Resource Kit
`wrkc12_1.htm:15-23` separates DirectDraw offscreen blits from Direct3D device
rendering; neither that text nor Win98 NTVDM is a register specification.

In the following references M means Mesa's `src/mesa/drivers/dri/r128/` and L
means Linux's `drivers/gpu/drm/r128/`, at the versions above.
The two older Linux files are saved as `*-v2.6.12.c` in the same download
directory; they are research material only. The CCE file contains the original
ATI instruction array and permission notice (:1-90). The GART implementation
establishes the 8192-entry, 4 KiB-page, 32 MiB aperture (:36-54), little-endian
physical page entries, pinned DMA mappings and publication barrier (:130-215).
Neither is compiled or copied into a runtime asset. In particular, fetching
the firmware source does not establish a safe startup/stop lifecycle.

## Family and features

Vendor 1002; the exact existing 2D match list is retained: 4c45,4c46,4d46,4d4c;
5041–5058; 5245,5246,5247,524b,524c; 5345,5346,5347,5348,534b,534c,534d,534e;
5446,544c,5452,5453,5454,5455. These cover Rage 128, Pro and Mobility 128
variants. Matching a PCI ID supplies potential features, never qualification.

The setup engine accepts transformed XY/Z/reciprocal-W, packed diffuse ARGB,
and two ST pairs (M/server/r128_reg.h:902-938,1014-1040,1371-1393). There are
two texture units (M/r128_context.c:194-196), power-of-two textures through
1024, nearest/bilinear and mip/trilinear, wrap/clamp, MODULATE/REPLACE/ADD/DECAL.
Native depth includes D16 and D24/S8 (M/r128_span.c:129-203,206-300);
register definitions also name a 32-bit Z width, which is not an admission
claim. Vertex/table fog is defined at M/server/r128_reg.h:975-976,1105;
these formats/features remain software in the first proposed hardware gate.
Native source formats are ARGB8888, RGB565, ARGB4444; L8/A8 are expanded to
ARGB8888 while retaining their combiner semantics. Texture level layout is
32-byte aligned with offsets in reversed mip order (M/r128_texstate.c:97-146,
M/r128_texmem.c:262-278). Fog, stencil and unsupported GL states remain whole
context software. Hardware D16 is the first admitted depth format; depth and
alpha support all eight comparisons, blending the ten public factors.

## Register and command audit

Every emitted address belongs to the following closed list. No PLL, CRTC,
AGP, GART, bus-master, scanout or mode programming is part of 3D submission.

| Registers/packets | Evidence |
| --- | --- |
| PM4_BUFFER_OFFSET 0700, BUFFER_CNTL 0704, BUFFER_ADDR 07f0, MICRO_CNTL 07fc | L/r128_drv.h:293-337; L/r128_cce.c:231-268,307-346 |
| PM4_STAT 07b8, FIFO_DATA_EVEN/ODD 1000/1004 | L/r128_drv.h:323-338; M/server/r128_reg.h:878-951 |
| microcode ADDR/DATAH/DATAL 07d4/07dc/07e0 | L/r128_cce.c:147-189; 256 big-endian instruction pairs |
| SCALE_3D_CNTL 1a00 | M/server/r128_reg.h:953-1010; L/r128_state.c:90-105 |
| SETUP_CNTL 1bc4, WINDOW_XY_OFFSET 1bcc, FPU_SETUP 071c | M/server/r128_reg.h:902-938,1014-1040; M/r128_state.c:1359-1390 |
| Vertex XY sampling offset (X=0, Y=+0.125) | M/r128_context.h:98-99; M/r128_state.c:838-851 |
| DST_PITCH_OFFSET_C 1c80, GUI_MASTER_C 1c84, SC_TOP_LEFT_C/SC_BOTTOM_RIGHT_C 1c88/1c8c | L/r128_state.c:107-137; M/r128_state.c:1311-1327 |
| Z_OFFSET_C/Z_PITCH_C/Z_STEN_CNTL_C 1c90/1c94/1c98 | M/server/r128_reg.h:1044-1097; M/r128_state.c:1287-1344 |
| TEX_CNTL_C/MISC_3D 1c9c/1ca0 | M/server/r128_reg.h:1098-1138; M/r128_state.c:132-207 |
| TEXTURE_CLR_CMP_CLR_C/MASK_C 1ca4/1ca8, FOG_COLOR_C 1cac | M/server/r128_reg.h:1141-1145; M/r128_state.c:1353-1357 |
| texture controls/combiners/size/offset banks 1cb0-1ce4,1d00-1d30 | M/server/r128_reg.h:1147-1297; L/r128_state.c:190-245; M/r128_texstate.c:152-302; M/r128_tex.c:58-132 |
| CONSTANT_COLOR_C 1d34, PRIM/SEC_TEXTURE_BORDER_COLOR_C 1d38/1d3c | M/server/r128_reg.h:1290-1310; M/r128_state.c:1381-1382 |
| DP_WRITE_MASK 16cc, STEN_REF_MASK_C 1d40, PLANE_3D_MASK_C 1d44 | M/server/r128_reg.h:436,1311-1322; L/r128_state.c:157-176; M/r128_state.c:1384-1387 |
| PACKET0, PACKET2, GEN_INDX_PRIM 23, GEN_PRIM 25, PAINT_MULTI 9a, BITBLT_MULTI 9b | M/server/r128_reg.h:1324-1393; L/r128_state.c:394-545,571-613 |
| Preinitialized-ring RPTR/WPTR 0710/0714, DL_DONE bit 31, 192BM + NOUPDATE | L/r128_drv.h:293-335,481-549; L/r128_cce.c:192-242 |
| PC_NGUI_CTLSTAT 0184, FLUSH_ALL ff, BUSY bit 31 | L/r128_drv.h:268-273; L/r128_cce.c:84-103,208-225 |

The current ring helper emits only PACKET0 and GEN_INDX_PRIM, plus direct
WPTR/cache-control writes. Startup/microcode registers and the other packet
opcodes in this audit remain research references, not implemented operations.

The transport choice must be checked separately from the state compiler:
Linux 6.1 explicitly admits only bus-master CCE modes (L/r128_cce.c:383-395),
despite defining PIO modes. A register constant alone does not establish the
inline vertex packet body or PIO startup/flush protocol. A PIO implementation must refuse startup until primary X.Org
PIO/inline-primitive evidence is available. The documented Linux bus-master
alternative requires its own pinned DMA/GART lifecycle and restoration;
this patch implements submission to an **already initialized** PCI CCE ring,
not its startup, GART installation or teardown. It does not implement PIO.
The ring helper therefore remains disconnected from the production descriptor.
Host packet construction must not be represented as a qualified silicon
emitter. This is an implementation/evidence gate, not an owner override switch.

## Memory, ownership, qualification and admission

Use the existing display owner, presenter-then-engine exclusion and framebuffer
generation. A 3D heap must be claimed through the registry, disjoint from
scanout, cursor and every live registry reservation. The largest free page run
is selected; a truncated inventory refuses admission. ARGB8888 color targets,
D16 and an owned linear presentation target receive page guards; immutable
textures occupy a separate LRU pool. CPU shadows stay canonical and charged by
the existing service. Only completed, unbound textures may be evicted.

The intended execution sequence is minimum pixel/depth/copy/guard/restore,
full-size deterministic two-stage scene, then perspective precision. Until the
transport source gate is closed these phases are unavailable on hardware and
capability snapshots remain zero. No new panic path or guessed hardware write
is justified by this design. The current boot hook is used unless f7-13 is
integrated; no generic code is allowed to select an ATI family.

The precision target is the existing universal sample-space contract:
1/16 texel (`CIUKI_R3D_SAMPLE_DELTA_Q16=4096` in Q16), at least
8 filter-fraction bits (`CIUKI_R3D_FILTER_FRACTION_BITS`), +/-1 D16 and exact
coverage, with 1/16 octave LOD tolerance. It is a
proposed envelope to measure, not a documented Rage 128 precision claim. The
same position must witness all color channels of each stage; alpha ambiguity
is pixel-local and blend envelopes use the exact destination. Proposed ranges
are Q4 screen coordinates, reciprocal W 1/2..256 with ratio <=4, |UV|<=16,
textures <=256 per stage, with the common mip-gradient proof. Numeric failures
refuse perspective; guard/restore/idle failures quarantine the common owner.

Quake III requires base/lightmap stages, mipmapped 128/256 textures, sampled
alpha and additive/modulated/blended shader passes. A complete H1 replay may
only count GPU work once it passes through a source-backed transport decoder.
Unsupported state latches the whole context to software, including resize;
no partial-frame CPU replay and no fabricated GPU/CPU totals are acceptable.
D24/S8, fog, arbitrary texture env, unsupported primitives and excessive
numeric ranges continue in software. Fences are existing service receipts
published only after completed GPU work, cache visibility and restoration.

Risks: inaccessible X.Org PIO evidence; firmware availability/licensing and
upload restoration; linear versus native tiled depth/texture layout; precision
undocumented in public sources; no available physical Rage 128 or QEMU model;
large readbacks and presenter hold time on a Pentium III. These are gates to
close with evidence, not reasons to widen tolerances or report hardware ready.

## Current implementation boundary and continuation

`rage3d.c` contains the compiler/validator and an inert backend descriptor. The
2D descriptor deliberately remains `R3D_NOT_IMPLEMENTED`; even an accidental
promotion to `R3D_UNQUALIFIED` cannot make its `qualified()` true or publish a
nonzero capability. The compiler itself has no MMIO or VRAM accesses. There is
no firmware loader, boot probe or owner/claim lifecycle. The
canonical build graph and host-test entry point include the new translation
unit and test. This does **not** complete f7-23.

The proposed linear layout and texture bank encoding can be tested as data,
but still require engine-backed upload/readback evidence before any use on a
card. Do not reuse a positive 2D test as a 3D qualification. Vertex Z is a
correctly rounded integer implementation of z/65535; the PM4 vertex payload
serializer is separate from any undocumented inline primitive packet body.
Mesa `r128_tex.c:103-120` maps LINEAR_MIPMAP_NEAREST to hardware filter code 3
(the similarly named code 4 is NEAREST_MIPMAP_LINEAR); the state compiler
preserves that distinction. With mip sampling disabled, every offset bank
selects the base level and MIN_SIZE equals SIZE: Mesa's first==last path in
`r128_texstate.c:90-150` and `r128_texmem.c:262-278`. Merely setting
MIP_MAP_DISABLE while leaving the smallest mip in bank zero is incorrect.
The serializer also applies Mesa's Y subpixel bias above to native top-down
coordinates; it performs no second API-origin inversion.

The source-backed `r1283d_primitive_packet` implements the five-word
memory-vertex command from L/r128_state.c:571-613, with the complete vertex
byte range checked against a trusted proposed DMA extent. It performs no DMA
allocation, mapping, submission or completion. This is a possible starting
point for the Linux bus-master route, not proof of the unresolved PIO route.

`rage3d_ring.c` supplies the next independently testable piece. The caller
must already own pinned, disjoint CPU/GPU mappings, hold presenter then engine,
and have started the exact 192BM/NOUPDATE configuration with a 4096-byte ring.
The helper verifies the configuration, tail identity, generation validity
callback, capacities and VM extents before writing. It copies only locally
compiled state and vertex bytes, applies the early-revision 32-word wrap
padding workaround (L/r128_drv.h:500-509), publishes stores before the write
pointer and reads the doorbell back. Idle requires RPTR==tail, at least 192
free FIFO slots, both PM4 busy bits clear and a completed pixel-cache flush.
Every wait is bounded by 20 ms and an iteration limit if the clock stops.
The saved state is restored through the same ring and checked before a
completion is counted. An unproved idle or restore latches loss and forbids
further writes; an eventual owner must retain all mappings and quarantine the
common 2D engine. This helper cannot itself install that owner quarantine.
Clear, copy, allocation, texture upload and readback are explicitly unsupported
by this draw-only transport, rather than silently omitted.

The new independent host decoder consumes the actual wrapped ring and mapped
vertex words, reads linear texture storage through emitted bank addresses and
rasterizes with host arithmetic. It checks 3696 flat/Gouraud/depth/format/
combiner/filter/two-stage/perspective cases and 512 alpha/blend cases against
the scalar renderer. Coverage uses the declared top-left model; interpolation
uses host long double and 8-bit bilinear fractions, not a measured ATI pipeline.
These tests use manually preuploaded 4x4 mip chains and smooth colors (maximum
two levels per output channel, one D16); they do **not** establish the universal
sample-space envelope on arbitrary high-contrast textures. Both 256-triangle
formats, restoration, delayed completion, stopped-clock faults, CPU/GPU extent
overlap, wrap padding and 100000 independent packet mutations/truncations are
covered. The earlier 20000 state-stream and 20000 request mutations remain.
No H1 replay, application hardware capabilities or silicon qualification are
claimed from these helper tests.
