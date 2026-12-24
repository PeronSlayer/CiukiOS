"""Cached NSIS 3.11 compiler of scripts/build_nsis3.py.

The fixtures (scripts/win32/nsis3_fixture.py, iso_fixtures.py) pass the
NSISDIR recorded in build/tools/nsis3/build.json to makensis. A tool directory
copied from another tree kept that tree's absolute path; once the tree was
removed, makensis found no stubs and every NSIS 3 fixture of acc-installers
failed (2026-12-23). build() repairs the record and the data as build_nsis.py
does for NSIS 2 (test_amendment6).
"""
# SPDX-License-Identifier: MIT
import json
import shutil
import unittest

from scripts import build_nsis3

OUT = build_nsis3.ROOT / 'build/host/win32/installers/nsis3-cache'


class Nsis3CacheTests(unittest.TestCase):
    def test_copied_tool_directory_gets_its_own_nsisdir(self):
        # A copied tool directory is exactly the case under test, and the mutations below must not touch
        # the shared build/tools/nsis3, which other host tests use at the same time in the parallel sweep
        # (test_amendment6 mutated the shared NSIS 2 cache the same way until 2026-12-24).
        shared = build_nsis3.build()
        shutil.rmtree(OUT, ignore_errors=True)
        OUT.mkdir(parents=True)
        shutil.copy2(shared, OUT / 'makensis')
        shutil.copy2(shared.parent / 'build.json', OUT / 'build.json')
        program = build_nsis3.build(OUT)
        self.assertEqual(program, OUT / 'makensis')
        before = build_nsis3.sha(program)
        self.assertEqual(before, build_nsis3.sha(shared))
        record_path = program.parent / 'build.json'
        record = json.loads(record_path.read_text())
        data = program.parent / 'data/nsis-3.11'
        expected = record['data_manifest']
        self.assertEqual(record['data'], str(data))

        record['data'] = '/removed-worktree/build/tools/nsis3/data/nsis-3.11'
        record_path.write_text(json.dumps(record))
        self.assertEqual(build_nsis3.build(OUT), program)
        repaired = json.loads(record_path.read_text())
        self.assertEqual(repaired['data'], str(data))
        self.assertEqual(repaired['data_manifest'], expected)
        self.assertEqual(build_nsis3.sha(program), before)

        stub = sorted((data / 'Stubs').iterdir())[0]
        stub.write_bytes(b'not a verified release stub')
        self.assertEqual(build_nsis3.build(OUT), program)
        self.assertEqual(build_nsis3.data_manifest(data), expected)
        self.assertEqual(build_nsis3.sha(program), before)


if __name__ == '__main__':
    unittest.main()
