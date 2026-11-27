"""Sequential packet, RGB565 runtime, ownership and refusal suites. No device/image or scope.

ASan/UBSan and their default leak checks are always enabled. The fake engine
is not physical silicon qualification.
"""
from pathlib import Path
import os
import runpy
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]


class I810Tests(unittest.TestCase):
    def build_run(self, fixture):
        out = ROOT / 'build/host/i8103d'
        out.mkdir(parents=True, exist_ok=True)
        binary = out / Path(fixture).stem
        sources = [fixture,
                   'src/kernel/drivers/video/i810/i8103d.c',
                   'src/kernel/drivers/video/i810/i8103d_runtime.c',
                   'src/kernel/drivers/video/i810/i8103d_probe.c',
                   'src/kernel/drivers/video/render3d.c',
                   'src/kernel/drivers/video/render3d_transport.c',
                   'src/kernel/drivers/video/render3d_scalar.c']
        if fixture.endswith('i8103d_owner_test.c'):
            sources = [fixture]
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I', str(ROOT / 'src/kernel/include'),
                        *(str(ROOT / s) for s in sources), '-lm', '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
        if fixture.endswith('i8103d_owner_test.c'):
            subprocess.run([str(binary), 'background'], check=True)
            for scenario in ('phase', 'q2', 'q3', 'total', 'late', 'stale'):
                subprocess.run([str(binary), 'background'], check=True,
                               env={**os.environ, 'CIUKI_BGQUAL_TEST': scenario})
            # fx-3dquar: contained refusal clears the marker, charged retains it.
            for fault in ('contained', 'charged'):
                subprocess.run([str(binary), 'background'], check=True,
                               env={**os.environ, 'CIUKI_I810_FAULT': fault})

    def test_packets_precision_and_refusal(self):
        self.build_run('tests/host/i8103d_test.c')

    def test_owner(self):
        self.build_run('tests/host/i8103d_owner_test.c')

    def test_runtime(self):
        self.build_run('tests/host/i8103d_runtime_test.c')

    def test_target_objects(self):
        out = ROOT / 'build/host/i8103d'
        out.mkdir(parents=True, exist_ok=True)
        flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
        symbols = set()
        for name in ('driver', 'i8103d', 'i8103d_runtime', 'i8103d_probe', 'i8103d_owner'):
            obj = out / (name + '.o')
            subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'), '-c',
                            str(ROOT / 'src/kernel/drivers/video/i810' / (name + '.c')),
                            '-o', str(obj)], check=True)
            dis = subprocess.check_output(['objdump', '-d', str(obj)], text=True)
            self.assertNotRegex(dis, r'\b(?:xmm\d|mm[0-7]|fld|fst|fadd|fmul|fdiv)\b')
            output = subprocess.check_output(['nm', '-g', '--defined-only', str(obj)], text=True)
            names = {line.split()[-1] for line in output.splitlines() if len(line.split()) == 3}
            self.assertFalse(symbols & names, output)
            symbols.update(names)


if __name__ == '__main__':
    unittest.main()
