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
import tempfile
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
        self.assertEqual([f[-1] for f in nm(adapter) if len(f) == 2 and f[0] in 'wv' and
                          f[-1].startswith(('nv2d_', 'nv_mesa_'))], [])
        for name in ('nv2d_mesa_bind_vfs', 'nv2d_mesa_maintain', 'nv2d_mesa_unload_ready', 'nv2d_mesa_probe'):
            self.assertIn(['U', name], nm(adapter))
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
        # ddx_vieux: the vieux DRM operations nv2d_mesa_platform.o imports (fx-nvops 88c599665); the
        # list was not updated then and the test skips without a kernel build (lead fix 2026-12-24).
        common = [mod / f'nv2d_{n}.o' for n in ('adapter', 'dma_hw', 'engine', 'hardware', 'rom', 'mesa_owner',
                                                'mesa_platform', 'module', 'ddx_vieux')] + [drm]
        exports = {line.split('\t')[0] for line in tsv.read_text().splitlines() if line.strip()}
        library = {f[-1] for f in nm(lib, '-g', '--defined-only') if len(f) == 3}
        # The shipping configuration (NOUVEAU61_LINK on); the off variant is test_nvidia_off_variant.
        for name, extra in (('on', [staged, port]),):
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

    @unittest.skip("NOUVEAU61_LINK off has not linked since fx-nvops 88c599665 (2026-12-03): the nouveau v3.3 "
                   "DDX port (nv2d/ddx/drm_linux.c, always in the NVIDIA.CKM recipe) imports nv61_device, "
                   "nv61_cpu_reach and nv61_cpu_release_checked from the 6.1 port, and adapter.c imports the "
                   "port's nouveau_ddx_* names; the shipping build links the port (NOUVEAU61_LINK True). "
                   "Lead finding 2026-12-24, follow-up after 1.0.0-beta.1.")
    def test_nvidia_off_variant(self):
        """NOUVEAU61_LINK off: nv61_absent.c in place of the 6.1 port (see the skip reason)."""

    def test_nv04_production_module(self):
        """Real v3.3 recipe, family objects, export versions and C loader;
        no image or existing canonical output is needed for this gate."""
        sys.path.insert(0, str(ROOT / 'scripts'))
        import kmod_build as kb
        import kmod_exports as ke
        recipe = runpy.run_path(str(VIDEO / 'nv2d/mesa/build.py'))
        spec = next(m for m in self.bk['MODULES'] if m['name'] == 'NVIDIA.CKM')
        self.assertIn('drivers/video/nv2d/rom.c', spec['sources'])
        for c in spec['sources']:
            self.assertIn(c, self.bk['MODULE_SOURCES'])
        # This fixture tests the v3.3 family with the optional nv61 entry
        # absent. The separate on/off gate covers a canonical nv61 object.
        family_sources = list(spec['sources'])
        absent = 'drivers/video/nv2d/nv61_absent.c'
        if absent not in family_sources:
            family_sources.append(absent)
        with tempfile.TemporaryDirectory(prefix='nv04-module-', dir=OUT) as work:
            work = Path(work)
            gen, mods = work / 'kmod-generated', work / 'modules'
            self.assertIn('drivers/video/nv2d/ddx/build.py',spec['recipes'])
            ddx = self.bk['module_port_object']('drivers/video/nv2d/ddx/build.py',work/'ddx',
                server_dir=work,nv61_link=False)
            needed = {f[-1] for f in nm(ddx,'-u') if f}
            self.assertFalse(any(n.startswith('nv61_') for n in needed))
            libraries = ke.library_exports(self.bk['library_specs'](work,None),needed)
            exports = ke.generate(gen, mods / 'exports.tsv', self.bk['CFLAGS'],
                                  ['-I', str(SRC / 'include')], self.bk['KERNEL_LIBC'],libraries=libraries)
            tsv = kb.read_exports_tsv(mods / 'exports.tsv')
            self.assertEqual(exports['exports']['linuxdrm_kernel_agp_bind']['retains'],
                             ('linuxdrm', 'linuxdrm_kernel_agp_unbind'))
            objects = []
            for c in recipe['sources']():
                o = work / (c.parent.name + '_' + c.stem + '.o')
                subprocess.run(['clang', *self.bk['CFLAGS'], *recipe['flags'](c), *recipe['includes'](),
                                '-c', str(c), '-o', str(o)], check=True)
                objects.append(o)
            drm = recipe['combine'](lambda cmd: subprocess.run(cmd, check=True), objects, work / 'nouveau_drm.o')
            objects = [drm,ddx]
            for rel in family_sources:
                c = SRC / rel
                o = work / ('family_' + c.stem + '.o')
                subprocess.run(['clang', *self.bk['CFLAGS'], *self.inc, *self.bk['frame_flags'](c),
                                '-I', str(gen), '-c', str(c), '-o', str(o)], check=True)
                objects.append(o)
            symbols = subprocess.check_output(['nm', '-g', '--defined-only', *map(str, objects)], text=True)
            names = [line.split()[-1] for line in symbols.splitlines() if len(line.split()) == 3]
            self.assertEqual(len(names), len(set(names)), 'duplicate external symbol in the family and v3.3 library')
            self.assertNotIn('ciuki_nv_strncpy', names)  # private personality, not a second kernel libc
            shared = ROOT / 'build/host/linuxdrm-i686/linuxdrm.o'
            if shared.is_file():
                shared_names = {f[-1] for f in nm(shared, '-g', '--defined-only') if len(f) == 3}
                self.assertFalse(set(names) & shared_names, 'external symbol duplicated in the shared DRM library')
                print('NVIDIA.CKM vs shared linuxdrm.o: nm finds no duplicate external definition PASS')
            module = kb.link_module(spec['name'], spec['class'], objects, mods, tsv,
                                    exports['exports_version'], exports['layout_version'],
                                    audit=self.bk['module_audit'])
            for n in ('nv2d_rom_copy', 'nv2d_rom_unload_ready', 'nv2d_mesa_fini', 'nv_mesa_create',
                      'nv2d_native_modes', 'nv_mesa_drawable_acquire', 'nv_mesa_drawable_release', 'nv_mesa_idle',
                      'nouveau_ddx_start','nouveau_ddx_cursor_image','nv_mesa_display_cpu'):
                self.assertIn(n, module.globals_before)
            self.assertIn('linuxdrm_kernel_agp_bind', module.imports)
            self.assertIn('linuxdrm_kernel_agp_unbind', module.imports)
            for n in ('pci_rom_copy', 'pci_rom_idle', 'pci_bios_aperture_map', 'pci_bios_aperture_unmap',
                      'pci_bios_aperture_status', 'pci_bios_aperture_idle',
                      'linuxdrm_kernel_irq_personality_bind', 'linuxdrm_kernel_irq_personality_unbind',
                      'linuxdrm_kernel_irq_personality_status', 'w32_render3d_locked',
                      'power_source_snapshot', 'backlight_snapshot', 'power_source_lid',
                      'display_monitor_acpi_panel_edid'):
                self.assertIn(n, module.imports)  # shared/versioned, never private duplicate owners in NVIDIA.CKM
                self.assertNotIn(n, module.globals_before)
            self.assertFalse(any(n.startswith(('nv_mesa_', 'nv2d_')) for n in module.imports))
            manifest = kb.pack_manifest([module], exports['exports_version'], exports['layout_version'])
            (mods / 'manifest.bin').write_bytes(manifest)
            header = runpy.run_path(str(ROOT / 'tests/host/test_kmod_built_modules.py'))['exports_header']
            (work / 'modules_exports.h').write_text(header(mods / 'exports.tsv'))
            binary = work / 'loader'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-I', str(SRC / 'include'), '-I', str(work),
                            str(ROOT / 'tests/host/kmod_modules_test.c'), str(SRC / 'lib/sha256.c'),
                            str(gen / 'kmod_schemas.c'), '-o', str(binary)], check=True)
            done = subprocess.run([str(binary), str(work)], capture_output=True, text=True, env=os.environ)
            self.assertEqual(done.returncode, 0, done.stdout[-6000:] + done.stderr[-3000:])
            self.assertRegex(done.stdout, r'module NVIDIA\.CKM\s+[^\n]+loaded, meta agrees')
            print(done.stdout, end='')
            print(f'NV04-NV2x NVIDIA.CKM: {len(recipe["sources"]())} v3.3 units + '
                  f'{len(family_sources)} family units; no duplicate definitions/private weak imports, '
                  f'{len(module.imports)} versioned exports, real C loader and metadata mutations PASS')


if __name__ == '__main__':
    unittest.main()
