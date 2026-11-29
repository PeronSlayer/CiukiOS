# Native document and clipboard metafile playback

The native consumers share `apps/libdeskui/metafile.c`. This is a bounded,
handle-free software playback adapter; the Win32 recorder and its process-local
GDI handles remain independent. Private WMF/EMF record identifiers are shared
with `sdk/win32/gdi32/metafile.c`; record layouts and reference-device mapping
follow that implementation, checked against Microsoft's specifications.

Research and implementation decision:

- [PlayMetaFile](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-playmetafile)
  plays records into a device context. Native playback owns and releases its
  object table, saved states and raster for each call.
- [PlayEnhMetaFile](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-playenhmetafile)
  maps the header frame into the destination rectangle and preserves caller
  state. A private state per decode provides that isolation.
- [METAFILEPICT](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-metafilepict)
  distinguishes logical units from HIMETRIC suggested sizes in scalable modes.
  The clipboard's existing 12-byte mode/extents prefix is metadata, never a
  cross-process handle. WordPad keeps these properties alongside original bytes.
- [MS-WMF device independence](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-wmf/b67679cd-b777-492a-b3bd-903dde5de6fa)
  recommends window origins/extents for scalable pictures. These determine raw
  WMF framing when no placeable header supplies a frame.
- [MS-WMF](https://learn.microsoft.com/openspecs/windows_protocols/ms-wmf/)
  and [MS-EMF](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-emf)
  define byte lengths, object indices and record layouts. Validate lengths with
  subtraction and division before reading or allocating.
- The owner's local Windows 98 Resource Kit `wrkappd_3.htm`, lines 120 and
  180, lists WordPad and Clipboard Viewer as installed components. This is
  accessory context; it does not specify pixel rendering or CLP serialization.

Inputs, output dimensions/pixels, objects, saved states, polygon vertices,
clipping holes, record count and drawing work have explicit limits. Unknown
records or unsupported drawing semantics return `-ENOTSUP`; malformed inputs
return `-EINVAL`, resource bounds `-EFBIG`, allocation failure `-ENOMEM`.
No partially rendered image is reported as success. Consumers retain source
bytes and show a placeholder or explanatory message on failure; WordPad labels unsupported metafiles explicitly.
PICT and OLE activation remain outside this contract.

## Playback boundary

| Area | Native support |
| --- | --- |
| Dimensions | Raw and placeable WMF; clipboard mode/extents; EMF physical frame/reference device, pixel-bounds fallback |
| Mapping | Modes 1–8, window/viewport origins and extents; equal-axis isotropic scale; negative isotropic aspect metadata |
| State | 16 SaveDC levels, colours, text alignment, character spacing, fill rule, rectangle intersection/exclusion |
| Vector | Pixels, solid/cosmetic and dashed cosmetic pens, solid/null brushes, lines, rectangles, rounded rectangles, ellipses, polygons and polylines (16/32-bit points); all sixteen ROP2 combinations |
| Text | ANSI and Unicode printable ASCII; existing bundled CiukiOS Sans regular/bold, scaled in both axes; alignment, opaque/clipped rectangles and positive dx arrays |
| DIB | All ternary raster combinations with a solid pattern, RGB colours, source crop, destination stretch/reflection; packed uncompressed/bitfield/RLE4/RLE8 DIBs through the existing decoder; WMF PatBlt for source-independent operations |
| Palette | 1–256 LOGPALETTE entries, ordered RGB swatches with grid borders |
| Retention | Original WMF/EMF bytes and mode/extents in WordPad/RTF; serialized WMF/EMF/palette payloads in native CLP files |

Text substitutes the existing bundled font; exact face matching, non-ASCII
characters, rotated/reflected text, negative dx/spacing,
geometric dashed pens, dashed curve outlines, thick ellipse outlines, hatched brushes,
non-copy thick strokes and filled polygons,
world transforms, arcs, paths, complex regions, poly-polygons and EMF+ playback
are explicitly unsupported. Palette entries using PC_EXPLICIT also return an
unsupported result because their display palette index is not an RGB colour.
These failures retain the source. PICT and OLE activation remain deferred.
A font record's width (lfWidth) is accepted and the bundled face is drawn
with its own advances at the record's height: GDI's horizontal scaling to
the requested average width is not synthesized (fx-pointprint c34: Windows
98's stock LOGFONTs carry their natural widths, e.g. SYSTEM_FONT 16x7, and
GDI32's WMF recorder writes the stock font as a font record when a RestoreDC
selects it again; before, the custom width was refused). Since fx-pointprint
c35 GDI32's EMF recorder references stock objects (ENHMETA_STOCK_OBJECT |
index, as Windows): DC_BRUSH / DC_PEN play as the white brush and black pen
of a fresh DC; the stock fonts kept the preview's approximation (16 pixels,
regular) until c36, so a recorded SYSTEM_FONT previewed regular, not bold.
Since fx-pointprint c36 the preview draws Windows 98's stock fonts, the table of
GDI32 (`sdk/win32/gdi32/font.c stock_specs`, from Windows 98 SE's GDI.EXE):
OEM_FIXED/ANSI_FIXED/ANSI_VAR 12 pixels regular, SYSTEM_FONT 16 bold (also the
font of a fresh DC, so default text previews bold), DEVICE_DEFAULT 16 regular
(lfHeight 0), SYSTEM_FIXED 15 regular, DEFAULT_GUI -11 regular; the bundled
regular/bold face is scaled to the height. A changed DC brush/pen colour
(SetDCBrushColor/SetDCPenColor in an enhanced metafile) arrives as a created
solid brush/pen that is selected, and the previous colour object is deleted while
still selected: the enhanced player then selects the default pen/brush/font (as
GDI32's own player), where a Windows metafile (META_DELETEOBJECT) and a saved
state that still holds the object remain errors.

The file limit is 16 MiB; natural sides above 8192 are refused. Preview output
is reduced by an integer factor to sides <=2048 and <=1,048,576 pixels. Object
storage is fixed at 256 slots including stock objects; polygons/text have at
most 4096 points/characters, clips at most 16 excluded rectangles, and streams
at most 65,536 records. A 32-million-unit drawing budget covers raster work,
line steps and polygon crossing insertion work. Temporary arrays are heap
allocated to stay within the SDK's 4 KiB frame bound. All failures free the
entire private player and discard its partial raster.

[SetMapMode](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setmapmode)
fixes the physical units. One inch at 96 dpi is independently tested in each
mode, including nonzero origins. The native mapper uses 377,953 pixels per
100 metres at 96 dpi and 393,701 / 3,937,008 English units per 100 metres.
The pre-existing EMF mapper's English divisors are ten times these values;
that separate Win32 behaviour is flagged for lead review, without changing its
playback in this directive's record-identifier extraction.

The serialized 12-byte WMF prefix also matches Microsoft's documented
[packed metafile payload](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpeclip/051ca890-f6f1-4a9a-a86b-b59827b698bc).
Native CLP saves keep this existing Ciuki serialization, as well as raw EMF
and LOGPALETTE payloads. Cross-version Windows CLP file interoperability is
not established by the host round-trip tests.

The shared player and private record header retain LGPL-2.1-or-later notices
from the existing GDI implementation. The reused font remains covered by
`assets/fonts/LICENSES.TXT` (SIL OFL 1.1). Build input hashes include both
external private headers used by the native toolkit.

[LineTo](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-lineto)
excludes the terminal point. Native line records preserve that rule; independent
pixel fixtures check that the final column of their horizontal line stays white.

## Review corrections (fx-os-metaview2)

The follow-up preserves the existing bounded playback contract:

- [MS-EMF SMALLTEXTOUT](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-emf/20eee81d-0bd4-42d1-a624-860adfe62358)
  identifies record 108 as drawing text. This record remains unsupported and
  returns `-ENOTSUP`, discarding all output; it must never change character spacing.
- Each playback iteration checks both the record handler's return value and the
  player's sticky resource error. A final clipping record cannot hide an invalid
  mapped coordinate merely because EOF follows it.
- Word's existing PIC/PICF METAFILEPICT fields at bytes 6/8/10 and Write's at
  bytes 0/2/4 supply the WMF mode and signed source extents. Keep these alongside
  the original bytes and the separate document goal/scale fields, including on
  RTF save/reload. The Write header layout was also checked against
  [AbiWord's upstream WRI_PICTURE_HEADER](https://github.com/AbiWord/abiword/blob/master/plugins/mswrite/xp/ie_imp_MSWrite.cpp).
  The existing legacy Write `0x88` marker keeps its anisotropic default.
- [ENHMETAHEADER](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-enhmetaheader)
  supplies the EMF physical frame in 0.01 mm. WordPad reads it when creating the
  picture, before any layout or rasterization; natural twips use that physical
  frame, rounded to the nearest twip. A zero frame uses inclusive pixel bounds.
  Reduced preview pixels never replace those natural document dimensions.

Independent regressions exercise valid SMALLTEXTOUT fallback, final intersection
and exclusion clips in both formats, imported Word/Write pictures with no mapping
records, and small/large EMF paste before painting with printed and RTF sizes.
