"""H0 startup costs and exact permission oracle; no application DLL execution."""
from pathlib import Path
import re
import statistics
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from scripts.win32 import fixtures


class StartupCostTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out = ROOT / 'build/host/win32/startup-cost'
        cls.out.mkdir(parents=True, exist_ok=True)
        cls.images = cls.out / 'images'
        fixtures.build(cls.images)
        # Four MiB of virtual data with only 8 KiB on disk, plus text/header.
        raw = fixtures.template()
        fixtures.put(raw, fixtures.O + 56, 0x402000)
        fixtures.put(raw, fixtures.TABLE + 40 + 8, 0x400000)
        (cls.images / 'large.exe').write_bytes(raw)
        sdk = ROOT / 'sdk/win32'
        sources = sorted((sdk / 'ldr').glob('*.c')) + sorted((sdk / 'ntdll').glob('*.c'))
        sources += [sdk / 'services/ciuki_stub.c', ROOT / 'tests/host/win32/adapter/model.c',
                    ROOT / 'tests/host/win32/startup_cost.c']
        cls.programs = {}
        for mode in ('sanitized', 'optimized'):
            program = cls.out / mode
            flags = ['-O2'] if mode == 'optimized' else [
                '-O1', '-g', '-fsanitize=undefined,bounds', '-fno-sanitize-recover=all']
            subprocess.run(['clang', '-std=c17', '-DW32_HOST_MODEL', '-ffreestanding', '-fno-builtin',
                            '-Wall', '-Wextra', '-Werror', '-pthread', *flags,
                            '-I' + str(sdk / 'include'), '-I' + str(ROOT / 'src/kernel/include'),
                            '-I' + str(ROOT / 'tests/host/win32'),
                            # fx-q3cpu: Wine 10.0 heap.c through its glue.
                            '-I' + str(sdk / 'ntdll/wine_heap'), '-I' + str(ROOT / 'third_party/wine/ntdll/include'),
                            *map(str, sources),
                            '-Wl,--wrap=w32_pe_parse,--wrap=w32_pe_copy_image',
                            '-Wl,--wrap=w32_pe_validate,--wrap=w32_pe_relocate',
                            '-o', str(program)], check=True)
            cls.programs[mode] = program

    def command(self, mode, *args):
        result = subprocess.run([str(self.programs[mode]), *map(str, args)],
                                capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def measure(self, name, mode='optimized'):
        output = self.command(mode, self.images / name, self.images)
        return {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', output)}

    def test_page_permissions_and_failed_runs(self):
        self.assertIn('PASS page oracle', self.command('sanitized', 'oracle'))

    def test_large_image_protect_cost_is_per_run(self):
        cost = self.measure('large.exe', 'sanitized')
        self.assertEqual(cost['pages'], 1026)
        self.assertEqual(cost['protects'], 3)  # READ header, RX text, RW data
        self.assertEqual(cost['maps'], 1)

    def test_dependency_attach_and_startup_costs(self):
        cost = self.measure('consumer.exe', 'sanitized')
        self.assertEqual(cost['attaches'], 1)
        self.assertEqual(cost['modules'], 2)
        for name in ('large.exe', 'consumer.exe'):
            samples = [self.measure(name) for _ in range(9)]
            medians = {key: int(statistics.median(row[key] for row in samples))
                       for key in samples[0]}
            print('STARTUP_COST', name, medians, flush=True)


if __name__ == '__main__':
    unittest.main()
