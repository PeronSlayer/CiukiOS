# Nouveau DDX channel inventory

The Round 3 audit also checks the upstream
[context methods](https://raw.githubusercontent.com/envytools/envytools/master/hwtest/pgraph_class_ctx.cc),
[surface methods](https://raw.githubusercontent.com/envytools/envytools/master/hwtest/pgraph_class_surf.cc),
[SIFM methods](https://raw.githubusercontent.com/envytools/envytools/master/hwtest/pgraph_class_sifm.cc)
and [blit class definitions](https://raw.githubusercontent.com/envytools/envytools/master/rnndb/graph/nv1_blit.xml)
against the pinned headers. Decisions: reject reserved format/origin bits;
require complete YUV pixel pairs; poison the compact surface notifier slot on
deletion as well as its source/destination slots. SIFM's `0194` is Beta4 and
`0198` is the destination surface for every admitted NV04+ class, so they
must not alias. Rectangle/clip/output coordinates and extents must stay in
the nonnegative signed-16 range; wrapped coordinates cannot be justified
by a BO at the corresponding unsigned address. The old unnamed auxiliary NV30 DMA bindings are admitted
only with their memory effects disabled, as described below. Tests must
exercise persistent state with a changed BO list and compare the entire live
shadow after refusal. No public ABI changes are needed.

The masked-copy golden exposed undefined C in pinned `nv04_exa.c`:
`~0 << bitsPerPixel` shifts a negative value and can shift by 32. Per the
[Clang shift checks](https://clang.llvm.org/docs/UndefinedBehaviorSanitizer.html),
this has no defined result; the optimized driver lost the caller's mask.
The build therefore makes one exact-context generated correction: shift an
unsigned value only for bpp below 32. This preserves upstream's explicit
32-bpp ROP refusal and its CPU fallback, and qualifies ROP/pattern execution
on 16-bpp pixmaps separately. Pristine donor files stay unchanged.

The source is xf86-video-nouveau 1.0.1 `nv_accel_common.c` and `nv04_exa.c`,
with `hwdefs/nv01_2d.xml.h` and `hwdefs/nv_object.xml.h`. These tables are
additional to the existing Gallium NV30/NV40 verifier tables. `gen_methods.py`
checks the exact named methods/array lengths against the pinned headers.
All graphics groups also admit NOP `0100` and bounded NOTIFY `0104`.
Object bind `0000` always resolves a handle owned by this channel; FIFO
methods `0004–00fc` remain refused. No NV50+ class is admitted for NV30–G7x.

## BETA1 — `0012`

| Pinned method | Byte offsets |
| --- | --- |
| `NV01_BETA_DMA_NOTIFY` | `0180` |
| `NV01_BETA_BETA_1D31` | `0300` |

## BETA4 — `0072`

| Pinned method | Byte offsets |
| --- | --- |
| `NV04_BETA4_DMA_NOTIFY` | `0180` |
| `NV04_BETA4_BETA_FACTOR` | `0300` |

## ROP — `0043`

| Pinned method | Byte offsets |
| --- | --- |
| `NV01_ROP_DMA_NOTIFY` | `0180` |
| `NV01_ROP_ROP` | `0300` |

## PATTERN — `0044`

| Pinned method | Byte offsets |
| --- | --- |
| `NV01_PATTERN_DMA_NOTIFY` | `0180` |
| `NV01_PATTERN_COLOR_FORMAT` | `0300` |
| `NV01_PATTERN_MONOCHROME_FORMAT` | `0304` |
| `NV01_PATTERN_MONOCHROME_SHAPE` | `0308` |
| `NV04_PATTERN_PATTERN_SELECT` | `030c` |
| `NV01_PATTERN_MONOCHROME_COLOR` | `0310–0314`, step 4 |
| `NV01_PATTERN_MONOCHROME_PATTERN` | `0318–031c`, step 4 |

## CLIP — `0019`

| Pinned method | Byte offsets |
| --- | --- |
| `NV01_CLIP_DMA_NOTIFY` | `0180` |
| `NV01_CLIP_POINT` | `0300` |
| `NV01_CLIP_SIZE` | `0304` |

## RECT — `004a`

| Pinned method | Byte offsets |
| --- | --- |
| `NV04_GDI_DMA_NOTIFY` | `0180` |
| `NV04_GDI_DMA_FONTS` | `0184` |
| `NV04_GDI_SURFACE` | `0198` |
| `NV04_GDI_ROP` | `018c` |
| `NV04_GDI_PATTERN` | `0188` |
| `NV04_GDI_OPERATION` | `02fc` |
| `NV04_GDI_MONOCHROME_FORMAT` | `0304` |
| `NV04_GDI_COLOR_FORMAT` | `0300` |
| `NV04_GDI_COLOR1_A` | `03fc` |
| `NV04_GDI_UNCLIPPED_RECTANGLE_POINT` | `0400–04f8`, step 8 |
| `NV04_GDI_UNCLIPPED_RECTANGLE_SIZE` | `0404–04fc`, step 8 |

## BLIT — `005f`, `009f`

| Pinned method | Byte offsets |
| --- | --- |
| `NV01_BLIT_DMA_NOTIFY` | `0180` |
| `NV01_BLIT_COLOR_KEY` | `0184` |
| `NV04_BLIT_SURFACES` | `019c` |
| `NV01_BLIT_CLIP` | `0188` |
| `NV01_BLIT_PATTERN` | `018c` |
| `NV01_BLIT_ROP` | `0190` |
| `NV01_BLIT_OPERATION` | `02fc` |
| `NV01_BLIT_POINT_IN` | `0300` |
| `NV01_BLIT_POINT_OUT` | `0304` |
| `NV01_BLIT_SIZE` | `0308` |
| `NV15_BLIT_FLIP_SET_READ` | `0120` |
| `NV15_BLIT_FLIP_SET_WRITE` | `0124` |
| `NV15_BLIT_FLIP_MAX` | `0128` |
| `NV15_BLIT_FLIP_INCR_WRITE` | `012c` |
| `NV15_BLIT_FLIP_WAIT` | `0130` |
| `NV15_BLIT_FLIP_CRTC_INCR_READ` | `0134` |

## IFC — `0061`, `008a`

| Pinned method | Byte offsets |
| --- | --- |
| `NV01_IFC_DMA_NOTIFY` | `0180` |
| `NV01_IFC_CLIP` | `0188` |
| `NV01_IFC_PATTERN` | `018c` |
| `NV01_IFC_ROP` | `0190` |
| `NV01_IFC_BETA` | `0194` |
| `NV04_IFC_BETA4` | `0198` |
| `NV04_IFC_SURFACE` | `019c` |
| `NV01_IFC_OPERATION` | `02fc` |
| `NV01_IFC_COLOR_FORMAT` | `0300` |
| `NV01_IFC_POINT` | `0304` |
| `NV01_IFC_SIZE_OUT` | `0308` |
| `NV01_IFC_SIZE_IN` | `030c` |
| `NV04_IFC_COLOR` | `0400–1ffc`, step 4 |

## Existing groups consumed by the DDX

| Group | Classes | Methods |
| --- | --- | --- |
| Surface 2D | `0042,0062` | NOTIFY/DMA `0180,0184,0188`; format/pitch/source/destination `0300–030c` |
| M2MF | `0039` | DMA `0180–0188`; source/destination/pitches/length/count/format/notify `030c–0328` |
| SIFM | `0077,0063,0089,0389,3089` | DMA/context `0180–0198`; conversion `02fc`; colour/operation/clip/output/scales `0300–031c`; source size/format/offset/point `0400–040c` |
| Swizzled surface | `0052,009e,039e,309e` | DMA `0180,0184`; format/offset `0300,0304` |
| NV30 3D | `0397,0497,0697` | Existing RANKINE table plus raw bursts of pinned `nv30_exa.c`; EXA fixed transform/combiners and Xv FP/texture state |
| NV40 3D | `4097,4497` | Existing CURIE table plus raw bursts of pinned `nv40_exa.c`; EXA VP/FP/texture state and Xv |

`methods.h` contains the exact complete 3D bitmaps, generated from the pinned
Mesa rnndb, Gallium emissions and architecture-specific DDX raw bursts. The
3D rules keep owned FP/index copies, texture/vertex/target BO extents and
notifier bounds. DDX linear draws bound RT/scissor intersection; clear still
bounds the full RT. Xv scissor writes inside BEGIN/END recheck target reach.

## Arguments, ownership and effects

| Object / method | Admitted arguments and launch checks |
| --- | --- |
| All new groups: NOP / NOTIFY / DMA_NOTIFY | NOP ignores its 32-bit data; NOTIFY is `0` or `1` and bounds 16 bytes; DMA_NOTIFY names this channel's NULL or bounded notifier, never its whole-aperture DMA |
| Beta1 / Beta4 | Beta1 `0..0x7fffffff` (hardware uses `0x7f800000`); Beta4 all RGBA words; these are state, with no memory access |
| ROP | `0..255`, a three-input truth table |
| Pattern | colour format `1..3`, monochrome format `1..2`, shape `0..2`, selection `1` (mono); colours and bitmap words are 32-bit state |
| Clip | point X/Y and size W/H `0..32767`; these only reduce an already bounded blit/IFC destination |
| Rectangle | fonts context NULL; pattern/ROP nullable at bind, required for operation `1`; surface exactly SURFACE_2D; operation `1` or `3`; colour format `1..3`, monochrome `1..2`; colour all words; each size method checks signed coordinates, extents, pitch and current destination BO |
| Blit | colour key NULL; clip/pattern/ROP exact groups or NULL; surface exactly SURFACE_2D; operation `1` or `3`; launch bounds source and destination rectangles; flip counters `0..2`, increment/wait data `0`, head `0..1`; flip methods require class `009f` |
| IFC | clip/pattern/ROP/Beta1/Beta4 exact groups or NULL; surface SURFACE_2D; format `1..5`; inline data arbitrary; launch requires operation `3`, nonzero input dimensions, output no larger than input, a remaining padded input word, and bounded destination |
| Surface 2D / swizzled | format `1..11`; SWZ additionally log2 width/height `0..12` and no reserved bits; DMA refs owned; pitch is two 16-bit fields, offsets 32-bit state; consumers check actual byte extents |
| SIFM | typed nullable pattern/ROP/Beta1/Beta4, owned image DMA, exact 2D/SWZ destination; conversion `0..2`, operation `3`, colour format `1..9`; origin `1..2`, filter `0..1`, pitch 16-bit, other FORMAT bits zero; signed nonnegative clip/output extents cannot wrap; launch bounds the full source (complete YUV pairs) and destination clip |
| M2MF | offsets unsigned 32-bit, pitches signed 32-bit; launch length `0..0x3fffff`, lines `0..0x7ff`, input/output increments `1,2,4` with reserved FORMAT bits zero, notify `0..1`; both signed-pitch spans bounded |
| NV30/NV40 3D | inherited class bitmap, texture/vertex/RT format rules and owned FP/index checks; inactive auxiliary DMA and bounded scissor changes are the DDX additions below |

State setters can precede a complete drawing configuration. Bounds are checked
at each launch against the current submission, including when earlier state
is reused; merely setting an offset grants no memory access.

- Beta1 rejects negative factors. Beta4 stores the RGBA factor. ROP is an
  eight-bit truth table. Pattern supports the emitted monochrome format,
  shape, two colours and two bitmap words; unused colour-pattern methods refuse.
- Every reference checks its exact group in the channel: NULL, pattern, ROP,
  clip, Beta1, Beta4 or surface. Rectangles admit only ROP_AND/SRCCOPY, known
  colour/monochrome formats and bounded 16-bit coordinates. Blits check both
  spans, notifiers and the two-head flip-counter vocabulary.
- IFC bounds its output on each inline word and tracks its padded input-word
  cursor across submissions. Extra words, absent destination BOs and foreign
  references refuse. SIFM bounds the full input and clipped output; source-copy
  conversion/filter encodings are checked. M2MF keeps signed-pitch spans.
- Deleting a referenced object poisons its shadow references. Each group has
  one context on a channel; deletion retires the group rather than allowing a
  replacement to inherit hardware state absent from the shadow.
- The independent host model resolves RAMHT and context DMA, writes actual
  solid/copy/upload/scaled pixels and notifiers, and runs the existing 3D
  shader model with fixed transforms, register combiners, texture swizzles
  and nearest/bilinear filtering. Unknown DDX methods produce a model error.

## RANKINE auxiliary DMA bindings

The DDX binds VRAM at `01ac/01b0`, which the old header calls unknown.
[Upstream envytools hardware tests](https://raw.githubusercontent.com/envytools/envytools/master/hwtest/pgraph_class_kelvin.cc)
identify them as clip-ID and ZCULL DMA (Rankine method list), with auxiliary
surface controls at `0224–0230`, clip-ID clear `1da0` and enable `1da4`.
Only the inactive DDX configuration is admitted: a non-NULL auxiliary binding
cannot be used for clip-ID/depth/stencil/ZCULL work, and clip-ID clear refuses.
CURIE retains the existing NULL-only policy. This is no authorization for
arbitrary auxiliary reads/writes. The original verifier test and new negative
cases cover refusal and rollback.

## Transformed Rankine pictures

Nouveau 1.0.1 `nv30_exa.c:295-317` emits sixteen texture-matrix words per
unit for transformed Render pictures. Its pinned
`hwdefs/nv30-40_3d.xml.h:542-544` defines the two-dimensional 8x16 stripe
starting at 0x06c0, unit stride 0x40, coefficient stride 4. The generator
expands both dimensions, rather than treating a two-index macro as an
unknown method. The definitions and bounds also match upstream
[envytools rnndb](https://raw.githubusercontent.com/envytools/envytools/master/rnndb/graph/nv30-40_3d.xml).
Coefficients do not grant memory authority; existing texture, target,
vertex, notifier and owned-program checks still run at launch. Negative
tests cover every class, foreign objects and rollback of the complete
live shadow. The full DDX rotation model checks interior and outside
pixels using the actual matrix stream.
