"""Focused production accounting checks; sequential, default ASan leak policy."""
from pathlib import Path
import os
import runpy
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/q3perf3'


class Q3Perf3Tests(unittest.TestCase):
    def test_pe_bridge(self):
        OUT.mkdir(parents=True, exist_ok=True)
        sys.path.insert(0, str(ROOT))
        recipe = runpy.run_path(str(ROOT / 'scripts/win32/opengl32.py'))
        obj = OUT / 'mesa-bridge.obj'
        includes = ['src/kernel/include', 'sdk/win32/opengl32/freestanding',
                    'sdk/win32/include', 'sdk/libgl/vendor/include']
        subprocess.run(['clang', *recipe['FLAGS'], *['-I' + str(ROOT / p) for p in includes],
                        '-c', str(ROOT / 'sdk/win32/opengl32/mesa.c'), '-o', str(obj)], check=True)
        disassembly = subprocess.check_output(['llvm-objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
        recipe['audit_object'](disassembly)
        print('WGL Mesa bridge: canonical i686 COFF compilation and baseline instruction audit PASS')

    def test_driver_records(self):
        OUT.mkdir(parents=True, exist_ok=True)
        source = (ROOT / 'src/kernel/drivers/video/s3savage/savage3d_owner.c').read_text()
        begin = source.index('struct savage_mesa_client {')
        end = source.index('static int mesa_submit(', begin)
        emit = source.index('static void mesa_perf_emit(')
        emit_end = source.index('static int mesa_poll(', emit)
        wait = source.index('static int mesa_upload_wait(')
        wait_end = source.index('static int mesa_transfer(', wait)
        (OUT / 'mesa_perf_production.inc').write_text(source[begin:end] + source[emit:emit_end] + source[wait:wait_end])
        san = 'undefined' if os.environ.get('Q3PERF3_UBSAN') else 'address,undefined'
        binary = OUT / 'driver_records'
        # The extracted client region also carries static helpers the records test does not call (fx-q3submit's
        # mesa_defer_begin/mesa_defer_end since 2026-12-04).
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                        '-fsanitize=' + san, '-fno-sanitize-recover=undefined',
                        '-I', str(OUT), '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/mesa_perf_records_test.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

    def test_fat_seek(self):
        OUT.mkdir(parents=True, exist_ok=True)
        source = (ROOT / 'src/kernel/proc/fdtable.c').read_text()
        begin = source.index('int file_seek_locked(')
        end = source.index('\nextern int w32_file_sync', begin)
        (OUT / 'fat_seek_production.inc').write_text(source[begin:end])
        san = 'undefined' if os.environ.get('Q3PERF3_UBSAN') else 'address,undefined'
        binary = OUT / 'seek'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + san, '-fno-sanitize-recover=undefined',
                        '-I', str(OUT), '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/fat_seek_perf_test.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

    def test_completion_and_arena(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'completion'
        san = 'undefined' if os.environ.get('Q3PERF3_UBSAN') else 'address,undefined'
        units = ['tests/host/render3d_completion_test.c', 'src/kernel/drivers/video/drm/drm.c',
                 'src/kernel/drivers/video/render3d.c', 'src/kernel/drivers/video/render3d_scalar.c',
                 'src/kernel/drivers/video/render3d_transport.c']
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + san, '-fno-sanitize-recover=undefined',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I', str(ROOT / 'src/kernel/include'),
                        *[str(ROOT / p) for p in units], '-lm', '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
        reference = os.environ.get('Q3PERF3_COMPARE_BASELINE')
        if not reference:
            return
        # Same scheduler/device fixture, original core at the directive base.
        # This compares host source snapshots, never an OS build variant.
        original = OUT / 'baseline_transport.c'
        original.write_bytes(subprocess.check_output(
            ['git', 'show', reference + ':src/kernel/core/render3d_transport.c'], cwd=ROOT))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + san, '-fno-sanitize-recover=undefined',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'src/kernel/core'),
                        '-DQ3PERF3_BASELINE', '-DCIUKI_RENDER3D_CORE_SOURCE="' + str(original) + '"',
                        *[str(ROOT / p) for p in units], '-lm', '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

    def test_accounting(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'lease_perf'
        san = 'undefined' if os.environ.get('Q3PERF3_UBSAN') else 'address,undefined'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + san, '-fno-sanitize-recover=undefined',
                        '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/lease_perf_test.c'),
                        str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

    def test_target_objects(self):
        OUT.mkdir(parents=True, exist_ok=True)
        flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
        for unit in ('core/cpustat.c', 'proc/win32/syscall.c', 'proc/win32/files.c',
                     'proc/syscalls_proc.c', 'proc/fdtable.c', 'proc/syscalls_file.c'):
            subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(ROOT / 'src/kernel/fs'), '-c',
                            str(ROOT / 'src/kernel' / unit), '-o',
                            str(OUT / (unit.replace('/', '_') + '.o'))], check=True)


if __name__ == '__main__':
    unittest.main()
