"""fx-wormsinst: the kernel's Win16 DOS frontend (proc/win32/win16_dos.c) on the host."""
# SPDX-License-Identifier: GPL-2.0-only
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
UNITS = ['fs/fs_port', 'fs/blkreq', 'fs/cache', 'fs/path', 'fs/fat', 'fs/vfs', 'fs/fs_ro', 'fs/native_namespace',
         'vm/dos_file', 'vm/dos_file_volume', 'vm/dos_unified', 'vm/dos_unified_ifs']


class Win16DosKernel(unittest.TestCase):
    def test_real_frontend_over_real_dos_file_and_ldt_descriptors(self):
        """OPEN, then the INT 21h calls files.c/main.c make for GetExpandedName/OpenFile,
        1Ah/4Eh/4Fh, 47h, 36h, through w32_win16_dos_call: every changed byte of the
        flat arena lies inside the extent of the selector the guest named, refusals
        stop at the descriptor limit and at the 16-bit offset wrap."""
        out = ROOT / 'build/host/win16/dosk'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'win16_dos_kernel_test'
        subprocess.run(['nice', '-n', '19', 'clang', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-std=gnu17', '-Wall', '-Wextra',
                        '-Wno-unused-parameter', '-Wno-macro-redefined', '-g', '-O1', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer', '-pthread',
                        '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'src/kernel/fs'),
                        '-Wl,--wrap=malloc,--wrap=calloc,--wrap=aligned_alloc,--wrap=free',
                        *[str(ROOT / 'src/kernel' / (u + '.c')) for u in UNITS],
                        str(ROOT / 'tests/host/win16/win16_dos_kernel_test.c'), '-o', str(program)], check=True)
        result = subprocess.run(['nice', '-n', '19', str(program)], capture_output=True, text=True, timeout=120,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS win16_dos.c', result.stdout)


if __name__ == '__main__':
    unittest.main()
