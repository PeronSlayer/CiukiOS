#!/usr/bin/env python3
"""fx-gpuhist round 22 (lead decision 1): the ViRGE frontend over the REAL retained DRI1 owner and a register-level,
DMA-executing ViRGE chip model (tests/host/s3v_chip_model.h). See the header of tests/host/s3v_retained_test.c.

The native half is built exactly as tests/host/test_gpuhist.py test_native_dri_device_binding builds it: the whole X.Org DRI
module, the retained owner, the pool, the server, the family DMA core and the ORIGINAL s3v_dma.c, the original ViRGE DDX.
The kernel half is the frontend, the session glue, the transport and the ViRGE 3D owner, with the fixture in the test."""
from pathlib import Path
import os
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
RECIPE = runpy.run_path(str(ROOT / 'sdk/mesa-historical/build.py'))
VIDEO = ROOT / 'src/kernel/drivers/video'
HIST = VIDEO / 'historical'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']


class Retained(unittest.TestCase):
    def test_frontend_over_the_retained_owner_and_the_chip(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        xddx = runpy.run_path(str(VIDEO / 'xddx/build.py'))
        generator = runpy.run_path(str(HIST / 'dri_server.py'))
        keep = os.environ.get('S3V_RETAINED_KEEP')      # a debugging aid: build into this directory and leave the binary
        import contextlib
        scope = contextlib.nullcontext(keep) if keep else tempfile.TemporaryDirectory(prefix='s3v-retained-', dir=parent)
        with scope as temp:
            out = Path(temp)
            out.mkdir(exist_ok=True)
            view = generator['generate'](out, native_backend=True)
            trident_ddx = generator['generate_trident'](view)
            s3v_ddx = generator['generate_s3v'](view)
            dma_recipe = runpy.run_path(str(HIST / 'build.py'))
            flags = ['-std=gnu99', '-O1', '-g', *SAN, '-I', str(view), '-I', str(HIST),
                     '-I', str(ROOT / 'src/kernel/include'), *xddx['includes']([], False)]
            sources = [view / name for name in ('dri.c', 'xf86dri.c', 'drimodule.c')]
            sources += [HIST / 'dri_frontend.c', HIST / 'dri_transport.c', HIST / 'dri_owner.c', HIST / 'dma_pool.c',
                        HIST / 'trident_submit.c', HIST / 'trident_verify.c', HIST / 'trident_xp_verify.c', HIST / 'trident_xp_dma.c',
                        HIST / 'dri_backend.c',  # fx-tridentxp round 3: trident_submit.c dispatches the XP engine
                        VIDEO / 'drm/dri1_server.c', VIDEO / 'drm/dri1_dma.c', VIDEO / 'drm/dri1_irq.c',
                        trident_ddx, HIST / 'trident_ddx.c', s3v_ddx, HIST / 's3v_ddx.c']
            objects, symbols = [], set()
            for index, source in enumerate([*sources, *xddx['SHARED']]):
                obj = out / f'native-{index}.o'
                compile_flags = flags if index < len(sources) else flags[:6] + xddx['includes']([], False)
                subprocess.run(['clang', *compile_flags, '-Wno-everything', '-c', str(source), '-o', str(obj)], check=True)
                exports = {n for n in RECIPE['strong_symbols'](obj) if not n.startswith('__odr_asan_gen_')}
                self.assertFalse(symbols & exports, ('native duplicate', symbols & exports))
                symbols |= exports
                objects.append(obj)
            dma_out = out / 'dma-native'
            dma_out.mkdir()
            _, dma_module = dma_recipe['build'](dma_out, flags)
            objects.append(dma_module)
            kernel_flags = ['-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-function', '-Wno-unused-parameter', *SAN, '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(ROOT), '-I', str(HIST)]
            kernel = []
            for name, source in (('test', ROOT / 'tests/host/s3v_retained_test.c'), ('drm', VIDEO / 'drm/drm.c'),
                                 ('r3d', VIDEO / 'render3d.c'), ('r3ds', VIDEO / 'render3d_scalar.c'),
                                 ('layout', HIST / 's3v_layout.c'), ('verify', HIST / 's3v_verify.c'),
                                 ('owner3d', HIST / 's3v_3d_owner.c'), ('alias', HIST / 'dri_alias.c'),
                                 ('stubs', ROOT / 'tests/host/display_driver_stubs.c')):
                obj = out / f'kernel-{name}.o'
                subprocess.run(['clang', *kernel_flags, '-c', str(source), '-o', str(obj)], check=True)
                kernel.append(obj)
            screen = out / 'screen.o'
            subprocess.run(['clang', *flags, '-Wall', '-Wextra', '-Werror', '-c', str(ROOT / 'tests/host/s3v_retained_screen.c'),
                            '-o', str(screen)], check=True)
            binary = out / 's3v-retained'
            subprocess.run(['clang', *flags, *map(str, kernel), str(screen), *map(str, objects), '-lm', '-o', str(binary)],
                           check=True)
            done = subprocess.run([str(binary)], env=dict(os.environ, ASAN_OPTIONS='detect_leaks=0'), text=True,
                                  capture_output=True, timeout=600)
            sys.stdout.write(done.stdout[-4000:])
            self.assertEqual(done.returncode, 0, done.stdout[-3000:] + done.stderr[-4000:])
            self.assertIn('s3v retained: PASS', done.stdout)


if __name__ == '__main__':
    unittest.main()
