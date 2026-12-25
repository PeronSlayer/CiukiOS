"""fx-gpuhist round 18 (decision 1): the GL modules of the display driver model are staged in the image
(scripts/win32/glmodules.py).

1. coverage: every module family opengl32 knows (sdk/win32/opengl32/module.c gl_module_dll), every Gallium
   family of sdk/gallium/ciuki_gallium.h and the kernel's Riva 128 DRM driver id either has its module
   staged or is a recorded software fallback (FALLBACK; round 20 adds the ViRGE's id 20); no staged name is unknown to the loader, and the
   Gallium recipe's MODULE_FAMILIES are exactly the staged Gallium families (fx-gpumerge round 4, lead decision 2:
   ciukigl-r300.dll included; no fallback is left); the kernel drivers that name families 11 (radeon_kms), 17
   (sis315_3d_gl, fx-gpumerge round 5) and 19 (i740_3d_drm) select the staged DLLs;
2. wiring: `make apps` builds it, build_image.py stages it from the manifest and installs the notices, the
   System File Checker baseline covers /windows/system/, the release inventories classify the sources it
   compiles (mesa-21.3.9, utah-glx-historical, xorg-client-headers) as shipped, the Setup CD component
   lists the six paths and the source tree includes the vendored trees, the credits list Mesa 21.3.9;
3. recipe (builds once into build/host/glmodules-test, cached on the inputs): each DLL imports only
   msvcrt.dll and kernel32.dll with every imported name in Wine 10.0's msvcrt export list or the reviewed
   kernel32 list / CiukiOS's kernel32 sources, the Gallium modules export exactly the cm_* boundary with the
   optional cm_flipped (fx-intelops round 5) and the Riva 128 module the boundary plus cm_flipped, stage() names the six image paths and refuses
   a changed DLL.
No guest, no image, no hardware.
"""
from pathlib import Path
import importlib.util
import json
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


glm = load('ciuki_glmodules_image', ROOT / 'scripts/win32/glmodules.py')
# The modules that are not Gallium profile builds (Utah-GLX Riva 128, the Mesa 6.5.3 clients).
HISTORICAL = ('riva128', 's3v', 'trident', 'i740', 'sis315')
GALLIUM = load('ciuki_glmodules_profiles', ROOT / 'sdk/gallium/profiles.py')
MODULE_C = (ROOT / 'sdk/win32/opengl32/module.c').read_text()
MODULE_H = (ROOT / 'sdk/win32/opengl32/module.h').read_text()


def opengl32_families():
    """{family number: DLL name} of gl_module_dll's switch, the numbers from module.h and ciuki_gallium.h."""
    numbers = {name: int(value.rstrip('uU'), 0)
               for name, value in re.findall(r'#define (GL_MODULE_FAMILY_\w+) +(0x[0-9a-fA-F]+u?|\d+u?)', MODULE_H)}
    body = MODULE_C[MODULE_C.index('const char *gl_module_dll('):]
    body = body[:body.index('\n}\n')]
    return {numbers[n]: dll for n, dll in re.findall(r'case (GL_MODULE_FAMILY_\w+): return "([^"]+)";', body)}


class Coverage(unittest.TestCase):
    def test_every_family_has_a_module_or_a_recorded_fallback(self):
        families = opengl32_families()
        self.assertEqual(sorted(families), [11, 12, 13, 14, 16, 17, 19, 20, 21, 24, 0x8001])   # 24: fx-chromeh6 part 4
        staged = {number: source for _, (_f, number, source) in glm.MODULES.items()}
        for number, dll in families.items():
            with self.subTest(family=number, dll=dll):
                if number in glm.FALLBACK:
                    self.assertNotIn(number, staged)
                    self.assertTrue(glm.FALLBACK[number].strip())
                else:
                    self.assertEqual(staged.get(number), dll)
        # Nothing staged is unknown to the loader, and no fallback names a family that also has a module.
        self.assertEqual(set(staged) | set(glm.FALLBACK), set(families))
        self.assertFalse(set(staged) & set(glm.FALLBACK))

    def test_gallium_and_kernel_family_numbers(self):
        header = (ROOT / 'sdk/gallium/ciuki_gallium.h').read_text()
        gallium = {name: int(value.rstrip('uU'), 0) for name, value in re.findall(
            r'#define (CG_FAMILY_\w+) +(0x[0-9a-fA-F]+u?|\d+u?)', header)}
        families = opengl32_families()
        for name, number in gallium.items():
            self.assertIn(number, families, name)
            self.assertTrue(number in glm.FALLBACK or number in {n for _f, n, _s in glm.MODULES.values()}, name)
        kernel = (ROOT / 'src/kernel/drivers/video/riva128/nv3_3d_drm.h').read_text()
        riva = int(re.search(r'#define RIVA128_DRM_DRIVER_ID (\d+)u', kernel).group(1))
        self.assertEqual(riva, 16)
        self.assertEqual(families[riva], 'ciukigl-riva128.dll')
        self.assertIn(riva, {n for _f, n, _s in glm.MODULES.values()})
        # fx-gpuhist round 20: the ViRGE's private DRM driver id is the family opengl32 selects its module by
        s3v_kernel = (ROOT / 'src/kernel/drivers/video/s3virge/s3v_3d_drm.h').read_text()
        s3v = int(re.search(r'#define S3V_DRM_DRIVER_ID (\d+)u', s3v_kernel).group(1))
        self.assertEqual(s3v, 20)
        self.assertEqual(families[s3v], 'ciukigl-s3v.dll')
        self.assertIn(s3v, {n for _f, n, _s in glm.MODULES.values()})
        # fx-tridentxp round 3: the Trident family's private DRM driver id (21) is the family of its module
        tri_kernel = (ROOT / 'src/kernel/drivers/video/trident/trident_3d_drm.h').read_text()
        tri = int(re.search(r'#define TRIDENT_DRM_DRIVER_ID (\d+)u', tri_kernel).group(1))
        self.assertEqual(tri, 21)
        self.assertEqual(families[tri], 'ciukigl-trident.dll')
        self.assertIn(tri, {n for _f, n, _s in glm.MODULES.values()})
        # The recipe's Gallium families are the staged Gallium modules (one module per family, decision D1).
        staged_gallium = {family for _n, (family, _num, _s) in glm.MODULES.items()
                          if family not in HISTORICAL}
        # fx-gpumerge round 4 (lead decision 2): the r300 module is staged like every other family's; no
        # family is left on a recorded fallback.
        self.assertEqual(glm.FALLBACK, {})
        self.assertEqual(staged_gallium, set(GALLIUM.MODULE_FAMILIES))
        for name, (family, number, source) in glm.MODULES.items():
            self.assertEqual(name.lower(), source)
            self.assertEqual(source, 'ciukigl-' + family + '.dll')
        self.assertIn('r300', GALLIUM.MODULE_FAMILIES)

    def test_kernel_families_select_the_staged_modules(self):
        """fx-gpumerge round 4 (lead decision 2): the family number the kernel's DRM QUERY/OPEN reply names
        (ciuki_drm_info.driver) for an R300-R500 board (radeon_kms's linuxdrm module, the Radeon KMS owner) and for
        the Intel740 (i740_3d_drm.c) is the opengl32 family whose module the image stages. fx-gpumerge round 5: so is
        the SiS 315/330's (sis315_3d_gl.h SIS315_DRM_DRIVER_ID, the DRM frontend's ciuki_drm_info.driver)."""
        families = opengl32_families()
        staged = {number: name for name, (_f, number, _s) in glm.MODULES.items()}
        radeon = (ROOT / 'src/kernel/drivers/video/radeon_kms/device.c').read_text()
        # fx-radeonops: R100/R200 boards name the classic family, R300-R500 the Gallium r300 family.
        self.assertIn('.name = "radeon", .family = family < CHIP_R300 ? RADEON_KMS_CLASSIC_FAMILY : RADEON_KMS_R300_FAMILY',
                      radeon)
        kms = (ROOT / 'src/kernel/drivers/video/radeon_kms/ciuki_radeon_kms.h').read_text()
        r300 = int(re.search(r'#define RADEON_KMS_R300_FAMILY (\d+)u', kms).group(1))
        owner = (ROOT / 'src/kernel/drivers/video/radeon2d/kms_owner.h').read_text()
        self.assertEqual(int(re.search(r'#define RADEON_KMS_GALLIUM_FAMILY (\d+)u', owner).group(1)), r300)
        self.assertEqual(r300, 11)
        self.assertEqual(families[r300], 'ciukigl-r300.dll')
        self.assertEqual(staged[r300], 'CIUKIGL-R300.DLL')
        i740 = (ROOT / 'src/kernel/drivers/video/i740/i740_3d_drm.h').read_text()
        i740 = int(re.search(r'#define I740_DRM_DRIVER_ID (\d+)u', i740).group(1))
        self.assertEqual(i740, 19)
        self.assertEqual(families[i740], 'ciukigl-i740.dll')
        self.assertEqual(staged[i740], 'CIUKIGL-I740.DLL')
        sis = (ROOT / 'src/kernel/drivers/video/sis/sis315_3d_gl.h').read_text()
        sis = int(re.search(r'#define SIS315_DRM_DRIVER_ID (\d+)u', sis).group(1))
        self.assertEqual(sis, 17)
        self.assertEqual(families[sis], 'ciukigl-sis315.dll')
        self.assertEqual(staged[sis], 'CIUKIGL-SIS315.DLL')
        # one staging recipe for every family's module (driver rule 3): the i740's and the SiS 315's own recipes are gone
        image = (ROOT / 'scripts/build_image.py').read_text()
        apps = (ROOT / 'apps/build_apps.py').read_text()
        for lane in ('i740', 'sis315'):
            self.assertFalse((ROOT / 'scripts/win32' / (lane + '.py')).exists(), lane)
            self.assertNotIn(lane + '_recipe', image)
            self.assertNotIn('win32_' + lane, apps)


class Wiring(unittest.TestCase):
    def test_build_and_image(self):
        apps = (ROOT / 'apps/build_apps.py').read_text()
        self.assertLess(apps.index('load("win32_voodoo"'),
                        apps.index('load("win32_glmodules", ROOT / "scripts/win32/glmodules.py").build()'))
        self.assertLess(apps.index('scripts/win32/builtins.py'), apps.index('win32_glmodules'))
        image = (ROOT / 'scripts/build_image.py').read_text()
        payloads = image[image.index('def win32_payloads('):]
        self.assertIn('sources.update(glmodules_recipe().stage(folder / "glmodules"))',
                      payloads[:payloads.index('\ndef ', 10)])
        self.assertIn('sources.update(glmodules_recipe().notice_sources())', image)
        self.assertEqual(glm.OUT, ROOT / 'build/apps/win32/glmodules')
        self.assertEqual(glm.SYSTEM, '/WINDOWS/SYSTEM/')
        self.assertIn('"/windows/system/"', image)          # the System File Checker baseline

    def test_system_file_checker_baseline(self):
        image = load('ciuki_glmodules_build_image', ROOT / 'scripts/build_image.py')
        import tempfile
        with tempfile.TemporaryDirectory(prefix='glmod-sfc-', dir=ROOT / 'build/host') as temp:
            sources = {glm.SYSTEM + name: Path(temp) / name for name in glm.MODULES}
            for path in sources.values():
                path.write_bytes(b'x' * 16)
            self.assertEqual(image.stage_sfc(Path(temp) / 'sfc', sources), len(glm.MODULES))

    def test_notices_and_inventories(self):
        notices = glm.notice_sources()
        for path, source in notices.items():
            self.assertTrue(path.startswith('/system/licenses/') and source.is_file(), path)
        sources = json.loads((ROOT / 'config/release-sources.json').read_text())['vendored']
        installed = {str(p.relative_to(ROOT)) for p in notices.values()}
        for name in ('mesa-21.3.9', 'utah-glx-historical', 'xorg-client-headers', 'mesa-6.5.3-historical'):
            row = sources[name]
            self.assertEqual((row['shipped'], row['source']), ('binary', 'CIUKIOS.TXZ'), name)
            self.assertLessEqual(set(row['notices']), installed, name)
            self.assertTrue(any('ciukigl-' in x for x in row['in']), name)
        # round 22: the ViRGE module links no Expat code, so the inventory, the staged notices and the module's inputs
        # name Expat only as NetSurf's library
        external = json.loads((ROOT / 'config/release-sources.json').read_text())['external']
        self.assertFalse(any('ciukigl' in x for x in external['expat-2.9.0']['in']))
        self.assertEqual(external['expat-2.9.0']['in'], ['/Programs/netsurf'])
        self.assertNotIn('/system/licenses/expat-2.9.0-NOTICE.txt', external['expat-2.9.0']['installed_notices'])
        self.assertFalse(any('expat' in k.lower() for k in notices))
        self.assertTrue(any('ciukigl-i915' in x for x in sources['libdrm-intel']['in']))
        self.assertTrue(any('ciukigl-nv30' in x for x in sources['libdrm-2.4.110']['in']))
        config = json.loads((ROOT / 'config/cd-components.json').read_text())
        include = config['source_tree']['include']
        for tree in ('third_party/mesa-21.3.9/', 'third_party/mesa-6.5.3-historical/', 'third_party/utah-glx-historical/',
                     'third_party/xorg-client-headers/', 'third_party/libdrm-2.4.110/', 'third_party/libdrm-intel/'):
            self.assertIn(tree, include)
        excluded = ' '.join(config['source_tree']['excluded'])
        for tree in ('mesa-21.3.9', 'utah-glx-historical', 'xorg-client-headers'):
            self.assertNotIn(tree, excluded)
        component = next(c for c in config['components'] if 'CIUKIGL-VOODOO*' in ' '.join(c['paths']))
        for name in glm.MODULES:
            self.assertIn(glm.SYSTEM + name, component['paths'])
        credits = (ROOT / 'docs/credits.md').read_text()
        about = (ROOT / 'apps/desktop/credits.inc').read_text()
        self.assertIn('| Mesa Gallium core and drivers | 21.3.9 | MIT; BSD, BSL, Apache '
                      '| `third_party/mesa-21.3.9/NOTICE.txt` | image |', credits)
        self.assertIn('CREDIT(0, "Mesa Gallium core and drivers", "21.3.9", "MIT; BSD, BSL, '
                      'Apache")', about)
        self.assertIn('| Utah-GLX Riva 128 GLX driver | cvs-20010702 | NVIDIA grant; MIT/XFree86 | '
                      '`third_party/utah-glx-historical/NOTICE.txt` | image |', credits)
        self.assertIn('| Historical Mesa S3V client | 6.5.3 | MIT / per-file grants | '
                      '`third_party/mesa-6.5.3-historical/NOTICE.txt` | image |', credits)


def win32_names(folder):
    text = ''
    for path in (ROOT / 'sdk/win32' / folder).rglob('*'):
        if path.suffix in ('.c', '.h', '.inc', '.def', '.S'):
            text += path.read_text(errors='replace')
    recipe = ROOT / 'scripts/win32' / (folder + '.py')
    if recipe.is_file():
        text += recipe.read_text()
    return set(re.findall(r'[A-Za-z_][A-Za-z0-9_]*', text))


class Recipe(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host/glmodules-test'
        folder.parent.mkdir(parents=True, exist_ok=True)
        cls.out = folder
        cls.log = []
        cls.data = glm.build(cls.out, log=cls.log.append)

    def test_1_dlls_imports_and_exports(self):
        self.assertEqual(set(self.data['dlls']), set(glm.MODULES))
        self.assertFalse((self.out / 'work').exists())                 # work tree removed
        crt = set(json.loads((ROOT / 'sdk/mesa/compat-pe/msvcrt-exports.json').read_text())['exports'])
        kernel32 = win32_names('kernel32') | win32_names('ntdll')
        reviewed = {n.split('@')[0] for n in GALLIUM.KERNEL32}
        device = set(re.findall(r'\b(cm_device_[a-z_]+)\(', (ROOT / 'sdk/mesa/device.h').read_text()))
        boundary = {'cm_create', 'cm_destroy', 'cm_make_current', 'cm_swap', 'cm_finish', 'cm_get_proc',
                    'cm_get_cost', 'cm_share', 'cm_error', 'cm_platform_initialize', 'cm_platform_shutdown',
                    'cm_swap_control', 'cm_set_swap_interval', 'cm_wait_swap'} | device
        listing = MODULE_C[MODULE_C.index('exports[] = {'):]
        loader = set(re.findall(r'"(cm_[a-z_]+)"', listing[:listing.index('};')]))
        self.assertEqual(len(loader), 26)
        for name, (family, number, source) in glm.MODULES.items():
            with self.subTest(dll=name):
                entry = self.data['dlls'][name]
                self.assertEqual((entry['source'], entry['family'], entry['opengl32_family']), (source, family, number))
                # Gallium modules: msvcrt + kernel32 (threads, TLS, VirtualAlloc); the Utah module is
                # single-threaded and imports msvcrt only.
                self.assertEqual(entry['imports'], ['msvcrt.dll'] if family in ('riva128', 's3v')
                                 else ['kernel32.dll', 'msvcrt.dll'])   # the i740/SiS 315 modules: the Gallium PE profile
                functions = glm.imported_functions(self.out / 'pe' / name)
                if family == 'trident':
                    # Mesa 6.5.3's trident UNLOCK_HARDWARE is DRM_UNLOCK, whose slow path is drmUnlock
                    # (trident_lock.h). Since fx-chromerec Part 7 (a3b2588ea) the shared sdk/mesa/dri_platform.c
                    # drmUnlock waits 1 ms and asks again on a transient refusal, as Linux's blocking
                    # DRM_IOCTL_LOCK waits; on PE that wait is pe_runtime.c usleep -> kernel32 Sleep
                    # (recland Part 2, 50ed606da). That is its only kernel32 name (no threads, no TLS).
                    self.assertEqual(functions['kernel32.dll'], ['Sleep'])
                self.assertEqual([n for n in functions['msvcrt.dll'] if n not in crt], [])
                self.assertEqual([n for n in functions.get('kernel32.dll', []) if n not in kernel32], [])
                if family not in HISTORICAL:         # the reviewed list of the Gallium PE profile
                    self.assertEqual([n for n in functions['kernel32.dll'] if n not in reviewed], [])
                    # fx-intelops round 5: the Gallium frontend's optional cm_flipped too
                    self.assertEqual(set(entry['exports']), boundary | {'cm_flipped'})
                elif family in ('i740', 'sis315'):
                    # fx-gpumerge round 4 (round 5: also the SiS 315/330 module, sis315_module.py PE_PLATFORM): the i740 module links the Gallium PE profile's platform units
                    # (sdk/mesa-historical/i740/build.py PE_PLATFORM) and the shared device, so its kernel32
                    # names are the reviewed list's and its exports the Gallium boundary plus cm_flipped
                    self.assertEqual([n for n in functions['kernel32.dll'] if n not in reviewed], [])
                    self.assertEqual(set(entry['exports']), boundary | {'cm_flipped'})
                else:
                    # opengl32's own list (module.c exports[]) plus the optional cm_flipped (the Utah and the
                    # Mesa 6.5.3 modules)
                    self.assertEqual(set(entry['exports']), loader | {'cm_flipped'})
                self.assertGreater(entry['size'], 100000)

    def test_2_cached(self):
        log = []
        glm.build(self.out, log=log.append)
        self.assertEqual(log, ['[glmodules] cached GL modules current'])

    def test_3_stage(self):
        staged = glm.stage(self.out)
        self.assertEqual(sorted(staged), sorted('/WINDOWS/SYSTEM/' + n for n in glm.MODULES))
        for path, source in staged.items():
            self.assertTrue(source.is_file(), path)
        victim = self.out / 'pe' / 'CIUKIGL-RIVA128.DLL'
        raw = victim.read_bytes()
        victim.write_bytes(raw + b'\0')
        try:
            with self.assertRaises(ValueError):
                glm.stage(self.out)
        finally:
            victim.write_bytes(raw)
        self.assertTrue(glm.manifest_ok(self.out))

    def test_4_every_selected_family_has_its_staged_module(self):
        families = opengl32_families()
        staged = {self.data['dlls'][n]['source']: self.data['dlls'][n]['opengl32_family'] for n in self.data['dlls']}
        for number, dll in families.items():
            if number in glm.FALLBACK:
                self.assertIn(str(number), self.data['fallback'])
            else:
                self.assertEqual(staged[dll], number)
                self.assertTrue((self.out / 'pe' / dll.upper()).is_file(), dll)


if __name__ == '__main__':
    unittest.main(verbosity=2)
