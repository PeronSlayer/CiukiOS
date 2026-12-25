#!/usr/bin/env python3
"""Decode the command streams recorded by the CiukiOS Trident capture harness
(tests/host/trident_vendor/capture.c) from Trident's Windows 2000 Blade ICDs.

Two grammars (docs/design/trident-blade-3d-commands.md):

* Blade engine (tridicdp.dll, "buf" blocks): (offset, value) pairs relative to
  GEbase 0x2100; offset 0x3c (primitive type) is followed by a count word
  (bits 15-0 = n - 1) and n vertex dwords streamed to GEbase+0x40 upward, then
  one pad dword when n is even (trid3d.dll 0x51b20).
* XP engine (tridicdf.dll, "dma" blocks): tagged dwords of the command DMA
  engine.  0x7f88RRRf writes register 0x2000 + 4*RRR; 0xffcFFFFF loads the
  primitive format; 0xffeFFFFF starts a primitive whose vertices follow;
  0xff800000 pads to 16 bytes (tridxp.dll 0x86510).

The decoders refuse anything they cannot place, so new evidence shows up as an
error rather than being skipped.  No vendor code or data is reproduced here.
"""
import struct
import sys


class DecodeError(Exception):
    pass


def f32(w):
    return struct.unpack('<f', struct.pack('<I', w))[0]


def parse_capture(path):
    """Return a list of blocks: dicts with kind ('buf', 'dma', 'scene'), head, words."""
    out, cur = [], None
    with open(path) as fh:
        for line in fh:
            t = line.split()
            if not t:
                continue
            if t[0] in ('buf', 'dma'):
                if 'truncated' in t:
                    raise DecodeError('truncated capture block: ' + line.strip())
                cur = {'kind': t[0], 'head': line.strip(), 'words': [], 'count': int(t[-1])}
                out.append(cur)
            elif t[0] in ('note', 'esc'):
                if t[0] == 'note' and len(t) > 2 and t[1] == 'scene':
                    out.append({'kind': 'scene', 'head': ' '.join(t[2:]), 'words': []})
                cur = None
            elif cur is not None:
                cur['words'] += [int(x, 16) for x in t]
    for b in out:
        if b['kind'] != 'scene' and len(b['words']) != b['count']:
            raise DecodeError('short block: ' + b['head'])
    return out


# ---------------------------------------------------------------- Blade engine
BLADE_REGS = {
    0x08: 'dst1', 0x0c: 'dst2', 0x30: 'attribute', 0x3c: 'type', 0x44: 'command',
    0x4c: 'zfunc', 0x50: 'texfunc', 0x54: 'clip0', 0x58: 'clip1', 0x60: 'fg',
    0x6c: 'pattern', 0x84: 'bitmask',
    0x7c: 'alpha', 0x80: 'alphafunc', 0xa0: 'texctl', 0xa4: 'texcolour',
    0xac: 'texbound', 0xb8: 'dstbase0', 0xbc: 'dstbase1', 0xc0: 'dstbase2',
    0xc4: 'dstbase3', 0xd8: 'zbase',
}
for _l in range(9):
    BLADE_REGS[0xdc + 4 * _l] = 'texbase%d' % _l


def blade_words_per_vertex(attr):
    return ((attr >> 28) & 1) + ((attr >> 27) & 1) + ((attr >> 26) & 1) + \
        ((attr >> 29) & 1) + 2 * ((attr >> 30) & 1) + (attr >> 31) + 2


def decode_blade(words):
    """Return [('reg', offset, value) | ('prim', type, [vertex dwords])]."""
    out, i, attr = [], 0, None
    while i < len(words):
        if i + 1 >= len(words):
            raise DecodeError('dangling Blade word %08x' % words[i])
        off, val = words[i], words[i + 1]
        if off == 0x3c:
            if i + 2 >= len(words):
                raise DecodeError('primitive without count')
            hdr = words[i + 2]
            if hdr >> 16 != 0x0040:
                raise DecodeError('Blade count word %08x' % hdr)
            n = (hdr & 0xffff) + 1
            vals = words[i + 3:i + 3 + n]
            if len(vals) != n:
                raise DecodeError('short vertex stream')
            if attr is None:
                raise DecodeError('primitive before attribute')
            if (val >> 30) == 0:
                # Rasterization-engine target (lines, points): edge-walk
                # parameters computed by the ICD, not setup-engine vertices.
                out.append(('rprim', val, vals))
                i += 3 + n
                if n % 2 == 0:
                    if i >= len(words) or words[i] != 0:
                        raise DecodeError('missing pad dword')
                    i += 1
                continue
            if (val >> 30) != 1:
                raise DecodeError('reserved loading target %08x' % val)
            per = blade_words_per_vertex(attr)
            full = (val >> 21) & 1
            if n != (3 if full else 1) * per:
                raise DecodeError('vertex count %d does not match type %08x attr %08x' % (n, val, attr))
            out.append(('prim', val, vals))
            i += 3 + n
            if n % 2 == 0:
                if i >= len(words) or words[i] != 0:
                    raise DecodeError('missing pad dword')
                i += 1
            continue
        if off not in BLADE_REGS:
            raise DecodeError('unknown Blade register offset %#x' % off)
        if off == 0x30:
            attr = val
        out.append(('reg', off, val))
        i += 2
    return out


# ------------------------------------------------------------------ XP engine
XP_FMT_FIXED = 0x30000          # bits 17-16 set in every captured format word
XP_FMT_Z, XP_FMT_W, XP_FMT_ARGB, XP_FMT_FOG, XP_FMT_TEX0 = 0x08000, 0x04000, 0x02000, 0x01000, 0x00c00
XP_FMT_TEX1 = 0x00300           # round 8: the second U/V pair (GL_ARB_multitexture unit 1), after the first
XP_PRIM = {0x00: 1, 0x10: 2, 0x20: 3}   # points, lines, triangles


def xp_words_per_vertex(fmt):
    """Vertex dwords for an XP primitive format word: X, Y, [Z], [W], [ARGB], [fog], [U, V], [U1, V1]
    (order observed in the round 2 captures; round 8: the second pair).  Unknown bits are refused."""
    f = fmt & 0xfffff
    known = XP_FMT_FIXED | XP_FMT_Z | XP_FMT_W | XP_FMT_ARGB | XP_FMT_FOG | XP_FMT_TEX0 | XP_FMT_TEX1 | 0xf0
    if (f & ~known) or (f & XP_FMT_FIXED) != XP_FMT_FIXED or (f & 0xf0) not in XP_PRIM:
        raise DecodeError('unknown XP format bits %08x' % fmt)
    if (f & XP_FMT_TEX0) not in (0, XP_FMT_TEX0) or (f & XP_FMT_TEX1) not in (0, XP_FMT_TEX1):
        raise DecodeError('partial texture field %08x' % fmt)
    if f & XP_FMT_TEX1 and not f & XP_FMT_TEX0:
        raise DecodeError('second U/V pair without the first %08x' % fmt)
    return 2 + bool(f & XP_FMT_Z) + bool(f & XP_FMT_W) + bool(f & XP_FMT_ARGB) + \
        bool(f & XP_FMT_FOG) + (2 if f & XP_FMT_TEX0 else 0) + (2 if f & XP_FMT_TEX1 else 0)


def xp_new_vertices(draw, fmt):
    """Bit 15 of the draw word: all vertices of the primitive are new; else one
    vertex replaces a slot of the previous primitive (strips)."""
    return XP_PRIM[fmt & 0xf0] if draw & 0x8000 else 1


def decode_xp(words):
    """Return [('reg', reg, value) | ('fmt', word) | ('draw', word, [vertex dwords]) | ('pad',)]."""
    out, i, fmt = [], 0, None
    while i < len(words):
        w = words[i]
        if (w & 0xffff000f) == 0x7f88000f:
            if i + 1 >= len(words):
                raise DecodeError('register tag without value')
            out.append(('reg', 0x2000 + ((w >> 4) & 0xfff) * 4, words[i + 1]))
            i += 2
        elif w == 0xff800000:
            out.append(('pad',))
            i += 1
        elif (w >> 20) == 0xffc:
            fmt = w
            out.append(('fmt', w))
            i += 1
        elif (w >> 21) == 0x7ff:   # 0xffe/0xfff: draw; bit 20 = line pattern
            if fmt is None:
                raise DecodeError('draw before format')
            n = xp_new_vertices(w, fmt) * xp_words_per_vertex(fmt)
            vals = words[i + 1:i + 1 + n]
            if len(vals) != n:
                raise DecodeError('short XP vertex data after %08x' % w)
            out.append(('draw', w, vals))
            i += 1 + n
        else:
            raise DecodeError('unknown XP word %08x at %d' % (w, i))
    return out


def decode_file(path):
    res = []
    for b in parse_capture(path):
        if b['kind'] == 'buf':
            res.append(('buf', b['head'], decode_blade(b['words'])))
        elif b['kind'] == 'dma':
            res.append(('dma', b['head'], decode_xp(b['words'])))
        else:
            res.append(('scene', b['head'], []))
    return res


if __name__ == '__main__':
    for path in sys.argv[1:]:
        print('==', path)
        for kind, head, items in decode_file(path):
            print(kind, head)
            for it in items:
                if it[0] == 'reg':
                    print('  %04x := %08x' % ((0x2100 + it[1]) if kind == 'buf' else it[1], it[2]))
                elif it[0] in ('prim', 'rprim'):
                    print('  prim %08x: %s' % (it[1], ' '.join('%g' % f32(x) if (x >> 23) & 0xff else '%08x' % x
                                                                for x in it[2])))
                elif it[0] == 'fmt':
                    print('  fmt %08x' % it[1])
                elif it[0] == 'draw':
                    print('  draw %08x: %s' % (it[1], ' '.join('%08x' % x for x in it[2])))
