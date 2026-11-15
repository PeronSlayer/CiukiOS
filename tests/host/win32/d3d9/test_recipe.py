"""Integrity and linkage checks for the separate Wine 9 graphics lane."""
import hashlib
import json
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from scripts.win32 import wine9_d3d as d3d


class RecipeTests(unittest.TestCase):
    def test_every_vendored_byte_matches_the_upstream_manifest(self):
        manifest = json.loads((d3d.VENDOR / 'UPSTREAM.json').read_text())
        self.assertEqual(manifest['archive_sha256'],
                         '7cfd090a5395f5b76d95bb5defac8a312c8de4c070c1163b8b58da38330ca6ee')
        for name, digest in manifest['files'].items():
            self.assertEqual(hashlib.sha256((d3d.VENDOR / name).read_bytes()).hexdigest(), digest, name)

    def test_all_upstream_graphics_translation_units_are_retained(self):
        manifest = json.loads((d3d.VENDOR / 'UPSTREAM.json').read_text())
        for module in d3d.MODULES:
            directory = d3d.VENDOR / 'dlls' / module
            units = re.findall(r'^\s*(\w+\.c)(?:\s*\\)?$', (directory / 'Makefile.in').read_text(), re.M)
            self.assertTrue(units)
            for unit in units:
                self.assertIn(f'dlls/{module}/{unit}', manifest['files'])
        for backend in ('arb_program_shader.c', 'ati_fragment_shader.c', 'nvidia_texture_shader.c',
                        'glsl_shader.c', 'adapter_vk.c', 'shader_spirv.c'):
            self.assertIn('dlls/wined3d/' + backend, manifest['files'])

    def test_prepared_tree_is_exactly_the_archive_plus_documented_patch(self):
        source = d3d.OUTPUT / 'source'
        if not source.exists():
            self.skipTest('Wine 9 source not prepared')
        # Reverse the patch in a small temporary copy of its inputs. Successful
        # zero-fuzz reversal followed by the pristine hashes catches omitted edits.
        patch = d3d.VENDOR / 'ciuki-platform.patch'
        paths = re.findall(r'^--- a/(.+)$', patch.read_text(), re.M)
        with tempfile.TemporaryDirectory(dir=d3d.ROOT / 'build/host') as temp:
            temp = Path(temp)
            for name in paths:
                target = temp / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes((source / name).read_bytes())
            subprocess.run(['patch', '--batch', '--fuzz=0', '-R', '-p1', '-i', str(patch)],
                           cwd=temp, stdout=subprocess.DEVNULL, check=True)
            manifest = json.loads((d3d.VENDOR / 'UPSTREAM.json').read_text())
            # Unpatched inputs must also match: catches undocumented edits
            # left in the extracted compiler tree during an investigation.
            for name,digest in manifest['files'].items():
                if name not in paths:
                    self.assertEqual(hashlib.sha256((source/name).read_bytes()).hexdigest(),digest,name)
            for name in paths:
                if name in manifest['files']:
                    self.assertEqual(hashlib.sha256((temp / name).read_bytes()).hexdigest(),
                                     manifest['files'][name], name)

    def test_candidate_static_archives_have_no_duplicate_externals(self):
        record = d3d.OUTPUT / 'build.json'
        if not record.exists():
            self.skipTest('Wine 9 PE candidates not built')
        audit = json.loads(record.read_text())['symbol_audit']
        self.assertEqual(audit['duplicates'], [])
        self.assertGreater(audit['strong_external_symbols'], 0)
        self.assertEqual(len(audit['libraries']), 5)

    def test_native_graphics_archives_have_no_duplicate_externals(self):
        host = d3d.ROOT / 'build/host'
        groups = (
            (host / 'win32/d3d9/native-ubsan/libwine-native.a',
             host / 'mesa-d3d-ubsan/libmesa-savage.a', host / 'tinygl/libtinygl.a'),
            (host / 'win32/d3d9/native-sanitized/libwine-native.a',
             host / 'mesa-savage-sanitize/libmesa-savage.a', host / 'tinygl-sanitize/libtinygl.a'),
        )
        checked = 0
        for archives in groups:
            if not all(path.exists() for path in archives):
                continue
            seen = {}
            for path in archives:
                output = subprocess.check_output(
                    ['nm', '-A', '-g', '--defined-only', str(path)], text=True)
                for row in output.splitlines():
                    fields = row.rsplit(None, 2)
                    if len(fields) != 3 or fields[1] not in ('T', 'D', 'B', 'R', 'S', 'C'):
                        continue  # COM GUIDs and C++ template definitions may be weak.
                    name = fields[2]
                    # Clang emits the same mergeable common bookkeeping
                    # marker in every ASan translation unit. It is not a
                    # competing library implementation or a runtime waiver.
                    if fields[1] == 'C' and name == '___asan_globals_registered':
                        continue
                    self.assertNotIn(name, seen, (name, row, seen.get(name)))
                    seen[name] = row
            self.assertGreater(len(seen), 0)
            checked += 1
        if not checked:
            self.skipTest('Native graphics archives not built')

    def test_actual_cross_compiler_flags_match_the_i686_baseline(self):
        path = d3d.OUTPUT / 'objects/Makefile'
        if not path.exists():
            self.skipTest('Wine 9 PE configuration unavailable')
        actual = re.search(r'^i386_CFLAGS = (.*)$', path.read_text(), re.M)
        self.assertIsNotNone(actual)
        self.assertEqual(actual[1].strip(), d3d.CROSS_CFLAGS)

    def test_pe_images_have_no_simd_register_instructions(self):
        record = d3d.OUTPUT / 'build.json'
        if not record.exists():
            self.skipTest('Wine 9 PE candidates not built')
        for name in json.loads(record.read_text())['dlls']:
            disassembly = subprocess.check_output(
                ['llvm-objdump', '-d', str(d3d.OUTPUT / 'pe' / name)], text=True)
            offenders = [line for line in disassembly.splitlines()
                         if re.search(r'\b(?:[xyz]mm\d+|mm[0-7])\b', line)]
            self.assertEqual(offenders, [], name + ': SIMD register instructions')


if __name__ == '__main__':
    unittest.main()
