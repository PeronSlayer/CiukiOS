"""w32crash: IMAGEHLP.DLL path helpers ported from Wine 10.0 (sdk/win32/imagehlp/path.c).

The Worms Armageddon CD autorun (Visual Basic 5) declares SearchTreeForFile
from imagehlp.dll; the builtin lacked it (trial upd12f record
`load check=missing-export:SearchTreeForFile module=imagehlp.dll`). Fails on
the old tree: path.c and the exports do not exist.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))

PORTED = ('SearchTreeForFile', 'MakeSureDirectoryPathExists', 'FindExecutableImage', 'FindExecutableImageEx',
          'FindDebugInfoFile', 'FindDebugInfoFileEx', 'SymMatchFileName', 'ImagehlpApiVersion',
          'ImagehlpApiVersionEx', 'TouchFileTimes', 'ImageLoad', 'ImageUnload')
UPSTREAM_STUBS = ('FindFileInPath', 'FindFileInSearchPath')   # "@ stub" in Wine 10.0 imagehlp.spec


class ImagehlpPathTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host/win32'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='imagehlp-', dir=parent)
        cls.addClassCleanup(cls.temp.cleanup)
        cls.out = Path(cls.temp.name)

    def test_ported_functions_on_a_host_tree(self):
        binary = self.out / 'path-test'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-ignored-attributes',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        str(ROOT / 'sdk/win32/imagehlp/path.c'), str(ROOT / 'tests/host/win32/imagehlp_path_test.c'),
                        '-o', str(binary)], check=True, timeout=120)
        tree = self.out / 'tree'
        tree.mkdir()
        result = subprocess.run([str(binary), str(tree)], capture_output=True, text=True, timeout=60,
                                env={'ASAN_OPTIONS': 'detect_leaks=0'})
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('imagehlp path:', result.stdout)

    def test_builtin_exports_the_ported_names_and_not_the_upstream_stubs(self):
        from scripts.win32 import imagehlp
        # The flags scripts/win32/builtins.py passes to every builtin.
        flags = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-ffreestanding', '-fno-builtin',
                 '-fno-stack-protector', '-mno-sse', '-mno-sse2', '-mno-mmx', '-O1', '-Wall', '-Wextra', '-Werror',
                 '-I' + str(ROOT / 'sdk/win32/include')]
        record = imagehlp.build(self.out / 'pe', 0x7f000000, flags)
        image = self.out / 'pe' / record['name']
        dump = subprocess.run(['llvm-readobj', '--coff-exports', '--coff-imports', str(image)],
                              capture_output=True, text=True, check=True, timeout=60).stdout
        names = set(re.findall(r'Name: (\S+)', dump))
        for name in PORTED + ('MapAndLoad', 'CheckSumMappedFile', 'BindImage'):
            self.assertIn(name, names)
        for name in UPSTREAM_STUBS:
            self.assertNotIn(name, names)
        self.assertNotIn('msvcrt', dump.lower())   # freestanding: kernel32 and ntdll imports only


if __name__ == '__main__':
    unittest.main()
