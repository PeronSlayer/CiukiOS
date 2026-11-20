"""fx-gap61 (tdfxddx): the production tdfx display driver on the X.Org DDX.

driver.c and ddx.c with the real upstream port objects and the chip model
(tdfx_ddx_model.h): identity, resource leases and their release, activation
and every refused or failed start falling back to the firmware path with the
firmware's picture untouched, 2D, cursor, DPMS, the command FIFO hand-over
to the 3D owner, stop, and the mode provider's application-mode transaction.
Each scenario runs in a fresh process (same-boot latches are not reset by
design). ASan and UBSan on CiukiOS code. No guest, no image.
"""
from pathlib import Path
import importlib.util
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
DDX = ROOT / 'third_party/xf86-video-tdfx-1.5.0'
RECIPE = runpy.run_path(str(VIDEO / 'tdfx/build.py'))
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
STRICT = ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter']
SCENARIOS = ('identity', 'activation16', 'activation32', 'previous_attempt', 'mode_provider', 'claim_top', 'map_regs',
             'refused_frame', 'overlay_bits', 'vram_mismatch', 'hang')


def run(argv, **kw):
    return subprocess.run([str(a) for a in argv], check=True, **kw)


def is_port(source):
    return not ({'upstream', 'gen', 'xorg-server-headers'} & set(Path(source).parts))


class TdfxDriver(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='tdfx-', dir=folder)
        cls.addClassCleanup(cls.temp.cleanup)
        out = Path(cls.temp.name)
        objects = []
        for source in RECIPE['sources']():
            obj = out / (Path(source).parent.name + '_' + Path(source).stem + '.o')
            flags = ['-std=gnu99', '-O1', '-g', *RECIPE['includes'](False), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H']
            flags += [*STRICT, *SANITIZE] if is_port(source) else ['-w', '-fsanitize=address', '-fno-omit-frame-pointer']
            run(['clang', *flags, '-c', source, '-o', obj])
            objects.append(obj)
        glue = [VIDEO / 'tdfx/driver.c', VIDEO / 'tdfx/ddx.c', VIDEO / 'registry.c', VIDEO / 'swdib.c',
                ROOT / 'tests/host/display_driver_stubs.c', ROOT / 'tests/host/tdfx3d_inert_stubs.c']
        cls.binary = out / 'test'
        run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', *STRICT, *SANITIZE, '-DTDFX_HOST',
             '-I', ROOT / 'src/kernel/include', '-I', DDX / 'ciuki', ROOT / 'tests/host/tdfx_test.c', *glue, *objects,
             '-o', cls.binary])

    def test_scenarios(self):
        for name in SCENARIOS:
            with self.subTest(name=name):
                done = subprocess.run([str(self.binary), name], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr[-3000:])
                self.assertIn(f'tdfx driver {name}: PASS', done.stderr)

    def test_target_objects(self):
        spec = importlib.util.spec_from_file_location('tdfx_flags', ROOT / 'scripts/build_kernel.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        out = Path(self.temp.name)
        objects = []
        for source in ('driver', 'ddx', 'tdfx3d_owner', 'mesa_platform'):
            obj = out / ('kernel_' + source + '.o')
            run(['clang', *module.CFLAGS, '-I', ROOT / 'src/kernel/include', '-c', VIDEO / 'tdfx' / (source + '.c'),
                 '-o', obj])
            objects.append(obj)
        # Partial target link also catches duplicate externally defined symbols.
        run(['ld.lld', '-m', 'elf_i386', '-r', *objects, '-o', out / 'tdfx.o'])
        builder = (ROOT / 'scripts/build_kernel.py').read_text()
        self.assertIn('"tdfx/driver.c"', builder)
        self.assertIn('"tdfx/ddx.c"', builder)
        self.assertIn('drivers/video/tdfx/build.py', builder)
        self.assertNotIn('"tdfx/engine.c"', builder)
        self.assertFalse((VIDEO / 'tdfx/engine.c').exists())


if __name__ == '__main__':
    unittest.main()
