"""Pinned upstream data and an independent codec oracle for clipboard text."""
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
DATA = ROOT / 'third_party/wine/clipboard'


class ClipboardCodepages(unittest.TestCase):
    def test_mapping_against_independent_python_codecs(self):
        text = (DATA / 'codepages.h').read_text()
        body, pages = text.split('} clip_cp_pages[] = {')
        blocks = [tuple(int(v, 16) for v in re.findall('0x[0-9a-f]+', b))
                  for b in re.findall(r' \{\n(.*?) \},', body, re.S)]
        self.assertTrue(blocks)
        self.assertTrue(all(len(b) == 256 for b in blocks))
        records = [tuple(map(int, row.split(',')))
                   for row in re.findall(r' \{([0-9,]+)\},', pages.split('};')[0])]
        self.assertEqual(len(records), 30)
        checked = 0
        differences = 0
        for cp, single, double, reverse in records:
            for first in range(256):
                lead = blocks[double][first]
                sequences = (bytes((first, trail)) for trail in range(256)) if lead else (bytes((first,)),)
                for raw in sequences:
                    try:
                        expected = raw.decode('cp' + str(cp))
                    except UnicodeDecodeError:
                        continue
                    if len(expected) != 1:
                        continue
                    actual = blocks[lead][raw[1]] if lead else blocks[single][first]
                    # Wine follows Windows NLS where Python follows DOS
                    # CP864 or a different Big5 extension. Pin these exact
                    # differences, rather than weakening the whole oracle.
                    if cp == 864 and raw == b'%':
                        expected = '%'
                        differences += 1
                    elif cp == 950 and (0xc6a1 <= int.from_bytes(raw, 'big') <= 0xc6fe or
                                       0xc740 <= int.from_bytes(raw, 'big') <= 0xc7fc):
                        trail = raw[1] - (0x40 if raw[1] < 0xa1 else 0x62)
                        expected = chr(0xf672 + (raw[0] - 0xc6) * 157 + trail)
                        differences += 1
                    self.assertEqual(actual, ord(expected), (cp, raw.hex()))
                    # An exact reverse must decode to the same codepoint;
                    # duplicate legacy encodings need not retain the alias.
                    encoded = blocks[blocks[reverse][actual >> 8]][actual & 255]
                    returned = (blocks[blocks[double][encoded >> 8]][encoded & 255]
                                if encoded > 255 else blocks[single][encoded])
                    self.assertEqual(returned, actual, (cp, raw.hex(), hex(encoded)))
                    checked += 1
        self.assertEqual(checked, 69303)
        self.assertEqual(differences, 250)
        print(f'PASS {checked} SBCS/DBCS mappings against independent Python codecs')

    def test_reproducible_from_pinned_upstream(self):
        source = ROOT / 'build/external/wine-10.0/nls'
        if not source.is_dir():
            self.skipTest('pinned Wine 10.0 source is not extracted')
        manifest = json.loads((DATA / 'sources.json').read_text())
        for name, digest in manifest.items():
            self.assertEqual(hashlib.sha256((source / name).read_bytes()).hexdigest(), digest, name)
        spec = importlib.util.spec_from_file_location('clip_codepages', Path(__file__).with_name('clip_codepages.py'))
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        out = ROOT / 'build/host/clip-codepages'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as directory:
            module.generate(source, Path(directory))
            for name in ('codepages.h', 'sources.json'):
                self.assertEqual((Path(directory) / name).read_bytes(), (DATA / name).read_bytes(), name)


if __name__ == '__main__':
    unittest.main()
