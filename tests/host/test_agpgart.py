#!/usr/bin/env python3
"""fx-agpport: the Linux v6.1.100 agpgart port (core, intel-agp/intel-gtt,
via-agp, nvidia-agp, ati-agp, drm_agpsupport) on modelled bridges of the hardware
baseline, under ASan/UBSan with default leak checking (--ubsan: UBSan only).
Also: upstream bytes against SHA256SUMS (only the listed CiukiOS hunks
differ), the i686 kernel compilation of the port and its platform with the
kernel's flags, and the combined object's exported/undefined symbols.
No QEMU, no image."""
from pathlib import Path
import ast
import hashlib
import runpy
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/agpgart'
LINUX = ROOT / 'third_party/linux-agpgart'
# Upstream files carrying a documented CiukiOS hunk (docs/validation/fx-agpport.md).
MODIFIED = {'drivers/char/agp/nvidia-agp.c', 'drivers/char/agp/intel-gtt.c'}   # fx-legacydrm round 6: i81x S1/S2
# Scenarios whose upstream layout needs the kernel's ILP32 data model (ati-agp.c).
ILP32_ONLY = {'ati-igp', 'ati-igp-no-bar1'}


def kernel_cflags():
    tree = ast.parse((ROOT / 'scripts' / ('build_' + 'kernel.py')).read_text())
    env = {'ROOT': ROOT}
    for node in tree.body:
        if isinstance(node, ast.Assign) and any(isinstance(t, ast.Name) and t.id in ('KERNEL_FRAME_LIMIT', 'CFLAGS') for t in node.targets):
            exec(compile(ast.Module(body=[node], type_ignores=[]), '<flags>', 'exec'), env)
    return env['CFLAGS']


class AgpTests(unittest.TestCase):
    recipe = runpy.run_path(str(ROOT / 'src/kernel/drivers/agp/build.py'))

    def test_upstream_bytes(self):
        seen = set()
        for line in (LINUX / 'SHA256SUMS').read_text().splitlines():
            digest, name = line.split()
            name = name.removeprefix('./')
            seen.add(name)
            actual = hashlib.sha256((LINUX / name).read_bytes()).hexdigest()
            if name in MODIFIED:
                self.assertNotEqual(actual, digest, name)
                self.assertIn('CIUKI_AGP_PORT', (LINUX / name).read_text())
            else:
                self.assertEqual(actual, digest, name)
        for src in self.recipe['sources']()[:-1]:
            self.assertIn(str(src.relative_to(LINUX)), seen)

    def test_bridges(self):
        OUT.mkdir(parents=True, exist_ok=True)
        sanitizer = 'undefined' if '--ubsan' in sys.argv else 'address,undefined'
        # fx-radeonops (row 4): every scenario also runs in an i686 build
        # (-m32), the kernel's data model. ati-agp.c's GATT is an array of
        # unsigned long that the bridge reads as 32-bit entries, which only
        # an ILP32 build lays out as the hardware does; its scenario runs
        # there only.
        for variant, abi in (('', []), ('m32_', ['-m32'])):
            binary = OUT / (variant + 'agp_test')
            objects = []
            for src in self.recipe['sources']():
                obj = OUT / (variant + src.stem + '.o')
                subprocess.run(['clang', *abi, '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + sanitizer,
                                '-fno-sanitize-recover=undefined', *self.recipe['flags'](), *self.recipe['includes'](),
                                '-c', str(src), '-o', str(obj)], check=True)
                objects.append(str(obj))
            subprocess.run(['clang', *abi, '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + sanitizer,
                            '-fno-sanitize-recover=undefined', '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/agp_test.c'),
                            str(ROOT / 'src/kernel/drivers/video/xddx/agp_kernel.c'), *objects, '-o', str(binary)], check=True)
            cases = subprocess.check_output([str(binary), 'list'], text=True).split()
            self.assertGreaterEqual(len(cases), 18)
            if not abi:
                cases = [c for c in cases if c not in ILP32_ONLY]
            for case in cases:
                result = subprocess.run([str(binary), case], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, (abi, case, result.stdout[-3000:], result.stderr[-3000:]))
                print(('i686 ' if abi else '') + result.stdout.splitlines()[-1], flush=True)

    def test_heap_clear_safe_points(self):
        """fx-q3perf4: Linux clears AGP pages at GFP_KERNEL reschedule points;
        the platform clears in 64 KiB pieces with kpreempt_point after each
        (trial: one 61 ms memset stretch for a 16 MiB Quake III AGP heap)."""
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'kzero_test'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/kzero_test.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
        source = (ROOT / 'src/kernel/drivers/agpgart.c').read_text()
        body = source[source.index('static uint32_t platform_alloc_pages('):source.index('static void platform_free_pages(')]
        self.assertIn('kzero_preemptible(P2V(phys)', body)
        self.assertNotIn('memset(', body)

    def test_xddx_optional_provider(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'xddx_agp_missing_test'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                        '-I', str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host/xddx_agp_missing_test.c'),
                        str(ROOT / 'src/kernel/drivers/video/xddx/agp_kernel.c'), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

    def test_kernel_objects(self):
        OUT.mkdir(parents=True, exist_ok=True)
        flags = kernel_cflags()
        objects = []
        for src in self.recipe['sources']():
            obj = OUT / ('k_' + src.stem.replace('-', '_') + '.o')
            subprocess.run(['clang', *flags, *self.recipe['flags'](), *self.recipe['includes'](), '-c', str(src), '-o', str(obj)], check=True)
            objects.append(obj)
        combined = self.recipe['combine'](lambda cmd: subprocess.run(cmd, check=True), objects, OUT / 'agpgart_linux.o')
        exported = subprocess.check_output(['nm', '-g', '--defined-only', str(combined)], text=True).split('\n')
        names = {line.split()[2] for line in exported if len(line.split()) == 3}
        self.assertTrue(names and all(n.startswith('ciuki_agp_') for n in names), sorted(names))
        for seam in ('ciuki_agp_bringup', 'ciuki_agp_drm_alloc', 'ciuki_agp_drm_alloc_typed', 'ciuki_agp_gart_info',
                     'ciuki_agp_drm_bind', 'ciuki_agp_write', 'ciuki_agp_shutdown'):
            self.assertIn(seam, names)
        undefined = set(subprocess.check_output(['nm', '-u', str(combined)], text=True).split()) - {'U', 'w'}
        self.assertLessEqual(undefined, {'memcpy', 'memset', 'strlen', 'strcmp', '__stack_chk_fail', '__stack_chk_guard',
                                         '__udivdi3', '__umoddi3', 'ciuki_agp_platform_get'}, undefined)
        platform = OUT / 'k_agpgart_platform.o'
        subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'), '-c', str(ROOT / 'src/kernel/drivers/agpgart.c'),
                        '-o', str(platform)], check=True)
        xddx = OUT / 'k_xddx_agp.o'
        subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'), '-c',
                        str(ROOT / 'src/kernel/drivers/video/xddx/agp_kernel.c'), '-o', str(xddx)], check=True)
        # No x87/MMX/SSE and no CLFLUSH (asm/agp.h flushes with WBINVD).
        for obj in [combined, platform, xddx]:
            for line in subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True).splitlines():
                parts = line.split('\t')
                if len(parts) < 2 or ':' not in parts[0]:
                    continue
                mnemonic = parts[1].split()[0] if parts[1].split() else ''
                self.assertFalse((mnemonic.startswith('f') and mnemonic != 'fs') or 'clflush' in mnemonic or '%xmm' in line or '%mm' in line, line)
        print(f'agpgart i686: {len(objects)} objects combined, {len(names)} ciuki_agp_* exports, undefined {sorted(undefined)} PASS')


if __name__ == '__main__':
    unittest.main(argv=[a for a in sys.argv if a != '--ubsan'])
