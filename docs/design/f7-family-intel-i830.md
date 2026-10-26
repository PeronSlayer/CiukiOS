# Intel gen2 3D: source audit and contained implementation

Prepared after checking `date` on 2026-10-26. Directive:
[f7-22](../directives/f7-22-intel-i830.md). **Not silicon qualification and
not closure of f7-22.** No image or guest execution is evidence for this work.

## Source pins and availability

* [Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
  SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`.
  The lead's existing archive under `build/downloads/f7-sources/` was read;
  selected files were extracted under ignored `build/research/f7-22/`.
  Paths below are relative to `Mesa-7.11.2/src/mesa/drivers/dri/`.
  The worktree's downloads directory links to the read-only lead checkout;
  no shared download or source file was changed.
* [Linux v6.1 legacy ring submission](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/i915/gt/intel_ring_submission.c)
  was read through the browser: request allocation invalidates caches before
  context switching. The requested
  [gen2 engine file](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/i915/gt/gen2_engine_cs.c)
  could not be retrieved (browser cache miss; shell DNS fails). No downloaded
  file or checksum is claimed for either browser view. Existing ring retirement
  remains the source-audited f2-107 implementation, not a newly invented flush.
* [X.Org release index](https://www.x.org/releases/individual/driver/) was
  accessible, but the 2.9.1/2.21.15 archives and `i830_render.c` were not.
  [Intel's documentation index](https://www.intel.com/content/www/us/en/developer/articles/guide/intel-graphics-developers-guides.html)
  did not supply a gen2 PRM. Newer-generation PRMs are not substitutes.
* `third_party/drivers/# Description.txt` and the driver-pack filenames were
  checked: this is a DOS peripheral pack, with no Intel graphics manual.
  The read-only Resource Kit's `wrkc24_3.htm:204-212` and `wrkc26_5.htm:12-28`
  describe incremental acceleration and DIB fallback, not GTT ownership or
  Intel packet programming. No proprietary material is copied.

## Chips and limits

The existing `intel2d/driver.c` match table is authoritative:

| PCI vendor:device | Chip | Current prerequisite |
| --- | --- | --- |
| 8086:3577 | 830M | Existing chipset-publication refusal retained |
| 8086:2562 | 845G | Qualified 2D owner still required |
| 8086:3582 | 852GM/855GM | Qualified 2D owner still required |
| 8086:2572 | 865G | Existing chipset-publication refusal retained |
| 8086:2582 | 915G | Gen3; excluded from this gen2 backend |

Mesa `i915/i830_context.h:115` and `i830_context.c:84-97` describe four
texture units, twelve mip levels (2048 side), and twofold anisotropy. These
are research limits, not advertised capabilities. Hardware provides screen
triangle setup, XYZ/XYZW vertices, BGRA diffuse, up to four coordinate sets,
fixed-function combiners, alpha test, blend, fog, D16 and D24S8. Sources:
`i830_reg.h:65-83,106-193,196-252,350-372,442-488,528-650`.

The implemented contained subset is linear ARGB8888 color, D16, flat or
Gouraud triangles, all eight depth/alpha comparisons, legal native blend
factors, MODULATE/REPLACE/ADD/DECAL, and clamp/repeat. Canonical texture
shadows support ARGB/RGBA8888, RGB565, ARGB4444, L8 and A8 inputs. The
source-backed candidate now covers two stages, nearest/bilinear/mip/trilinear,
and shared reciprocal W. Minimum admission retains the original single-stage
nearest subset and 64-square surfaces; broader states refuse before emission
unless the private precision gate is present. Full-size admission is bounded
by the qualified mode (at most 1024 per side), with 256-square textures.
These private gates have **no production setter or owner attachment** here.
Stencil, fog, polygon offset and other state outside the native contract stay
in software. The host-only synthetic H1 owner exercises the packet candidate
at 640x480 and 1024x768; it does not close any real boot gate.

## Exact command evidence

The implementation names only the following source-defined commands. It
does not introduce a new MMIO register, GTT mapping, reset or interrupt.

| Packet/field | Mesa 7.11.2 file:line |
| --- | --- |
| MI_FLUSH / map-cache invalidation | `intel/intel_reg.h:35-42` |
| Linear color/depth buffer info; byte pitch; base address | `intel/intel_reg.h:206-220`; `i915/i830_vtbl.c:633-639` |
| Inline triangle-list primitive and length | `intel/intel_reg.h:222-232` |
| Destination ARGB8888/D16, half-pixel biases | `i915/i830_reg.h:65-83`; `i830_vtbl.c:644-658` |
| Draw rectangle and disabled scissor | `i915/i830_reg.h:90-104,430-440` |
| Enables, write masks, blending and comparisons | `i915/i830_reg.h:106-152,178-193,323-372`; `intel/intel_context.h:471-478,506-521` |
| Color/alpha combiner operations and arguments | `i915/i830_reg.h:196-252`; `i830_state.c:903-929` |
| Coordinate mapping, transform disable and normalized wrap/clamp | `i915/i830_reg.h:257-310`; `i830_vtbl.c:322-361` |
| XYZ/XYZW plus diffuse, two-component UV | `i915/i830_reg.h:461-488`; `i830_vtbl.c:88-103,128-160` |
| Linear ARGB texture load, pitch, no mip/filter, border, cube disable | `i915/i830_reg.h:528-650`; `i830_texstate.c:161-175,186,249-309`; `i830_vtbl.c:540-555` |
| Default diffuse/specular/Z, disabled stipple, W state | `i915/i830_reg.h:58-62,510-522`; `i830_vtbl.c:304-361`; `i830_state.c:1060` |

The integer serializer converts fixed-point to IEEE single with nearest-even
rounding, including the rational normalized D16 depth. Native coordinates
already have the renderer's screen origin. No API-origin inversion is hidden
in packet encoding. Half-pixel destination biases follow Mesa exactly.

## Ownership, submission and admission

The backend accepts an **owner-supplied**, page-aligned disjoint heap only.
Each surface has page guards and a 64-byte pitch. Texture residency uses the
existing service's reference-aware heap/eviction rules; transfers always
upload current shadows, then read mutable targets back after idle. An extent
or pairwise-overlap failure must precede every memory/packet write.
Both stages may reuse the same immutable texture descriptor. Distinct
descriptors with overlapping extents and all writable aliases refuse.

The proposed owner must place the heap below the existing last-25-page 2D
reservation, above scanout, using only independently proved free GPU pages
and pinned backing. A minimum full-mode budget is two guarded color surfaces,
one guarded D16 surface and the texture pool. Each target consumes
`align4096(align64(width*bpp)*height)+8192` bytes; each mip chain uses its base
pitch and consecutive two-row-aligned levels. An unused aperture address is
not proof that either its GPU span or physical backing is free. No fixed
production heap size or new hardware memory limit is selected in this patch.

Submission uses the existing owned primary ring, not a second ring, AGP
allocator, or foreign context. Every bounded command group uses existing
publication, flush, breadcrumb and gen2 INSTDONE proof. An overall deadline
and command/transfer caps complement its frozen-clock polling limit.
Generation-specific ownership must hold before transfers and submission.

The device boundary requires presenter/engine enter/leave, live heap ownership,
state save/restore, memory access, and bounded submission/idle callbacks.
Save must complete before any upload or engine write; restore is attempted
after every started transaction for which idle is still provable. Failed
idle never licenses CPU restoration into memory the GPU might still write.
Failures close admission and retain owner resources for quarantine.

The affected state consists of default diffuse/specular/Z, texture streams 0/1,
coordinate and vertex transform enables, W state, AA/raster/stipple,
independent alpha blend, enables 1/2, modes 1–5, vertex formats 0/1,
coordinate bindings, color/depth buffer descriptors, destination format,
draw rectangle, scissor enable, texture maps/coordinates/cube state 0/1 and
both stages' color/alpha combiner operations/arguments. The 256-word private
snapshot buffer is a capacity bound, **not** an invented hardware context
layout. A source-proven capture/restore of those fields is a prerequisite
for implementing the production callbacks.

**The current 2D owner has no such heap or state snapshot.** Its 25 pinned
pages are exactly ring, physical status page and 2D scanline scratch;
`intel_reserve` proves only those mappings. Neither the VBE aperture size nor
unused stolen RAM proves additional backing. Therefore this patch supplies
no runtime owner attachment and never sets a live qualification token.
The descriptor references the candidate but remains NOT_IMPLEMENTED until
the complete owner and gates exist; this pointer does not advertise hardware.
The internal backend can be exercised with a fake, positively claimed owner.
Applications see zero hardware capabilities and AUTO uses the existing
scalar renderer; HARDWARE_REQUIRED reports unsupported. Public ABI/SDK and
generic family-selection code do not change.

## Qualification still required before attachment

Use the current explicit `3d=probe` hook when implementing the owner; f7-13
is absent at this worktree base. A durable device-keyed attempt marker must
be committed before writes. Measure free/reserved host pages and the complete
registry/GTT inventory before allocating. Claim a non-overlapping aperture
interval and pinned backing, check invalid original PTEs and physical aliases,
and retain both on any failed stop. The 2D heap and scanout are excluded.

1. Minimum: guarded 64-square color/D16/texture/copy, winding, flat/Gouraud,
   texture quadrants, clear, all depth/alpha functions, blend, fence and
   restore. Compare covered pixels and D16 against scalar reference.
2. Full-size: repeat at the current mode dimensions, corners/strips/shared
   edges, batches, maximum admitted work, texture replacement and eviction.
3. Precision: independent sample-space witnesses, signed UV, both stages,
   mip transitions, varying positive reciprocal W, sampled alpha and blend.
   Measure the family-specific precision envelope; do not copy the Savage
   envelope without evidence. The current candidate subset claims no
   projective or bilinear sampling bit.

Host comparison allows at most two levels per color channel and one D16
unit for candidate interpolation; coverage, guards, addresses and restoration
must match exactly. These tolerances are host diagnostics, not an approved
gen2 precision envelope. No successful fake run grants silicon admission.

## Continuation: source-backed texture candidate

The contained encoder is extended using the same pinned Mesa archive, without
adding live ownership. `i915/i915_tex_layout.c:204-230` specifies the gen2
linear mip tree: common base pitch and consecutive, two-row-aligned levels.
This is distinct from the i945 layout. `i830_texstate.c:161-175,205-284`
defines per-unit texture loads, min/mag/mip filters and the chip-specific
maximum mip field. `i830_texblend.c:150-159,200-203,224-265,350-405`
defines CURRENT, texture arguments, alpha replication and the three-argument
interpolate operator. `i830_vtbl.c:322-354` supplies stream/coordinate bindings
for each unit. These allow two stages, bilinear/mip/trilinear, DECAL and the
canonical RGB/L8/A8 environment semantics without new registers.

Encoding those packets is separate from admitting their numerical behavior.
The backend keeps conservative minimum admission unless an owner supplies
full-size and precision qualification for the current generation. No fake
test may create a production qualification token. The incomplete real owner
and source-backed state snapshot remain prerequisites to attachment.

The independent model decodes all emitted stages, arguments, filters and mip
addresses, recovers projective coordinates with host floating point, and
compares with the production integer scalar oracle. It includes signed UV,
gradient color/depth and subpixel witnesses. Full H1 replay reuses the existing
production stream, GL/GDI batching and copied-wire adapter, linking no Savage
engine. Counts distinguish a synthetic owner from an unqualified device.
H1 counts are workload evidence, not pixel equivalence or a timing estimate.

The added gradient differential exposed a two-unit D16 discrepancy for wide
depth gradients. `render3d_scalar.c:19-20,165-169` truncates two barycentric
weights to Q16 and recovers the third. For depth span S, the resulting
mathematical interpolation error is strictly below `2*S/65536`. The candidate
therefore refuses depth-test/write triangles with span above 32768 before
emission. The differential retains its one-unit D16 limit; it is not widened
to make the new witness pass. This conservative native admission restriction
does not establish gen2 silicon precision or depth-comparison equivalence
at arbitrary thresholds; those remain part of the missing precision gate.

## Risks and unfinished integration

Unproved chipset publication on 830M/865G, CLFLUSH unavailable on Pentium III,
foreign GTT aliases, stale state retaining freed addresses, gen2 flush errata,
and differences between scalar and hardware rasterization all require explicit
refusal rather than guessed programming. Complete Linux/X.Org source retrieval,
state save/restore evidence, a real claimed-heap owner, three boot gates,
and the measured gen2 precision envelope are outstanding.
The host tests and exact limitations are recorded in the implementation report.
