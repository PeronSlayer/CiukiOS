"""Contained gen2 candidate. Host only, sequential, no image or guest.

UBSan by default; CIUKI_DISPLAY_ASAN=1 adds ASan with its default leak checks.
"""
import importlib.util
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/intel3d'


class Intel3DTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        fixture = (ROOT / 'tests/host/intel3d_test.c').read_text()
        (OUT / 'intel3d_fixture.inc').write_text(fixture.replace(
            'int main(int argc,char **argv)', 'int intel3d_fixture_main(int argc,char **argv)'))
        cls.binary = OUT / 'test'
        sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
                        '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/intel3d_test.c'),
                        str(ROOT / 'src/kernel/drivers/video/intel2d/intel3d.c'),
                        str(ROOT / 'src/kernel/drivers/video/intel2d/intel3d_probe.c'),
                        str(ROOT / 'src/kernel/drivers/video/render3d.c'),
                        str(ROOT / 'src/kernel/drivers/video/render3d_scalar.c'),
                        '-lm', '-o', str(cls.binary)], check=True)

    def test_differential_containment_and_fallback(self):
        subprocess.run([str(self.binary)], check=True)

    def test_packet_and_validator_fuzz(self):
        subprocess.run([str(self.binary), 'fuzz'], check=True)

    def test_precision_not_gated(self):
        # fx-trust-hw, owner decision 2026-11-10: diagnostics; real faults still refuse.
        subprocess.run([str(self.binary), 'nogate'], check=True)

    def test_owner(self):
        sanitizer = 'address,undefined' if os.environ.get('CIUKI_DISPLAY_ASAN') else 'undefined'
        binary = OUT / 'owner'
        sources = ['tests/host/intel3d_owner_test.c',
                   'src/kernel/drivers/video/intel2d/intel3d_owner.c',
                   'src/kernel/drivers/video/intel2d/intel3d_probe.c',
                   'src/kernel/drivers/video/intel2d/intel3d.c',
                   'src/kernel/drivers/video/render3d.c', 'src/kernel/drivers/video/render3d_scalar.c']
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-function', '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
                        '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'tests/host'), '-I', str(OUT),
                        *[str(ROOT / n) for n in sources], '-lm', '-o', str(binary)], check=True)
        for variant in range(11):
            subprocess.run([str(binary), str(variant)], check=True)
        for scenario in ('phase', 'q2', 'q3', 'total', 'late', 'stale'):
            subprocess.run([str(binary), '0'], check=True,
                           env={**os.environ, 'CIUKI_BGQUAL_TEST': scenario})
        names = [line.split()[-1] for line in subprocess.check_output(
            ['nm', '--defined-only', '--extern-only', str(binary)], text=True).splitlines()]
        self.assertEqual(len(names), len(set(names)))

    def test_h1_replay(self):
        import sys
        if str(ROOT) not in sys.path:
            sys.path.insert(0, str(ROOT))
        from tests.host.win32.gl.test_gl import I830GLTests, check_i830_h1
        I830GLTests.build(sanitize=bool(os.environ.get('CIUKI_DISPLAY_ASAN')),
                         kernel_family='i830', ubsan=True)
        for synthetic in (False, True):
            result = subprocess.run([str(I830GLTests.binary),
                                     '--i830-synthetic' if synthetic else '--i830-unqualified'],
                                    capture_output=True, text=True, timeout=600)
            print(result.stdout, end='')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            check_i830_h1(result.stdout, synthetic)

    def test_target(self):
        spec = importlib.util.spec_from_file_location('intel3d_flags', ROOT / 'scripts/build_kernel.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        obj = OUT / 'intel3d.o'
        subprocess.run(['clang', *module.CFLAGS, '-I', str(ROOT / 'src/kernel/include'),
                        '-c', str(ROOT / 'src/kernel/drivers/video/intel2d/intel3d.c'),
                        '-o', str(obj)], check=True)
        disassembly = subprocess.check_output(['objdump', '-d', str(obj)], text=True)
        self.assertNotRegex(disassembly, r'\b(?:xmm\d|mm[0-7]|fld|fst|fadd|fmul|fdiv)\b')
        owner = OUT / 'intel3d_owner.o'
        subprocess.run(['clang', *module.CFLAGS, '-I', str(ROOT / 'src/kernel/include'),
                        '-c', str(ROOT / 'src/kernel/drivers/video/intel2d/intel3d_owner.c'),
                        '-o', str(owner)], check=True)
        symbols = subprocess.check_output(['nm', '--defined-only', '--extern-only', str(obj)], text=True)
        names = [line.split()[-1] for line in symbols.splitlines()]
        self.assertEqual(len(names), len(set(names)))
        self.assertEqual(set(names), {'intel3d_fixed_ieee', 'intel3d_layout', 'intel3d_mip_row', 'intel3d_validate',
                                      'intel3d_encode', 'intel3d_backend', 'intel3d_baseline',
                                      'intel3d_fault',  # fx-3dquar: containment decision
                                      'intel3d_precision_gate'})  # fx-trust-hw: oracle gate flag
        probe = OUT / 'intel3d_probe.o'
        subprocess.run(['clang', *module.CFLAGS, '-I', str(ROOT / 'src/kernel/include'),
                        '-c', str(ROOT / 'src/kernel/drivers/video/intel2d/intel3d_probe.c'),
                        '-o', str(probe)], check=True)
        symbols = subprocess.check_output(['nm', '--defined-only', '--extern-only', str(probe)], text=True)
        self.assertEqual({line.split()[-1] for line in symbols.splitlines()},
                         {'intel3d_probe_begin', 'intel3d_probe_step', 'intel3d_heap_bytes'})
        disassembly = subprocess.check_output(['objdump', '-d', str(probe)], text=True)
        self.assertNotRegex(disassembly, r'\b(?:xmm\d|mm[0-7]|fld|fst|fadd|fmul|fdiv)\b')
        disassembly = subprocess.check_output(['objdump', '-d', str(owner)], text=True)
        self.assertNotRegex(disassembly, r'\b(?:xmm\d|mm[0-7]|fld|fst|fadd|fmul|fdiv)\b')
        all_names = []
        for unit in (obj, probe, owner):
            symbols = subprocess.check_output(['nm', '--defined-only', '--extern-only', str(unit)], text=True)
            all_names += [line.split()[-1] for line in symbols.splitlines()]
        self.assertEqual(len(all_names), len(set(all_names)))
        self.assertEqual(len(all_names), 18)  # fx-3dquar: + intel3d_fault; fx-trust-hw: + intel3d_precision_gate
        self.assertIn('intel3d_desktop_presented', all_names)
        print('PASS i686 target flags, 4096-byte frame limit, no FPU/SIMD, 18 unique backend/probe/owner definitions')
        for source in ('engine.c', 'driver.c'):
            unit = OUT / source.replace('.c', '.o')
            subprocess.run(['clang', *module.CFLAGS, '-I', str(ROOT / 'src/kernel/include'),
                            '-c', str(ROOT / 'src/kernel/drivers/video/intel2d' / source),
                            '-o', str(unit)], check=True)
            disassembly = subprocess.check_output(['objdump', '-d', str(unit)], text=True)
            self.assertNotRegex(disassembly, r'\b(?:xmm\d|mm[0-7]|fld|fst|fadd|fmul|fdiv)\b')
            symbols = subprocess.check_output(['nm', '--defined-only', '--extern-only', str(unit)], text=True)
            all_names += [line.split()[-1] for line in symbols.splitlines()]
        self.assertEqual(len(all_names), len(set(all_names)))
        self.assertEqual(len(all_names), 35)  # fx-3dquar: + intel3d_fault; fx-trust-hw: + intel3d_precision_gate
        print('PASS all five Intel production units: 35 unique external definitions')


if __name__ == '__main__':
    unittest.main()
