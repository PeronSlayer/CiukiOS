"""Authored AVI layout fixtures (XF-4): idx1 bases, 'rec ' lists, OpenDML
indx/ix##/odml with RIFF AVIX segments, no index, many streams, duplicate
headers, junk and odd padding. Payload bytes are synthetic counters.
Layouts follow the Microsoft AVI RIFF reference and the OpenDML AVI 2.0 spec."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import struct


def chunk(kind, payload, pad=True):
    return kind + struct.pack('<I', len(payload)) + payload + (b'\0' if pad and len(payload) % 2 else b'')


def lst(kind, payload, pad=True):
    return chunk(b'LIST', kind + payload, pad)


def strl(kind, nframes, extra=b'', sample_size=0, header_len=56):
    """kind 'vids' (raw 'mrle', 4x4 8-bit) or 'auds' (PCM16 mono) or 'txts'."""
    if kind == b'vids':
        fmt = struct.pack('<IiiHHIIiiII', 40, 4, 4, 1, 8, 1, 0, 0, 0, 0, 0) + bytes(1024)
        strh = struct.pack('<4s4sIHHIIIIIIIIhhhh', b'vids', b'mrle', 0, 0, 0, 0, 1, 15, 0, nframes, 0, 0, 0, 0, 0, 4, 4)
    elif kind == b'auds':
        fmt = struct.pack('<HHIIHHH', 1, 1, 8000, 16000, 2, 16, 0)
        strh = struct.pack('<4s4sIHHIIIIIIIIhhhh', b'auds', b'\0\0\0\0', 0, 0, 0, 0, 1, 8000, 0, nframes * 4, 0, 0, 2, 0, 0, 0, 0)
    else:
        fmt = b''
        strh = struct.pack('<4s4sIHHIIIIIIIIhhhh', kind, b'\0\0\0\0', 0, 0, 0, 0, 1, 1, 0, nframes, 0, 0, 0, 0, 0, 0, 0)
    body = chunk(b'strh', strh[:header_len]) + (chunk(b'strf', fmt) if fmt else b'') + extra
    return lst(b'strl', body)


def payload(stream, n):
    """Chunk contents: video frames are 5..8 bytes, audio chunks 8 bytes
    (4 PCM16 samples); each is recognisable from (stream, n)."""
    if stream.kind == b'auds':
        return bytes((stream.number * 16 + n * 3 + i) & 255 for i in range(8))
    return bytes((stream.number * 16 + n * 5 + i) & 255 for i in range(5 + n % 4))


class Stream:
    def __init__(self, kind, number):
        self.kind, self.number = kind, number

    def tag(self, n):
        return b'%02d%s' % (self.number, b'wb' if self.kind == b'auds' else b'dc')


def build(kinds, order, *, idx=None, rec=0, segments=(), opendml=False, dup=False, junk=False,
          pc=False, ix=False, odd_tail=False, strh_len=56, trailing=b''):
    """kinds: stream kinds in strl order; order: [(stream, n)] in file order.
    idx: None, 'rel' (offsets from the 'movi' fourcc), 'abs' (from file start),
    'bad' (offsets outside the file). rec: chunks per 'rec ' list.
    segments: chunk counts of the first movi and of each RIFF AVIX movi.
    opendml: odml LIST, indx super indexes in every strl and ix## in movi."""
    st = [Stream(k, i) for i, k in enumerate(kinds)]
    counts = [sum(1 for s, n in order if s.number == i) for i in range(len(st))]
    sl = b''
    for i, s in enumerate(st):
        extra = chunk(b'indx', struct.pack('<HBBI4sQQI', 4, 0, 0, 0, b'00dc', 0, 0, 0)) if opendml else b''
        part = strl(s.kind, counts[i], extra, header_len=strh_len)
        if dup and i == 0:  # a second strh/strf in the same strl: the first pair wins
            part = lst(b'strl', part[12:] + chunk(b'strh', bytes(56)) + chunk(b'strf', bytes(8)) + chunk(b'JUNK', b'xyz'))
        sl += part
    odml = lst(b'odml', chunk(b'dmlh', struct.pack('<I', len(order)) + bytes(244))) if opendml else b''
    hdrl = lst(b'hdrl', chunk(b'avih', bytes(56)) + sl + odml)
    sizes = list(segments) or [len(order)]
    pieces, at = [], 0
    for size in sizes:
        pieces.append(order[at:at + size])
        at += size
    assert at == len(order)

    def movi_body(items, last):
        out = bytearray()
        rows = []

        def emit(s, n, container, final):
            data = payload(s, n)
            off = 4 + len(out)
            container.extend(chunk(s.tag(n), data, pad=not final))
            return off, len(data)
        if pc:
            rows.append((b'00pc', 0, 4 + len(out), 8))
            out.extend(chunk(b'00pc', bytes(8)))
        groups = [items[i:i + rec] for i in range(0, len(items), rec)] if rec else [[x] for x in items]
        for gi, group in enumerate(groups):
            final = odd_tail and last and gi == len(groups) - 1
            if rec:
                inner = bytearray(b'rec ')
                base = 4 + len(out)
                for ki, (s, n) in enumerate(group):
                    emit(s, n, inner, final and ki == len(group) - 1)
                # child offsets: list header at `base`, 'rec ' at base+8, children follow
                kids = []
                pos = 4
                for s, n in group:
                    d = payload(s, n)
                    kids.append((s.tag(n), 0x10, base + 8 + pos, len(d)))
                    pos += 8 + len(d) + (len(d) & 1)
                out.extend(chunk(b'LIST', bytes(inner), pad=not final))
                rows.append((b'rec ', 1, base, len(inner)))
                rows.extend(kids)
            else:
                (s, n), = group
                off, size = emit(s, n, out, final)
                rows.append((s.tag(n), 0x10, off, size))
                if ix and n == 0:
                    out.extend(chunk(b'ix%02d' % s.number, struct.pack('<HBBI4sQ', 2, 0, 1, 1, s.tag(n), 0) + bytes(16)))
        if junk:
            out.extend(chunk(b'JUNK', bytes(7)))
        return bytes(out), rows
    first, rows = movi_body(pieces[0], len(pieces) == 1)
    head = b'AVI ' + (chunk(b'JUNK', bytes(12)) if junk else b'') + hdrl + \
        (lst(b'INFO', chunk(b'ISFT', b'ciuki\0')) if junk else b'')
    movi_at = 8 + len(head) + 8  # file offset of the 'movi' fourcc
    tail = len(pieces) == 1 and odd_tail
    movi0 = lst(b'movi', first, pad=not tail)
    index = b''
    if idx:
        ent = b''
        for tag, flags, off, size in rows:
            off = 0x7fffff00 if idx == 'bad' else off + (movi_at if idx == 'abs' else 0)
            ent += struct.pack('<4sIII', tag, flags, off, size)
        index = chunk(b'idx1', ent)
    riffs = [chunk(b'RIFF', head + movi0 + index, pad=False)]
    for k, items in enumerate(pieces[1:]):
        mb, _ = movi_body(items, k == len(pieces) - 2)
        riffs.append(chunk(b'RIFF', b'AVIX' + lst(b'movi', mb)))
    return b''.join(riffs) + trailing


def interleaved(streams, frames):
    st = [Stream(k, i) for i, k in enumerate(streams)]
    return st, [(s, n) for n in range(frames) for s in st if s.kind in (b'vids', b'auds')]
