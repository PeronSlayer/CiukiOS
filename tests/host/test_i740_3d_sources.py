"""Intel i740 3D source census (fx-i740, docs/design/gpu-historical-ports.md Round 17).

The lane found no public definition of the i740 3D instruction encoding. This test
pins, on the bytes vendored in the tree, the facts that conclusion rests on, so
that the record cannot drift silently and so that the first source that does
define a 3D encoding makes the census fail (and the lane restart from it):

* the XFree86/X.Org i740 DDX (xf86-video-i740 1.3.6) defines the instruction FIFOs,
  the command parser mode register and the 2D BLT packet, and no 3D instruction;
* the i740 2D packet header differs from the i810 one, so the i810 grammar of Mesa
  6.5.3 / 7.11.2 cannot be read as the i740 grammar;
* Mesa 6.5.3 and 7.11.2 carry no i740 client; i810_reg.h only credits the 2D driver;
* the hardware-support ledger records the i740 3D renderer as absent with the
  exact-chip item list.
"""
from pathlib import Path
import hashlib
import json
import re
import tarfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
DDX = ROOT / 'third_party/xf86-video-i740-1.3.6'
MESA653 = ROOT / 'third_party/mesa-6.5.3-historical/MesaLib-6.5.3.tar.gz'
MESA7 = ROOT / 'third_party/mesa-7.11.2'

# Documents read for the record (not vendored: Intel copyright, retrieval pins only).
INTEL_DOCS = {
    'i740-sdm-290617-001.pdf': ('215d67c86850af74d1b1ab7f3ee3cd1be73969d6c11dd489c9c3e0235e1382d9', 124),
    'i740-datasheet-290618-002.pdf': ('27320ef524ec02c874a782c60d6eaf8f5cf048021427d3b6ba0e06c784144c7c', 94),
    'i740-hw-specupdate-290622-002.pdf': ('4f2784abf3ebe44e31b6ce0595fe8179b2ba54a43ccd34d9f65e8f432100ad1a', 20),
    'i740-sw-specupdate-september-1998.pdf': ('26104735bf897d6b1cea1c295ad889b492811582bf6f40d7de7771f094aa543a', 26),
}


def macros(text):
    return dict(re.findall(r'^#define\s+(\w+)\s+(\(?0x[0-9A-Fa-f]+\)?)', text, re.M))


class I740ThreeDCensus(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.reg = (DDX / 'upstream/src/i740_reg.h').read_text()
        cls.accel = (DDX / 'upstream/src/i740_accel.c').read_text()

    def test_ddx_defines_fifo_parser_and_2d_only(self):
        defs = macros(self.reg)
        self.assertEqual(defs['LP_FIFO'], '0x1000')
        self.assertEqual(defs['HP_FIFO'], '0x2000')
        self.assertEqual(defs['COMPARS'], '0x3038')
        self.assertEqual(defs['CLIENT'], '0xE0000000')
        self.assertEqual(defs['CLIENT_2D'], '0x60000000')
        self.assertEqual(defs['THREE_D_INST_DISABLE'], '0x04')
        self.assertEqual(defs['THREE_D_PIPE_FLUSHED'], '0x0001')
        # No instruction definition other than the 2D client exists.
        clients = [name for name in defs if name.startswith('CLIENT')]
        self.assertEqual(sorted(clients), ['CLIENT', 'CLIENT_2D'])
        for word in ('TRIANGLE', 'PRIM', 'VERTEX', 'TEXTURE', 'ZBUFFER', 'FOG', 'STATE3D'):
            self.assertIsNone(re.search(r'^#define\s+\w*' + word, self.reg, re.M | re.I), word)
        # The DDX source has no DRI/3D module.
        names = [p.name for p in (DDX / 'upstream/src').iterdir()]
        self.assertFalse([n for n in names if re.search(r'(^|_)dri(\.|_)', n.lower())])

    def test_2d_packet_is_not_the_i810_packet(self):
        self.assertIn('OUTREG(LP_FIFO, 0x6000000A);', self.accel)
        self.assertEqual(self.accel.count('OUTREG(LP_FIFO, 0x6000000A);'), 4)
        i810 = (MESA7 / 'src/mesa/drivers/dri/i810/server/i810_reg.h').read_text()
        # i810: client 2 (bits 31:29) opcode packets, client 3 for 3D state. i740: client 3
        # carries the 12-dword 2D packet, so the client numbers are not the i810 ones.
        self.assertIn('#define COLOR_BLT_CMD\t\t((2<<29)|(0x40<<22)|(0x3))', i810)
        self.assertIn('#define STATE3D_COLOR_FACTOR\t((0x3<<29)|(0x1d<<24)|(0x01<<16))', i810)
        self.assertEqual(int('0x6000000A', 16) >> 29, 3)
        self.assertNotEqual(int('0x6000000A', 16) & 0x1FFFFFFF, (0x40 << 22) | 3)
        self.assertIn('based on the i740 driver by', i810)

    def test_mesa_releases_have_no_i740_client(self):
        with tarfile.open(MESA653) as archive:
            names = archive.getnames()
        self.assertFalse([n for n in names if '/drivers/dri/i740' in n])
        self.assertTrue([n for n in names if '/drivers/dri/i810/' in n])
        self.assertFalse((MESA7 / 'src/mesa/drivers/dri/i740').exists())

    def test_utah_snapshot_has_no_i740_directory(self):
        upstream = ROOT / 'third_party/utah-glx-historical/upstream'
        for path in upstream.rglob('*'):
            if path.is_dir():
                self.assertNotIn('i740', path.name.lower(), str(path))

    def test_documents_pinned_in_the_design_record(self):
        record = (ROOT / 'docs/design/gpu-historical-ports.md').read_text()
        self.assertIn('## Round 17: Intel i740', record)
        for name, (digest, pages) in INTEL_DOCS.items():
            self.assertIn(digest, record, name)
            self.assertEqual(len(digest), 64)
            self.assertGreater(pages, 0)
            hashlib.sha256(digest.encode())  # digest is well-formed hex
            int(digest, 16)

    def test_ledger_records_the_gap(self):
        ledger = json.loads((ROOT / 'config/hardware-support.json').read_text())
        family = next(f for f in ledger['families'] if f['id'] == 'display.intel.i740')
        text = json.dumps(family).lower()
        for needle in ('round 17', '290617', 'exact-chip', 'instruction', 'i740-3d-commands.md', 'lp_fifo'):
            self.assertIn(needle, text)
        # fx-i740 round 3: renderer, verifier, owner wiring, DRM id 19 and the WGL module exist with
        # host-model evidence only: partial, never implemented without exact-chip evidence.
        self.assertEqual(family['functions']['opengl']['tier'], 'partial')
        for needle in ('id 19', 'ciukigl-i740', 'batch', 'agp'):
            self.assertIn(needle, text)


if __name__ == '__main__':
    unittest.main()
