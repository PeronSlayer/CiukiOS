"""Focused production graphics admissions; host only, sequential ASan/UBSan."""
from pathlib import Path
import ast
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class GpuAdmissionTests(unittest.TestCase):
    def run_fixture(self, name, ranges):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='gpu-admission-', dir=out) as tmp:
            tmp = Path(tmp)
            for path, first, last, leaf in ranges:
                source = (ROOT / path).read_text()
                self.assertEqual(source.count(first), 1)
                start = source.index(first)
                end = source.index(last, start) if last else len(source)
                line = source.count('\n', 0, start) + 1
                (tmp / leaf).write_text(f'#line {line} "{ROOT / path}"\n' + source[start:end])
            binary = tmp / 'test'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-D__user=',
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(tmp),
                            '-I', str(ROOT / 'third_party/linux-i915-6.1.100/include/uapi'),
                            str(ROOT / f'tests/host/{name}_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env=os.environ)

    def test_no_field_evidence_link_hold(self):
        assignments = {node.targets[0].id: node.value.value
                       for node in ast.parse((ROOT / 'scripts/build_kernel.py').read_text()).body
                       if isinstance(node, ast.Assign) and isinstance(node.targets[0], ast.Name)
                       and isinstance(node.value, ast.Constant)}
        self.assertIs(assignments['I915_LINK'], True)
        # fx-kmod K2 owns RADEON_KMS_LINK; this lane must not prescribe its value.
        # Owner decision 2026-11-25: NV30/NV40/G7x 3D awaits accelerated
        # X.Org nouveau DDX 2D, lifted when that DDX lands (not field evidence).
        self.assertIs(assignments['NOUVEAU61_LINK'], True)
        build=__import__('runpy').run_path(str(ROOT/'scripts/build_kernel.py'))
        nvidia=next(m for m in build['MODULES'] if m['name']=='NVIDIA.CKM')
        self.assertIn('drivers/video/nv2d/ddx/build.py',nvidia['recipes'])
        self.assertIn('nouveau61',nvidia['prebuilt'])
        self.assertNotIn('drivers/video/nv2d/nv61_absent.c',nvidia['sources'])

    def test_mach64(self):
        self.run_fixture('mach64_admission', [('src/kernel/drivers/video/mach64/driver.c',
                         'static int activation(void *ctx)\n', '/* Every refusal before', 'mach64_activation.inc')])

    def test_i915(self):
        source = 'src/kernel/drivers/video/intel2d/i915_platform.c'
        self.run_fixture('i915_admission', [
            (source, 'static int prepare(uint32_t generation)\n',
             'static int attach(', 'i915_prepare.inc'),
            (source, 'int intel_i915_probe(uint32_t generation)\n', None, 'i915_admission.inc')])

    def test_i915_probe_pixels(self):
        self.run_fixture('i915_probe_pixels', [('src/kernel/drivers/video/intel2d/i915/selftest.c',
                         'int i915_port_selftest(', None, 'i915_selftest.inc')])

    def test_radeon(self):
        source = 'src/kernel/drivers/video/radeon2d/kms_owner.c'
        self.run_fixture('radeon_admission', [
            (source, 'static void marker_end(void)\n',
             'static const struct render3d_backend *backend(void);', 'radeon_marker_end.inc'),
            (source, 'static void agp_attempt_end(void)\n',
             'static void module_unload(void)', 'radeon_admission.inc')])


if __name__ == '__main__':
    unittest.main()
