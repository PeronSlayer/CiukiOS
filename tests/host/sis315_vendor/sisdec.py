#!/usr/bin/env python3
"""Decode a sisload capture: records (tag, n, n dwords). Framing per the ICD's own queue-dump routine."""
import struct, sys
def f32(x): return struct.unpack('<f', struct.pack('<I', x))[0]
def records(path):
    d = open(path, 'rb').read(); i = 0
    while i + 8 <= len(d):
        tag, n = struct.unpack_from('<II', d, i); i += 8
        yield tag, list(struct.unpack_from('<%dI' % n, d, i)); i += 4 * n
def decode(w, out, vsize=[0]):
    i = 0
    while i < len(w):
        h = w[i]
        if h == 0x168F0000: out('  NIL'); i += 1; continue
        if (h & 0x1FF00000) != 0x16800000 or i + 1 >= len(w):
            out('  ?? %08x' % h); i += 1; continue
        t = h >> 30; d1 = w[i + 1]
        if t == 0:
            eng = '3D' if h & 0x20000000 else '2D'
            reg = h & 0xffff
            extra = ''
            if reg == 0x8AE0: vsize[0] = (d1 >> 20) & 0x3f; extra = '  (vertex dwords=%d)' % vsize[0]
            out('  W%s %04x = %08x%s' % (eng, reg, d1, extra)); i += 2
        elif t == 1:
            n = d1 & 0xfffff; reg = h & 0xffff
            out('  BURST %08x/%08x reg %04x x%d' % (h, d1, reg, n))
            for k in range(n): out('    %04x = %08x  (%g)' % (reg + 4 * k, w[i + 2 + k], f32(w[i + 2 + k])))
            i += 2 + n
        elif t == 2:
            n = d1 & 0xfffff
            kind = '2D-PACKET' if (h & 0xffff0000) == 0x968A0000 else 'PACKET'
            out('  %s %08x/%08x len %d' % (kind, h, d1, n))
            data = w[i + 2:i + 2 + n]
            vs = vsize[0] or 8
            for k in range(0, n, vs):
                chunk = data[k:k + vs]
                out('    ' + ' '.join('%08x' % x for x in chunk) + '   | ' + ' '.join('%.3g' % f32(x) for x in chunk[:4]))
            i += 2 + n
        else:
            out('  TYPE3 %08x' % h); i += 1
def main():
    out = print
    for tag, w in records(sys.argv[1]):
        if tag == 0x4d41524b: out('== MARK ' + struct.pack('<%dI' % len(w), *w).split(b'\0')[0].decode())
        elif tag == 0x48445220: out('-- DISPATCH sub=%x flags=%x in2=%x in3=%x in6=%x in7=%x in8=%x in9=%x' % tuple(w))
        else: decode(w, out)
main()
