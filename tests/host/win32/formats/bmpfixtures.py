"""Authored .BMP fixtures: OS/2 BITMAPCOREHEADER, Windows INFO/V4 headers and
BI_RLE4/BI_RLE8 streams (absolute, encoded, delta, end-of-line), written by
this generator (no external payloads). SPDX-License-Identifier: MIT"""
import struct

PAL = [(0, 0, 0), (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0), (0, 255, 255),
       (255, 0, 255), (255, 255, 255)] + [(i * 16, 255 - i * 16, i * 8) for i in range(8, 16)]


def file_header(body, off):
    return b'BM' + struct.pack('<IHHI', 14 + len(body), 0, 0, off)


def core(width, height, bpp, rows, gap=0):
    """rows are bottom-up packed byte rows; palette entries are BGR triples."""
    pal = b''.join(bytes((b, g, r)) for r, g, b in (PAL + [(0, 0, 0)] * 256)[:1 << bpp]) if bpp <= 8 else b''
    head = struct.pack('<IHHHH', 12, width, height, 1, bpp) + pal
    body = head + b'\0' * gap + b''.join(rows)
    return file_header(body, 14 + len(head) + gap) + body


def info(width, height, bpp, comp, data, colors=16, size_image=None, header=40, gap=0, pal_n=None):
    n = pal_n if pal_n is not None else (colors if bpp <= 8 else 0)
    pal = b''.join(bytes((b, g, r, 0)) for r, g, b in PAL[:n])
    head = struct.pack('<IiiHHIIiiII', header, width, height, 1, bpp, comp,
                       len(data) if size_image is None else size_image, 2835, 2835, colors if bpp <= 8 else 0, 0)
    head += b'\0' * (header - 40)
    body = head + pal + b'\0' * gap + data
    return file_header(body, 14 + len(head) + len(pal) + gap) + body


def rle8_stream():
    # 6x4 image, bottom-up. Row0: encoded run 6 of index 1.
    # Row1: absolute 3 (idx 2,3,4, pad) then encoded 3 of 5. Row2: delta over 2, run 4 of 6.
    # Row3 (top): end-of-line already issued; run 2 of 7, delta right 2 down 0, run 2 of 3.
    return bytes([6, 1, 0, 0,
                  0, 3, 2, 3, 4, 0, 3, 5, 0, 0,
                  0, 2, 2, 0, 4, 6, 0, 0,
                  2, 7, 0, 2, 2, 0, 2, 3, 0, 1])


def rle4_stream():
    # 7x3 bottom-up. Row0: encoded run 7 of nibbles (1,2). Row1: absolute 5 nibbles 3 4 5 6 7 (+pad)
    # then end of line. Row2: encoded 4 of nibble 9,a then delta right 1 and run 2 of (b,c).
    return bytes([7, 0x12, 0, 0,
                  0, 5, 0x34, 0x56, 0x70, 0, 0, 0,
                  4, 0x9a, 0, 2, 1, 0, 2, 0xbc, 0, 1])


def fixtures():
    out = {}
    # CORE: 1bpp 9x2 (pitch 4), 4bpp 5x3, 8bpp 3x3, 24bpp 1x1 (30 bytes, below the old 54 byte limit)
    out['core1.bmp'] = core(9, 2, 1, [bytes([0xAA, 0x80, 0, 0]), bytes([0x55, 0x00, 0, 0])])
    out['core4.bmp'] = core(5, 3, 4, [bytes([0x01, 0x23, 0x40, 0]), bytes([0x56, 0x78, 0x90, 0]), bytes([0xab, 0xcd, 0xe0, 0])])
    out['core8.bmp'] = core(3, 3, 8, [bytes([1, 2, 3, 0]), bytes([4, 5, 6, 0]), bytes([7, 8, 9, 0])])
    out['core24.bmp'] = core(1, 1, 24, [bytes([10, 200, 30, 0])])
    out['core8_gap.bmp'] = core(3, 3, 8, [bytes([1, 2, 3, 0]), bytes([4, 5, 6, 0]), bytes([7, 8, 9, 0])], gap=6)
    out['rle8.bmp'] = info(6, 4, 8, 1, rle8_stream(), colors=16)
    out['rle8_nosize.bmp'] = info(6, 4, 8, 1, rle8_stream(), colors=16, size_image=0)
    out['rle4.bmp'] = info(7, 3, 4, 2, rle4_stream(), colors=16)
    out['rle4_nosize.bmp'] = info(7, 3, 4, 2, rle4_stream(), colors=16, size_image=0)
    out['info8_gap.bmp'] = info(3, 2, 8, 0, bytes([1, 2, 3, 0, 4, 5, 6, 0]), colors=16, gap=10)
    out['v4_24.bmp'] = info(2, 2, 24, 0, bytes([0, 0, 255, 0, 255, 0, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 0, 0][:16]), header=108)
    return out


BAD = {
    'trunc_core.bmp': core(3, 3, 8, [bytes([1, 2, 3, 0])] * 3)[:-5],
    'rle8_no_eob.bmp': info(6, 4, 8, 1, rle8_stream()[:-2], colors=16),
    'rle8_overrun.bmp': info(6, 4, 8, 1, bytes([9, 1, 0, 1]), colors=16),
    'rle_topdown.bmp': info(6, -4, 8, 1, rle8_stream(), colors=16),
}
