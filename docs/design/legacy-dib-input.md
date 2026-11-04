# Legacy DIB input (fx-os-dib)

The GDI, clipboard and USER resource consumers share a bounded layout parser
and RLE decoder. Accept CORE (12), INFO (40), classic mask extensions (52/56),
V4 (108) and V5 (124) headers. CORE uses unsigned dimensions and RGBTRIPLE
palettes and supports 1/4/8/24 bpp. INFO-family palettes use RGBQUADs (or WORD
logical-palette indexes in GDI). Rows are DWORD aligned and bottom-up unless
an INFO-family uncompressed header explicitly requests top-down storage.

BI_RLE8/BI_RLE4 are legal only for bottom-up 8/4 bpp respectively. Decode
encoded and absolute runs, WORD padding, EOL, EOB and unsigned deltas into
indexed rows with separate write coverage. Clipboard materialization uses
palette index zero for unwritten pixels; GDI raster transfers preserve the destination
for delta skips, short EOLs and early EOB. Explicit palette index zero remains
a written pixel. Compressed SetDIBits/SetDIBitsToDevice process the complete
image, ignoring start/nonzero lines; lines == 0 remains a no-op. The return
count is the source height, including when destination bounds clip the transfer;
SetDIBits aligns the source and destination top rows. Require a bounded stream and EOB; reject runs,
deltas and palette references outside the image. Finish validation before
publishing an output or touching a destination bitmap. A direct Win32 pointer
API supplies no allocation length: its caller owns the header/table allocation,
and biSizeImage supplies the compressed-stream bound. Packed clipboard and
resource inputs additionally validate against their actual byte lengths.
CreateDIBSection and GetDIBits remain uncompressed storage/output APIs; this
change adds compressed input decoding, not an RLE encoder.

USER icon/cursor resources accept uncompressed CORE/INFO-family XOR images,
including 16/32-bpp bitfields. The stored height covers XOR and AND images;
both masks retain their own DWORD pitch and the actual rectangular dimensions.
Validate cursor hotspots before resampling. Preserve the XOR colour even when
the AND bit is set, so DrawIconEx retains its existing AND/XOR semantics.
PNG resource images and alpha compositing are outside the Win98 boundary.
Colour profiles are not interpreted; V4/V5 headers supply layout and masks.

Sources checked before implementation:

- [Microsoft Bitmap Header Types](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-header-types): header/palette families, row alignment and orientation.
- [Microsoft Bitmap Compression](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-compression): RLE commands and absolute-run WORD alignment.
- [Microsoft BITMAPCOREHEADER](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-bitmapcoreheader): legal CORE depths and unsigned dimensions.
- [Microsoft BITMAPV4HEADER](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-bitmapv4header): embedded component masks and compression constraints.
- [Microsoft Icons, John Hornick (1995)](https://learn.microsoft.com/en-us/previous-versions/ms997538(v=msdn.10)): doubled height and separate XOR/AND images.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc28_8.htm`
  (Graphics Subsystem) and `wrkc24_3.htm` (Display Driver Overview): the shared
  32-bit DIB engine and classic display depths. These passages describe the
  graphics architecture; they do not specify individual RLE commands.

The modern documentation's minimum-client tables are not historical evidence
against Windows 98 support. No asset, clipboard protocol or public ABI changes
are needed.

Review follow-up sources and decisions (fx-os-dib2):

- [Microsoft Windows 3.0 DDK Adaptation Guide, SetRLEBits decoder](https://www.pcjs.org/documents/books/mspl13/win/w3ddkadp/):
  delta and EOL update coordinates; only encoded/absolute segments transfer
  pixels. Preserve destination storage outside those segments.
- [Upstream Wine bitmap conformance tests, mirrored in ReactOS](https://doxygen.reactos.org/df/db4/modules_2rostests_2winetests_2gdi32_2bitmap_8c_source.html#l04900):
  SetDIBits RLE8 tests retain the prefill in skipped pixels and ignore startscan
  and nonzero lines; SetDIBitsToDevice RLE8 checks the same at lines 5528–5535.
  These API observations supplement the format specification, which does not
  define scan-band API arguments. Apply the behavior to both RLE4 and RLE8.

The existing metafile recorder still normalizes DIB input to an uncompressed
bitmap without recording sparse write coverage. RLE-hole preservation on later
metafile playback is not established here; the directive assigns metafile
playback to audit item 10. The raster input APIs above retain coverage through
clipping, stretching and raster operations.
