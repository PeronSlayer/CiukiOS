"""fx-d3dinteg: the Wine 9 graphics lane in the image's builtin store.

The four PEs are verified against config/wine9-d3d.json and staged as
wined3d.dll, d3d8.dll, d3d9.dll and wineddraw.dll (Wine's DirectDraw, used
only by processes with the ddraw-wined3d@1 shim). PE32 execution is the
lead's QEMU/hardware gate; these checks cover the record, the cache key and
the staged manifest.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
import shutil
import struct
import tempfile
import unittest
from pathlib import Path

from scripts.win32 import wine9_d3d, wine_d3d, upper_dlls

ROOT = wine9_d3d.ROOT


class Wine9IntegrationTests(unittest.TestCase):
    def test_record_describes_the_current_recipe(self):
        data = json.loads(wine9_d3d.RECORD.read_text())
        self.assertEqual(data['recipe_sha256'], wine9_d3d.recipe_key())
        self.assertEqual(data['archive_sha256'], wine9_d3d.archive_sha())
        self.assertEqual(set(data['dlls']), set(wine9_d3d.STAGED_NAMES))
        self.assertEqual(data['dlls']['ddraw.dll']['staged_name'], 'wineddraw.dll')
        self.assertFalse(data['runtime_qualified'])
        spans = sorted((r['base'], r['base'] + r['size_of_image']) for r in data['dlls'].values())
        self.assertTrue(all(wine_d3d.BASE <= a < b <= wine_d3d.LIMIT for a, b in spans))
        self.assertTrue(all(x[1] <= y[0] for x, y in zip(spans, spans[1:])))

    def _built(self):
        data = json.loads(wine9_d3d.RECORD.read_text())
        if not wine9_d3d.pes_match(wine9_d3d.OUTPUT, data):
            raise unittest.SkipTest('Wine 9 graphics PEs not built (scripts/win32/wine9_d3d.py --cached)')
        return data

    def _store(self, folder, extra=()):
        authored = {'name': 'ddraw.dll', 'path': 'ddraw.dll', 'base': 0x70820000, 'size': 0x80000,
                    'sha256': '0' * 64, 'version': [4, 10, 0, 2222]}
        return {'schema': 1, 'dlls': [authored, *extra]}

    def test_stage_adds_four_builtins_and_keeps_the_authored_ddraw(self):
        data = self._built()
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host') as t:
            folder = Path(t)
            merged = wine9_d3d.stage(folder, self._store(folder))
            names = [d['name'] for d in merged['dlls']]
            self.assertEqual(names[0], 'ddraw.dll')
            self.assertEqual(sorted(names[1:]), ['d3d8.dll', 'd3d9.dll', 'wined3d.dll', 'wineddraw.dll'])
            wine = next(d for d in merged['dlls'] if d['name'] == 'wineddraw.dll')
            self.assertEqual(wine['sha256'], data['dlls']['ddraw.dll']['sha256'])
            self.assertIn('ddraw-wined3d', wine['origin'])
            self.assertTrue((folder / 'wineddraw.dll').is_file() and not (folder / 'ddraw.dll').exists())
            raw = (folder / 'BUILTIN.BIN').read_bytes()
            self.assertEqual(struct.unpack_from('<II', raw), (1, 5))
            self.assertEqual(len(raw), 8 + 5 * struct.calcsize('<64s65s3xII4H'))
            self.assertEqual(json.loads((folder / 'builtin-store.json').read_text())['wine_d3d']['runtime_qualified'],
                             False)

    def test_stage_refuses_changed_shadowing_or_overlapping_builtins(self):
        self._built()
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host') as t:
            folder = Path(t)
            shadow = {'name': 'wined3d.dll', 'path': 'wined3d.dll', 'base': 0x70900000, 'size': 0x1000,
                      'sha256': '1' * 64, 'version': [0, 0, 0, 0]}
            with self.assertRaisesRegex(ValueError, 'shadows a builtin'):
                wine9_d3d.stage(folder, self._store(folder, [shadow]))
            overlap = {'name': 'other.dll', 'path': 'other.dll', 'base': wine_d3d.BASE, 'size': 0x10000,
                       'sha256': '2' * 64, 'version': [0, 0, 0, 0]}
            with self.assertRaisesRegex(ValueError, 'overlap'):
                wine9_d3d.stage(folder, self._store(folder, [overlap]))
            candidate = folder / 'candidate'
            shutil.copytree(wine9_d3d.OUTPUT / 'pe', candidate / 'pe')
            raw = bytearray((candidate / 'pe/ddraw.dll').read_bytes())
            raw[-1] ^= 1
            (candidate / 'pe/ddraw.dll').write_bytes(raw)
            with self.assertRaisesRegex(ValueError, 'missing or changed'):
                wine9_d3d.stage(folder, self._store(folder), candidate)

    def test_cached_build_is_current_and_keyed_on_inputs(self):
        self._built()
        self.assertEqual(wine9_d3d.cached_build(keep=True), ['cached Wine 9 graphics PEs current'])
        key = wine9_d3d.recipe_key()
        self.assertEqual(len(key), 64)
        # The patch is part of the key: the PE build of fx-d3dcaps' legacy
        # texture environment helper failed (DWORD vs uint32_t) until fixed.
        self.assertIn('const uint32_t *tss', (wine9_d3d.VENDOR / 'ciuki-platform.patch').read_text())

    def test_image_builder_and_upper_target_stage_the_lane(self):
        text = (ROOT / 'scripts/build_image.py').read_text()
        self.assertIn('wine9_d3d.stage(staged_dir, staged)', text)
        self.assertIn('upper_dlls.staged_entry(dll)', text)
        # 53406529a moved image staging selection into the shared resolver.
        for flag in ('wine_reused', 'wine_wsh', 'wine_help', 'wine_d3d'):
            self.assertTrue(upper_dlls.staged_entry({flag: True}), flag)
            self.assertFalse(upper_dlls.staged_entry({flag: 'true'}), flag)
        self.assertFalse(upper_dlls.staged_entry({}))
        self.assertIn('scripts/win32/wine9_d3d.py --cached', (ROOT / 'Makefile').read_text())
        notices = wine9_d3d.notice_sources()
        self.assertTrue(all(path.is_file() for path in notices.values()))


if __name__ == '__main__':
    unittest.main()
