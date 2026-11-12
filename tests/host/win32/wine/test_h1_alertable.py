"""fx-w32gate8: alertable waits and OLE standard marshalling on the H1
game-exec host (production kernel32, the reused Wine 10.0 OLE32/COMBASE/
RPCRT4 PEs).

  nice -n 19 python3 -B -m unittest tests.host.win32.wine.test_h1_alertable

kernel32 registers its APC dispatcher (kernel op W32_APC) before every
alertable wait and fails the wait when that fails. The host answered ENOSYS,
so Wine's RPCRT4_server_thread died at its first alertable wait and the
thread that started listening waited for its server_ready_event for ever:
CoMarshalInterface, RegisterDragDrop and OleSetClipboard hung (the strict
gate's comdlg32 filedlg and riched20 editor/richole units). The fixture
(tests/win32/fixtures/kernel32/alertable.c) checks the documented Windows
answers; on the old host it hangs at the marshal case and fails the
alertable cases.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import re
import shutil
import unittest
from pathlib import Path

from scripts.win32 import installer_fixture
from tests.host.win32.wine import test_filedlg as fd

ROOT = Path(__file__).resolve().parents[4]
SOURCE = ROOT / 'tests/win32/fixtures/kernel32/alertable.c'
IMPORTS = {name: 'ole32' for name in ('CoInitialize', 'CoUninitialize', 'CreateStreamOnHGlobal',
                                      'CoMarshalInterface', 'CoReleaseMarshalData')}
LINE = re.compile(r'^ALERTABLE case=(\S+) result=(PASS|FAIL) value=(\d+) error=(\d+)\r?$', re.M)
CASES = {'single-timeout', 'multiple-signaled', 'sleepex', 'worker-alertable', 'ole-marshal', 'ole-release'}


class AlertableWaitTests(unittest.TestCase):
    def test_alertable_waits_and_ole_marshal_on_h1(self):
        fd.OUT.mkdir(parents=True, exist_ok=True)
        folder = fd.scratch(self)
        root = folder / 'root'
        service = fd.services(self, root)
        image = installer_fixture.authored_pe(folder, 'alertable.exe', SOURCE, IMPORTS)
        shutil.copyfile(image, root / 'C/TEST/alertable.exe')
        code, output = fd.run(service, 'C:\\TEST\\alertable.exe', '"C:\\TEST\\alertable.exe"', 120)
        (fd.OUT / 'alertable.log').write_text(output)
        self.assertIsNotNone(code, 'the program hung: ' + output[-4000:])
        results = {name: (verdict, int(value), int(error)) for name, verdict, value, error in LINE.findall(output)}
        for line in LINE.finditer(output):
            print(line.group(0))
        # The H1 host delivers no APC: QueueUserAPC is refused, never accepted and dropped.
        self.assertEqual(set(results), CASES | {'apc-refused'}, output[-4000:])
        for name, (verdict, value, error) in results.items():
            with self.subTest(case=name):
                self.assertEqual(verdict, 'PASS', (value, error))
        self.assertEqual(results['apc-refused'][2], 120)
        self.assertIn('ALERTABLE done errors=0', output)
        self.assertEqual(code, 0, output[-4000:])
        self.assertNotIn('KERNEL ENOSYS op=0x00000102', output)
        self.assertNotIn('unhandled exception', output)


if __name__ == '__main__':
    unittest.main()
