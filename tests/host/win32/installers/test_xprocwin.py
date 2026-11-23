"""fx-xprocwin: one program queries and operates on another program's windows, on the H1 adapter.

tests/win32/fixtures/xprocwin/xprocwin.c runs as two i386 PE processes with the production DLLs (USER32,
kernel32, ntdll) and the production w32srv window directory of the run's host services: the caller starts
"XPROCWIN.EXE child", finds its window, checks every query (GetWindowRect, GetClientRect, ClientToScreen,
GetDlgItem, GetWindowLong, GetWindowText, EnumChildWindows, FindWindowEx, GetWindow, GetAncestor) against the
target's own answer, operates on it (SetWindowPos, MoveWindow, EnableWindow, ShowWindow, SetWindowLong,
PostMessage) and ends it with a posted WM_CLOSE. Sends between the two processes go through fx-winerecord's
relay and posted messages through fx-xprocwin's (host_services.py SendRelay). Exit 0 and
C:\\WINDOWS\\TEMP\\XPROCWIN.TXT "PASS xprocwin <n> checks".

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_xprocwin -v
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
from scripts.win32 import installer_fixture  # noqa: E402

OUT = ROOT / 'build/host/win32/installers/xprocwin'
SOURCE = ROOT / 'tests/win32/fixtures/xprocwin/xprocwin.c'
USER32 = ('RegisterClassA', 'CreateWindowExA', 'GetMessageA', 'TranslateMessage', 'DispatchMessageA', 'PeekMessageA',
          'DefWindowProcA', 'PostQuitMessage', 'GetWindowRect', 'GetClientRect', 'ClientToScreen', 'ScreenToClient',
          'IsWindowEnabled', 'GetDlgItem', 'GetDlgCtrlID', 'FindWindowA', 'FindWindowExA', 'GetWindowThreadProcessId',
          'GetClassNameA', 'GetWindowTextA', 'SendMessageTimeoutA', 'GetWindowLongA', 'SetWindowLongA',
          'EnumChildWindows', 'GetWindow', 'GetParent', 'GetAncestor', 'IsChild', 'IsWindowVisible', 'SetWindowPos',
          'MoveWindow', 'EnableWindow', 'ShowWindow', 'DestroyWindow', 'PostMessageA', 'IsWindow',
          'GetNextDlgTabItem', 'GetLastActivePopup', 'GetClassLongA', 'SetClassLongA', 'SetActiveWindow',
          'SetForegroundWindow', 'GetNextDlgGroupItem', 'ChildWindowFromPoint', 'ChildWindowFromPointEx',
          'RealChildWindowFromPoint')


class CrossProcessWindowTests(unittest.TestCase):
    def test_another_programs_windows(self):
        from . import test_is5boot
        OUT.mkdir(parents=True, exist_ok=True)
        media = Path(tempfile.mkdtemp(dir=OUT))
        self.addCleanup(shutil.rmtree, media, True)
        scratch = Path(tempfile.mkdtemp(dir=OUT))
        self.addCleanup(shutil.rmtree, scratch, True)
        (scratch / 'build').mkdir()
        image = installer_fixture.authored_pe(scratch / 'build', 'xprocwin.exe', SOURCE,
                                              {name: 'user32' for name in USER32})
        shutil.copyfile(image, media / 'XPROCWIN.EXE')
        with patch.object(test_is5boot, 'CD', media):
            service = test_is5boot.cd_services(self, scratch / 'root', 'watchdog=90000')
            child = service.start('D:\\XPROCWIN.EXE', '"D:\\XPROCWIN.EXE"', 'D:\\')
            code, output = child.finish(120)
        own = test_is5boot.diagnostics(service)
        report = service.root / 'C/WINDOWS/TEMP/XPROCWIN.TXT'
        text = report.read_text() if report.is_file() else '(no report)'
        print(text, end='')
        self.assertTrue(text.startswith('PASS xprocwin'), text + '\n' + own[-4000:])
        self.assertEqual(code, 0, own[-4000:])


if __name__ == '__main__':
    unittest.main()
