"""IS5 DDE/COM -> real FAT reboot -> fresh COM Resolve/launch inputs."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[4]


class HalfLifeShortcutTests(unittest.TestCase):
    def pipeline(self, sanitize):
        out = ROOT / 'build/host/win32/hlfix'
        out.mkdir(parents=True, exist_ok=True)
        sources = ['sdk/win32/shell/' + n + '.c' for n in ('link', 'execute', 'strings', 'folders')]
        sources += ['sdk/win32/services/bytes.c', 'sdk/win32/kernel32/text.c',
                    'sdk/win32/advapi32/registry.c', 'sdk/win32/advapi32/text.c',
                    'apps/desktop/protocol.c']
        sources += ['apps/w32srv/' + n + '.c' for n in
                    ('registry', 'storage', 'defaults', 'directory', 'posix_io', 'progman', 'restart', 'shell_fs')]
        sources += ['tests/host/win32/installers/host.c', 'tests/host/win32/installers/hlfix_test.c']
        binary = out / ('shortcuts-' + sanitize.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DW32_HOST_MODEL', '-Wno-unused-parameter', '-Wno-sign-compare',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-fsanitize=' + sanitize, '-fno-sanitize-recover=all',
                        '-Isdk/win32/include', '-Isrc/kernel/include', *sources, '-o', str(binary)],
                       cwd=ROOT, check=True)
        with tempfile.TemporaryDirectory(dir=out) as scratch:
            work = Path(scratch)
            producer, consumer, records = (work / n for n in ('producer', 'consumer', 'records'))
            for directory in (producer, consumer, records):
                directory.mkdir()
            self.run_fixture([binary, producer, 'create', records])
            for index in range(4):
                shutil.copyfile(producer / f'C/WINDOWS/Start Menu/Programs/Sierra/Link{index}.lnk',
                                records / f'Link{index}.lnk')
            original = [p.read_bytes() for p in sorted(records.iterdir())]
            subprocess.run(['bash', ROOT / 'scripts/test/host_fs_tests.sh', '--hlfix', records],
                           cwd=ROOT, check=True, timeout=120)
            self.assertEqual([p.read_bytes() for p in sorted(records.iterdir())], original)
            self.run_fixture([binary, consumer, 'verify', records])
            spawns = (consumer / 'spawn.txt').read_text().splitlines()
            # fx-installcompat: one more launch, hl.exe found in lpDirectory.
            self.assertEqual(len(spawns), 8)
            for index, line in enumerate(spawns[:4]):
                folder = r'E:\Sierra\Half-Life' if index < 2 else r'E:\Sierra Games\Half-Life'
                self.assertIn('cwd=' + folder, line)
                self.assertIn(f'command="{folder}\\hl.exe" -game valve -console +map "test map"', line)

    def run_fixture(self, command):
        result = subprocess.run(command, capture_output=True, text=True, timeout=30)
        if 'LeakSanitizer has encountered a fatal error' in result.stderr:
            self.skipTest('LeakSanitizer cannot inspect threads in this sandbox; leak detection was not disabled')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        print(result.stdout, end='')

    def test_dde_and_com_across_fat_reboot(self):
        self.pipeline('undefined')

    def test_address_and_leak_sanitizers(self):
        self.pipeline('address,undefined')
