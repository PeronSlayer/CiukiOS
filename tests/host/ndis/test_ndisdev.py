"""fx-ndis round 31 (lead decision 4): kernel32's CreateFile/DeviceIoControl/CloseHandle
on an NDIS driver's control device (\\\\.\\X, call 108), over a scripted kernel."""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/ndisdev'


class NdisDeviceWin32Tests(unittest.TestCase):
    def test_kernel32_handles(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'ndisdev'
        # The Win32 core is i386 code: built -m32 with the host model, as tests/host/win32/test_comm_io.py.
        subprocess.run(['clang', '-m32', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-DW32_HOST_MODEL',
                        '-D_GNU_SOURCE', '-fuse-ld=lld', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isdk/win32/include', '-Isrc/kernel/include',
                        'tests/host/ndis/ndisdev_test.c', '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=120,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        self.assertIn('PASS fx-ndis round 31 kernel32 NDIS control devices', result.stdout)
        # fx-ndis round 32: overlapped handles, CancelIo/CancelIoEx, NTSTATUS results.
        self.assertIn('PASS fx-ndis round 32 kernel32 overlapped control I/O', result.stdout)

    def test_terminated_thread_ends_wait(self):
        """fx-ndis round 33: the production call-108 wait (control_syscall.c) ends at once for a thread
        terminated alone (TerminateThread), not at a one-second re-check; signals do not end it."""
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'control_wait'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'tests/host/ndis/r33g_control_wait_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        self.assertIn('PASS round 33 control wait', result.stdout)


if __name__ == '__main__':
    unittest.main()
