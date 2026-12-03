#!/usr/bin/env python3
"""Decode an Intel740 instruction stream recorded by the CiukiOS capture
harness (tests/host/i740_vendor/capture.c).

The grammar implemented here is the working hypothesis documented in
docs/design/i740-3d-commands.md; the decoder refuses anything it cannot
place so that new evidence shows up as an error rather than being skipped.
"""
import struct
import sys


def f32(w):
    return struct.unpack('<f', struct.pack('<I', w))[0]


def parse_capture(path):
    """Return (notes, buffers) from a capture text file."""
    notes, bufs = [], []
    cur = None
    with open(path) as fh:
        for line in fh:
            line = line.rstrip('\n')
            if line.startswith('note '):
                notes.append(line[5:])
                cur = None
                if bufs is not None:
                    notes_marker = ('note', len(bufs), line[5:])
                    bufs.append(notes_marker)
            elif line.startswith('buf '):
                _, serial, phys, count = line.split()
                cur = {'serial': int(serial), 'phys': int(phys, 16), 'count': int(count), 'words': []}
                bufs.append(cur)
            elif cur is not None and line.strip():
                cur['words'].extend(int(x, 16) for x in line.split())
    return notes, bufs


def instruction_length(words, i):
    """Length in dwords of the instruction at words[i], or raise."""
    w = words[i]
    client = w >> 29
    if client == 0:            # 3D primitive: count dword, then (count-1) dword, then data
        if i + 1 >= len(words):
            raise ValueError('truncated primitive header')
        return 2 + (w & 0xffff)
    if client == 1:            # 3D state
        op = (w >> 16) & 0xff
        if op & 0x80:
            return 2 + (w & 0xffff)
        return 1
    if client == 2:            # 3D bulk state (palette/stipple)
        return 2 + (w & 0xffff)
    if client == 3:            # 2D BLT
        return 2 + (w & 0xff)
    if client == 4:            # instruction parser (MI)
        op = (w >> 16) & 0xff
        if op == 0x08:         # flush
            return 1
        if op == 0x00:         # store dword: address, value
            return 2 + (w & 0xff)
        if op == 0x02:         # batch buffer: address
            return 2
        raise ValueError('unknown MI opcode %#x in %08x' % (op, w))
    if client == 5:            # NOP / padding
        return 1
    raise ValueError('unknown client %d in %08x' % (client, w))


def describe(words, i, n):
    w = words[i]
    client = w >> 29
    body = words[i + 1:i + n]
    if client == 0:
        nverts = (w & 0xffff)
        kind = (w >> 16) & 0x1fff
        return 'PRIM kind=%#x dwords=%d arg=%08x data=%s' % (kind, nverts, body[0], ' '.join('%08x' % x for x in body[1:]))
    if client == 1:
        op = (w >> 16) & 0xff
        if op & 0x80:
            return 'S3D %02x  %s' % (op, ' '.join('%08x' % x for x in body))
        return 'S3D %02x = %04x' % (op, w & 0xffff)
    if client == 2:
        return 'BULK %04x n=%d %s' % ((w >> 16) & 0x1fff, len(body), ' '.join('%08x' % x for x in body[:8]) + (' ...' if len(body) > 8 else ''))
    if client == 3:
        return 'BLT2D %s' % ' '.join('%08x' % x for x in [w] + body)
    if client == 4:
        return 'MI   %s' % ' '.join('%08x' % x for x in [w] + body)
    if client == 5:
        return 'NOP  %08x' % w
    return '???  %08x' % w


def decode_words(words):
    out = []
    i = 0
    while i < len(words):
        n = instruction_length(words, i)
        if i + n > len(words):
            raise ValueError('instruction at %d (%08x) overruns the buffer (%d > %d)' % (i, words[i], i + n, len(words)))
        out.append((i, n, describe(words, i, n)))
        i += n
    return out


def vertices(words, i, n, stride=8):
    data = words[i + 2:i + n]
    vs = []
    for k in range(0, len(data) - stride + 1, stride):
        v = data[k:k + stride]
        vs.append(tuple(f32(x) for x in v[:4]) + tuple(v[4:]))
    return vs


def main(argv):
    for path in argv[1:]:
        notes, bufs = parse_capture(path)
        print('==', path)
        for b in bufs:
            if isinstance(b, tuple):
                if b[2].startswith('scene') or b[2].startswith('ddraw Blt') or b[2].startswith('ddraw Lock'):
                    print('   #', b[2])
                continue
            print('buffer %d phys=%08x count=%d' % (b['serial'], b['phys'], b['count']))
            for (i, n, d) in decode_words(b['words']):
                print('  %4d: %s' % (i, d))
                if (b['words'][i] >> 29) == 0:
                    for v in vertices(b['words'], i, n):
                        print('        v x=%.4f y=%.4f z=%.4f w=%.4f c=%08x s=%08x u=%08x v=%08x' % v)


if __name__ == '__main__':
    main(sys.argv)
