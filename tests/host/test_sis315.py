"""fx-sis315 round 2: SiS 315/330 3D renderer, verifier, owner and chip model (host only).

Grammar: docs/design/sis315-3d-commands.md. No QEMU, image, i386 execution or
physical device. The optional vendor-capture diagnostic runs only when the ignored
interoperability captures exist (build/sis315re/run); it is printed, never a gate.
"""
from pathlib import Path
import os
import re
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SIS = ROOT / 'src/kernel/drivers/video/sis'
SDK = ROOT / 'sdk/mesa-historical'
KERNEL_UNITS = [SIS / 'sis315_3d_verify.c', SIS / 'sis315_3d_exec.c', SIS / 'sis315_3d_owner.c']
SANITIZE = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
            '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
CAPTURES = ROOT / 'build/sis315re/run'


def parent():
    path = ROOT / 'build/host'
    path.mkdir(parents=True, exist_ok=True)
    return path


class SiS315(unittest.TestCase):
    def test_encoder_verifier_owner_model(self):
        """Both chip classes: scenes, owner lifetime, refusals, bounded mutation sweep."""
        with tempfile.TemporaryDirectory(prefix='sis315-', dir=parent()) as temp:
            binary = Path(temp) / 'sis315'
            subprocess.run(['clang', *SANITIZE, '-I', str(ROOT / 'src/kernel/include'), '-I', str(SDK),
                            '-I', str(ROOT / 'tests/host'), str(ROOT / 'tests/host/sis315_test.c'),
                            str(ROOT / 'tests/host/sis315_model.c'), str(SDK / 'sis315_emit.c'),
                            *map(str, KERNEL_UNITS), '-lm', '-o', str(binary)], check=True)
            env = dict(os.environ)
            if (CAPTURES / 'cap.tri.7').exists():
                env['SIS315_CAPTURE_DIR'] = str(CAPTURES)
            out = subprocess.run([str(binary)], check=True, timeout=900, env=env,
                                 capture_output=True, text=True).stdout
            print(out[-3000:], flush=True)
            self.assertIn('sis315: all host checks PASS', out)
            self.assertEqual(out.count('mutation sweep'), 2)

    def test_mesa_653_renderer(self):
        """Real GL calls through the pinned Mesa 6.5.3 core and the CiukiOS stage."""
        build = runpy.run_path(str(SDK / 'build.py'))
        with tempfile.TemporaryDirectory(prefix='sis315-mesa-', dir=parent()) as temp:
            out = Path(temp)
            mesa = build['extract'](out / 'src')
            build['patch_build_copy'](mesa)
            (out / 'core').mkdir()
            core, units = build['build_core'](out / 'core', mesa)
            self.assertEqual(units, 187)
            flags = build['flags'](mesa) + ['-UIN_DRI_DRIVER', '-I', str(ROOT / 'src/kernel/include'),
                                            '-I', str(ROOT / 'tests/host'), '-I', str(SDK)]
            objects = []
            sources = [ROOT / 'tests/host/sis315_mesa_test.c', SDK / 'sis315_render.c', SDK / 'sis315_emit.c',
                       ROOT / 'tests/host/sis315_model.c', *KERNEL_UNITS]
            for index, source in enumerate(sources):
                obj = out / f'unit-{index}.o'
                subprocess.run(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-c', str(source), '-o', str(obj)],
                               check=True)
                objects.append(str(obj))
            binary = out / 'mesa'
            subprocess.run(['clang', '-fsanitize=address,undefined', *objects, str(core), '-lm', '-lpthread',
                            '-o', str(binary)], check=True)
            result = subprocess.run([str(binary)], check=True, timeout=900, capture_output=True, text=True).stdout
            print(result[-4000:], flush=True)
            self.assertIn('sis315 mesa: all checks PASS', result)
            self.assertEqual(len(re.findall(r'hw batches +[1-9]', result)), 8)

    def test_kernel_units_freestanding(self):
        """Canonical i686/no-FPU kernel flags, disassembly audit and import closure."""
        kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        recipe = runpy.run_path(str(SIS / 'build.py'))
        with tempfile.TemporaryDirectory(prefix='sis315-kernel-', dir=parent()) as temp:
            symbols, imports = set(), set()
            for index, source in enumerate(KERNEL_UNITS):
                obj = Path(temp) / f'k{index}.o'
                subprocess.run(['clang', *kernel['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'),
                                '-c', str(source), '-o', str(obj)], check=True)
                assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
                self.assertEqual(kernel['audit_disassembly'](assembly, {}), [])
                for line in subprocess.check_output(['nm', str(obj)], text=True).splitlines():
                    parts = line.split()
                    if len(parts) == 3 and parts[1] in 'TDBR':
                        symbols.add(parts[2])
                    elif len(parts) == 2 and parts[0] == 'U':
                        imports.add(parts[1])
            self.assertLessEqual(imports - symbols, {'__stack_chk_guard', '__stack_chk_fail'})
            port = Path(temp) / 'sis_port.o'
            subprocess.run(['clang', *kernel['CFLAGS'], *recipe['flags'](kernel['KERNEL_FRAME_LIMIT']),
                            *recipe['includes'](), '-c',
                            str(ROOT / 'third_party/xf86-video-sis-0.12.0/ciuki/sis_port.c'), '-o', str(port)],
                           check=True)
            assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(port)], text=True)
            self.assertEqual(kernel['audit_disassembly'](assembly, {}), [])
            # The provider glue (session, DRM frontend) and the provider/DDX units it touches.
            for index, source in enumerate([SIS / 'sis315_3d_gl.c', SIS / 'register.c', SIS / 'ddx.c']):
                obj = Path(temp) / f'p{index}.o'
                subprocess.run(['clang', *kernel['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'),
                                '-I', str(ROOT / 'src/kernel/drivers/video/xddx/include/libc'),
                                '-c', str(source), '-o', str(obj)], check=True)
                assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
                self.assertEqual(kernel['audit_disassembly'](assembly, {}), [])
        text = (ROOT / 'scripts/build_kernel.py').read_text()
        for unit in [*KERNEL_UNITS, SIS / 'sis315_3d_gl.c']:
            self.assertEqual(text.count(f'sis/{unit.name}'), 2, unit.name)

    def test_specification_covers_verifier(self):
        """Every register the verifier accepts is named in the specification."""
        spec = (ROOT / 'docs/design/sis315-3d-commands.md').read_text()
        source = (SIS / 'sis315_3d_verify.c').read_text()
        named = {int(x, 16) for x in re.findall(r'0x([89][0-9A-Fa-f]{3})\b', spec)}
        ranges = [(0x95A0, 0x95DC), (0x95E0, 0x9630), (0x9408, 0x941C), (0x8D68, 0x8D74), (0x8D90, 0x8DAC)]
        for reg in {int(x, 16) for x in re.findall(r'case (0x[89][0-9a-f]{3}):', source)}:
            covered = reg in named or any(lo <= reg <= hi for lo, hi in ranges)
            self.assertTrue(covered, hex(reg))
        for literal in ('0x168F0000', '0x36800000', '0xB68A0000', '0x968A0005', '0x62100000'):
            self.assertIn(literal, spec)


if __name__ == '__main__':
    unittest.main()
