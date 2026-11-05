"""Boot-map guard: target bounds, rounding, missing symbols and img25."""
import contextlib
import io
from pathlib import Path
import runpy
import unittest
from unittest.mock import patch

BUILD = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'scripts/build_kernel.py'))


class BootMemoryTest(unittest.TestCase):
    def check_end(self, end):
        with contextlib.redirect_stdout(io.StringIO()):
            return BUILD['check_boot_memory'](end)

    def test_img25_rejected_with_actionable_diagnostic(self):
        with self.assertRaisesRegex(SystemExit, r'boot-map guard failed:.*tables=256.*early DMA=9.*16 MiB'):
            self.check_end(0xc0f40000)

    def test_full_reserve_boundary_and_rounding(self):
        limit = (BUILD['KERNEL_VBASE'] + BUILD['BOOT_MAP_LIMIT'] -
                 (BUILD['BOOT_TABLE_PAGES'] + BUILD['BOOT_OTHER_DMA_PAGES']) * 4096 -
                 BUILD['BOOT_MIN_HEADROOM'])
        self.assertEqual(self.check_end(limit), 2 * 1024 * 1024)
        self.assertEqual(self.check_end(limit - 1), 2 * 1024 * 1024)
        with self.assertRaisesRegex(SystemExit, 'boot-map guard failed'):
            self.check_end(limit + 1)

    def test_image_outside_boot_map_and_invalid_virtual_end(self):
        for end in (0xc1000000, 0xc1100000, 0x100000, 0xc0000000, 0x100000000):
            with self.subTest(end=end), self.assertRaises(SystemExit):
                self.check_end(end)

    def test_linked_symbol_is_required(self):
        for symbols in ('', 'c0c18000 B __kernel_end\nc0c18000 B __kernel_end\n'):
            with patch('subprocess.check_output', return_value=symbols):
                with self.assertRaisesRegex(SystemExit, 'exactly one __kernel_end'):
                    BUILD['audit_boot_memory'](Path('kernel.elf'))

    def test_linked_symbol_passes(self):
        with patch('subprocess.check_output', return_value='c0c18000 B __kernel_end\n') as nm:
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertGreater(BUILD['audit_boot_memory'](Path('kernel.elf')), 2 * 1024 * 1024)
            nm.assert_called_once_with(['llvm-nm', '--defined-only', 'kernel.elf'], text=True)


if __name__ == '__main__':
    unittest.main()
