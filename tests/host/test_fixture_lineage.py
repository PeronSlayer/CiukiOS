"""Offline lineage checks with tiny files and mocked qemu-img; no guest/image build."""

from copy import deepcopy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import fixture_lineage as lineage


class LineageTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.base = self.root / 'public.img'
        self.fixture = self.root / 'fixture.img'
        self.overlay = self.root / 'run.qcow2'
        self.result = self.root / 'result.json'
        self.base.write_bytes(b'public disk')
        self.fixture.write_bytes(b'installed fixture')
        self.overlay.write_bytes(b'retained overlay bytes')
        # _run_boot's actual result.json image/artifacts/cleanup subset. A
        # failed installer run can legitimately supply an installed fixture.
        self.source = {'schema_version': 1, 'outcome': 'fail',
                       'image': {'path': str(self.base), 'sha256': lineage.sha(self.base)},
                       'cleanup': {'clean': True},
                       'artifacts': {'run.qcow2': {'sha256': lineage.sha(self.overlay),
                                                  'size': self.overlay.stat().st_size}}}
        self.result.write_text(json.dumps(self.source))
        self.info = {'format': 'qcow2', 'backing-filename-format': 'raw',
                     'full-backing-filename': str(self.base), 'virtual-size': self.fixture.stat().st_size}

    def record(self, **options):
        with patch.object(lineage.subprocess, 'check_output', return_value=json.dumps(self.info)) as info, \
                patch.object(lineage.subprocess, 'run', **options) as compare:
            path = lineage.record(self.result, self.fixture, self.base, 'fixture-qemu-img')
        info.assert_called_once_with(['fixture-qemu-img', 'info', '-f', 'qcow2', '--output=json', str(self.overlay)],
                                     text=True, timeout=60)
        compare.assert_called_once_with(['fixture-qemu-img', 'compare', '-q', '-f', 'qcow2', '-F', 'raw',
                                         str(self.overlay), str(self.fixture)], check=True, timeout=3600)
        return path

    def test_record_and_attach_verified_base_and_fixture_digests(self):
        path = self.record()
        expected = {'schema_version': 1, 'base_disk_sha256': lineage.sha(self.base),
                    'fixture_sha256': lineage.sha(self.fixture), 'source_result_sha256': lineage.sha(self.result)}
        self.assertEqual(lineage.read_json(path), expected)
        image = {'path': str(self.fixture), 'sha256': lineage.sha(self.fixture)}
        lineage.attach(image)
        self.assertEqual(image['lineage'], expected)
        self.assertNotIn('lineage_error', image)
        with self.assertRaises(FileExistsError):
            self.record()

    def test_missing_stale_and_invalid_sidecar_never_attach(self):
        path = lineage.sidecar(self.fixture)
        valid = {'schema_version': 1, 'base_disk_sha256': lineage.sha(self.base),
                 'fixture_sha256': lineage.sha(self.fixture), 'source_result_sha256': lineage.sha(self.result)}
        for data in (None, {}, [], {**valid, 'fixture_sha256': 'a' * 64},
                     {**valid, 'base_disk_sha256': 'invalid'}, {**valid, 'schema_version': 2}):
            if data is not None:
                path.write_text(json.dumps(data))
            image = {'path': str(self.fixture), 'sha256': lineage.sha(self.fixture)}
            with self.subTest(data=data):
                lineage.attach(image)
                self.assertNotIn('lineage', image)
                self.assertIn('lineage_error', image)

    def test_stale_source_or_overlay_unclean_and_nested_runs_refused(self):
        for mutation in ('source', 'overlay', 'unclean', 'nested'):
            source = deepcopy(self.source)
            if mutation == 'source': source['image']['sha256'] = 'a' * 64
            elif mutation == 'overlay': source['artifacts']['run.qcow2']['sha256'] = 'a' * 64
            elif mutation == 'unclean': source['cleanup']['clean'] = False
            else: source['image']['lineage'] = {'base_disk_sha256': 'a' * 64}
            self.result.write_text(json.dumps(source))
            with self.subTest(mutation=mutation), self.assertRaises(ValueError):
                self.record()
            self.assertFalse(lineage.sidecar(self.fixture).exists())

    def test_wrong_backing_format_or_size_refused(self):
        for change in ({'full-backing-filename': str(self.fixture)}, {'format': 'raw'},
                       {'backing-filename-format': 'qcow2'}, {'virtual-size': 0}):
            info = {**self.info, **change}
            with self.subTest(change=change), \
                    patch.object(lineage.subprocess, 'check_output', return_value=json.dumps(info)), \
                    patch.object(lineage.subprocess, 'run') as compare, self.assertRaises(ValueError):
                lineage.record(self.result, self.fixture, self.base)
            compare.assert_not_called()
            self.assertFalse(lineage.sidecar(self.fixture).exists())

    def test_content_mismatch_and_changed_inputs_never_publish(self):
        with self.assertRaises(subprocess.CalledProcessError):
            self.record(side_effect=subprocess.CalledProcessError(1, 'qemu-img compare'))
        self.assertFalse(lineage.sidecar(self.fixture).exists())
        for path in (self.base, self.fixture, self.overlay, self.result):
            original = path.read_bytes()
            with self.subTest(path=path.name), self.assertRaisesRegex(ValueError, 'input changed'):
                self.record(side_effect=lambda *a, **k: path.write_bytes(b'changed'))
            path.write_bytes(original)
            self.assertFalse(lineage.sidecar(self.fixture).exists())


if __name__ == '__main__':
    unittest.main()
