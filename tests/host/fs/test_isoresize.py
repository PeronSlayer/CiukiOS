"""Compile the affected target objects and prove the GPL-3 engine stays out.
No image build, target execution, QEMU or H1 adapter is involved.
"""
import ast
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/isoresize-objects'


class SeparationTests(unittest.TestCase):
    def test_kernel_objects_and_source_inputs(self):
        tree = ast.parse((ROOT / 'scripts/build_kernel.py').read_text())
        constants = {}
        for node in tree.body:
            if isinstance(node, ast.Assign) and len(node.targets) == 1 and isinstance(node.targets[0], ast.Name):
                try:
                    constants[node.targets[0].id] = ast.literal_eval(node.value)
                except (ValueError, TypeError):
                    pass
        values = next(n.value for n in tree.body if isinstance(n, ast.Assign) and
                      any(isinstance(t, ast.Name) and t.id == 'CFLAGS' for t in n.targets))
        flags = []
        for n in values.elts:
            if isinstance(n, ast.JoinedStr):
                flags.append(''.join(v.value if isinstance(v, ast.Constant) else str(constants[v.value.id])
                                     for v in n.values))
            else:
                flags.append(ast.literal_eval(n))
        OUT.mkdir(parents=True, exist_ok=True)
        objects = []
        for name in ('fs/fatresize.c', 'fs/storage_resize.c', 'fs/mount.c', 'proc/resize_program.c', 'proc/process.c', 'core/syscall.c'):
            source = ROOT / 'src/kernel' / name
            obj = OUT / (source.stem + '.o')
            deps = obj.with_suffix('.d')
            subprocess.run(['clang', *flags, '-Isrc/kernel/include', '-MMD', '-MF', str(deps),
                            '-c', str(source), '-o', str(obj)], cwd=ROOT, check=True)
            inventory = deps.read_text()
            self.assertNotIn('parted-fatresize', inventory)
            self.assertNotIn('apps/fatresz', inventory)
            names = subprocess.check_output(['nm', '-a', str(obj)], text=True)
            self.assertNotRegex(names, r'\b(?:frp_\w*|ped_\w*|ciuki_fat32_reserved_sectors)\b')
            objects.append(obj)
        # Audit actual kernel builder inputs as well as undefined/defined names.
        builder = (ROOT / 'scripts/build_kernel.py').read_text()
        self.assertNotIn('fs/fatresize/build.py', builder)
        self.assertNotIn('fatresize_parted.o', builder)
        self.assertFalse((ROOT / 'src/kernel/fs/fatresize').exists())
        kernel = ROOT / 'src/kernel/fs/fatresize.c'
        self.assertNotRegex(kernel.read_text(), r'#include.*(?:parted|bridge\.h)')
        for obj in objects:
            obj.unlink()
            obj.with_suffix('.d').unlink()

    def test_distribution_inventory(self):
        import json
        row = json.loads((ROOT / 'config/release-sources.json').read_text())['vendored']['parted-fatresize']
        self.assertIn('GPL-3', row['licence'])
        self.assertTrue(any('/System/fatresz' in s for s in row['in']))
        self.assertFalse(any('VMM.ELF' in s for s in row['in']))
        self.assertEqual(row['source'], 'CIUKIOS.TXZ')
        source = (ROOT / 'scripts/build_image.py').read_text()
        self.assertIn('"/System/fatresz": DESKTOP / "fatresz"', source)
        self.assertIn('"/system/fatresz"', source)
        component = json.loads((ROOT / 'config/cd-components.json').read_text())['components'][0]
        self.assertIn('/System/fatresz', component['paths'])
        self.assertIn('GPL-3.0-or-later', component['licence'])
        # No upstream algorithm was modified for this boundary change. The
        # existing C1-C11 provenance remains the authoritative port delta.
        self.assertIn('C1–C11', (ROOT / 'third_party/parted-fatresize/PORTING.md').read_text())
        for p in (ROOT / 'apps/fatresz').rglob('*.c'):
            self.assertIsNone(re.search(r'#\s*include\s*[<"][^>"\n]*\.c[>"]', p.read_text()), p)


if __name__ == '__main__':
    unittest.main(verbosity=2)
