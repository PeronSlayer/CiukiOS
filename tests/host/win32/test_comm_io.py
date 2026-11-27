"""fx-gap61 w32r4: overlapped COM ReadFile/WriteFile with COMMTIMEOUTS, GetOverlappedResult, PurgeComm,
CancelIo, CloseHandle and ReadFileEx on the production KERNEL32 sources (comm.c, files.c, npipe.c) over a
model of the COM_TRANSFER/COM_CANCEL driver contract; real threads, i686 (-m32), ASan/UBSan/LSan.
SPDX-License-Identifier: LGPL-2.1-or-later"""
import os
from pathlib import Path
import subprocess
import unittest
ROOT = Path(__file__).resolve().parents[3]


class Kernel32CommIoTests(unittest.TestCase):
    def test_overlapped_comm_io(self):
        out = ROOT / 'build/host/win32/comm-io'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'kernel32-comm-io'
        k32 = 'sdk/win32/kernel32/'
        sources = ['tests/host/win32/kernel32_comm_io_test.c', 'tests/host/win32/comm_io_unused.c',
                   k32 + 'comm.c', k32 + 'files.c', k32 + 'npipe.c', k32 + 'text.c', k32 + 'wide.c',
                   'sdk/win32/services/bytes.c']
        subprocess.run(['clang', '-m32', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-DW32_HOST_MODEL',
                        '-D_GNU_SOURCE', '-pthread', '-ffunction-sections', '-fdata-sections', '-fuse-ld=lld',
                        '-Wl,--gc-sections', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                        *[str(ROOT / s) for s in sources], '-o', str(program)], check=True)
        result = subprocess.run([program], capture_output=True, text=True, timeout=120,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-cxstackrec COM: terminated synchronous read/write/event', result.stdout)
        self.assertIn('PASS fx-cxstackrec COM: overlapped issuer stopped before its worker, cleaner stopped holding the table lock',
                      result.stdout)
        for part in ('overlapped ReadFile', 'overlapped WriteFile', 'PurgeComm', 'ReadFileEx', 'non-overlapped',
                     'io workers='):
            self.assertIn('PASS kernel32 comm ' + part, result.stdout)
        print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
