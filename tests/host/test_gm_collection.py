"""fx-dxextras item 2: structure of the DirectMusic General MIDI collection.

SPDX-License-Identifier: LGPL-2.1-or-later
An independent reader of assets/audio/soundfonts/FluidR3_Ciuki.dls (the
generated output of sf2dls.py, recorded in dls.json) checks it against the
DLS Level 1 layout (MMA DLS Level 1 v1.1b; Microsoft dls1.h/dmdls.h) and the
rules Wine 10.0's dmusic parser enforces (dlls/dmusic/collection.c,
instrument.c, wave.c): an exact 12-byte rgnh, art1 articulation (lar2/art2
are ignored), ptbl cues as offsets from the wave pool's data, one wave per
cue. It also checks General MIDI coverage (bank 0 programs 0-127 and the
standard drum kit), disjoint regions (dmsynth plays the first matching
region only), loops inside their waves and the licence record. Runs offline;
skips when the generated file is absent.
"""
from pathlib import Path
import hashlib
import json
import struct
import unittest

ROOT = Path(__file__).resolve().parents[2]
FOLDER = ROOT / 'assets/audio/soundfonts'
RECORD = FOLDER / 'dls.json'
F_INSTRUMENT_DRUMS = 0x80000000


def chunks(data, at=0, end=None):
    """(tag, list type or None, body) of each chunk in data[at:end]."""
    end = len(data) if end is None else end
    while at < end:
        if end - at < 8:
            raise AssertionError(f'truncated chunk header at {at}')
        tag, size = struct.unpack_from('<4sI', data, at)
        if at + 8 + size > end:
            raise AssertionError(f'chunk {tag} at {at} overflows its parent')
        body = data[at + 8:at + 8 + size]
        yield (tag, body[:4], body[4:], at + 12) if tag in (b'RIFF', b'LIST') else (tag, None, body, at + 8)
        at += 8 + size + (size & 1)


def children(body):
    return [(t, k, b) for t, k, b, _ in chunks(body)]


def first(items, tag, kind=None):
    found = [b for t, k, b in items if t == tag and (kind is None or k == kind)]
    if len(found) != 1:
        raise AssertionError(f'expected one {tag} {kind}, found {len(found)}')
    return found[0]


class GMCollectionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.record = json.loads(RECORD.read_text())
        path = FOLDER / cls.record['file']
        if not path.is_file():
            raise unittest.SkipTest('GM collection absent (python3 assets/audio/soundfonts/sf2dls.py)')
        cls.data = path.read_bytes()

    def test_record_and_container(self):
        data, record = self.data, self.record
        self.assertEqual(hashlib.sha256(data).hexdigest(), record['sha256'])
        self.assertEqual(len(data), record['bytes'])
        self.assertLessEqual(len(data), 32 << 20)
        self.assertEqual(record['license'], 'MIT')
        self.assertNotIn('gm.dls', record['file'].lower())
        top = list(chunks(data))
        self.assertEqual([(t, k) for t, k, _, _ in top], [(b'RIFF', b'DLS ')])
        self.assertEqual(len(data), 8 + struct.unpack_from('<I', data, 4)[0])
        items = children(top[0][2])
        self.assertEqual([t if t != b'LIST' else k for t, k, _ in items],
                         [b'vers', b'colh', b'lins', b'ptbl', b'wvpl', b'INFO'])
        info = {t: b.rstrip(b'\0').decode('latin-1') for t, _, b in children(first(items, b'LIST', b'INFO'))}
        self.assertIn('Frank Wen', info[b'ICOP'])
        self.assertIn('MIT', info[b'ICOP'])
        self.assertNotIn('microsoft', ' '.join(info.values()).lower())
        print(f'PASS GM collection container: RIFF DLS, {len(data)} bytes, hash as recorded, Frank Wen / MIT, '
              'no Microsoft material')

    def test_waves_instruments_regions(self):
        data, record = self.data, self.record
        items = children(next(chunks(data))[2])
        # Wave pool: ptbl cue i is wave i's offset from the start of wvpl's data.
        ptbl = first(items, b'ptbl')
        size, cues = struct.unpack_from('<II', ptbl)
        self.assertEqual(size, 8)
        offsets = struct.unpack_from(f'<{cues}I', ptbl, 8)
        wvpl = first(items, b'LIST', b'wvpl')
        waves, positions = [], []
        for tag, kind, body, start in chunks(wvpl):
            self.assertEqual((tag, kind), (b'LIST', b'wave'))
            positions.append(start - 12)
            parts = children(body)
            fmt = first(parts, b'fmt ')
            self.assertEqual(len(fmt), 18)   # WAVEFORMATEX with cbSize = 0
            tag_, channels, rate, average, align, bits, extra = struct.unpack('<HHIIHHH', fmt)
            self.assertEqual((tag_, channels, bits, align, extra), (1, 1, 16, 2, 0))
            self.assertEqual(average, rate * 2)
            self.assertTrue(0 < rate <= 96000, rate)   # FluidR3 carries rates down to 4000 Hz
            pcm = first(parts, b'data')
            self.assertTrue(pcm and len(pcm) % 2 == 0)
            waves.append(len(pcm) // 2)
        self.assertEqual(cues, len(waves))
        self.assertEqual(cues, record['waves'])
        self.assertEqual(list(offsets), positions)
        # Instruments.
        colh, = struct.unpack('<I', first(items, b'colh'))
        lins = children(first(items, b'LIST', b'lins'))
        self.assertEqual(colh, len(lins))
        self.assertEqual(colh, record['instruments'])
        locales, regions, loops, used = set(), 0, 0, set()
        for tag, kind, body in lins:
            self.assertEqual((tag, kind), (b'LIST', b'ins '))
            parts = children(body)
            count, bank, program = struct.unpack('<III', first(parts, b'insh'))
            self.assertLessEqual(program, 127)
            self.assertEqual(bank & ~(F_INSTRUMENT_DRUMS | 0x7f7f00) & 0xffffffff, 0, hex(bank))
            self.assertNotIn((bank, program), locales)
            locales.add((bank, program))
            rgns = children(first(parts, b'LIST', b'lrgn'))
            self.assertEqual(count, len(rgns))
            self.assertGreater(count, 0)
            rects = []
            for rtag, rkind, rbody in rgns:
                self.assertEqual((rtag, rkind), (b'LIST', b'rgn '))
                r = children(rbody)
                rgnh = first(r, b'rgnh')
                self.assertEqual(len(rgnh), 12)   # Wine 10.0 dmusic: exact size
                k0, k1, v0, v1, options, group = struct.unpack('<6H', rgnh)
                self.assertTrue(k0 <= k1 <= 127 and v0 <= v1 <= 127, (k0, k1, v0, v1))
                self.assertLessEqual(group, 15)
                for a in rects:
                    self.assertFalse(k0 <= a[1] and a[0] <= k1 and v0 <= a[3] and a[2] <= v1,
                                     f'overlapping regions in {bank:#x}/{program}')
                rects.append((k0, k1, v0, v1))
                wlnk = first(r, b'wlnk')
                self.assertEqual(len(wlnk), 12)
                _, _, channel, index = struct.unpack('<HHII', wlnk)
                self.assertEqual(channel, 1)
                self.assertLess(index, cues)
                used.add(index)
                wsmp = first(r, b'wsmp')
                size, root, fine, gain, flags, nloops = struct.unpack_from('<IHhiII', wsmp)
                self.assertEqual(size, 20)
                self.assertLessEqual(root, 127)
                self.assertLessEqual(nloops, 1)
                self.assertEqual(len(wsmp), 20 + 16 * nloops)
                if nloops:
                    lsize, ltype, lstart, length = struct.unpack_from('<IIII', wsmp, 20)
                    self.assertEqual(lsize, 16)
                    self.assertIn(ltype, (0, 1))   # WLOOP_TYPE_FORWARD, WLOOP_TYPE_RELEASE
                    self.assertTrue(length > 0 and lstart + length <= waves[index], (lstart, length, waves[index]))
                    loops += 1
                art1 = first(children(first(r, b'LIST', b'lart')), b'art1')
                size, connections = struct.unpack_from('<II', art1)
                self.assertEqual((size, len(art1)), (8, 8 + 12 * connections))
                regions += 1
        self.assertEqual(regions, record['regions'])
        self.assertEqual(used, set(range(cues)))
        programs = {p for b, p in locales if b == 0}
        self.assertEqual(programs, set(range(128)))
        self.assertIn((F_INSTRUMENT_DRUMS, 0), locales)   # GM standard drum kit
        self.assertEqual(sum(1 for b, _ in locales if b & F_INSTRUMENT_DRUMS), record['drum_kits'])
        print(f'PASS GM collection structure: {colh} instruments (bank 0 programs 0-127, {record["drum_kits"]} drum '
              f'kits including the GM standard kit), {regions} disjoint regions with 12-byte rgnh and art1, {cues} '
              f'mono 16-bit waves each referenced, ptbl offsets exact, {loops} loops inside their waves')


if __name__ == '__main__':
    unittest.main()
