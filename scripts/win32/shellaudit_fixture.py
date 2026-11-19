"""shellaudit.exe, the authored shell/restart probe, as an image-resident fixture.

tests/win32/fixtures/installers/shellaudit.c (fx-inst-shellreboot) makes the
calls of a 1996-2004 installer and leaves the registrations an installer
leaves; fx-inst-acceptance puts it in the image at
/System/Win32/Fixtures/shellaudit.exe (builtins.py adds it to fixtures.json)
for the QEMU cases acc-installer-restart and acc-installer-progman. The host
tests (test_shellreboot.py) build it with the same function.
"""
# SPDX-License-Identifier: MIT
import hashlib
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import installer_fixture

NAME = 'shellaudit.exe'
SOURCE = ROOT / 'tests/win32/fixtures/installers/shellaudit.c'
ADVAPI = ('RegCreateKeyExA', 'RegSetValueExA', 'RegQueryValueExA', 'RegCloseKey')
USER = ('DdeInitializeA', 'DdeCreateStringHandleA', 'DdeConnect', 'DdeClientTransaction', 'DdeDisconnect',
        'DdeUninitialize', 'DdeFreeStringHandle', 'DdeFreeDataHandle', 'DdeGetData')
DLLS = {**{n: 'advapi32' for n in ADVAPI}, **{n: 'user32' for n in USER}}


def build(out):
    """Compile into `out`; returns the path of shellaudit.exe."""
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    return installer_fixture.authored_pe(out, NAME, SOURCE, DLLS)


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()
