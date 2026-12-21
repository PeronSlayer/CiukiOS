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
             'refused_frame', 'overlay_bits', 'vram_mismatch', 'hang', 'reset', 'reset_loan', 'reset_dead', 'mesa_reset',
             # fx-tdfxall: Voodoo4 0007, Voodoo5 boards with two and four dies, topology refusals
             'voodoo4_0007', 'voodoo5_2', 'voodoo5_2_plain', 'voodoo5_4', 'topology',
             # fx-tdfxfin Part 11: inherited SLI/AA adopted through the original disable branch
             'inherited_1', 'inherited_2', 'inherited_4', 'inherited_write', 'inherited_ddx',
             # fx-tdfxfin Part 13: review r1 findings 2 and 9
             'inherited_release', 'inherited_primitive', 'board_slave_ring',
             'board_claim', 'board_map', 'board_write1', 'board_write4', 'board_write7', 'board_rollback', 'board_busy',
             'board_fifo1', 'board_depth1', 'board_lend_busy', 'board_reclaim_busy',
             'board_stop_write1', 'board_stop_write4', 'board_stop_write9', 'board_stop_write12',
             # fx-kmod K2: TDFX.CKM nomination, bind, exit, reload
             'module', 'resident')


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
        glue = [VIDEO / 'tdfx/driver.c', VIDEO / 'tdfx/ddx.c', VIDEO / 'tdfx/mesa_platform.c',
                VIDEO / 'tdfx/mesa_transport.c', VIDEO / 'registry.c', VIDEO / 'swdib.c',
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

    def test_upstream_single_chip_facts(self):
        """fx-tdfxall: the vendored upstream sources this lane relies on.
        Both DRI-side upstreams drive one VSA-100 die; SLI/AA lives only in
        Glide's non-DRI hwc; the 0007 identity hunks are present."""
        glide = ROOT / 'third_party/glide3x/glide3x/h5'
        src = DDX / 'upstream/src'
        linhwc = (glide / 'minihwc/linhwc.c').read_text(errors='replace')
        self.assertIn('hInfo.boardInfo[0].h3nwaySli=1;', linhwc)
        self.assertIn('Determine the number of chips on the board XXX */\n  bInfo->pciInfo.numChips=1;', linhwc)
        makefile = (glide / 'glide3/src/Makefile.linux').read_text(errors='replace')
        dri = makefile[makefile.index('ifeq ($(DRI),1)\nGLIDE_OBJECTS'):]
        self.assertLess(dri.index('linhwc.o'), dri.index('else'))
        self.assertGreater(dri.index('lin_mode.o'), dri.index('else'))
        gsst = (glide / 'glide3/src/gsst.c').read_text(errors='replace')
        self.assertIn('gc->chipCount = gc->bInfo->pciInfo.numChips ;', gsst)
        driver = (src / 'tdfx_driver.c').read_text(errors='replace')
        self.assertIn('/* Disable the secondary chips for now */\n  pTDFX->numChips=1;', driver)
        self.assertRegex(driver, r'#if 0\n  if \(pTDFX->numChips>1\) \{\n    if \(xf86ReturnOptValBool\(pTDFX->Options, OPTION_NO_SLI')
        self.assertIn('the FullScreen DRI code is dead', (src / 'tdfx_dri.c').read_text(errors='replace'))
        gpci = (glide / 'glide3/src/gpci.c').read_text(errors='replace')
        self.assertIn('hwcInit(0x121a, 0x9)) == NULL)\n    if ((hInfo = hwcInit(0x121a, 0x7)) == NULL)', gpci)
        self.assertIn('MODIFIED by CiukiOS on 2026-11-25', gpci)
        # fx-tdfxold: 0x4 (SST_DEVICE_ID_H4, two-TMU Voodoo3 silicon in the
        # same function's board switch) is probed after 0x5, before Banshee.
        self.assertIn('hwcInit(0x121a, 0x5)) == NULL) /* Voodoo3 */\n    if ((hInfo = hwcInit(0x121a, 0x4)) == NULL)\n'
                      '    if ((hInfo = hwcInit(0x121a, 0x3)) == NULL)', gpci)
        self.assertIn('MODIFIED by CiukiOS on 2026-11-25 (fx-tdfxold', gpci)
        self.assertRegex(gpci, r'case SST_DEVICE_ID_H4: /\* Avenger low speed \*/\n\s+case SST_DEVICE_ID_H4_OEM:.*\n'
                               r'(?:.*\n){4}\s+GC\.num_tmu = 2;')
        mesa = ROOT / 'third_party/mesa-7.11.2/src/mesa/drivers/dri/tdfx'
        self.assertIn('#define PCI_CHIP_VOODOO4\t0x0007', (mesa / 'tdfx_context.h').read_text())
        self.assertIn('   case PCI_CHIP_VOODOO4:\n   case PCI_CHIP_VOODOO5:', (mesa / 'tdfx_context.c').read_text())
        self.assertIn('#ifndef PCI_CHIP_VELOCITY\n#define PCI_CHIP_VELOCITY\t0x0004\n#endif', (mesa / 'tdfx_context.h').read_text())
        self.assertIn('   case PCI_CHIP_BANSHEE:\n   case PCI_CHIP_VELOCITY:\n   case PCI_CHIP_VOODOO3:\n      libName = "libglide3-v3.so";',
                      (mesa / 'tdfx_context.c').read_text())
        # Mesa's single-TMU test stays Banshee-only: 0004 keeps two units,
        # as Glide's SST_DEVICE_ID_H4 does.
        self.assertIn('ctx->Const.MaxTextureUnits = TDFX_IS_BANSHEE( fxMesa ) ? 1 : 2;', (mesa / 'tdfx_context.c').read_text())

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
