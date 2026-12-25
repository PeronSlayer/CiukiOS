"""f7-28 helpers and independent guarded direct-register experiment.

UBSan by default; CIUKI_DISPLAY_ASAN=1 adds ASan with default leak detection.
"""
import ast
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'src/kernel/drivers/video/tdfx/tdfx3d.c'
EXPERIMENT = SOURCE.with_name('tdfx3d_experiment.c')


class Tdfx3dTests(unittest.TestCase):
    def test_register_experiment(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='tdfx3d-engine-', dir=out) as folder:
            binary = Path(folder) / 'engine'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/tdfx3d_experiment_test.c'), str(SOURCE),
                            str(EXPERIMENT), str(SOURCE.with_name('tdfx3d_backend.c')), str(SOURCE.with_name('tdfx3d_probe.c')),
                            str(SOURCE.parent.parent / 'render3d.c'),
                            str(SOURCE.parent.parent / 'render3d_scalar.c'),
                            str(SOURCE.parent.parent / 'render3d_transport.c'),
                            '-lm', '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_runtime_owner(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='tdfx3d-owner-', dir=out) as folder:
            binary = Path(folder) / 'owner'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-function', '-DTDFX3D_OWNER_HOST', '-fsanitize=' + sanitizer,
                            '-fno-sanitize-recover=undefined', '-ffunction-sections', '-fdata-sections',
                            '-Wl,--gc-sections', '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/tdfx3d_experiment_test.c'),
                            *(str(SOURCE.with_name(n)) for n in ('tdfx3d.c', 'tdfx3d_experiment.c',
                              'tdfx3d_backend.c', 'tdfx3d_probe.c', 'tdfx3d_owner.c')),
                            str(SOURCE.parent.parent / 'render3d.c'),
                            str(SOURCE.parent.parent / 'render3d_scalar.c'),
                            str(SOURCE.parent.parent / 'render3d_transport.c'), '-lm', '-o', str(binary)], check=True)
            for scenario in ('h3-success', 'h5-success', 'h3-forced', 'h5-forced', 'h3-retained', 'h5-marker', 'h5-clear',
                             'h5-map', 'h5-activate', 'h5-pin', 'h5-inventory', 'h5-fault',
                             'h3-format', 'h5-noopt', 'h5-2dloss', 'h5-fifo', 'h5-delayed',
                             'h5-pixels', 'h3-pixels', 'h5-ddx', 'h3-ddx', 'h5-v4', 'h5-v5', 'h5-reset',
                             'h5-reset-recover', 'h5-reset-recover-ddx', 'h5-reset-restore', 'h5-banshee',
                             'h3-reset-recover', 'h3-banshee-reset-recover',
                             'h5-reset-parked', 'h3-reset-parked', 'h3-banshee-reset-parked',
                             'h3-banshee', 'h3-velocity'):
                subprocess.run([str(binary), scenario], check=True)

            for scenario in ('phase', 'q2', 'q3', 'total', 'late', 'stale'):
                subprocess.run([str(binary), 'h5-success'], check=True,
                               env={**os.environ, 'CIUKI_BGQUAL_TEST': scenario})

    def test_helpers(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='tdfx3d-', dir=out) as folder:
            binary = Path(folder) / 'helpers'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/tdfx3d_helpers_test.c'), str(SOURCE),
                            '-lm', '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_target_object(self):
        # Extract the flags without running the build script.
        flags = {'ROOT': ROOT}
        for node in ast.parse((ROOT / 'scripts/build_kernel.py').read_text()).body:
            if isinstance(node, ast.Assign) and any(isinstance(t, ast.Name) and
                    t.id in ('KERNEL_FRAME_LIMIT', 'CFLAGS') for t in node.targets):
                exec(compile(ast.Module(body=[node], type_ignores=[]), '<flags>', 'exec'), flags)
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='tdfx3d-object-', dir=out) as folder:
            all_names = set()
            for source in (SOURCE, EXPERIMENT, SOURCE.with_name('tdfx3d_backend.c'),
                           SOURCE.with_name('tdfx3d_probe.c'), SOURCE.with_name('tdfx3d_owner.c')):
                obj = Path(folder) / (source.stem + '.o')
                subprocess.run(['clang', *flags['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'),
                                '-c', str(source), '-o', str(obj)], check=True)
                disassembly = subprocess.check_output(['objdump', '-d', str(obj)], text=True)
                self.assertNotRegex(disassembly, r'\b(?:xmm\d|mm[0-7]|fld|fst|fadd|fmul|fdiv)\b')
                symbols = subprocess.check_output(['nm', '--defined-only', '--extern-only', str(obj)], text=True)
                names = [line.split()[-1] for line in symbols.splitlines()]
                self.assertEqual(len(names), len(set(names)))
                self.assertFalse(all_names.intersection(names))
                all_names.update(names)
                self.assertTrue(all(name.startswith('tdfx3d_') for name in names), names)


if __name__ == '__main__':
    unittest.main()
