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

    def run_scenarios(self):
        for scenario in self.scenarios:
            with self.subTest(scenario=scenario):
                done = subprocess.run([str(self.binary), scenario], capture_output=True, text=True, timeout=300,
                                      env=ENV)
                self.assertEqual(done.returncode, 0, done.stderr[-3000:])
                self.assertIn(f'{self.name} mesa lock {scenario}: PASS', done.stderr)


class Rage128(Family, unittest.TestCase):
    def test_scenarios(self):
        self.run_scenarios()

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
    def test_scenarios(self):
        self.run_scenarios()

    name = 'radeon'
    test = 'radeon_mesa_lock_test.c'
    units = ('radeon2d/mesa_owner.c', 'drm/drm.c')
    scenarios = ('concurrent', 'refused', 'fault', 'open', 'power', 'parked', 'parked_power', 'flip')
    std = 'gnu11'


class Mach64(Family, unittest.TestCase):
    def test_scenarios(self):
        self.run_scenarios()

    name = 'mach64'
    test = 'mach64_mesa_lock_test.c'
    units = ('mach64/mesa_owner.c', 'drm/drm.c')
    scenarios = ('concurrent', 'refused', 'fault', 'busmaster')


class Nouveau(Family, unittest.TestCase):
    def test_scenarios(self):
        self.run_scenarios()

    name = 'nv2d'
    test = 'nv2d_mesa_lock_test.c'
    # fx-nv30 round 6: the real render3d.c serves the owner stop's service close
    units = ('nv2d/mesa_owner.c', 'drm/drm.c', 'render3d.c', 'linuxdrm/agp_kernel.c')
    scenarios = ('concurrent', 'refused', 'probe', 'handoff', 'handoff_refused', 'handoff_lost',
                 'bridge_identity', 'probe_teardown', 'probe_dma', 'open_cleanup', 'close_heap', 'close_unpin',
                 'admission', 'admission_fail', 'admission_missing', 'marker_store', 'marker_previous',
                 'marker_deferred', 'marker_deferred_fail', 'marker_end', 'marker_cancel', 'agp', 'agp_map_refused', 'agp_retained',
                 'rom', 'rom_lost', 'native', 'native_load', 'native_nomode', 'native_restore', 'native_publish', 'native_reclaim',
                 'native_gl', 'native_gl_stop', 'native_gl_refused', 'native_irq', 'native_render')
    # fx-nv30 round 6 (the DOS hand-off, design f7-family-nvidia-nv30.md
    # 18.1): one safeguard of mesa_platform.c taken out of a scratch copy;
    # the named scenario must fail.
    mutants = (
        ('published mode replacement crosses the private scanout API',
         'int e=nv2d_mesa_native_reclaim();',
         'int e=nv2d_mesa_native_reclaim(); if (!e) e=nv_mesa_kms_cpu(native.nv,1,&native.scanout);',
         'native_publish'),
        ('probe discards teardown loss after request refusal',
         'if (d) e = d; /* teardown loss outranks an earlier request refusal */', 'if (!e) e = d;', 'probe_teardown'),
        ('failed PCI update discards possible DMA ownership',
         'else { platform.master = true; platform.lost = true; }',
         'else platform.master = false;', 'probe_dma'),
        ('probe discards owner cleanup loss after request refusal',
         'if (r) e = r;', 'if (!e) e = r;', 'probe_dma'),
        ('end ignores a failed heap release or unpin',
         'if (platform.lost) { e = -EIO; clean = false; }', '', 'close_heap'),
        ('close in the stop re-enters the presenter',
         '    if (platform.stopping) return 0;\n    return fbdev_render3d_enter', '    return fbdev_render3d_enter',
         'handoff_refused'),
        ('end takes the 2D owner back inside the stop',
         'if (clean && !platform.stopping) e = nv2d_mesa_restart();', 'if (clean) e = nv2d_mesa_restart();',
         'handoff_refused'),
        ('lent without the owner stop (the round-5 refusal)',
         'e = nv2d_mesa_lend(owner_stop, NULL);', 'e = nv2d_mesa_lend(refuse_stop, NULL);', 'handoff'),
        ('a lost port is closed like a live one', '    if (platform.lost) {\n        if (s) {',
         '    if (0) {\n        if (s) {', 'handoff_lost'),
        ('the heap claim kept after a clean unload', '    if (clean) release_heap();', '', 'probe'),
        ('the qualification survives the stop', '    platform.qualified = false;        /*',
         '    /*', 'handoff_refused'),
        # fx-gpunv render minor: a render file only on the published native device.
        ('a render file opens on an unpublished native device',
         'static int native_render_device(void *ctx, struct nv_mesa **out)\n{\n    (void)ctx;\n'
         '    if (!platform.native || !native.published ||',
         'static int native_render_device(void *ctx, struct nv_mesa **out)\n{\n    (void)ctx;\n'
         '    if (!platform.native ||', 'native_render'),
    )

    def test_mutants(self):
        source = VIDEO / 'nv2d/mesa_platform.c'
        text = source.read_text()
        for n, (what, old, new, scenario) in enumerate(self.mutants):
            with self.subTest(mutant=what):
                self.assertEqual(text.count(old), 1, what)
                changed = text.replace(old, new)
                if 'refuse_stop' in new:
                    changed = changed.replace('static int owner_stop(void *ctx)',
                                              'static int refuse_stop(void *ctx) { (void)ctx; return -EBUSY; }\n'
                                              'static int owner_stop(void *ctx)')
                folder = Path(self.temp.name) / f'mutant{n}'
                folder.mkdir(exist_ok=True)
                (folder / 'mesa_platform.c').write_text(changed)
                binary = folder / 'test'
                subprocess.run(['nice', '-n', '19', *COMMON, '-Wno-unused-function',
                                f'-DNV2D_MESA_PLATFORM_SOURCE="{folder / "mesa_platform.c"}"',
                                '-I', str(VIDEO / 'nv2d'), str(ROOT / 'tests/host' / self.test),
                                *[str(VIDEO / u) for u in self.units], '-o', str(binary)], check=True)
                done = subprocess.run([str(binary), scenario], capture_output=True, text=True, timeout=300, env=ENV)
                self.assertNotEqual(done.returncode, 0, f'mutant "{what}" survived {scenario}')
                self.assertNotIn(f'{self.name} mesa lock {scenario}: PASS', done.stderr)


if __name__ == '__main__':
    unittest.main()
