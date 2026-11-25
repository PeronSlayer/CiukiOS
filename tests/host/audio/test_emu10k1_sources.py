"""Exact upstream inputs and reproducible minimal safety patches."""
import hashlib
import json
from pathlib import Path
import runpy
import re
import tarfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
VENDOR = ROOT / 'third_party/linux-emu10k1'


class EmuSources(unittest.TestCase):
    def test_exact_inputs_and_archive(self):
        manifest = json.loads((VENDOR / 'UPSTREAM.json').read_text())
        self.assertEqual(manifest['tag'], 'v6.12')
        for record in manifest['files']:
            data = (VENDOR / record['path']).read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest(), record['sha256'], record['path'])
            blob = b'blob ' + str(len(data)).encode() + b'\0' + data
            self.assertEqual(hashlib.sha1(blob).hexdigest(), record['git_blob_sha1'])
        archive = VENDOR / manifest['archive']['path']
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), manifest['archive']['sha256'])
        with tarfile.open(archive) as tar:
            self.assertEqual(set(tar.getnames()), {record['path'] for record in manifest['files']})
            for record in manifest['files']:
                self.assertEqual(tar.extractfile(record['path']).read(), (VENDOR / record['path']).read_bytes())
        directory = json.loads((VENDOR / 'DIRECTORY.json').read_text())
        names = {record['path'] for record in directory}
        self.assertEqual(names, {str(p.relative_to(VENDOR / 'upstream'))
                                for p in (VENDOR / 'upstream/sound/pci/emu10k1').iterdir()})
        for record in directory:
            data = (VENDOR / 'upstream' / record['path']).read_bytes()
            self.assertEqual(len(data), record['bytes'])
            self.assertEqual(hashlib.sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest(), record['git_blob_sha1'])

    def test_build_copies(self):
        runpy.run_path(str(ROOT / 'src/kernel/drivers/emu10k1/sources.py'))['generate'](True)

    def test_every_upstream_c_unit_is_built_once(self):
        adapter = ROOT / 'src/kernel/drivers/emu10k1'
        recipe = runpy.run_path(str(adapter / 'build.py'))
        included = []
        for path in recipe['sources']():
            for name in re.findall(r'#include "([^"]+\.c)"', path.read_text()):
                target = (path.parent / name).resolve()
                if target.parent == adapter / 'patched':
                    target = VENDOR / 'upstream/sound/pci/emu10k1' / target.name
                included.append(target)
        expected = set((VENDOR / 'upstream/sound/pci/emu10k1').glob('*.c'))
        expected.add(VENDOR / 'upstream/sound/synth/util_mem.c')
        self.assertEqual(set(included), expected)
        self.assertEqual(len(included), len(expected))


if __name__ == '__main__':
    unittest.main()
