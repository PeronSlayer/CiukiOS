"""Host PE/build and strict runner checks; no guest or proprietary client."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
from pathlib import Path
import sys
import tempfile
import unittest

from scripts.win32 import census, lobby_fixture
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance


class LobbyFixture(unittest.TestCase):
    def test_reproducible_real_pe_and_imports(self):
        if not (lobby_fixture.WINE / 'include/dplobby.h').is_file():
            self.skipTest('pinned Wine source not staged')
        parent = ROOT / 'build/host/win32/directplay'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=parent) as directory:
            a = lobby_fixture.build(Path(directory) / 'a')
            b = lobby_fixture.build(Path(directory) / 'b')
            self.assertEqual(a.read_bytes(), b.read_bytes())
            pe = census.PE(a.read_bytes())
            self.assertEqual(pe.base, 0x400000)
            self.assertFalse(pe.flags & 0x2000)
            imports = {row['dll']: set(row['symbols']) for row in pe.imports()}
            self.assertEqual(set(imports), {'kernel32.dll', 'dplayx.dll'})
            self.assertEqual(imports['dplayx.dll'], {'DirectPlayLobbyCreateA'})
            self.assertTrue({'OpenProcess', 'CreateEventW', 'WaitForSingleObject',
                             'GetExitCodeProcess', 'ExitProcess', 'LoadLibraryA', 'GetProcAddress', 'FreeLibrary'} <= imports['kernel32.dll'])
            self.assertFalse(pe.imports(True))

    def test_runner_requires_both_processes_and_successful_exits(self):
        suite = json.loads((ROOT / 'tests/suites/dplay-lobby.json').read_text())
        self.assertTrue(suite['acceptance'])
        self.assertEqual(suite['image'], 'full')
        case, = suite['cases']
        self.assertEqual(acceptance.validate_case(case, ROOT), acceptance.KIND)
        waits = {s['name']: s['wait'] for s in case['steps'] if 'wait' in s}
        self.assertIn('(?P<lobby_parent>', waits['parent-start'])
        self.assertIn('(?P<lobby_child>', waits['child-start'])
        for role in ('parent', 'child'):
            self.assertIn('pid=<<lobby_' + role + '>> code=00000000 reason=normal ', waits[role + '-exit'])
            # [user N] carries the kernel thread id (syscall.c), never the Win32 pid.
            self.assertTrue(waits[role + '-pass'].startswith('^\\[user \\d+\\] PASS Lobby channel ' + role))
        self.assertTrue(any('FAIL lobby' in p for p in case['forbid']))
        self.assertIn('lobby_fixture.build(fixture_source,out)', (ROOT / 'scripts/win32/builtins.py').read_text())
