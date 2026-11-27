"""Independent semantic-outline audit; asset-maintenance dependency: FontTools.

This never imports the builder or its mapping. The reviewed expected table
selects the licensed source glyph; contour topology and an independently fitted
uniform affine transform prove that the output retains that actual pictogram.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parents[3]
ASSETS = ROOT / 'assets/fonts/fallback'


class SymbolSourceTests(unittest.TestCase):
    def test_offline_rebuild_is_byte_identical(self):
        out = ROOT / 'build/host/font-symbol-sources'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            for name in ('first.ttf', 'second.ttf'):
                rebuilt = Path(temp) / name
                subprocess.run([sys.executable, str(ASSETS / 'build_wingdings.py'),
                                '--output', str(rebuilt)], check=True)
                self.assertEqual(rebuilt.read_bytes(), (ASSETS / 'wingding.ttf').read_bytes())

    def test_webdings_offline_rebuild_is_byte_identical(self):
        """fx-bc-acc1 FT-6: build_webdings.py reproduces the shipped webdings.ttf."""
        out = ROOT / 'build/host/font-symbol-sources'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            rebuilt = Path(temp) / 'webdings.ttf'
            subprocess.run([sys.executable, str(ASSETS / 'build_webdings.py'), '--output', str(rebuilt)], check=True)
            self.assertEqual(rebuilt.read_bytes(), (ASSETS / 'webdings.ttf').read_bytes())

    def test_every_outline_has_the_declared_licensed_identity(self):
        expected = [line.split('\t')[:2] for line in Path(__file__).with_name('wingdings-expected.tsv').read_text().splitlines()
                    if line and not line.startswith('#')]
        self.audit('wingding.ttf', expected, ('NotoSansSymbols2', 'NotoSansSymbols'), 221)

    def test_every_webdings_outline_has_the_declared_licensed_identity(self):
        """fx-bc-acc1 FT-6, against the N4384 section 6 tables (webdings-expected.tsv)."""
        expected = [['20', '00020']] + [line.split('\t') for line in
                                        Path(__file__).with_name('webdings-expected.tsv').read_text().splitlines() if line]
        self.audit('webdings.ttf', expected, ('NotoSansSymbols2', 'NotoSansSymbols', 'NotoSansMath'), 222)

    def audit(self, output_name, expected, donor_names, total):
        with TTFont(ASSETS / output_name) as output:
            donors = [TTFont(ASSETS / (n + '.source')) for n in donor_names]
            versions = {'NotoSansSymbols2': 'Version 2.008', 'NotoSansSymbols': 'Version 2.003', 'NotoSansMath': 'Version 3.000'}
            for donor, n in zip(donors, donor_names):
                self.assertTrue(donor['name'].getDebugName(5).startswith(versions[n]))
                self.assertIn('SIL Open Font License, Version 1.1', donor['name'].getDebugName(13))
                self.assertIn('Copyright 2022', donor['name'].getDebugName(0))
            cmap = output['cmap'].tables[0].cmap
            count = 0
            for byte, unicode in expected:
                byte, unicode = int(byte, 16), int(unicode, 16)
                if not unicode:
                    self.assertNotIn(0xf000 + byte, cmap)
                    continue
                with self.subTest(byte=hex(byte), semantic=hex(unicode)):
                    donor = next(f for f in donors if unicode in f.getBestCmap())
                    original = donor['glyf'][donor.getBestCmap()[unicode]]
                    actual_name = cmap[0xf000 + byte]
                    actual = output['glyf'][actual_name]
                    source_points, source_ends, source_flags = original.getCoordinates(donor['glyf'])
                    points, ends, flags = actual.getCoordinates(output['glyf'])
                    self.assertEqual(list(ends), list(source_ends))
                    self.assertEqual([f & 1 for f in flags], [f & 1 for f in source_flags])
                    self.assertEqual(len(points), len(source_points))
                    if not points:
                        self.assertEqual(byte, 0x20)
                        continue
                    # Least-squares uniform scale and translation, independent
                    # of the builder's cell-fitting choices. Integer rounding
                    # may move each coordinate by at most one font unit.
                    def mean(items, axis):
                        return sum(p[axis] for p in items) / len(items)
                    sm = [mean(source_points, a) for a in (0, 1)]
                    am = [mean(points, a) for a in (0, 1)]
                    variance = sum((s[a] - sm[a]) ** 2 for s in source_points for a in (0, 1))
                    scale = sum((s[a] - sm[a]) * (p[a] - am[a])
                                for s, p in zip(source_points, points) for a in (0, 1)) / variance
                    self.assertGreater(scale, 0)
                    for source_point, point in zip(source_points, points):
                        for axis in (0, 1):
                            self.assertLessEqual(abs((source_point[axis] - sm[axis]) * scale
                                                     + am[axis] - point[axis]), 1.1)
                    advance = output['hmtx'].metrics[actual_name][0]
                    self.assertGreaterEqual(actual.xMin, 0)
                    self.assertLessEqual(actual.xMax, advance)
                    self.assertGreaterEqual(actual.yMin, -357)
                    self.assertLessEqual(actual.yMax, 1837)
                    count += 1
            self.assertEqual(count, total)
            for donor in donors:
                donor.close()


if __name__ == '__main__':
    unittest.main()
