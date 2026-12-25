"""The compile gates read flags, but never execute the image builder."""
from pathlib import Path
import tempfile
import unittest

from tests.host.kernel_flags import kernel_flags


class KernelFlagsTests(unittest.TestCase):
    def read_flags(self, source):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'scripts').mkdir()
            (root / 'scripts/build_kernel.py').write_text(source)
            return root, kernel_flags(root)

    def test_known_path_and_literal_constants_without_execution(self):
        root, flags = self.read_flags('''raise RuntimeError('must never execute')
ROOT = arbitrary_builder_call()
KERNEL_FRAME_LIMIT = 4096
CFLAGS = [f'-ffile-prefix-map={ROOT}=.', '--target=i686-unknown-elf',
          f'-Wframe-larger-than={KERNEL_FRAME_LIMIT}']
''')
        self.assertEqual(flags, [f'-ffile-prefix-map={root}=.', '--target=i686-unknown-elf',
                                 '-Wframe-larger-than=4096'])

    def test_rejects_nonliteral_flags(self):
        for expression in ("[str(ROOT)]", "[f'{ROOT.parent}']", "[f'{UNKNOWN}']",
                           "[f'{ROOT!r}']", "[f'{ROOT:>2}']", "[1]", "make_flags()"):
            with self.subTest(expression=expression), self.assertRaises((ValueError, TypeError)):
                self.read_flags('CFLAGS = ' + expression)
