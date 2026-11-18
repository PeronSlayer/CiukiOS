"""fx-inst-engines: loader-level conventions the 32-bit installer engines depend on.

Real i386 execution of authored fixtures only (no installer bytes): the loader
core runs as a Linux i386 process, as test_loader's i386 units do.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright 2026 CiukiOS contributors.
from pathlib import Path
import signal
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from scripts.win32 import fixtures
from tests.host.win32.adapter import build


class InstallerEngineTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host/win32'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='instengines-', dir=parent)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.out = Path(cls.temp.name)
        cls.units = build.build(cls.out / 'i386-units', ROOT / 'tests/host/win32/adapter/runtime_tests.c', windows=False)
        probe = subprocess.run([cls.units, 'heap'], capture_output=True, text=True, timeout=60)
        cls.runnable = probe.returncode != -signal.SIGSYS

    def command(self, *args, expected=0):
        p = subprocess.run(list(map(str, [self.units, *args])), capture_output=True, text=True, timeout=30)
        self.assertEqual(p.returncode, expected, p.stdout + p.stderr)
        return p.stdout

    def test_advpack_doinfinstall_is_bool_on_the_builtin(self):
        """IExpress' wextract treats a zero DoInfInstall result as failure
        (the real ADVPACK returns TRUE; wextract's disassembly: test eax,eax /
        je -> exit 0x8007042b). Wine 10.0 returns an HRESULT, S_OK = 0, so
        every IExpress INF package ended with exit 43 after a complete
        install. The loader's builtin ADVPACK hands out a BOOL adapter; a copy
        a package carries keeps its own function. Fails on the old loader
        (RESULT 0 for a successful install)."""
        if not self.runnable:
            self.skipTest('i386 adapter cannot run here')
        specs = {s['id']: s for s in fixtures.manifests()}
        # a stdcall function of one argument returning: S_OK, a failure HRESULT, a success code above S_OK.
        variants = (('ok', b'\x31\xc0\xc2\x04\x00', 'builtin', '1'),
                    ('fail', b'\xb8\x05\x40\x00\x80\xc2\x04\x00', 'builtin', '0'),
                    ('success-code', b'\xb8\x01\x00\x00\x00\xc2\x04\x00', 'builtin', '1'),
                    ('copy', b'\x31\xc0\xc2\x04\x00', 'copy', '0'))
        for name, code, mode, expected in variants:
            with self.subTest(variant=name):
                folder = self.out / ('advpack-' + name)
                folder.mkdir()
                raw = bytearray(fixtures.synthetic(specs['exports']))
                struct.pack_into('<I', raw, fixtures.O + 28, 0x70010000 if mode == 'builtin' else 0x02000000)
                raw[512:512 + len(code)] = code
                at = raw.index(b'FixtureValue')
                raw[at:at + 12] = b'DoInfInstall'
                (folder / 'advpack.dll').write_bytes(raw)
                out = self.command('win9x-convention', folder, mode, expected)
                self.assertIn('RESULT ' + expected, out)


if __name__ == '__main__':
    unittest.main()
