"""fx-inst-engines: an authored NSIS 2 Modern UI wizard on the H1 census host (no vendor bytes).

NSIS runs its sections in a worker thread and reports every list line, progress step and the end of the install
to its dialogs with cross-thread SendMessage; its nsDialogs pages pump `IsDialogMessage(page)` before
`IsDialogMessage(parent)`. Two defects kept every NSIS 2 installer on its "Installing" page forever, with all
the files already copied:

* the H1 adapter answered a worker's SendMessage with error 1400 (h1_game.c `sent_message`: START / POLL_REPLY /
  GET / REPLY, as proc/win32/message.c);
* USER's IsDialogMessage took the Enter key on a Finish page's check box to the nsDialogs page, which has no
  default button, and beeped; Windows hands a nested dialog's Enter to the default button of the dialog it sits
  in (Raymond Chen, "When the default pushbutton is invoked, the invoke goes to the top-level dialog", 2012-06-21).

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_nsis_gui
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT))
from scripts import build_nsis
from . import census

SOURCE = ROOT / 'tests/win32/fixtures/nsis-gui'


class NsisGuiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host/win32'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='nsisgui-', dir=parent)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.out = Path(cls.temp.name)
        compiler = build_nsis.build()
        record = json.loads((Path(compiler).parent / 'build.json').read_text())
        for name in ('gui.nsi', 'payload.txt'):
            shutil.copyfile(SOURCE / name, cls.out / name)
        env = dict(os.environ, NSISDIR=record['data'], LC_ALL='C', TZ='UTC')
        done = subprocess.run([compiler, '-NOCONFIG', '-V2', cls.out / 'gui.nsi'], env=env, capture_output=True, text=True)
        assert done.returncode == 0 and not re.search(r'\bwarning\b', done.stdout + done.stderr, re.I), done.stdout + done.stderr

    def test_wizard_installs_finishes_with_enter_and_uninstalls(self):
        families = dict(census.FAMILIES, gui=('NSIS 2 Modern UI fixture', self.out, 'ciuki-gui-fixture.exe', 120))
        with patch.dict(census.FAMILIES, families, clear=True):
            result = census.run_one('gui', 120)
        if result['stage'].startswith('skipped'):
            self.skipTest(result['stage'])
        self.assertNotEqual(result['stage'], 'harness-error', result)
        # Welcome, Directory, (install), Finish: the setup ends by itself, files and the Uninstall key written.
        self.assertFalse(result['timeout'], result)
        self.assertEqual(result['processes'][0]['exit'], 0, result)
        self.assertEqual(result['stage'], 'completed', result)
        self.assertEqual(result['written']['program_files'], 3, result)    # two files and the uninstaller
        self.assertEqual(result['uninstall_keys'], 1, result)
        uninstall = result['uninstall']
        self.assertTrue(uninstall['ran'] and not uninstall['timeout'] and uninstall['key_removed'], result)
        self.assertEqual(uninstall['program_files_after'], 0, result)


if __name__ == '__main__':
    unittest.main()
