"""Authored ICO/CUR/RT_ICON fixtures: BI_BITFIELDS 16/32-bit (INFO+masks, V3,
V4, V5 headers), 32-bit alpha, PNG-compressed images. Expected ARGB is
written from the source colours, independently of the decoders.
SPDX-License-Identifier: MIT"""
import struct, zlib

N = 16


def src(n=N):
    """Straight RGBA source image (top-down): quadrants with distinct colours,
    a transparent diagonal and a half-transparent column."""
    px = []
    for y in range(n):
        for x in range(n):
            if x == y:
                px.append((0, 0, 0, 0))
            elif x < n // 2 and y < n // 2:
                px.append((255, 0, 0, 255))
            elif x >= n // 2 and y < n // 2:
                px.append((0, 255, 0, 255))
            elif x < n // 2:
                px.append((0, 0, 255, 255))
            else:
                px.append((255, 255, 255, 255))
    return px


def expected(px, alpha=True):
    out = []
    for r, g, b, a in px:
        a = a if alpha else 255
        out.append(0 if a == 0 else (a << 24 | r << 16 | g << 8 | b))
    return out


def dib(n, bpp, rows, header, comp, masks, mask_in_header, and_rows=None, colors=0):
    head = struct.pack('<IiiHHIIiiII', header, n, 2 * n, 1, bpp, comp, 0, 0, 0, colors, 0)
    extra = b''
    if header > 40:
        extra = struct.pack('<4I', *masks) if header >= 56 else struct.pack('<3I', *masks[:3])
        extra += b'\0' * (header - 40 - len(extra))
    elif comp == 3:
        extra = struct.pack('<3I', *masks[:3])      # masks follow the 40-byte header
    pitch = (n * bpp + 31) // 32 * 4
    xor = b''.join(rows[y].ljust(pitch, b'\0') for y in range(n - 1, -1, -1))
    mp = (n + 31) // 32 * 4
    andm = (and_rows or [b'\0' * mp] * n)
    andm = b''.join(r for r in reversed(andm))
    return head + extra + xor + andm


def pack_rows(px, bpp, masks, order):
    rows = []
    for y in range(N):
        row = b''
        for x in range(N):
            r, g, b, a = px[y * N + x]
            if bpp == 16:
                def f(v, m):
                    sh = (m & -m).bit_length() - 1
                    return ((v * (m >> sh) + 127) // 255) << sh
                v = f(r, masks[0]) | f(g, masks[1]) | f(b, masks[2]) | (f(a, masks[3]) if masks[3] else 0)
                row += struct.pack('<H', v)
            else:
                v = (r * (masks[0] // 255 if False else 1))  # placeholder, replaced below
                ch = {'r': r, 'g': g, 'b': b, 'a': a}
                val = 0
                for c, m in zip('rgba', masks):
                    if m:
                        sh = (m & -m).bit_length() - 1
                        val |= ch[c] << sh
                row += struct.pack('<I', val)
        rows.append(row)
    return rows


def png(px, n=N):
    raw = b''.join(b'\0' + b''.join(bytes(px[y * n + x]) for x in range(n)) for y in range(n))
    def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', n, n, 8, 6, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def ico(images, n=N):
    head = struct.pack('<HHH', 0, 1, len(images))
    off = 6 + 16 * len(images); body = b''; entries = b''
    for i in images:
        entries += struct.pack('<BBBBHHII', n % 256, n % 256, 0, 0, 1, 32, len(i), off + len(body))
        body += i
    return head + entries + body


def fixtures():
    px = src()
    out = {}
    m565 = (0xf800, 0x07e0, 0x001f, 0)
    out['bf565_info.bin'] = (dib(N, 16, pack_rows(px, 16, m565, 'rgb'), 40, 3, m565, False), expected(px, False), 'opaque')
    m1555 = (0x7c00, 0x03e0, 0x001f, 0x8000)
    out['bf1555_v4.bin'] = (dib(N, 16, pack_rows(px, 16, m1555, 'rgb'), 108, 3, m1555, True), expected(px), 'alpha')
    mbgra = (0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000)
    out['bf32_v5.bin'] = (dib(N, 32, pack_rows(px, 32, mbgra, 'rgb'), 124, 3, mbgra, True), expected(px), 'alpha')
    mswap = (0x000000ff, 0x0000ff00, 0x00ff0000, 0)
    out['bf32_swapped_info.bin'] = (dib(N, 32, pack_rows(px, 32, mswap, 'rgb'), 40, 3, mswap, False), expected(px, False), 'opaque')
    out['bf32_v3_alpha.bin'] = (dib(N, 32, pack_rows(px, 32, mbgra, 'rgb'), 56, 3, mbgra, True), expected(px), 'alpha')
    p = png(px)
    out['png.bin'] = (p, expected(px), 'alpha')
    out['png.ico'] = (ico([p]), expected(px), 'alpha')
    out['bf565.ico'] = (ico([out['bf565_info.bin'][0]]), expected(px, False), 'opaque')
    return out


BAD = {
    'bitfields_zero_mask.bin': dib(N, 16, [b'\0' * 32] * N, 40, 3, (0, 0x7e0, 0x1f, 0), False),
    'bitfields_overlap.bin': dib(N, 16, [b'\0' * 32] * N, 40, 3, (0xffff, 0x7e0, 0x1f, 0), False),
    'bitfields_8bpp.bin': dib(N, 8, [b'\0' * 16] * N, 40, 3, (0xe0, 0x1c, 0x03, 0), False),
    'png_truncated.bin': png(src())[:60],
}


def user_fixtures(out):
    """32x32 images for USER's fixed-size icon model: alpha DIB and PNG."""
    n = 32
    px = []
    for y in range(n):
        for x in range(n):
            a = (255, 0, 127, 128)[x % 4]
            px.append(((x * 8) & 255, (y * 8) & 255, (x + y) * 4 & 255, a))
    def want(px):
        o = b''
        for r, g, b, a in px:
            o += struct.pack('<I', 0 if a < 128 else 0xff000000 | r << 16 | g << 8 | b)
        return o
    rows = []
    for y in range(n - 1, -1, -1):
        rows.append(b''.join(struct.pack('<BBBB', b, g, r, a) for r, g, b, a in px[y * n:(y + 1) * n]))
    head = struct.pack('<IiiHHIIiiII', 40, n, 2 * n, 1, 32, 0, 0, 0, 0, 0, 0)
    d = head + b''.join(rows) + b'\0' * (4 * n)
    (out / 'alpha32.dib').write_bytes(d); (out / 'alpha32.exp').write_bytes(want(px))
    (out / 'png32.bin').write_bytes(png(px, n)); (out / 'png32.exp').write_bytes(want(px))
