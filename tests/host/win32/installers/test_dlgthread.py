"""fx-gap61 G7 (W32-5): an installer wizard whose worker thread ends the wizard.

NSIS 2.x (and Wise, Setup Factory) run the installation in a thread that sends
progress messages to the wizard and, last, `WM_NOTIFY_INSTPROC_DONE`; the UI
thread's handler moves to the next page and ends the modal wizard with
EndDialog. `tests/win32/fixtures/installers/dlgthread.c` models exactly that
shape; it runs here as i386 PE code on H1 with the production DLLs, from a
read-only D:.

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_dlgthread -v
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT))
from scripts.win32 import dlgthread_fixture  # noqa: E402

OUT = ROOT / 'build/host/win32/installers/dlgthread'


class WizardThreadTests(unittest.TestCase):
    def run_wizard(self, argument='', seconds=120):
        from . import test_is5boot
        OUT.mkdir(parents=True, exist_ok=True)
        media = Path(tempfile.mkdtemp(dir=OUT))
        self.addCleanup(shutil.rmtree, media, True)
        scratch = Path(tempfile.mkdtemp(dir=OUT))
        self.addCleanup(shutil.rmtree, scratch, True)
        shutil.copyfile(dlgthread_fixture.build(scratch / 'build'), media / 'DLGTHREAD.EXE')
        patcher = patch.object(test_is5boot, 'CD', media)
        patcher.start()
        self.addCleanup(patcher.stop)
        service = test_is5boot.cd_services(self, scratch / 'root', 'watchdog=90000')
        command = '"D:\\DLGTHREAD.EXE"' + (' ' + argument if argument else '')
        child = service.start('D:\\DLGTHREAD.EXE', command, 'D:\\')
        code, _ = child.finish(seconds)
        own = test_is5boot.diagnostics(service)
        temp = service.root / 'C/WINDOWS/TEMP'
        report = temp / 'DLGTHREAD.TXT'
        self.stages = sorted(p.stem[3:] for p in temp.glob('DT-*.TXT')) if temp.is_dir() else []
        return code, report.read_bytes().decode() if report.is_file() else None, own

    def test_the_wizard_ends_from_the_last_message_of_its_worker_thread(self):
        """H1 refused every cross-thread send (error 1400, "no other thread exists here"): the worker's
        WM_NOTIFY_INSTPROC_DONE returned to it at once, the UI thread never ran the handler and the process stayed in
        the modal loop (NSIS 2.46 never finished). Every handler ran now, in order, and EndDialog ended the loop."""
        code, report, own = self.run_wizard()
        self.assertEqual(self.stages, sorted(['START', 'PROGRESS', 'DONE', 'NEXT', 'DESTROYED', 'ENDED', 'WORKERDONE',
                                              'WORKERRETURNED']), own[-3000:])
        self.assertEqual(report, dlgthread_fixture.REPORT.decode(), 'stages reached: %s\n%s' % (self.stages, own[-3000:]))
        self.assertEqual(code, 0, own[-3000:])

    def test_the_wizard_ends_after_a_burst_of_progress_messages(self):
        code, report, own = self.run_wizard('burst')
        self.assertEqual(report, dlgthread_fixture.REPORT.decode(), 'stages reached: %s\n%s' % (self.stages, own[-3000:]))
        self.assertEqual(code, 0, own[-3000:])


if __name__ == '__main__':
    unittest.main()
