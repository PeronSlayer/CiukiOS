"""Sequential host-only protocol/lifecycle evidence; no image or guest.

UBSan by default. CIUKI_VMWARESVGA_ASAN=1 adds ASan with default leak detection.
"""
from pathlib import Path
import importlib.util
import hashlib
import os
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
DRIVER = ROOT / 'src/kernel/drivers/video/vmwaresvga'


class SvgaTests(unittest.TestCase):
    def test_import_pin(self):
        # Exclude only CiukiOS's two-line origin comment, then compare the
        # exact upstream Git blob. The fixture needs no downloaded checkout.
        header = (DRIVER / 'svga_reg.h').read_bytes().split(b'\n', 2)[2]
        blob = b'blob ' + str(len(header)).encode() + b'\0' + header
        self.assertEqual(hashlib.sha1(blob).hexdigest(), '0e1aa17b9bf7b5c3f890582dacf7fa39c537bba6')

    def run_host(self, fixture, extra=()):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='vmwaresvga-', dir=folder) as tmp:
            binary = Path(tmp) / 'test'
            sanitizer = 'address,undefined' if os.environ.get('CIUKI_VMWARESVGA_ASAN') else 'undefined'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=' + sanitizer, '-fno-sanitize-recover=undefined',
                '-I', str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host' / fixture),
                str(DRIVER / 'engine.c'), str(ROOT / 'src/kernel/drivers/video/swdib.c'),
                *extra, str(ROOT/'tests/host/display_driver_stubs.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_engine(self):
        self.run_host('vmwaresvga_engine_test.c')

    def test_measure(self):
        # fx-svga round 3 (decision S11.3, measured): engine.c's device work
        # per 2D operation, beside test_vmware_ddx.py's owner measurement.
        self.run_host('vmwaresvga_measure_test.c')

    def test_registry_lifecycle(self):
        self.run_host('vmwaresvga_driver_test.c', [str(ROOT / 'src/kernel/drivers/video/registry.c')])

    def test_vmwgfx_owner(self):
        # fx-svga round 4: the SVGA II 3D owner on the complete stack
        # (vmwgfx_owner.c) behind the real render3d DRM framework and the
        # real linuxdrm adapter, the vmwgfx seam faked at its boundary;
        # ASan+UBSan, three processes (the lost cases end the module).
        video = ROOT / 'src/kernel/drivers/video'
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='vmwgfx-owner-', dir=folder) as tmp:
            binary = Path(tmp) / 'test'
            subprocess.run(['clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host/vmwgfx_owner_test.c'),
                str(video / 'vmwaresvga/vmwgfx_owner.c'), str(video / 'linuxdrm/adapter.c'), str(video / 'drm/drm.c'),
                str(video / 'render3d.c'), str(video / 'render3d_scalar.c'), '-o', str(binary)], check=True)
            for mode in ([], ['lost-destroy'], ['lost-present'], ['window'], ['convert']):   # window: round 24; convert: round 26
                subprocess.run([str(binary), *mode], check=True)
        # The family number the owner reports is the Gallium module's.
        gallium = (ROOT / 'sdk/gallium/ciuki_gallium.h').read_text()
        owner = (video / 'vmwaresvga/vmwgfx_owner.h').read_text()
        import re
        self.assertEqual(re.search(r'#define CG_FAMILY_SVGA\s+(\d+)u', gallium)[1],
                         re.search(r'#define VMSVGA_GALLIUM_FAMILY (\d+)u', owner)[1])

    def test_target_units(self):
        spec = importlib.util.spec_from_file_location('svga_kernel_flags', ROOT / 'scripts/build_kernel.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        sources = [DRIVER / name for name in ('engine.c', 'driver.c', 'io.c', 'ddx.c', 'vmwgfx_owner.c')]
        sources += [ROOT / 'src/kernel/drivers/video/linuxdrm' / name for name in ('adapter.c', 'kernel.c')]
        sources += [ROOT / 'src/kernel/drivers/video/registry.c', ROOT / 'src/kernel/core/hardware_check.c']
        with tempfile.TemporaryDirectory(prefix='vmwaresvga-target-', dir=folder) as tmp:
            for source in sources:
                subprocess.run(['clang', *module.CFLAGS, '-I', str(ROOT / 'src/kernel/include'),
                    '-c', str(source), '-o', str(Path(tmp) / (source.stem + '.o'))], check=True)
        builder = (ROOT / 'scripts/build_kernel.py').read_text()
        for name in ('engine.c', 'driver.c', 'io.c', 'ddx.c'):
            self.assertIn('"vmwaresvga/' + name + '"', builder)
        # fx-svga round 3: the DDX port object and the vmwgfx port object are
        # linked (decision S11.8), the latter with its caller (driver.c).
        # fx-xddxinteg round 5: the VMware DDX is one of the native ports of
        # the kernel's one X server object (xddx_ports.o, link_ports).
        self.assertIn('"drivers/video/vmwaresvga/ddx/build.py"', builder)
        # fx-kmod K2 (docs/design/kernel-modules.md KM1, section 5 K2): the family is VMSVGA.CKM:
        # its sources, the VMware DDX port recipe and the staged vmwgfx object are the module's
        # (scripts/build_kernel.py MODULES), and the kernel builds no native DDX port any more.
        vmsvga = next(m for m in module.MODULES if m['name'] == 'VMSVGA.CKM')
        for name in ('engine.c', 'driver.c', 'io.c', 'ddx.c', 'vmwaresvga3d.c', 'vmwaresvga3d_owner.c',
                     'vmwgfx_owner.c', 'module.c'):
            self.assertIn('drivers/video/vmwaresvga/' + name, vmsvga['sources'])
        self.assertEqual(vmsvga['recipes'], ['drivers/video/vmwaresvga/ddx/build.py'])
        self.assertEqual(vmsvga['prebuilt'], ['vmwgfx'])
        self.assertIn('a native DDX port is built in: fx-kmod K2 puts every native port in its family\'s module', builder)
        self.assertIn('out["vmwgfx"] = vmwgfx["combine"](run, vmwgfx_objs, obj / "vmwgfx_port.o", linuxdrm[1])', builder)
        self.assertIn('vmw_port_preflight(', (DRIVER / 'driver.c').read_text())
        # fx-svga round 4: the shared layer's build step, vmwgfx combined
        # against its library symbols, the layer's kernel files and the 3D
        # owner in the direct list.
        self.assertIn('"drivers/video/linuxdrm/build.py"', builder)
        self.assertIn('"vmwaresvga/vmwgfx_owner.c"', builder)
        # fx-gpuplat round 6: the kernel firmware hook (N6) beside them;
        # fx-gpunv review r1: the shared stolen-memory answer (stolen_kernel.c).
        # Each kernel file of the layer is checked in the direct list itself,
        # so another lane's addition to the same list does not break the check.
        direct = re.search(r'\[SRC / "drivers/video/linuxdrm" / name for name in \(([^)]*)\)\]', builder)
        self.assertTrue(direct, 'the linuxdrm kernel files in the direct list')
        for name in ('adapter.c', 'kernel.c', 'irq_kernel.c', 'firmware_kernel.c', 'agp_kernel.c', 'stolen_kernel.c',
                     'native_ddx.c', 'native_vm_kernel.c'):
            self.assertIn('"%s"' % name, direct.group(1))
        # fx-intelops round 3: the kernel BO VM (native_vm_kernel.c) last.
        self.assertLess(direct.group(1).index('"native_ddx.c"'),
                        direct.group(1).index('"native_vm_kernel.c"'))
        self.assertTrue(direct.group(1).rstrip().endswith('"native_vm_kernel.c"'))


if __name__ == '__main__':
    unittest.main()
