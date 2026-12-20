"""Bounded NDP v2 registry ownership mechanism; no foreign code execution."""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/reg-effects'


class RegistryEffectsTests(unittest.TestCase):
    def test_binary_bit_operations(self):
        OUT.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'apps/control/driver_pack.c',
                        'src/kernel/ndis/reg_effects.c', 'src/kernel/ndis/package.c',
                        'src/kernel/lib/sha256.c', 'tests/host/ndis/bitreg_test.c',
                        '-o', str(OUT/'bitreg')], cwd=ROOT, check=True)
        subprocess.run([OUT/'bitreg'], cwd=ROOT, check=True, env=dict(os.environ), timeout=60)

    def test_manifest_versions(self):
        OUT.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-Isrc/kernel/include', 'src/kernel/ndis/reg_effects.c',
                        'src/kernel/ndis/package.c', 'src/kernel/lib/sha256.c',
                        'tests/host/ndis/manifest_versions_test.c', '-o', str(OUT/'versions')], cwd=ROOT, check=True)
        subprocess.run([OUT/'versions'], cwd=ROOT, check=True, env=dict(os.environ), timeout=30)

    def test_ownership_and_recovery(self):
        OUT.mkdir(parents=True, exist_ok=True)
        sources = ['src/kernel/ndis/reg_effects.c', 'src/kernel/ndis/package.c',
                   'src/kernel/lib/sha256.c', 'tests/host/ndis/reg_effects_test.c']
        command = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                   '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   '-I.', '-Isrc/kernel/include', *sources, '-o', str(OUT/'effects')]
        subprocess.run(command, cwd=ROOT, check=True)
        subprocess.run([OUT/'effects'], cwd=ROOT, check=True, env=dict(os.environ), timeout=30)

    def test_i686_mechanism_compiles(self):
        OUT.mkdir(parents=True, exist_ok=True)
        subprocess.run(['clang', '--target=i686-unknown-elf', '-march=pentiumpro',
                        '-ffreestanding', '-fno-builtin', '-fno-pic', '-fno-pie',
                        '-mno-sse', '-mno-sse2', '-mno-mmx', '-mno-80387',
                        '-mstack-alignment=4', '-std=c17', '-O2', '-Wall', '-Wextra',
                        '-Werror', '-Wframe-larger-than=2048', '-Isrc/kernel/include',
                        '-c', 'src/kernel/ndis/reg_effects.c', '-o', str(OUT/'reg_effects.o')],
                       cwd=ROOT, check=True)


if __name__ == '__main__':
    unittest.main()
