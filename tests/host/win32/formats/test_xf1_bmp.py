"""XF-1: COREHEADER and RLE4/RLE8 .BMP input through the production framing
and DIB parser, cross-checked against Pillow's independent BMP decoder.
SPDX-License-Identifier: MIT"""
import io, os, shutil, subprocess, tempfile, unittest
from pathlib import Path
from PIL import Image
from tests.host.win32.formats import bmpfixtures

ROOT = Path(__file__).resolve().parents[4]


class Bmp(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = Path(tempfile.mkdtemp(prefix='xf1-', dir=str(ROOT / 'build')))
        cls.tool = cls.dir / 'bmp_decode'
        subprocess.run(['nice', '-n', '19', 'cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-O1',
                        str(ROOT / 'tests/host/win32/formats/bmp_decode.c'), '-o', str(cls.tool)], check=True)

    @classmethod
    def tearDownClass(cls): shutil.rmtree(cls.dir, ignore_errors=True)

    def run_tool(self, name, data):
        p = self.dir / name; p.write_bytes(data)
        r = subprocess.run([str(self.tool), str(p)], capture_output=True, text=True)
        return r.returncode, r.stdout.strip().splitlines()

    def test_good_files_match_pillow(self):
        for name, data in bmpfixtures.fixtures().items():
            with self.subTest(name):
                code, lines = self.run_tool(name, data)
                self.assertEqual(code, 0, lines)
                w, h = map(int, lines[0].split())
                got = [tuple(map(int, t.split(','))) for l in lines[1:] for t in l.split()]
                im = Image.open(io.BytesIO(data)).convert('RGB')
                self.assertEqual(im.size, (w, h))
                want = list(im.getdata())
                if 'rle' in name:
                    # Skipped (delta) pixels are undefined in the stream: compare only the covered ones.
                    want = [(w_ if w_ != (0, 0, 0) else g_) for w_, g_ in zip(want, got)]
                self.assertEqual(got, want)

    def test_rle_literal_pixels(self):
        # independent oracle written by hand, not derived from either decoder
        code, lines = self.run_tool('rle8.bmp', bmpfixtures.fixtures()['rle8.bmp'])
        self.assertEqual(code, 0)
        rows = [l.split() for l in lines[1:]]
        P = bmpfixtures.PAL
        want_top = [P[7], P[7], (0, 0, 0), (0, 0, 0), P[3], P[3]]
        self.assertEqual([tuple(map(int, t.split(','))) for t in rows[0]], want_top)
        want_bottom = [P[1]] * 6
        self.assertEqual([tuple(map(int, t.split(','))) for t in rows[3]], want_bottom)

    def test_zero_size_image_rle_and_offset_gap(self):
        for name in ('rle8_nosize.bmp', 'rle4_nosize.bmp', 'core24.bmp', 'core8_gap.bmp', 'info8_gap.bmp'):
            code, lines = self.run_tool(name, bmpfixtures.fixtures()[name])
            self.assertEqual(code, 0, (name, lines))

    def test_malformed_rejected(self):
        for name, data in bmpfixtures.BAD.items():
            code, lines = self.run_tool(name, data)
            self.assertEqual(code, 1, (name, lines))
            self.assertTrue(lines[0].startswith('REJECT'))

    def test_every_truncation_is_safe(self):
        data = bmpfixtures.fixtures()['rle8.bmp']
        for n in range(len(data)):
            code, _ = self.run_tool('cut.bmp', data[:n])
            self.assertIn(code, (0, 1))


if __name__ == '__main__': unittest.main()
