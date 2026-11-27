# ATI Rage 128 family 3D backend (f7-23)

Current disposition: **software-only under D-F4**. Review round 1 at the end
supersedes the earlier DMA alternative and firmware availability questions.
The bus-master ring helper is host research only and excluded from the kernel.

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

## Review round 1 — Lead amendment 1

Recorded after `date -Is`: 2026-10-26T21:31:18+01:00. This section supersedes
the transport alternatives and firmware decisions above. D-F4 prohibits the
bus-master route. The earlier ring helper is moved to
`tests/host/rage3d_ring.{c,h}` and removed from the kernel source list; it is not a production
transport. No DMA, AGP or GART setup is added.

### Primary-source transport finding and decision

The newly supplied local sources resolve access problems, but do **not**
establish the requested PIO transport:

* [Linux v2.6.12 CCE](https://github.com/torvalds/linux/blob/v2.6.12/drivers/char/drm/r128_cce.c)
  (`L2/r128_cce.c:386-399`) explicitly rejects every mode except four
  bus-master configurations. Its PIO cases at :401-419 only choose FIFO
  capacities **after** that rejection. Start (:231-246), flush (:195-205),
  idle (:210-224), and reset (:249-268) operate on the initialized ring;
  they do not specify even/odd PIO writes, pairing/padding, or PIO completion.
* [X.Org r128 6.12.1](https://www.x.org/releases/individual/driver/xf86-video-r128-6.12.1.tar.xz)
  (`X/r128_driver.c:1271-1277`) exposes CCEPIOMode, but its default
  (`X/r128_dri.h:44`) is 64PIO/64VCBM/64INDBM: vertex and indirect
  fetches still bus-master. The mode is handed to DRM
  (`X/r128_dri.c:632-666`); the rejection above applies.
* `X/r128_exa_render.c:712-742` does establish GEN_PRIM inline vertex
  framing. However, OUT_RING writes a CPU mapped indirect buffer
  (`X/r128.h:669-706`), submitted by DRM_R128_INDIRECT
  (`X/r128_accel.c:1612-1640`). It never writes the PIO FIFO data registers.
  `X/r128_reg.h:1092-1093` defines those registers but provides no protocol.
* [Linux v6.1 CCE](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/r128/r128_cce.c)
  (:383-395) retains the bus-master restriction. Mesa uses that DRM service.

Apply D-F4's explicit fallback: keep the family NOT_IMPLEMENTED and the
backend unqualified, with zero hardware features in native and copied-wire
capability snapshots. Firmware availability and a fake engine must not promote
the descriptor. No boot probe, upload, clear, copy or restore is issued without
a source-backed PIO lifecycle. In particular, a successful bus-master ring
fixture cannot qualify PIO. All context rendering stays in software.
This is an evidence refusal under the amendment, not a firmware/licensing
decision awaiting the owner. A future PIO implementation needs a primary
reference for startup, even/odd FIFO emission, tail padding/flush, idle and
restore before implementing owner claims and the three boot probes.

### Firmware delivery

The local [linux-firmware r128 image](https://gitlab.com/kernel-firmware/linux-firmware/-/blob/main/r128/r128_cce.bin)
is 2048 bytes. Its 512 big-endian words match the original ATI array in
`L2/r128_cce.c:39-90`; `L/r128_cce.c:147-189` specifies the size and
big-endian DATAH/DATAL ordering. The
[WHENCE](https://gitlab.com/kernel-firmware/linux-firmware/-/blob/main/WHENCE)
entry (:1880-1889 in the supplied file) identifies MIT and the AMD copyright.
No immutable linux-firmware revision was supplied; provenance pins the exact
local bytes by SHA-256 and independently ties the firmware to Linux v2.6.12.
The source URLs ending in main identify origin, not an invented commit pin.

Stage `/System/firmware/r128_cce.bin`, the exact relevant WHENCE excerpt and
the MIT/source notices from repository assets. Check size and hash before
building an image, include these payloads in its manifest and SFC baseline,
and fail closed if missing or changed. Merely installing the file does not
load it onto a device: firmware upload remains gated with the unproven PIO
startup. No proprietary driver bytes are redistributed.

### Exact local file identities

M and L retain the versioned meanings above; L2 is the lead-supplied Linux
v2.6.12 raw source, X is extracted from the release archive (SHA-256
`7d023c2b171f1664e43d12a1d21674079d8065536f82bb95b448bfce4981c741`),
and F is the lead-supplied linux-firmware subset. The earlier GitHub-connector
L2 and UAPI hashes identify whitespace-normalized research artifacts; the
following hashes identify the newly supplied actual files used in this review.

| File cited | SHA-256 |
| --- | --- |
| `L2/r128_cce.c` | `08dc55b9ebb94dee9fa3ac9100ae51e091395c267a5f804c0b9dbb7ca77cfa16` |
| `F/r128/r128_cce.bin` | `13a9e203bd49387926088448d2dc45d1e442bfc0646bf2255da5c17c959e3f63` |
| `F/WHENCE` | `ee6fcbd18f7b69d331ade28de5a7b0b9ba68220e86f26d445679a3f939906353` |
| `M/r128_state.c` | `0adaefb0fc44d4422e86c5608ee2df3acb0ef9cbb7eb16dd955a4badd464d6b4` |
| `M/r128_texstate.c` | `d4bf6fc8cf3f2ef1f46b3aa7ca1da363cd6c358753763f387153d35f36a143c3` |
| `M/r128_texmem.c` | `a924b9044202baf79fbfe78be96c580b7202c50dfbbafac16a545a40de734080` |
| `M/r128_tex.c` | `f35ad1700b78e1a8818337acf631d61f1cff7728d0e021fb7d77099b45e7ace2` |
| `M/r128_tris.c` | `8781d278663a09596baa67c4eb99a218c19d5b07b519f0437e72ed8512ec0b82` |
| `M/r128_context.c` | `3d230312aa7ac047e550610ddc3cce9073472b150d542ebcbdd18603e18e325b` |
| `M/r128_context.h` | `f7a35ca8ace849a2a20806d091854b1686c6c84757f8b0df45ac4f88f2f04435` |
| `M/r128_span.c` | `d2cb0e34b01d981eba1aaad45a6ea54bdf179e9f3e3a680aa65de710a4e535f0` |
| `M/server/r128_reg.h` | `52c6a15f841a5ffd7935c3083086ba0b5cf73f48d26aa679e72cbccfc7470c9d` |
| `L/r128_drv.h` | `cebff8cd9d781c898b1d3b7e22fffce386a78c3d871d8d9dcef79850249d64f4` |
| `L/r128_cce.c` | `1d86cb143ca6f425110765d0de2ee230e02b1fa45352d6f4a700b6dedf75ff3c` |
| `L/r128_state.c` | `2dfce1719d9e0100a2c79823b9b787c6ca01f5179db26e8389b75eb7babce522` |
| `L/uapi/r128_drm.h` | `b57b21d42c398705dfee7a19943169d028afdb6ae10ae5bd6712b7924aeabfe3` |
| `X/r128_driver.c` | `120d32393eff732fe299fc82700933ee43ba67d6c70e3306874554f432b92c93` |
| `X/r128_dri.c` | `87142e6dc0e060ed4c992cd827a41ab84869d378c6550e5c7b9c3a32c4e7272c` |
| `X/r128_dri.h` | `f344d09eed5cc9a8d712d2a2d4aaa50e8e0a27e190728553117e793f77fbac50` |
| `X/r128.h` | `bc98fef1b8af7f9c47422eb51ae263f0afe1078ed1e9f09a565e2b104591d815` |
| `X/r128_accel.c` | `f75ca9fcf634a0790c5d0e09e523c2c39f7944b8151ab8f45e2b6ca91fdbca74` |
| `X/r128_exa_render.c` | `0b06bee550bfd3b0d910bf46c64f51bf67e236deb51ca59fa7bfb946246c764c` |
| `X/r128_reg.h` | `8b41a1a62a1ff5b88bdddfa4e57092d8f0e48a69e8a92b3e79511dceea11f3b6` |
| Resource Kit `wrkc12_1.htm` (read-only, not redistributed) | `1baa4413eb736f0619541f804bd916a833132a1afa7a1cc27c9c40182b652960` |

### Additional research lead (not an implementation source)

A supplementary web search located a third-party
[transcription of ATI SDK-G04000 Rev 0.01](https://doczz.net/doc/734710/software-development-guide)
and a [mirrored vendor PDF](https://www.vgamuseum.info/index.php/cpu/item/download/149_d3f545e32599f0c9934597816a71e5b5).
The search/transcription shows a PIO example in chapter 5. This is a candidate
for closing the source gap, not evidence that the supplied Linux initializer
supports PIO. Neither host is an approved download origin in this directive,
and no PDF bytes/hash or publisher provenance have been established locally.
No mirror bytes are saved or vendored and no register programming is based
on that transcription. The lead can supply a verified vendor source (or
explicitly amend the source-origin restriction) for the next implementation
round. The current refusal is limited to the audited, allowed sources; it
is not a claim that PIO hardware or documentation never existed.

### Review verification boundary

The host-only ring differential/fuzz suites, firmware payload checks, production
2D lifecycle, strict display source inventory, generic display tests, Savage,
render3d, libgl and kernel-latency suites pass. The relocated ring implementation
is byte-identical; the strict inventory now covers all 61 production video C
files with no exclusion. Both normal and adversarially promoted family states
complete 24 H1 software frames at 640x480/1024x768 with zero GPU work/writes,
3000/4600 CPU triangles per complete single/multipass frame, stable checksums
and freed service allocations.

The ASan family run and full Win32 GL run fail at LeakSanitizer thread
inspection/ptrace shutdown in the sandbox. All 13 Win32 failure diagnostics
contain that fatal error; they are not green sanitizer evidence. The C H1
assertions complete before it. The lead's D-F6 rerun remains required. Exact
commands, all failures and corrections, and H1 fragment counts are recorded in
`build/codex/f7-23-report.md`. None of these results establishes a PIO transport,
real-chip precision, boot qualification or hardware capabilities.

## Unified harness integration audit (f7-unify2, round 2)

The unified family table selects only the inert production backend with its
own copied-wire fixture. The source gate above remains unchanged. The host-only
DMA ring helper stays outside the kernel source list. The complete H1 fallback
assertions move from the default Savage fixture to the Rage 128 table entry;
NOT_IMPLEMENTED and fabricated UNQUALIFIED statuses both expose zero hardware
capabilities. No public header, register programming or tolerance changes.

Before editing, the integration rechecked Linux v2.6.12 `r128_cce.c:386-419`,
X.Org r128 6.12.1 `src/r128_driver.c:1271-1277` and `src/r128_dri.h:38-47`,
and read-only Resource Kit `wrkc12_1.htm:15-23` and `wrkc24_3.htm:204-212`.
Their primary URLs and exact file hashes are already recorded above (the
last Resource Kit file is SHA-256
`d4a5b4b5e4f72b906575879331b7fbae7c0a9e2ebb1c9d2e6cb7cd91abb5bf1d`).
The reachable upstream Linux source agrees with the supplied pinned bytes:
PIO constants and the X.Org option do not establish a pure-PIO lifecycle.
D-F4's explicit fallback therefore remains binding. No private text is copied.

The integration also rechecked Linux v6.1 `r128_cce.c:383-398` (hash already
listed above) and Mesa 7.11.2 `r128/r128_ioctl.c:118-143`, SHA-256
`0b35e97effc8d49ed2d92b6fd5c76c336c8c6f458a1ccd7b28c8e126a2b31e8a`.
The latter submits vertices through DRM_R128_VERTEX, rather than supplying
an independent pure-PIO initialization/flush recipe; it does not remove D-F4's
transport gate. Its origin is the pinned Mesa archive linked above.


## f7-bgqual scheduling audit (2026-10-29)

Rage128 has an inert compiler backend: its qualified predicate always refuses.
The production record hook does not run a 3D qualification, so there is no
synchronous work to move and no mode cache to recheck.

See [the common audit](../validation/f7-bgqual.md).

## fx-gpugates: functional admission supersedes evidence holds

The owner's driver rule 1 and fx-gpugates supersede historical requirements in
this record to wait for a board, tester, qualified profile or pixel-reference
result. Implemented paths attempt bring-up on the running machine. Successful
command completion and safe ownership/restoration authorize use; bounded hangs,
bus faults and memory-containment failures quarantine the affected path for this
boot and keep unproved writers' resources retained. Attempts and fallback causes
are recorded. Comparisons and field reports remain diagnostics.

This amendment does not complete an absent port or invent a hardware capability.
Upstream chip tables describe programming differences, not tested-board lists;
explicit user settings and live resource/protocol checks still apply. See the
[source/decision record](../validation/fx-gpugates.md) and the family ledger in
`config/hardware-support.json` (implementation tiers are independent of report
status).

The DDX/CCE/Mesa path uses live bring-up, submission/idle checks and quarantine. Historical packet and pixel comparisons are validation diagnostics, not a tester admission requirement. Remaining unported features are not enabled by this amendment.
