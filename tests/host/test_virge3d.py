"""f7-32 restricted S3d candidate. Sequential host tests, no silicon claim."""
from pathlib import Path
import importlib.util
import os
import subprocess
import unittest
ROOT = Path(__file__).resolve().parents[2]

class VirgeTests(unittest.TestCase):
    def test_candidate(self):
        out = ROOT / 'build/host/virge3d'
        out.mkdir(parents=True, exist_ok=True)
        sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
        sources = ['tests/host/virge3d_backend_test.c',
                   'src/kernel/drivers/video/s3virge/virge3d.c',
                   'src/kernel/drivers/video/s3virge/virge3d_probe.c',
                   'src/kernel/drivers/video/render3d.c',
                   'src/kernel/drivers/video/render3d_scalar.c']
        binary = out / 'candidate'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize='+sanitizer, '-fno-sanitize-recover=all',
                        '-I', str(ROOT/'src/kernel/include'),
                        *(str(ROOT/s) for s in sources), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

    def test_target(self):
        spec = importlib.util.spec_from_file_location('kernel_flags', ROOT/'scripts/build_kernel.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        out = ROOT/'build/host/virge3d'
        out.mkdir(parents=True, exist_ok=True)
        for name in ('virge3d', 'virge3d_probe'):
            subprocess.run(['clang', *module.CFLAGS, '-I', str(ROOT/'src/kernel/include'),
                            '-c', str(ROOT/f'src/kernel/drivers/video/s3virge/{name}.c'),
                            '-o', str(out/f'{name}.o')], check=True)

if __name__ == '__main__':
    unittest.main()
