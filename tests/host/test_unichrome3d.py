"""VIA packet, fake-silicon, qualification and containment tests; no guest."""
from pathlib import Path
import os
import re
import sys
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class PacketTests(unittest.TestCase):
    def test_packets_layout_oracle_and_fuzz(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='unichrome3d-', dir=folder) as tmp:
            binary = Path(tmp) / 'packets'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            subprocess.run([
                'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all',
                '-I', str(ROOT / 'src/kernel/include'),
                str(ROOT / 'tests/host/unichrome3d_backend_test.c'),
                str(ROOT / 'src/kernel/drivers/video/unichrome/unichrome3d.c'),
                str(ROOT / 'src/kernel/drivers/video/unichrome/unichrome3d_state.c'),
                str(ROOT / 'src/kernel/drivers/video/render3d_scalar.c'),
                '-lm', '-o', str(binary)
            ], check=True)
            subprocess.run([str(binary)], check=True, timeout=60)

    def test_runtime_probe_differential_and_containment(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='unichrome3d-runtime-', dir=folder) as tmp:
            binary = Path(tmp) / 'runtime'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            sources = [ROOT / 'tests/host/unichrome3d_runtime_test.c']
            sources += [ROOT / f'src/kernel/drivers/video/unichrome/{n}.c' for n in
                        ('engine', 'unichrome3d', 'unichrome3d_state', 'unichrome3d_backend', 'unichrome3d_probe')]
            sources += [ROOT / 'src/kernel/drivers/video' / n for n in ('render3d.c', 'render3d_scalar.c', 'swdib.c')]
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-function', '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all',
                            '-I', str(ROOT / 'src/kernel/include'), *map(str, sources), '-lm', '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=180)

    def test_owner_marker_and_reservation_lifecycle(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='unichrome3d-owner-', dir=folder) as tmp:
            binary = Path(tmp) / 'owner'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            sources = [ROOT / 'tests/host/unichrome3d_owner_test.c']
            sources += [ROOT / f'src/kernel/drivers/video/unichrome/{n}.c' for n in
                        ('engine', 'unichrome3d', 'unichrome3d_state', 'unichrome3d_backend', 'unichrome3d_probe')]
            sources += [ROOT / 'src/kernel/drivers/video' / n for n in ('render3d.c', 'render3d_scalar.c', 'swdib.c')]
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-function', '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all',
                            '-I', str(ROOT / 'src/kernel/include'), *map(str, sources), '-lm', '-o', str(binary)], check=True)
            symbols = subprocess.check_output(['nm', '-g', '--defined-only', str(binary)], text=True)
            exports = [line.split()[-1] for line in symbols.splitlines()]
            self.assertEqual(len(exports), len(set(exports)))
            subprocess.run([str(binary)], check=True, timeout=180)

    def test_h1_gl_replay(self):
        sys.path.insert(0, str(ROOT))
        from tests.host.win32.gl.test_gl import GLTests
        class ViaGL(GLTests):
            pass
        # Keep the GL suite's ASan+UBSan and default leak checking. A sandbox
        # LeakSanitizer refusal remains a failed run for the lead to repeat.
        ViaGL.build(sanitize=True, kernel_fixture='kernel_unichrome.c')
        result = subprocess.run([str(ViaGL.binary), '--kernel-h1'], text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=900)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout)
        rows = re.findall(r'^GL_UNICHROME_H1 scope=(\S+) width=(\d+) height=(\d+) frame=(\d+) gpu_draws=(\d+) gpu_fragments=(\d+) cpu_draws=(\d+)', result.stdout, re.M)
        self.assertEqual(len(rows), 12)
        for scope, width, height, frame, gpu, fragments, cpu in rows:
            self.assertIn((width, height), [('640', '480'), ('1024', '768')])
            self.assertIn(int(frame), range(3))
            self.assertEqual(int(gpu), 4600 if scope=='complete-multipass' else 3000)
            self.assertGreater(int(fragments), 0)
            self.assertEqual(int(cpu), 0)


if __name__ == '__main__':
    unittest.main()
