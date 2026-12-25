"""fx-voodoo12 round 4: the 3dfx Voodoo Graphics / Voodoo2 payload of the
image (scripts/win32/voodoo.py).

1. recipe: the two GL modules and the six Glide DLLs build from the
   repository (sdk/voodoo/mesa/build.py PE profile, sdk/voodoo/glide/dll.py)
   into a scratch folder; each imports only its allowed DLLs and every
   imported name exists in CiukiOS's Win32 layer (sdk/win32 sources, the
   Gallium modules' reviewed kernel32 list, Wine 10.0's msvcrt exports); the
   same inputs give the same bytes (a second build in another folder) and a
   rebuild in the same folder is accepted from the cache; stage() names the
   eight image paths in C:\\WINDOWS\\SYSTEM and refuses a changed DLL;
   round 5 (point 3): build_image.stage_sfc puts all eight in the System
   File Checker baseline, so SFC reports a game's GLIDE2X.DLL as changed
   and offers Update verification information / Restore, as Windows 98
   does (Resource Kit ch. 27, Tables 27.3-27.4; sysrecovery_test.c drives
   that generic flow).
2. wiring: `make apps` builds it (apps/build_apps.py), build_image.py stages
   the DLLs from build/apps/win32/voodoo and installs the Mesa 6.2.1 notices;
   the names are the ones opengl32 and the front Glide DLLs load; the release
   inventories classify Mesa 6.2.1 (corresponding source in CIUKIOS.TXZ,
   notices installed) and the credits list it.
No guest, no image, no hardware.
"""
from pathlib import Path
import importlib.util
import json
import re
import shutil
import sys
import tempfile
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


voodoo = load('ciuki_voodoo_image', ROOT / 'scripts/win32/voodoo.py')


def win32_names(folder):
    """Every identifier of a sdk/win32 DLL's sources (exports are defined or
    forwarded there: W32API functions, .def files, recipe forwarder tables)."""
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
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='voodoo-image-', dir=folder)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.out = Path(cls.temp.name) / 'a'
        cls.log = []
        cls.data = voodoo.build(cls.out, log=cls.log.append)

    def test_1_dlls_and_imports(self):
        self.assertEqual(set(self.data['dlls']), set(voodoo.DLLS))
        self.assertTrue(self.log and self.log[-1].startswith('[voodoo] built 8 DLLs'))
        self.assertFalse((self.out / 'work').exists())                # work tree removed
        crt = set(json.loads((ROOT / 'sdk/mesa/compat-pe/msvcrt-exports.json').read_text())['exports'])
        kernel32 = win32_names('kernel32') | win32_names('ntdll')
        names = {dll: win32_names(dll[:-4]) for dll in ('user32.dll', 'gdi32.dll', 'advapi32.dll')}
        for name, (source, allowed) in voodoo.DLLS.items():
            with self.subTest(dll=name):
                entry = self.data['dlls'][name]
                self.assertEqual(entry['source'], source)
                self.assertLessEqual(set(entry['imports']), allowed)
                self.assertIn('kernel32.dll', entry['imports'])
                functions = voodoo.imported_functions(self.out / 'pe' / name)
                for dll, wanted in functions.items():
                    if dll == 'msvcrt.dll':
                        missing = [n for n in wanted if n not in crt]
                    elif dll == 'kernel32.dll':
                        missing = [n for n in wanted if n not in kernel32]
                    else:
                        missing = [n for n in wanted if n not in names[dll]]
                    self.assertEqual(missing, [], dll)
        # The GL modules stay msvcrt/kernel32 only (the Gallium module rule);
        # the per-chip Glide builds draw the window copy with user32/gdi32.
        for name in ('CIUKIGL-VOODOO1.DLL', 'CIUKIGL-VOODOO2.DLL'):
            self.assertEqual(self.data['dlls'][name]['imports'], ['kernel32.dll', 'msvcrt.dll'])
        for name in ('GLIDE2X-VOODOO1.DLL', 'GLIDE3X-VOODOO2.DLL'):
            self.assertIn('gdi32.dll', self.data['dlls'][name]['imports'])

    def test_2_reproducible_and_cached(self):
        inputs = set(voodoo.inputs())
        ini = ROOT / 'third_party/glide3x/ciuki'
        for path in ('ini.c', 'ini.h', 'ini_platform.h', 'generate_ini.py',
                     'gen/ini_sst1_upstream.h', 'gen/ini_cvg_upstream.h'):
            self.assertIn(ini / path, inputs)
        second = Path(self.temp.name) / 'b'
        again = voodoo.build(second, log=lambda *_: None)
        self.assertEqual({k: v['sha256'] for k, v in again['dlls'].items()},
                         {k: v['sha256'] for k, v in self.data['dlls'].items()})
        shutil.rmtree(second)
        log = []
        voodoo.build(self.out, log=log.append)
        self.assertEqual(log, ['[voodoo] cached Voodoo Graphics/Voodoo2 DLLs current'])

    def test_3_stage(self):
        staged = voodoo.stage(self.out)
        self.assertEqual(sorted(staged), sorted('/WINDOWS/SYSTEM/' + n for n in voodoo.DLLS))
        for path, source in staged.items():
            self.assertTrue(source.is_file(), path)
        victim = self.out / 'pe' / 'GLIDE3X.DLL'
        raw = victim.read_bytes()
        victim.write_bytes(raw + b'\0')
        try:
            with self.assertRaises(ValueError):
                voodoo.stage(self.out)
        finally:
            victim.write_bytes(raw)
        self.assertTrue(voodoo.manifest_ok(self.out))

    def test_4_system_file_checker_baseline(self):
        # Round 5 (point 3): the Windows 98 behaviour is kept. The staged
        # DLLs are system payloads of /WINDOWS/SYSTEM, so the image's
        # /System/SFC.LST lists each one with its SHA-256 and size; an
        # installer that overwrites GLIDE2X.DLL is then reported by
        # apps/sysrecovery/sfc.c as changed, and the user updates the
        # verification information (SFC.DAT) or restores the original
        # (the current file backed up first), as Windows 98's SFC offers
        # (Resource Kit ch. 27 "Using System File Checker", Tables 27.3-27.4).
        image = load('ciuki_voodoo_build_image', ROOT / 'scripts/build_image.py')
        sources = dict(voodoo.stage(self.out))
        other = Path(self.temp.name) / 'user.txt'
        other.write_text('not a system file\n')
        sources['/Users/Ciuki/user.txt'] = other
        listing = Path(self.temp.name) / 'sfc'
        count = image.stage_sfc(listing, sources)
        self.assertEqual(count, len(voodoo.DLLS))
        lines = (listing / 'SFC.LST').read_text().splitlines()[1:]
        listed = {line.split()[2]: line.split()[:2] for line in lines}
        for name, entry in self.data['dlls'].items():
            path = '/WINDOWS/SYSTEM/' + name
            self.assertIn(path, listed)
            self.assertEqual(listed[path][0], entry['sha256'])
            self.assertEqual(int(listed[path][1]), (self.out / 'pe' / name).stat().st_size)
        self.assertNotIn('/Users/Ciuki/user.txt', listed)
        self.assertEqual(sources['/System/SFC.LST'], listing / 'SFC.LST')
        sfc = (ROOT / 'apps/sysrecovery/sfc.c').read_text()
        self.assertNotIn('glide', sfc.lower())                         # no name is exempt or auto-restored
        for call in ('int sfc_update(', 'int sfc_restore(', 'SFC_CHANGED'):
            self.assertIn(call, sfc)


class Wiring(unittest.TestCase):
    def test_build_and_image(self):
        apps = (ROOT / 'apps/build_apps.py').read_text()
        self.assertLess(apps.index('scripts/win32/builtins.py'), apps.index('load("win32_voodoo", ROOT / "scripts/win32/voodoo.py").build()'))
        image = (ROOT / 'scripts/build_image.py').read_text()
        payloads = image[image.index('def win32_payloads('):]
        self.assertIn('sources.update(voodoo.stage(folder / "voodoo"))', payloads[:payloads.index('\ndef ', 10)])
        self.assertIn('sources.update(voodoo.notice_sources())', image)
        self.assertEqual(voodoo.OUT, ROOT / 'build/apps/win32/voodoo')
        # /windows/system/ is in the System File Checker baseline.
        self.assertIn('"/windows/system/"', image)

    def test_names_match_the_loaders(self):
        module = (ROOT / 'sdk/win32/opengl32/module.c').read_text()
        for name in ('ciukigl-voodoo1.dll', 'ciukigl-voodoo2.dll'):
            self.assertIn('"' + name + '"', module)
        dll = load('ciuki_voodoo_glide_dll_names', ROOT / 'sdk/voodoo/glide/dll.py')
        produced = {n + '.dll' for n in dll.BUILDS.values()} | {n + '.dll' for n in dll.FRONTS}
        self.assertEqual(produced | {'ciukigl-voodoo1.dll', 'ciukigl-voodoo2.dll'},
                         {source for source, _ in voodoo.DLLS.values()})
        # front.c loads CG_FRONT_API "-voodoo1.dll"/"-voodoo2.dll", the API
        # name dll.py defines per front DLL.
        front = (ROOT / 'sdk/voodoo/glide/front.c').read_text()
        self.assertIn('CG_FRONT_API "-voodoo1.dll" : CG_FRONT_API "-voodoo2.dll"', front)
        self.assertIn('CG_FRONT_API', (ROOT / 'sdk/voodoo/glide/dll.py').read_text())
        self.assertEqual({n.rsplit('-', 1)[0] for n in dll.BUILDS.values()}, set(dll.FRONTS))

    def test_notices_and_inventories(self):
        notices = voodoo.notice_sources()
        for path, source in notices.items():
            self.assertTrue(path.startswith('/system/licenses/') and source.is_file(), path)
        sources = json.loads((ROOT / 'config/release-sources.json').read_text())['vendored']
        row = sources['mesa-6.2.1']
        self.assertEqual((row['shipped'], row['source']), ('binary', 'CIUKIOS.TXZ'))
        installed = {str(p.relative_to(ROOT)) for p in notices.values()}
        self.assertLessEqual(set(row['notices']), installed)
        self.assertTrue(any('ciukigl-voodoo' in x for x in sources['glide3x']['in']))
        include = json.loads((ROOT / 'config/cd-components.json').read_text())['source_tree']['include']
        self.assertIn('third_party/mesa-6.2.1/', include)
        self.assertIn('third_party/glide3x/', include)
        credits = (ROOT / 'docs/credits.md').read_text()
        about = (ROOT / 'apps/desktop/credits.inc').read_text()
        self.assertIn('| Mesa 3D core and fxMesa (3dfx Glide) | 6.2.1 | MIT | `third_party/mesa-6.2.1/NOTICE.txt` | image |',
                      credits)
        self.assertIn('CREDIT(0, "Mesa 3D core and fxMesa (3dfx Glide)", "6.2.1", "MIT")', about)
        self.assertIn('CREDIT(0, "3dfx Glide 2 and 3 (Voodoo, Voodoo2)", "sezero 2f226f0f", "3dfx Glide Source Code GPL")',
                      about)
        glide_notice = (ROOT / 'third_party/glide3x/NOTICE.txt').read_text()
        self.assertIn('glide3x-voodoo1.dll', glide_notice)
        self.assertNotIn('Not compiled yet', glide_notice)


if __name__ == '__main__':
    unittest.main(verbosity=2)
