"""Winsock PE compile/import binding and strict single-guest staging; no QEMU."""
import copy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import MagicMock, patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(ROOT))
import acceptance
import resources as res
import winsock_probe as probe
from scripts.win32 import census


class WinsockProbe(unittest.TestCase):
    def test_actual_pe(self):
        subprocess.run([sys.executable, '-B', str(ROOT / 'tests/win32/lan/build.py'), '--winsock'],
                       check=True, stdout=subprocess.DEVNULL)
        files, _ = probe.precheck(ROOT)
        pe = census.inspect(next(iter(files.values())))
        rows = json.loads((ROOT / probe.DIRECTORY / 'build.json').read_text())[probe.NAME]
        self.assertTrue(pe)
        for name in ('WSAEnumProtocolsA@12', 'WSAEnumProtocolsW@12', 'WSAAsyncGetHostByAddr@28',
                     'WSAAsyncGetServByPort@24', 'WSACancelBlockingCall@0', 'WSASetBlockingHook@4',
                     'WSASocketA@24', 'WSASocketW@24'):
            self.assertIn(name, rows['imports']['ws2_32'])
        self.assertIn('CreateThread@24', rows['imports']['kernel32'])
        self.assertIn('TerminateThread@8', rows['imports']['kernel32'])
        self.assertIn('DuplicateHandle@28', rows['imports']['kernel32'])
        self.assertIn('GetExitCodeThread@8', rows['imports']['kernel32'])
        self.assertIn('PeekMessageA@20', rows['imports']['user32'])
        print('PASS authored i686 Winsock PE imports and source/PE hash pin')

    def test_recipe(self):
        suite = json.loads((ROOT / 'tests/suites/winsock-beta.json').read_text())
        case = suite['cases'][0]
        self.assertEqual(case, probe.case_recipe())
        self.assertEqual(acceptance.validate_case(case, ROOT), acceptance.KIND)
        args = acceptance.qemu_args(case)
        self.assertEqual(args.count('-device'), 1)
        self.assertIn('user,id=ciuknet0,restrict=on', args)
        self.assertNotIn('guests', case)
        for key, value in (('winsock_probe', False), ('timeout', 90), ('profile', 'qemu-e500'),
                           ('steps', case['steps'][:-1]), ('forbid', [])):
            modified = copy.deepcopy(case); modified[key] = value
            with self.subTest(key=key), self.assertRaises(res.Refusal):
                acceptance.validate_case(modified, ROOT)

    def test_staging_and_stale_refusal(self):
        parent = ROOT / 'build/host/winsock-probe-test'; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as temp:
            root = Path(temp); directory = root / probe.DIRECTORY; directory.mkdir(parents=True)
            with self.assertRaises(probe.EvidenceNotRun): probe.precheck(root)
            sources = {}
            for rel in ('tests/win32/lan/build.py', 'tests/win32/lan/common.h',
                        'tests/win32/lan/winsock.c', 'scripts/win32/lobby_fixture.py'):
                p = root / rel; p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes((ROOT / rel).read_bytes()); sources[rel] = hashlib.sha256(p.read_bytes()).hexdigest()
            data = b'MZ' + bytes(range(64)); path = directory / probe.NAME; path.write_bytes(data)
            manifest = {probe.NAME: {'bytes': len(data), 'sha256': hashlib.sha256(data).hexdigest(), 'sources': sources}}
            (directory / 'build.json').write_text(json.dumps(manifest))
            run = root / 'build/test-runs/winsock/run'; run.mkdir(parents=True)
            overlay = run / 'run.qcow2'; overlay.write_bytes(b'overlay')
            image = root / 'canonical.img'; image.write_bytes(b'canonical')
            volume = run / 'volume'; host = MagicMock(); host.export_writable.return_value.__enter__.return_value = volume
            with patch.object(probe.dos_games, 'partition', return_value=(512, 4096)), \
                    patch.object(probe.dos_games, 'copy_files', return_value=['copied']) as copied, \
                    patch.object(probe.dos_fixtures, 'run') as fsck:
                result = probe.stage(host, probe.case_recipe(), image, overlay, run, root)
                self.assertEqual(result['pe']['sha256'], manifest[probe.NAME]['sha256'])
                self.assertEqual(copied.call_args.args[1], {'/TESTS/LAN/' + probe.NAME: data})
                host.export_writable.assert_called_once_with(overlay, run, 512, 4096)
                fsck.assert_called_once_with(['fsck.fat', '-n', volume])
                with self.assertRaises(res.Refusal): probe.stage(host, probe.case_recipe(), image, image, run, root)
            self.assertEqual(image.read_bytes(), b'canonical')
            helper = root / 'scripts/win32/lobby_fixture.py'
            helper_source = helper.read_bytes(); helper.write_bytes(b'changed')
            with self.assertRaises(probe.EvidenceNotRun): probe.precheck(root)
            helper.write_bytes(helper_source)
            (root / 'tests/win32/lan/winsock.c').write_bytes(b'changed')
            with self.assertRaises(probe.EvidenceNotRun): probe.precheck(root)
            path.unlink(); path.symlink_to(image)
            with self.assertRaises(res.Refusal): probe.precheck(root)


if __name__ == '__main__':
    unittest.main()
