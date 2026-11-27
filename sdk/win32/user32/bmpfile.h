/* SPDX-License-Identifier: LGPL-2.1-or-later
 * .BMP file framing and DIB admission shared by LoadImage and the host tests.
 * Wine 10.0 dlls/user32/cursoricon.c CURSORICON_... load_image(): the file
 * is 'BM' plus a 14-byte BITMAPFILEHEADER and the pixels start at
 * bfOffBits when it is non-zero, otherwise right after the header and
 * colour table. Any DIB header (CORE, INFO, V2..V5) and BI_RLE4/BI_RLE8 are
 * accepted, as Windows does. */
#ifndef W32_BMPFILE_H
#define W32_BMPFILE_H
#include "../../../apps/libdeskui/dibparse.h"
#define BMP_FILE_HEADER 14u
/* Frame a file image: dib_bytes names the packed DIB length, bits_off is the
 * pixel offset inside it (0 = derive from header and colour table). */
static inline int bmp_file_frame(const uint8_t *f, uint32_t n, uint32_t *dib_bytes, uint32_t *bits_off)
{
    if (!f || n < BMP_FILE_HEADER + 12 || f[0] != 'B' || f[1] != 'M') return 0;
    uint32_t off = dib_u32(f + 10);
    *dib_bytes = n - BMP_FILE_HEADER;
    *bits_off = 0;
    if (off) {
        if (off < BMP_FILE_HEADER + 12 || off > n) return 0;
        *bits_off = off - BMP_FILE_HEADER;
    }
    return 1;
}
/* Admit a packed DIB for bitmap creation. *bits receives the pixel offset.
 * RLE streams must lie inside the data; the stream length is biSizeImage,
 * or everything after the pixel offset when a writer left it zero (the
 * caller then supplies the length through *rle_bytes).
 * fx-gworms: no side limit of its own. Team17's DXMfc.dll (Worms
 * Armageddon) loads its font sheets with LoadImage(LR_LOADFROMFILE |
 * LR_CREATEDIBSECTION); BigFont.bmp is 32x5120 and a 4096-pixel cap here
 * refused it: CDxFont::Create ignored the failure, built zero-width glyph
 * sprites, _reBitmapCreate refused them and _reBitmapGetWritePtr read the
 * NULL bitmap (T23 crash DirectX2D.dll+23C7h). Wine 10.0 BITMAP_Load
 * (dlls/user32/cursoricon.c) and is_valid_dib_format (dlls/win32u/dib.c)
 * refuse only a non-positive width, a zero height and a stride x height
 * overflow; Windows 9x bounds bitmaps by bytes (16 MB), not by a side. The
 * DIB layer's own limits (dib_layout_read) remain, and the pixels must lie
 * inside the file, so memory stays bounded by the file read. */
static inline int bmp_dib_admit(const uint8_t *dib, uint32_t size, uint32_t bits_off,
                                struct dib_layout *d, uint32_t *bits, uint32_t *rle_bytes)
{
    if (!dib || !dib_layout_read(dib, size, 0, d) || d->compression > 3 ||
        d->offset > size) return 0;
    uint32_t at = bits_off ? bits_off : d->offset;
    if (at < d->table || at > size) return 0;
    *rle_bytes = 0;
    if (d->compression == 1 || d->compression == 2) {
        uint32_t room = size - at, len = d->image_bytes ? d->image_bytes : room;
        if (len > room || !dib_rle(d, dib + at, len, 0)) return 0;
        *rle_bytes = len;
    } else if (d->size > size - at) return 0;
    *bits = at;
    return 1;
}
#endif
