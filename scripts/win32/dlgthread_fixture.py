"""Authored wizard-with-worker-thread fixture of the installer CD (fx-gap61 G7, W32-5).

dlgthread.exe (tests/win32/fixtures/installers/dlgthread.c) models the shape of NSIS 2.x, Wise and Setup Factory: a
modal wizard whose worker thread sends progress and the final "done" message to a page of the wizard with cross-thread
SendMessage, the page's handler moves the wizard on and ends it with EndDialog. It makes the `WIZARD` folder of
scripts/test/iso_fixtures.py `installer_files`; the host twin (tests/host/win32/installers/test_dlgthread.py) runs the
same bytes on the H1 adapter. No commercial bytes.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import installer_fixture

SOURCE = ROOT / 'tests/win32/fixtures/installers/dlgthread.c'
IMPORTS = {name: 'user32' for name in ('SendMessageA', 'DestroyWindow', 'EndDialog', 'CreateDialogIndirectParamA',
                                       'DialogBoxIndirectParamA')}
# C:\WINDOWS\TEMP\DLGTHREAD.TXT when the wizard ended with EndDialog(7) after the worker's last message returned.
REPORT = b'OK 7 1\r\n'


def build(out):
    """dlgthread.exe in `out`; returns its path."""
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    return installer_fixture.authored_pe(out, 'dlgthread.exe', SOURCE, IMPORTS)


def medium_files(scratch):
    """The WIZARD folder of the installer CD."""
    return {'WIZARD/DLGTHREAD.EXE': build(Path(scratch) / 'dlgthread').read_bytes()}
