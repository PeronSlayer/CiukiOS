"""fx-i740 round 7: the WineD3D harness path for GL module families.

Host checks of module_family.py (the boundary names, the per-family entries,
the packaging rule) and, where a prepared Wine 9 tree exists
(scripts/win32/wine9_d3d.py prepare plus the generated headers, see
README.md), Wine's Direct3D 7, 8 and 9 over the Intel740's module."""
# SPDX-License-Identifier: MIT
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from tests.host.win32.d3d9 import module_family  # noqa: E402

SCRATCH = ROOT / 'build/host'


def wine_tree_ready():
    from scripts.win32 import wine9_d3d
    out = wine9_d3d.OUTPUT
    return ((out / 'source/dlls/wined3d/adapter_gl.c').is_file() and (out / 'objects/include/wtypes.h').is_file()
            and (out / 'objects/libs/vkd3d/libs/vkd3d-shader/hlsl.tab.h').is_file())


class ModuleFamilyTests(unittest.TestCase):
    def test_boundary_names_and_families(self):
        names = module_family.module_exports()
        self.assertEqual(len(names), 26)
        self.assertEqual(len(set(names)), 26)
        loader = (module_family.HERE / 'module_loader.inc').read_text()
        listed = re.findall(r'M\((cm_[a-z_]+)\)', loader)
        self.assertEqual(listed, names, 'module_loader.inc resolves module.c exports[] in order')
        ids = [e['family'] for e in module_family.FAMILIES.values()]
        self.assertEqual(len(set(ids)), len(ids))
        self.assertEqual(sorted(module_family.FAMILIES), ['i740', 'riva128', 's3v', 'sis315', 'trident'])
        entry = module_family.require('i740')
        self.assertEqual((entry['family'], entry['dll']), (19, 'ciukigl-i740.dll'))
        self.assertEqual(module_family.selected_dll(19), 'ciukigl-i740.dll')
        boundary = module_family.boundary('i740').read_text()
        self.assertIn('#define D3D_MODULE_DLL "ciukigl-i740.dll"', boundary)
        self.assertIn('#define D3D_TEXTURE_UNITS 1u', boundary)
        build = (module_family.HERE / 'build.py').read_text()
        self.assertIn('*module_family.FAMILIES', build)

    def test_absent_family_names_its_lane(self):
        for name, entry in module_family.FAMILIES.items():
            try:
                module_family.require(name)
            except ValueError as e:
                self.assertIn(entry['lane'], str(e))
                self.assertIn(name, str(e))
            else:
                self.assertTrue(module_family.boundary(name).is_file())

    def test_package_rule(self):
        if not shutil.which('llvm-objcopy') or not shutil.which('llvm-nm'):
            self.skipTest('no llvm-objcopy/llvm-nm')
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as t:
            t = Path(t)
            names = module_family.module_exports()
            body = ''.join(f'void {n}(void) {{}}\n' for n in names)
            for label, extra, error in (('ok', '', None), ('stray', 'int stray_global = 1;\n', 'outside the cm_'),
                                        ('short', None, 'lacks boundary names')):
                source = t / f'{label}.c'
                source.write_text((body if extra is not None else body.replace('void cm_swap(void) {}\n', ''))
                                  + (extra or '') + 'static int local_state;\nint *cm_private(void) { return &local_state; }\n')
                obj = t / f'{label}.o'
                subprocess.run(['clang', '-c', str(source), '-o', str(obj)], check=True)
                out = t / label
                out.mkdir()
                if error:
                    with self.assertRaisesRegex(ValueError, error):
                        module_family.package(obj, out, 'fake')
                    continue
                renamed = module_family.package(obj, out, 'fake')
                defined = subprocess.run(['llvm-nm', '--extern-only', '--defined-only', '--format=just-symbols',
                                          str(renamed)], check=True, capture_output=True, text=True).stdout.split()
                self.assertEqual(sorted(defined), sorted(['fake_host_' + n for n in names + ['cm_private']]))

    def test_i740_host_module(self):
        """The i740 module's host build: only the renamed cm_* boundary is
        global; it needs nothing but the C library from the program."""
        if not shutil.which('ld.lld') or not shutil.which('llvm-objcopy'):
            self.skipTest('no ld.lld/llvm-objcopy')
        SCRATCH.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as t:
            obj, kernel = module_family.build('i740', Path(t), None)
            self.assertEqual([k.name for k in kernel], ['i740_3d_owner.c', 'i740_3d_verify.c', 'i740_3d_exec.c'])
            nm = lambda *a: subprocess.run(['llvm-nm', *a, '--format=just-symbols', str(obj)], check=True,
                                           capture_output=True, text=True).stdout.split()
            defined = nm('--extern-only', '--defined-only')
            self.assertTrue(defined and all(n.startswith('i740_host_cm_') for n in defined))
            self.assertFalse({'i740_host_' + n for n in module_family.module_exports()} - set(defined))
            undefined = set(nm('--undefined-only'))
            self.assertFalse({n for n in undefined if n.startswith(('_mesa', '_glapi', 'cm_', 'gl', 'i740'))})
            self.assertTrue({'malloc', 'free', 'memcpy'} & undefined)
            self.assertFalse((Path(t) / 'i740-module').exists(), 'the Mesa extract is not kept')

    def test_i740_wined3d_acceptance(self):
        """Wine's Direct3D 7, 8 and 9 over ciukigl-i740.dll (module_loader.inc),
        the production opengl32 and drm.c, and the i740 session core."""
        if not wine_tree_ready():
            self.skipTest('no prepared Wine 9 tree (tests/host/win32/d3d9/README.md, module families)')
        result = subprocess.run([sys.executable, '-B', '-m', 'tests.host.win32.d3d9.build', '--driver', 'i740'],
                                cwd=ROOT, capture_output=True, text=True, timeout=1500)
        tail = result.stdout[-6000:] + result.stderr[-3000:]
        self.assertEqual(result.returncode, 0, tail)
        for version in (7, 8, 9):
            self.assertIn(f'D3D{version} acceptance: PASS', result.stdout, tail)
        lines = re.findall(r'D3D_MESA i740 module loads=1 resolved=26 .*', result.stdout)
        self.assertEqual(len(lines), 3, tail)
        for line in lines:
            fields = dict(re.findall(r'(\w+)=(\d+)', line))
            self.assertEqual((fields['refusals'], fields['violations'], fields['batch_errors'], fields['quarantines']),
                             ('0', '0', '0', '0'), line)
            self.assertGreater(int(fields['triangles']), 0, line)
            self.assertGreater(int(fields['pixels']), 0, line)
        self.assertIn('PASS D3D9 single texture unit: frame 1 (a second stage) refused by ValidateDevice',
                      result.stdout)
        self.assertIn('D3D_MESA renderer=Mesa DRI Intel740 (CiukiOS) version=1.2 Mesa 6.5.3 units=1 combine=0 add=0',
                      result.stdout)
        for version in (8, 9):   # fx-i740 round 6's WineD3D card entry
            self.assertIn(f'D3D{version} adapter vendor=8086 device=7800 description="Intel740 Win9x PV4.0" '
                          'driver="gfxdrv.drv"', result.stdout)


if __name__ == '__main__':
    unittest.main()
