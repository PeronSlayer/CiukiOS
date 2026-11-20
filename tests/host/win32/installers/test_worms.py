"""fx-wormsinst: Worms Armageddon (Team17 / Sold Out CD) installed on the H1 host.

Local only. The owner's complete CD is read in place as the read-only D:
(`legacy/local/worms-cd/full`, or $CIUKI_WORMS_CD); the install lands in a
temporary service root under build/ that is removed at the end. Nothing of
the disc is copied into a tracked file.

The disc's `D:\\Install\\install.exe` is the 16-bit InstallShield 5 stub that
the kernel admits (IS5 admission, `is5boot.exe` replaces the stub: the same
hand-off the stub makes: `_INS576._MP` with `-f...\\SETUP.INS`). The original
32-bit engine, `_WUTL50.DLL` and `ZDATAI5.DLL` then run unmodified on the
production PE DLLs of this tree (the H1 adapter of test_is5boot).

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_worms

CIUKI_IS5_CORE / CIUKI_IS5_UPPER point at a read-only build/apps/win32 and
build/win32/upper of another worktree when this one has no build outputs.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time
import unittest
from unittest import mock

from . import host_services, test_is5boot

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'build/host/win32/worms'


def disc():
    configured = os.environ.get('CIUKI_WORMS_CD')
    bases = [Path(configured)] if configured else \
        [base / 'legacy/local/worms-cd/full' for base in (ROOT, ROOT.parent / 'CiukiOS', Path.home() / 'Desktop/CiukiOS')]
    return next((b for b in bases if (b / 'Install' / 'Install.exe').is_file() and (b / 'Install' / 'setup.ins').is_file()), None)


CD = disc()


@unittest.skipUnless(CD, 'no local complete Worms Armageddon CD')
class WormsInstall(unittest.TestCase):
    def harness(self, options=None, volume=(4 << 30, 8 << 30)):
        OUT.mkdir(parents=True, exist_ok=True)
        scratch = tempfile.TemporaryDirectory(dir=OUT)
        self.addCleanup(scratch.cleanup)
        patch = mock.patch.object(test_is5boot, 'CD', CD)
        patch.start()
        self.addCleanup(patch.stop)
        if os.environ.get('CIUKI_WORMS_ACCEPT_STALE_UPPER'):
            # The two cached Wine PEs the record names (ole32, combase) may be
            # older than the record; the stub and engine here do not use them.
            from tests.host.win32.wine import test_wine_upper as upper
            patch = mock.patch.object(upper, 'local_build_matches', lambda: True)
            patch.start()
            self.addCleanup(patch.stop)
            patch = mock.patch.object(test_is5boot, 'stage_upper_files', lambda root: None)
            patch.start()
            self.addCleanup(patch.stop)
        return test_is5boot.cd_services(self, Path(scratch.name) / 'root', options, volume)

    def test_stub_hands_off_to_engine_and_shows_dialog(self):
        service = self.harness()
        service.start('D:\\Install\\install.exe', '"D:\\Install\\install.exe"', 'D:\\Install')
        deadline = time.monotonic() + 120
        while time.monotonic() < deadline:
            engine = [c for c in list(service.children) if c.session.image.upper().endswith('._MP')]
            if engine and test_is5boot.dialog_shown(service, engine[0]):
                return
            for c in list(service.children):
                if c.process.poll() is not None and not engine and 'is5boot' in c.session.image.lower():
                    self.fail('bootstrap exited, status %s\n%s' % (c.process.returncode, test_is5boot.diagnostics(service)))
            time.sleep(0.05)
        self.fail('no engine dialog\n' + test_is5boot.diagnostics(service))

    @unittest.skipUnless(os.environ.get('CIUKI_WORMS_INSTALL'), 'opt-in: the whole install (minutes)')
    def test_complete_install(self):
        answers = os.environ.get('CIUKI_WORMS_ANSWERS', '')
        options = 'defaults=%s%s' % (os.environ.get('CIUKI_WORMS_DEFAULTS', '5000,80'), (' answers=' + answers) if answers else '')
        if os.environ.get('CIUKI_WORMS_FRAMES'):
            # Diagnosis: one frame of every open window before each default
            # key press, as PPM files under build/ (never committed).
            run = OUT / 'run'
            (run / 'q3-frames').mkdir(parents=True, exist_ok=True)
            self.addCleanup(os.chdir, os.getcwd())
            os.chdir(run)
            options += ' gdiframes=1'
        service = self.harness(options)
        began = time.monotonic()
        child = service.start('D:\\Install\\install.exe', '"D:\\Install\\install.exe"', 'D:\\Install')
        # The last page of the engine asks to restart the computer (Yes is the
        # default) and has no Cancel: a host that cannot restart leaves it on
        # screen, as Windows does until the user chooses. The install is then
        # complete: the check is on what it left behind, within the limit.
        limit = time.monotonic() + int(os.environ.get('CIUKI_WORMS_SECONDS', '600'))
        root = service.root / 'C'
        marker = lambda: [p for p in root.rglob('*') if p.is_file() and p.name.lower() == 'uninst.isu']
        while time.monotonic() < limit and child.process.poll() is None:
            if marker() and time.monotonic() - began > 60 and len(list((root / 'Team17').rglob('*'))) > 1000:
                time.sleep(20)   # shortcuts and registry are written after the copy
                break
            time.sleep(1)
        files = [p for p in root.rglob('*') if p.is_file() and 'WINDOWS' not in p.parts and 'System' not in p.parts]
        self.assertTrue(marker(), 'the engine never wrote its uninstall log\n' + test_is5boot.diagnostics(service))
        links = [p for p in root.rglob('*.lnk')]
        report = 'Worms H1: %.1f s, %d files, %d bytes, %d shortcuts: %s' % (
            time.monotonic() - began, len(files), sum(p.stat().st_size for p in files), len(links),
            sorted(p.name for p in links))
        print(report)
        if os.environ.get('CIUKI_WORMS_KEEP'):
            keep = OUT / 'kept'
            shutil.rmtree(keep, ignore_errors=True)
            shutil.copytree(service.root, keep, symlinks=True)
        self.assertGreater(len(files), 1000, report)


if __name__ == '__main__':
    unittest.main()
