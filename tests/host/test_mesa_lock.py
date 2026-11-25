"""mesalock: every Mesa DRM operation of the Rage 128, Radeon, Mach64 and
NV04-NV2x (nouveau) ports runs inside one fbdev presenter 3D section
(fbdev_render3d_enter/leave), as the Savage and tdfx owners do, so it never
overlaps a desktop 2D request, the cursor, stop/LeaveVT or the DOS mode
provider, and two submitters never interleave
(docs/validation/mesalock.md).

Each family's *_mesa_lock_test.c runs the real mesa_platform.c, mesa_owner.c
and the shared DRM dispatcher with one presenter-serialised 2D producer and
two Mesa submitters on separate threads against a shared host register file;
a refused section touches nothing and costs no quarantine; a fault inside a
section quarantines and releases the presenter. ASan and UBSan. No guest, no
image. Run one family with e.g. `python3 -m unittest test_mesa_lock.Rage128`.
"""
from pathlib import Path
import importlib.util
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
COMMON = ['clang', '-std=c17', '-D_GNU_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
          '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer', '-pthread',
          '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include')]
# Leak checking is the families' own suites' business; these binaries keep
# quarantined clients on purpose in the fault scenarios.
ENV = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')


def mesa_includes():
    spec = importlib.util.spec_from_file_location('mesa_build', ROOT / 'sdk/mesa/build.py')
    mesa = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mesa)
    return [a for p in [str(ROOT / 'tests/host'), *mesa.includes()] for a in ('-I', p)]


class Family:
    name = ''
    test = ''
    units = ()
    scenarios = ()
    std = 'c17'
    extra = ()

    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix=cls.name + '-mesa-lock-', dir=folder)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.binary = Path(cls.temp.name) / 'test'
        command = [c if c != '-std=c17' else '-std=' + cls.std for c in COMMON]
        subprocess.run(['nice', '-n', '19', *command, *cls.extra, str(ROOT / 'tests/host' / cls.test),
                        *[str(VIDEO / u) for u in cls.units], '-o', str(cls.binary)], check=True)

    def test_scenarios(self):
        for scenario in self.scenarios:
            with self.subTest(scenario=scenario):
                done = subprocess.run([str(self.binary), scenario], capture_output=True, text=True, timeout=300,
                                      env=ENV)
                self.assertEqual(done.returncode, 0, done.stderr[-3000:])
                self.assertIn(f'{self.name} mesa lock {scenario}: PASS', done.stderr)


class Rage128(Family, unittest.TestCase):
    name = 'r128'
    test = 'r128_mesa_lock_test.c'
    units = ('rage128/mesa_drm.c', 'rage128/mesa_owner.c', 'drm/drm.c', 'rage128/mesa_cce.c', 'drm/dri1_irq.c')
    scenarios = ('concurrent', 'refused', 'fault', 'deferred')
    extra = ('-D__user=',)

    @classmethod
    def setUpClass(cls):
        cls.extra = ('-D__user=', *mesa_includes())
        super().setUpClass()


class Radeon(Family, unittest.TestCase):
    name = 'radeon'
    test = 'radeon_mesa_lock_test.c'
    units = ('radeon2d/mesa_owner.c', 'drm/drm.c')
    scenarios = ('concurrent', 'refused', 'fault', 'open', 'power', 'parked', 'parked_power', 'flip')
    std = 'gnu11'


class Mach64(Family, unittest.TestCase):
    name = 'mach64'
    test = 'mach64_mesa_lock_test.c'
    units = ('mach64/mesa_owner.c', 'drm/drm.c')
    scenarios = ('concurrent', 'refused', 'fault', 'busmaster')


class Nouveau(Family, unittest.TestCase):
    name = 'nv2d'
    test = 'nv2d_mesa_lock_test.c'
    units = ('nv2d/mesa_owner.c', 'drm/drm.c')
    scenarios = ('concurrent', 'refused', 'probe')


if __name__ == '__main__':
    unittest.main()
