"""fx-u13uismall focused host regressions, ASan/UBSan inherited from caller."""
import os
from unittest.mock import patch
from pathlib import Path
import subprocess
import shutil
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

class SmallUITests(unittest.TestCase):
    def test_cd_model(self):
        self.harness('cdplayer_test.c')

    def test_accessed_precision(self):
        from tests.host.desktop.test_deskui import TOOLKIT
        from tests.host.desktop import icon_assets
        from scripts import l10n
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='u13-accessed-', dir=parent) as temporary:
            work = Path(temporary)
            locale = work / 'locale'
            l10n.compile_all(ROOT, locale)
            include = work / 'include/ciuki'
            include.mkdir(parents=True)
            for header in ('channel.h', 'surface.h'):
                shutil.copy2(ROOT / 'sdk/sysroot-overlay/include/ciuki' / header, include / header)
            binary = work / 'accessed'
            sources = ['tests/host/desktop/u13uismall_accessed_test.c',
                       # fx-u13deskprops: the reused Properties fixture also
                       # exercises its production asynchronous transport.
                       'tests/host/desktop/files_properties_transport.c', 'apps/desktop/protocol.c',
                       'tests/host/desktop/fake_vfs.c', 'apps/files/app.c',
                       'apps/files/model.c', 'apps/files/transfer.c', *TOOLKIT]
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-D_POSIX_C_SOURCE=200809L', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-pthread',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-I'+str(ROOT/'apps/libdeskui'), '-I'+str(ROOT/'apps/files'),
                            '-I'+str(work/'include'), '-I'+str(ROOT/'src/kernel/include'),
                            '-idirafter', str(ROOT/'sdk/sysroot-overlay/include'),
                            *icon_assets.defines(), *(str(ROOT/s) for s in sources),
                            '-o', str(binary)], check=True)
            result = subprocess.run([binary], text=True, capture_output=True,
                                    env={**os.environ, 'TMPDIR': temporary, 'CIUKI_LOCALE_DIR': str(locale)}, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            self.assertIn('PASS English', result.stdout)
            self.assertIn('PASS Italian', result.stdout)
            print(result.stdout, end='')

    def test_paper_provenance(self):
        self.harness('u13uismall_paper_test.c')

    def test_cd_display_and_worker(self):
        self.harness('cdplayer_async_test.c', ['-DW32_HOST_MODEL'])

    def test_printer_localized_queue(self):
        from tests.host.desktop.test_fx_bc_w32b import W32BShellTests
        from scripts import l10n
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='u13-queue-', dir=parent) as temporary:
            locale = Path(temporary) / 'locale'
            l10n.compile_all(ROOT, locale)
            with patch.dict(os.environ, {'CIUKI_LOCALE_DIR': str(locale)}):
                W32BShellTests().test_printer_drop_ubsan()

    def test_help_reflow(self):
        # Compile the repository's complete Help C harness directly: its
        # older Python launcher forces LSan on, which cannot run in seccomp.
        from tests.host.desktop import test_accessories as acc
        from tests.host.desktop import icon_assets
        from scripts import l10n
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='u13-help-', dir=parent) as temporary:
            work = Path(temporary)
            binary = work / 'help'
            frames = work / 'frames'
            frames.mkdir()
            locale = work / 'locale'
            l10n.compile_all(ROOT, locale)
            sources = [*acc.TESTS['help'], *acc.TOOLKIT, 'apps/accessories/acc.c',
                       'tests/host/desktop/help_test.c']
            subprocess.run([*acc.FLAGS, *icon_assets.defines(), *acc.INCLUDES,
                            '-I'+str(ROOT/'sdk/win32/lz32/mspack'),
                            '-DHAVE_INTTYPES_H=1', '-DSIZEOF_OFF_T=8',
                            *(str(ROOT/s) for s in sources), '-pthread', '-lm', '-o', str(binary)], check=True)
            result = subprocess.run([binary, work, frames], text=True, capture_output=True,
                                    env={**os.environ, 'TMPDIR': temporary, 'CIUKI_LOCALE_DIR': str(locale)}, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            self.assertIn('PASS Help Italian', result.stdout)
            self.assertIn('PASS Help English', result.stdout)
            print(result.stdout, end='')

    def harness(self, source, flags=()):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='u13uismall-', dir=parent) as temporary:
            binary = Path(temporary) / 'test'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', *flags,
                            '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include'),
                            str(ROOT/'tests/host/desktop'/source), '-o', str(binary)], check=True)
            result = subprocess.run([binary], text=True, capture_output=True,
                                    env={**os.environ, 'TMPDIR': temporary}, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            self.assertIn('PASS', result.stdout)
            print(result.stdout, end='')

if __name__ == '__main__':
    unittest.main()
