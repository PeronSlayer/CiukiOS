#!/usr/bin/env python3
"""fx-kmod K2, lane unbind: the link-time references a module may not carry
(docs/design/kernel-modules.md KM2, KM10.7.1 "Convert", section 5 K2).

1. Savage's 3D qualification report is a provider operation
   (display_driver.qualification_report): no built-in unit names
   render3d_qualification_report or savage3d_qualification_report.
2. radeon2d's kms_host.c reaches the staged KMS backend through one
   operation table (a strong reference, defined by kms_owner.c); no weak
   radeon_kms_backend* reference is left.
3. NVIDIA.CKM's optional Linux 6.1.100 port: adapter.c names it only through
   nv2d_nv61_port (a strong reference), defined by nouveau61_platform.c when
   NOUVEAU61_LINK is on and by nv61_absent.c when it is off; no weak
   nv2d_nv61_* reference is left.
4. When a kernel build output exists (KMOD_BUILD_OUT, default build/f0),
   NVIDIA.CKM's objects link (ld.lld -r) with the port and without it, and
   every undefined symbol of either link is a kernel export or a name the
   linuxdrm library defines (the build exports those on demand).

Objects are compiled with scripts/build_kernel.py's CFLAGS into
build/host/kmod/k2-unbind/links."""
import os
import runpy
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'src/kernel'
VIDEO = SRC / 'drivers/video'
OUT = ROOT / 'build/host/kmod/k2-unbind/links'
sys.dont_write_bytecode = True


def nm(path, *flags):
    r = subprocess.run(['llvm-nm', *flags, str(path)], capture_output=True, text=True, check=True)
    return [line.split() for line in r.stdout.splitlines() if line.strip()]


class UnbindLinks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.bk = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        lwip = runpy.run_path(str(SRC / 'net/lwip/build.py'))
        cls.inc = [*lwip['includes'](lwip['source']()), '-I', str(SRC / 'net/lwip/libc'), '-I', str(SRC / 'include')]

    def kcc(self, rel):
        c = SRC / rel
        o = OUT / (c.parent.name + '_' + c.stem + '.o')
        subprocess.run(['clang', *self.bk['CFLAGS'], *self.inc, *self.bk['frame_flags'](c),
                        '-DCIUKI_BUILD_ID="kmod-check"', '-DCIUKI_BUILD_HEX8="00000000"', '-DCIUKI_VERSION="0.0.0"',
                        '-DCIUKI_VERSION_FULL="0.0.0"', '-DCIUKI_BUILD_EPOCH=0LL', '-DCIUKI_BUILD_NUMBER=0',
                        '-DCIUKI_BUILD_DIRTY=1', '-c', str(c), '-o', str(o)], check=True)
        return o

    def test_report_is_a_provider_operation(self):
        o = self.kcc('core/selftest_checks.c')
        names = {f[-1] for f in nm(o)}
        self.assertNotIn('render3d_qualification_report', names)
        self.assertNotIn('savage3d_qualification_report', names)
        hits = []
        for path in SRC.rglob('*.c'):
            if 's3savage' in path.parts:
                continue
            text = path.read_text(errors='replace')
            if 'savage3d_qualification_report' in text or 'render3d_qualification_report(' in text:
                hits.append(str(path.relative_to(ROOT)))
        self.assertEqual(hits, [])
        print('report3d: no built-in unit names the Savage report; the self-test reads display_driver.qualification_report PASS')

    def test_radeon_kms_operation_table(self):
        host = self.kcc('drivers/video/radeon2d/kms_host.c')
        owner = self.kcc('drivers/video/radeon2d/kms_owner.c')
        refs = {f[-1]: f[0] for f in nm(host) if len(f) == 2 and f[-1].startswith('radeon_kms_backend')}
        self.assertEqual(refs, {'radeon_kms_backend_operations': 'U'})
        defined = {f[-1]: f[1] for f in nm(owner, '--defined-only') if len(f) == 3}
        self.assertIn(defined.get('radeon_kms_backend_operations'), ('R', 'D'))
        print('radeon2d: kms_host.c -> radeon_kms_backend_operations (strong), defined by kms_owner.c; no weak backend reference PASS')

    def test_nv61_port_pointer(self):
        adapter = self.kcc('drivers/video/nv2d/adapter.c')
        absent = self.kcc('drivers/video/nv2d/nv61_absent.c')
        port = self.kcc('drivers/video/nv2d/nouveau61_platform.c')
        weak = [f[-1] for f in nm(adapter) if len(f) == 2 and f[0] in 'wv' and f[-1].startswith('nv2d_nv61')]
        self.assertEqual(weak, [])
        self.assertIn(['U', 'nv2d_nv61_port'], nm(adapter))
        for o in (absent, port):
            self.assertIn('nv2d_nv61_port', {f[-1] for f in nm(o, '--defined-only') if len(f) == 3 and f[1] in 'RD'})
        print('nv2d: adapter.c -> nv2d_nv61_port (strong), defined by nouveau61_platform.c (port linked) and by '
              'nv61_absent.c (NOUVEAU61_LINK off); no weak nv2d_nv61_* reference PASS')

    def test_nvidia_links_both_ways(self):
        build = Path(os.environ.get('KMOD_BUILD_OUT', ROOT / 'build/f0'))
        mod = build / 'obj/kmod/NVIDIA'
        staged = build / 'obj/nouveau61/nouveau61_staged.o'
        drm = build / 'obj/nouveau_drm.o'
        tsv = build / 'modules/exports.tsv'
        lib = build / 'obj/linuxdrm.o'
        port = mod / 'nv2d_ddxport.o'
        needed = [mod / 'nv2d_adapter.o', port, staged, drm, tsv, lib]
        if not all(p.exists() for p in needed):
            self.skipTest(f'no kernel build output with NVIDIA.CKM objects under {build}')
        common = [mod / f'nv2d_{n}.o' for n in ('adapter', 'dma_hw', 'engine', 'hardware', 'mesa_owner',
                                                'mesa_platform', 'module')] + [drm]
        exports = {line.split('\t')[0] for line in tsv.read_text().splitlines() if line.strip()}
        library = {f[-1] for f in nm(lib, '-g', '--defined-only') if len(f) == 3}
        absent = self.kcc('drivers/video/nv2d/nv61_absent.c')
        for name, extra in (('on', [staged, port]), ('off', [absent])):
            out = OUT / f'nvidia_{name}.o'
            subprocess.run(['ld.lld', '-m', 'elf_i386', '-r', '-o', str(out), *map(str, common + extra)], check=True)
            undefined = {f[-1] for f in nm(out, '-u')}
            self.assertEqual(sorted(undefined - exports - library), [], name)
            weak = [f[-1] for f in nm(out) if len(f) == 2 and f[0] in 'wv']
            self.assertEqual([w for w in weak if w.startswith('nv2d_nv61') or w.startswith('nv61_')], [], name)
            self.assertEqual(sorted(w for w in weak if w not in exports), [], name)
            defined = [f for f in nm(out, '--defined-only') if f[-1] == 'nv2d_nv61_port']
            self.assertEqual(len(defined), 1, name)
            print(f'NVIDIA.CKM with NOUVEAU61_LINK {name}: links, {len(undefined)} undefined all exported or '
                  f'library names, {len(weak)} weak imports all exported PASS')


if __name__ == '__main__':
    unittest.main()
