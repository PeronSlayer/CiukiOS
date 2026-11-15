"""fx-roundtrip: real document codecs and libc I/O under guest-sized requests."""
# SPDX-License-Identifier: MIT
import importlib.util
import os
import runpy
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class RoundtripTests(unittest.TestCase):
    def test_documents_with_guest_io_limit(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        spec = importlib.util.spec_from_file_location('roundtrip_wordpad', Path(__file__).with_name('test_wordpad.py'))
        wp = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(wp)
        with tempfile.TemporaryDirectory(prefix='roundtrip-', dir=parent) as tmp:
            folder = Path(tmp)
            # Like test_display_commands: compile the production wrappers,
            # substituting only newlib reentrancy and the syscall transport.
            source = (ROOT / 'sdk/libciuki/posix.c').read_text()
            first = source.index('_ssize_t _read_r(')
            last = source.index('_off_t _lseek_r(', first)
            (folder / 'io_wrappers.inc').write_text(source[first:last])
            sources = [*wp.CORE, *wp.IMPORT, 'apps/wordpad/image.c', 'apps/libdeskui/metafile.c',
                       'apps/libdeskui/clipstore.c', 'apps/desktop/protocol.c', 'apps/ciuknote/doc.c',
                       'apps/ciuknote/vfs.c', 'apps/mail/store.c', 'tests/host/desktop/roundtrip_test.c']
            binary = wp.WordpadTests().compile(folder, 'roundtrip', sources,
                extra=['-I', str(folder), '-Wl,--wrap=read,--wrap=write,--wrap=rename'])
            result = subprocess.run([str(binary), tmp], env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=1'},
                                    capture_output=True, text=True, timeout=180)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end='')


    def test_ciukide_project_roundtrip(self):
        spec = importlib.util.spec_from_file_location('roundtrip_ide_wp', Path(__file__).with_name('test_wordpad.py'))
        wp = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(wp)
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='ide-roundtrip-', dir=parent) as tmp:
            sources = ['apps/ciukide/app.c', 'apps/ciukide/model.c', 'apps/ciukide/job.c',
                       'apps/ciuknote/doc.c', *wp.TOOLKIT, 'tests/host/desktop/ciukide_test.c']
            binary = wp.WordpadTests().compile(Path(tmp), 'ide', sources)
            result = subprocess.run([str(binary)], env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=1'},
                                    capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end='')

    def test_control_panel_certificate_export(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        crypto = runpy.run_path(str(ROOT / 'apps/control/certificate_sources.py'))['CRYPTO']
        with tempfile.TemporaryDirectory(prefix='cert-roundtrip-', dir=parent) as tmp:
            binary = Path(tmp) / 'certificate'
            sources = ['tests/host/desktop/certificate_roundtrip_test.c', 'apps/control/certificates.c',
                       'src/kernel/lib/sha256.c', *crypto]
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
                            '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-I', str(ROOT / 'third_party/bearssl/inc'),
                            '-I', str(ROOT / 'third_party/bearssl/src'),
                            *(str(ROOT / p) for p in sources), '-o', str(binary)], check=True)
            result = subprocess.run([str(binary), tmp, str(ROOT / 'tests/suites/fixtures/f6-browser/ca.pem')],
                                    env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=1'},
                                    capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end='')

    def test_other_native_documents(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='native-roundtrip-', dir=parent) as tmp:
            work = Path(tmp)
            (work / 'include').mkdir()
            (work / 'include/ciuki').symlink_to(ROOT / 'sdk/sysroot-overlay/include/ciuki', target_is_directory=True)
            sources = ['apps/paint/io.c', 'apps/paint/stb.c', 'apps/accessories/recorder_wav.c',
                       'sdk/win32/codecs/pcm.c', 'sdk/win32/codecs/adpcm.c', 'apps/files/model.c',
                       'apps/files/vfs.c', 'apps/files/smb_client.c', 'apps/accessories/briefcase.c',
                       'src/kernel/lib/sha256.c', 'apps/ciuknote/doc.c', 'apps/ciuknote/vfs.c',
                       'tests/host/desktop/native_roundtrip_test.c']
            sources += [str(p.relative_to(ROOT)) for p in sorted((ROOT / 'sdk/libreg').glob('*.c'))]
            binary = work / 'native'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-DW32_HOST_MODEL',
                            '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-macro-redefined',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-Wl,--wrap=rename',
                            '-I', str(work / 'include'), '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(ROOT / 'sdk/win32/include'),
                            *(str(ROOT / p) for p in sources), '-lm', '-pthread', '-o', str(binary)], check=True)
            result = subprocess.run([str(binary), tmp], env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=1'},
                                    capture_output=True, text=True, timeout=180)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
