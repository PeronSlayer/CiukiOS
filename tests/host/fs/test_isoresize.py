"""Compile the affected target objects and prove the GPL-3 engine stays out.
No image build, target execution, QEMU or H1 adapter is involved.
"""
import ast
import os
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/isoresize-objects'


class SeparationTests(unittest.TestCase):
    def test_helper_protection_both_layouts(self):
        """Use production FAT, namespace, policy, credentials and dispatch.
        No i386 execution: the scheduler drives the real worker's syscalls.
        """
        output = OUT / 'security'
        output.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, TMPDIR=str(output))
        common = ['tests/host/proc/signal_legacy.c', 'tests/host/proc/media_legacy.c',
                  'tests/host/proc/desktop_legacy.c', 'tests/host/fs/fake.c',
                  'src/kernel/probes/f2_probes_files.c', 'src/kernel/lib/sha256.c',
                  'src/kernel/proc/resize_program.c', 'src/kernel/core/syscall.c',
                  'apps/files/model.c', 'apps/files/transfer.c']
        common += [f'src/kernel/fs/{name}.c' for name in (
            'fs_port', 'blkreq', 'cache', 'path', 'fat', 'vfs', 'fs_ro', 'iso9660',
            'fatview', 'partition', 'owner', 'owner_wire', 'owner_store', 'owner_checkpoint',
            'owner_roots', 'owner_vfs', 'security_policy', 'security_path')]
        for layout, fixture in ((0, 'file_enforcement'), (1, 'native_namespace')):
            with self.subTest(layout=layout):
                fat = output / f'fat-{layout}'
                subprocess.run(['python3', '-B', str(ROOT / 'tests/host/fs/fixtures.py'),
                                '--out', str(fat)], env=env, check=True, capture_output=True)
                sources = [f'tests/host/security/{fixture}_test.c', *common]
                extra = []
                if layout:
                    sources += [f'src/kernel/fs/{n}.c' for n in ('native_policy', 'native_namespace', 'native_activation')]
                    sources += ['src/kernel/vm/dos_identity.c']
                    extra = ['-Wl,--wrap=security_session_profile']
                program = output / fixture
                subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                                '-Wno-int-to-void-pointer-cast',
                                '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                                '-DFS_HOST', '-DCIUKI_ISORESIZE_TEST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                                '-Isrc/kernel/include', '-Isrc/kernel/fs', *extra,
                                *sources, '-o', str(program)], cwd=ROOT, env=env, check=True)
                result = subprocess.run([str(program), str(fat / 'fat32.img'), str(fat / 'fat16.img')],
                                        env=env, capture_output=True, text=True, timeout=300)
                print(result.stdout, end='')
                if result.returncode:
                    print(result.stderr, end='', flush=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn('fx-isoresize Round 2: administrator replacement refused;', result.stdout)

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
        for name in ('fs/fatresize.c', 'fs/storage_resize.c', 'fs/mount.c', 'proc/resize_program.c',
                     'proc/process.c', 'proc/security.c', 'fs/security_policy.c', 'fs/native_policy.c', 'core/syscall.c'):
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
