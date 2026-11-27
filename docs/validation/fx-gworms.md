# fx-gworms: Worms Armageddon crash at DirectX2D.dll+23C7h (LoadImage side cap)

Directive: `docs/directives/fx-gworms.md` (owner report 2026-11-20 23:18, T23 upd12j, identity
dc333585). Host evidence only (2026-11-21); no image has been built from this state.

## Cause

The T23 record (`[win32] crash pid=154 ... module=DirectX2D.dll+000023c7`, registers
`r=00000000,001c588c,00000000,001c588c,00000000,001c5854,001c5860,001c57dc`) is
`_reBitmapGetWritePtr` (DirectX2D RVA 23B0h) reading `[esi]` with ESI, the reBitmap handle,
NULL. The frame proves the caller:

- At entry ESP was 1C5854h and EBP 1C5860h: a `push ebp; mov ebp,esp; push ecx` wrapper.
- EBX = EDX = 1C588Ch is the surface-pointer out-argument.
- Only DXMfc.dll's function at RVA 24855h fits (`sub esp,20h`; the out-pointer is `[ebp-4]` =
  1C588Ch with EBP 1C5890h; caller ESP before its two pushes 1C5870h). None of wa.exe's four
  wrapper call sites (40945Ch, 40A36Bh, 40A511h, 434B1Ah) or its five direct calls fit.
- The saved EDI = 7137E6h is wa.exe's `"DirectX2D.dll"` buffer (7137D8h + 14): the fault is
  inside the frontend set-up after the DLL is bound, with ESI = 575FE0h (wa.exe's application
  object).

DXMfc 24855h copies a rectangle of a loaded image into a sprite. It is called from
`CDxFont::Create` (121C3h) at 124EEh, which:

1. loads the font sheet with `CDXImage::Load` (246F0h) and ignores the result. The load is
   `LoadImageA(resource)`, then `LoadImageA(NULL, name, IMAGE_BITMAP, 0, 0,
   LR_LOADFROMFILE|LR_CREATEDIBSECTION)`, `GetObjectA(sizeof(DIBSECTION))`, 8 bpp only;
2. for each of 160 glyph cells, computes the non-blank rectangle and calls
   `CSprite::Create(w, h, flags)` (24D8Ah = `_reBitmapCreate(w, h, 10000h, flags)`) through
   the vtable, ignoring the result;
3. copies the glyph with `_reBitmapGetWritePtr` on the sprite.

wa.exe 483CC0h opens the frontend: `_reDisplayOpenVideo(640,480,8,3,0)`, backdrop, stars,
cursor, then `CDxFont::InitFonts("Graphics")` (1292Fh). That loads StdFont (cell 16, flags 4),
MedFont (24, 4), BigFont (32, 4) and SmlFont (12, 8).

`Graphics\BigFont.bmp` is a 32x5120 8-bpp uncompressed DIB. `sdk/win32/user32/bmpfile.h`
`bmp_dib_admit` refused any DIB wider or taller than 4096 pixels, so LoadImageA returned NULL.
The sheet stayed 0 pixels wide and every glyph rectangle was empty. `_reBitmapCreate` refused
the 0 x -32 size (81000017h) and left the handle NULL, and the first copy faulted at +23C7h.
That limit was a defensive bound added with the fx-gap61 BMP loader. It has no Windows
counterpart.

Of the 927 bitmaps in the game's data1.cab, BigFont.bmp is the only one with a side above
4096, and none has one above 8192.

### fx-wormsrun revisited

fx-wormsrun attributed this crash to OpenVideo failing on the `DDSCAPS_3DDEVICE` primary. That
was wrong about the crash; its DirectDraw change was right. With 47c32f7d3 the T23 log shows
the lease grant, the native palette load and the first frames, without the 1 s revoke of the
failure path. So OpenVideo now succeeds, and the crash persisted because `InitFonts` runs after
OpenVideo whatever its result. On upd12f the same frontend path had stopped one step earlier,
at wa.exe+1F31h (`rand() % 0` on an empty stars list, fixed by c26b16f16). The 3DDEVICE
contract change (Wine 10.0 `ddraw_surface_create`) stays.

## Sources

- Wine 10.0 `dlls/user32/cursoricon.c` `BITMAP_Load`: maps the file, checks `'BM'`, reads the
  header with `DIB_GetBitmapInfo` and creates the bitmap. It has no side limit.
  <https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/cursoricon.c>
- Wine 10.0 `dlls/win32u/dib.c` `is_valid_dib_format`. It refuses only `biWidth <= 0`,
  `biHeight == 0`, a zero planes/bit count, and `UINT_MAX / stride < |biHeight|` (overflow).
  `NtGdiCreateBitmap` (`dlls/win32u/bitmap.c`) refuses sides above 7FFFFFFh.
  <https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dib.c>
- The Windows 9x limit is in bytes, not per side:
  - Microsoft's CreateBitmap note "Windows 95/98/Me: the created bitmap cannot exceed 16MB in
    size", quoted in <https://bugzilla.mozilla.org/show_bug.cgi?id=101018>, which also reports
    0xFF0000 measured on Windows 98;
  - Microsoft KB Q163878, the NT 4.0 bitmap size limits and the CreateDIBSection workaround:
    <https://techshelps.github.io/MSDN/KB/Source/winnt/q163878.htm>.
- unshield (libunshield `header.c`/`file.c`) for the InstallShield 5 cabinet layout the test
  reads.

## Decision and implementation

- `sdk/win32/user32/bmpfile.h`: `bmp_dib_admit` has no side limit of its own. LoadImage now
  admits what the DIB layer admits (`dib_layout_read`: 8192 per side, pitch x height computed
  in range). The pixels must still lie inside the file, so memory stays bounded by the file
  read.
- No DirectDraw, GDI or kernel change. Every `CreateSurface` of the sequence was already
  correct (see the host evidence).

## Class audit (bitmap side caps stricter than Windows)

| Site | Limit | Status |
| --- | --- | --- |
| `user32/bmpfile.h` `bmp_dib_admit` (LoadImage from file or resource, CopyImage/resampled loads through `dib_to_bitmap`) | was 4096 | removed (this fix) |
| `apps/libdeskui/dibparse.h` `dib_layout_read` (all DIB parsing: GDI, USER, desktop) | 8192 per side | kept; no game asset above 8192 is known. Windows 9x has a 16 MB byte limit and 16-bit GDI coordinates (32767). Raising it needs an audit of 32-bit arithmetic in gdi32/libdeskui (decision for the lead) |
| `gdi32/dib.c` `w32_dib_validate`, `gdi32/bitmap.c` CreateBitmap/CreateDIBitmap | 8192 | same as above |
| `ddraw/surface.c` CreateSurface | 8192 | same as above; DirectDraw 6/7 bounds surfaces by memory |
| `gdi32/metafile.c` DIB records (StretchDIBits/SetDIBitsToDevice playback) | 4096 | metafile playback only, not on the LoadImage/DirectDraw path. Left as is and reported |

## Host evidence

- `tests/host/win32/ddraw/pe_dx2d.c` with `test_ddraw.py`
  `test_real_team17_directx2d_frontend_and_dxmfc_fonts`. Local only: it skips without the CD.
  - The owner's DirectX2D.dll and six Graphics files are extracted from data1.cab under
    `build/` and removed after the run.
  - A small loader maps the DLL inside the i386 PE replay.
  - Its DDRAW/GDI32 imports run the production code.
  - LoadImageA uses the production `bmpfile.h` admission.
  - The test drives wa.exe and DXMfc's frontend sequence (OpenVideo, backdrop, 129 stars
    sprites, the four font sheets).
  - Before: `LoadImageA refused Graphics\BigFont.bmp`, 160 glyphs refused with 81000017h at size
    0 x -32 (the T23 NULL handle).
  - After: 769 sprites, none refused.
- `tests/host/win32/formats/test_xf1_bmp.py` `test_tall_sprite_sheet_admitted`. A synthetic
  32x5120 sheet decodes like Pillow, and a side of 8193 is still refused. It fails before the
  fix (`REJECT dib`).
- The replay links with `/opt:noref`. With reference elimination, lld bound the replay's locally
  defined KERNEL32 stand-ins that gdi32 imports to the image base, and `CreateDIBSection` jumped
  to 400000h. `pe_indexed` never reaches those imports.
