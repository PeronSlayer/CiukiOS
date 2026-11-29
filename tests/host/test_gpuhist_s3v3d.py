"""fx-gpuhist round 18 (decision 4): the ViRGE and Trident layout planners and the ViRGE depth/texture verifier grammar.

gpuhist_layout_test.c    both planners swept over every mode and memory size against a page-ownership oracle and
                         against the original DDX arithmetic (which overlaps in thousands of default modes);
gpuhist_s3v_3d_test.c    the DB019-B grammar (Z-buffered and textured triangles on the planner's extents): positive
                         streams, targeted refusals and a 200000-mutation sweep with an independent effects oracle.
Host x86_64 builds with ASan/UBSan; no kernel, no QEMU."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
H = ROOT / 'src/kernel/drivers/video/historical'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']


def build_run(test, sources):
    with tempfile.TemporaryDirectory(prefix='gpuhist-s3v3d-', dir=ROOT / 'build/host') as temp:
        binary = Path(temp) / test
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', *SAN,
                        '-I', str(H), '-I', str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host' / (test + '.c')),
                        *[str(H / s) for s in sources], '-o', str(binary)], check=True)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
        return subprocess.run([str(binary)], capture_output=True, text=True, env=env)


class S3V3D(unittest.TestCase):
    def test_layout_planners(self):
        run = build_run('gpuhist_layout_test', ['s3v_layout.c', 'trident_layout.c'])
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn('gpuhist_layout_test PASS', run.stdout)

    def test_depth_texture_grammar(self):
        run = build_run('gpuhist_s3v_3d_test', ['s3v_layout.c', 's3v_verify.c'])
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn('gpuhist_s3v_3d_test PASS', run.stdout)

    def test_line_grammar_and_window_clip(self):
        run = build_run('gpuhist_s3v_line_test', ['s3v_layout.c', 's3v_verify.c'])
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn('gpuhist_s3v_line_test PASS', run.stdout)

    def test_rectangle_fill_grammar(self):
        """Round 21 (lead decision 4): the client's hardware clear, DB019-B 15.4.4.2 and 19.4."""
        run = build_run('gpuhist_s3v_fill_test', ['s3v_layout.c', 's3v_verify.c'])
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn('gpuhist_s3v_fill_test PASS', run.stdout)
        sys.stdout.write(''.join(l + '\n' for l in run.stdout.splitlines() if l.startswith('gpuhist_s3v_fill_test:')))

    def test_owner_pins_and_providers(self):
        run = build_run('gpuhist_s3v_3d_owner_test', ['s3v_layout.c', 's3v_verify.c', 's3v_3d_owner.c', 'dri_alias.c'])
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn('gpuhist_s3v_3d_owner_test PASS', run.stdout)

    def test_trident_owner(self):
        run = build_run('gpuhist_trident_3d_owner_test', ['trident_layout.c', 'trident_3d_owner.c', 'dri_alias.c',
                                                          'trident_verify.c', 'trident_xp_verify.c'])
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn('gpuhist_trident_3d_owner_test PASS', run.stdout)

    def test_kernel_flags_compile(self):
        flags = ['-m32', '-std=c17', '-O2', '-ffreestanding', '-fno-pic', '-fno-stack-protector', '-mno-80387', '-mno-sse',
                 '-mno-mmx', '-Wall', '-Wextra', '-Werror', '-Wframe-larger-than=4096', '-I', str(ROOT / 'src/kernel/include'),
                 '-I', str(H), '-I', str(H.parent)]
        for source in ('s3v_layout.c', 'trident_layout.c', 's3v_verify.c', 's3v_3d_owner.c', 'dma_pool.c', 'trident_3d_owner.c', 'dri_alias.c'):
            with self.subTest(source=source), tempfile.TemporaryDirectory(dir=ROOT / 'build/host') as temp:
                subprocess.run(['clang', *flags, '-c', str(H / source), '-o', str(Path(temp) / 'x.o')], check=True)


if __name__ == '__main__':
    unittest.main(verbosity=2)
