#!/usr/bin/env python3
"""fx-gpuhist source recovery, whole-driver compilation and primitive gate.

No H1, image, guest, network or environment sanitizer override. Executables
cover real ViRGE/Trident GL primitives and Mesa fallbacks, not a runtime GPU
owner or WGL.
"""
from pathlib import Path
import hashlib
import json
import re
import runpy
import subprocess
import sys
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
RECIPE = runpy.run_path(str(ROOT / 'sdk/mesa-historical/build.py'))
MESA = ROOT / 'third_party/mesa-6.5.3-historical'
DRM = ROOT / 'third_party/historical-dri1-drm'
DDX = ROOT / 'third_party/historical-dri1-ddx'
UTAH = ROOT / 'third_party/utah-glx-historical'
# External symbols of the five upstream-built nv units (nv/Makefile.in SRCS),
# measured against the matching Mesa 3.2 / serverglx tree of the same archive.
UTAH_EXTERNALS = sorted((
    'GLXCreateImage GLXProcs XSMesa XSMesaDestroyBuffer XSMesaInitVisuals __vislist calloc cos dlerror '
    'dlsym exp fputs free frexp gl_Viewport gl_create_context gl_destroy_context gl_make_current glxsym '
    'sprintf sqrt stderr xsmesa_color_to_pixel xsmesa_setup_DD_pointers').split())


class HistoricalGPU(unittest.TestCase):
    def test_physical_display_owner(self):
        """Actual driver boundary; modeled transaction/native/PCI providers.

        No unresolved imports are hidden. The actual shared transaction's
        original-native and exhaustive rollback tests run independently.
        """
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='gpuhist-physical-', dir=parent) as temp:
            for family, defines in (('s3v', ['-DGPUHIST_PHYSICAL_S3V']),
                                    ('s3v-no-master', ['-DGPUHIST_PHYSICAL_S3V', '-DGPUHIST_PHYSICAL_NO_MASTER']),
                                    ('trident', [])):
                binary = Path(temp) / family
                subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                                '-Wno-unused-parameter', '-fsanitize=address,undefined',
                                '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                                '-Wl,--gc-sections', '-I', str(ROOT / 'src/kernel/include'), *defines,
                                str(ROOT / 'tests/host/gpuhist_physical_owner_test.c'),
                                '-o', str(binary)], check=True)
                subprocess.run([str(binary)], check=True, timeout=60)

    def test_family_module_composition(self):
        """Actual K2 recipe/exports/CKM checks for both recovered families.

        No kernel or image build, no i386 execution. Original included .c
        and both original DDXes survive without section GC. The other three
        families carry their recovered DDX; absent renderers are not invented.
        """
        kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        recipe = runpy.run_path(str(ROOT / 'src/kernel/drivers/video/historical/module_build.py'))
        modules = {m['name']: m for m in kernel['MODULES']}
        for name, family in (('S3.CKM', 's3virge'), ('TRIDENT.CKM', 'trident'),
                             ('RIVA128.CKM', 'riva128'), ('INTEL.CKM', 'i740'), ('SIS.CKM', 'sis')):
            self.assertIn(f'drivers/video/{family}/build.py', modules[name]['recipes'])
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='gpuhist-k2-', dir=parent) as temp:
            out = Path(temp)
            shared = kernel['xddx_server_objects'](out)
            symbols = set()
            for obj in shared:
                strong = RECIPE['strong_symbols'](obj)
                self.assertFalse(symbols & strong, ('shared duplicate', symbols & strong))
                symbols |= strong
            self.assertIn('gpuhist_DRICreateContext', symbols)
            self.assertIn('dri1_dma_open', symbols)
            self.assertIn('gpuhist_dma_pool_alloc', symbols)
            self.assertTrue({'gpuhist_dri_owner_open', 'gpuhist_dri_owner_close',
                             'gpuhist_dri_owner_references'} <= symbols)
            exports_recipe = runpy.run_path(str(ROOT / 'scripts/kmod_exports.py'))
            retained = exports_recipe['library_exports'](kernel['library_specs'](out, None),
                {'gpuhist_dri_owner_open', 'gpuhist_dri_owner_close',
                 'xddx_fbman_hold', 'xddx_fbman_release'})
            self.assertEqual(retained[0]['exports']['gpuhist_dri_owner_open']['retains'],
                             ('gpuhist_dri_owner', 'gpuhist_dri_owner_close'))
            self.assertEqual(retained[0]['exports']['xddx_fbman_hold']['retains'],
                             ('xddx', 'xddx_fbman_release'))
            retained_out = out / 'retained-exports'
            marked = exports_recipe['generate'](retained_out, retained_out / 'exports.tsv',
                kernel['CFLAGS'], ['-I', str(ROOT / 'src/kernel/include')], kernel['KERNEL_LIBC'],
                libraries=retained)
            self.assertIn('gpuhist_dri_owner_references', marked['scanners'])
            self.assertIn('xddx_references', marked['scanners'])
            prebuilt = {}
            for family in ('s3v', 'trident'):
                obj = recipe['build'](out / family, kernel['CFLAGS'], family=family)
                before = obj.read_bytes()
                self.assertEqual(recipe['build'](out / family, kernel['CFLAGS'], family=family).read_bytes(),
                                 before, 'rebuilding an existing output must be deterministic')
                names = RECIPE['strong_symbols'](obj)
                self.assertFalse(names & symbols, ('family/shared duplicate', names & symbols))
                symbols |= names
                self.assertFalse(any(n.startswith('dri1_dma_') for n in names))
                assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
                self.assertEqual(kernel['audit_disassembly'](assembly, {}), [])
                self.assertIn(f'gpuhist_{family.upper() if family == "trident" else "S3V"}DRIScreenInit', names)
                self.assertTrue({f'gpuhist_{family}_native_attach',
                                 f'gpuhist_{family}_native_detach',
                                 f'gpuhist_{family}_native_prepare',
                                 f'gpuhist_{family}_native_release',
                                 f'gpuhist_{family}_native_matches'} <= names)
                if family == 's3v':
                    self.assertTrue({'gpuhist_s3v_dma_open', 'gpuhist_s3v_dma_submit',
                                     'gpuhist_s3v_dma_reclaim', 'gpuhist_s3v_owner_family'} <= names)
                prebuilt['historical_' + family] = obj
            identity = dict(id='gpuhist-host', hex='00000000', version='test', full='test',
                            epoch=0, number=0, dirty=True)
            result = kernel['build_modules'](out, out, identity,
                modules=[modules[n] for n in ('S3.CKM', 'TRIDENT.CKM')], prebuilt=prebuilt)
            self.assertEqual(len(result['modules']), 2)
            for module, family, prefix in (('S3', 's3virge', 's3virge'), ('TRIDENT', 'trident', 'trident')):
                physical = out / 'kmod' / module / (family + '_driver.o')
                names = RECIPE['strong_symbols'](physical)
                self.assertTrue({prefix + '_dri_' + n for n in ('describe', 'open', 'open_native', 'close', 'live', 'current')} <= names)
                undefined = {line.split()[-1] for line in subprocess.check_output(
                    ['nm', '-u', str(physical)], text=True).splitlines() if line.split()}
                self.assertTrue({'gpuhist_dri_owner_open', 'gpuhist_dri_owner_close'} <= undefined)
                assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(physical)], text=True)
                self.assertEqual(kernel['audit_disassembly'](assembly, {}), [])
            xddx = runpy.run_path(str(ROOT / 'src/kernel/drivers/video/xddx/build.py'))
            xddx['link_server'](kernel['run'], shared, result['libraries']['xserver'], out / 'server.o',
                allowed=xddx['ALLOWED_UNDEFINED'] | {'dri1_queue_seen', 'dri1_queue_sleep',
                                                    'linuxdrm_kernel_platform'})
            # Run the actual C module loader as well as the packager; no
            # execution of module/i386 code and no sanitizer override here.
            fixture = runpy.run_path(str(ROOT / 'tests/host/test_kmod_built_modules.py'))
            (out / 'modules_exports.h').write_text(fixture['exports_header'](out / 'modules/exports.tsv'))
            binary = out / 'loader'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(out),
                            str(ROOT / 'tests/host/kmod_modules_test.c'), str(ROOT / 'src/kernel/lib/sha256.c'),
                            str(out / 'kmod-generated/kmod_schemas.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary), str(out)], check=True, timeout=60)
            print('Historical K2: actual S3/TRIDENT CKM packaging, versioned imports, '
                  'one shared server/core, nm no duplicates, i686/no-FPU PASS', flush=True)

    def test_retained_resource_pins(self):
        """Real shared DMA pin lifetime; backing and hardware providers modeled."""
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='gpuhist-resource-pins-', dir=parent) as temp:
            binary = Path(temp) / 'pins'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-fno-omit-frame-pointer', '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'src/kernel/drivers/video/drm/dri1_dma.c'),
                            str(ROOT / 'src/kernel/drivers/video/drm/dri1_irq.c'),
                            str(ROOT / 'tests/host/gpuhist_resource_pins_test.c'),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=60)

    def test_shared_dma_pool(self):
        """Real DRI1 storage/rollback over the shared page-service seam.

        The lower allocator and hardware owner are models; the pool, core,
        retirement and target objects are the production implementation.
        """
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        historical = ROOT / 'src/kernel/drivers/video/historical'
        sources = [historical / 'dma_pool.c', historical.parent / 'drm/dri1_dma.c',
                   historical.parent / 'drm/dri1_irq.c']
        kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        with tempfile.TemporaryDirectory(prefix='gpuhist-dma-pool-', dir=parent) as temp:
            out = Path(temp)
            flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-fno-omit-frame-pointer', '-I', str(ROOT / 'src/kernel/include')]
            binary = out / 'pool'
            subprocess.run(['clang', *flags, *map(str, sources),
                            str(ROOT / 'tests/host/gpuhist_dma_pool_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=60)
            obj = out / 'pool.o'
            subprocess.run(['clang', *kernel['CFLAGS'],
                            '-I', str(historical.parent / 'xddx/include/libc'),
                            '-I', str(ROOT / 'src/kernel/include'),
                            '-c', str(sources[0]), '-o', str(obj)], check=True)
            assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
            self.assertEqual(kernel['audit_disassembly'](assembly, {}), [])
            self.assertIn('lock', assembly)  # the actual no-SIMD publication barrier
            undefined = {line.split()[-1] for line in subprocess.check_output(
                ['nm', '-u', str(obj)], text=True).splitlines() if line.split()}
            self.assertLessEqual(undefined, {'linuxdrm_kernel_platform', 'memset',
                                            '__stack_chk_guard', '__stack_chk_fail'})
            self.assertIn('linuxdrm_kernel_platform', undefined)
            print('Historical DMA pool: real core rollback/retention, aligned shared pinned runs, '
                  'bounded publication, ASan/UBSan and i686/no-FPU PASS', flush=True)

    def test_copied_file_transport(self):
        """Real file/magic/server/core/Trident path, modeled user address space.

        The copy callback refuses every kernel alias; this gate exercises
        the boundary that a production drm_user_copy actually implements.
        No public ABI, physical I/O or i386 execution.
        """
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        historical = ROOT / 'src/kernel/drivers/video/historical'
        sources = [historical / 'dri_transport.c', historical / 'trident_submit.c',
                   historical / 'trident_verify.c', historical / 'trident_xp_verify.c', historical / 'trident_xp_dma.c',
                   historical.parent / 'drm/dri1_dma.c',
                   historical.parent / 'drm/dri1_server.c', historical.parent / 'drm/dri1_irq.c']
        kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        with tempfile.TemporaryDirectory(prefix='gpuhist-file-transport-', dir=parent) as temp:
            out = Path(temp)
            flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-fno-omit-frame-pointer', '-I', str(ROOT / 'src/kernel/include')]
            binary = out / 'transport'
            subprocess.run(['clang', *flags, *map(str, sources),
                            str(ROOT / 'sdk/mesa-historical/trident_render.c'),
                            str(ROOT / 'tests/host/gpuhist_dri_transport_test.c'),
                            '-lm', '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=60)
            symbols, imports = set(), set()
            for index, source in enumerate(sources):
                obj = out / f'target-{index}.o'
                subprocess.run(['clang', *kernel['CFLAGS'],
                                '-I', str(historical.parent / 'xddx/include/libc'),
                                '-I', str(ROOT / 'src/kernel/include'),
                                '-c', str(source), '-o', str(obj)], check=True)
                exports = RECIPE['strong_symbols'](obj)
                self.assertFalse(symbols & exports, ('transport/core duplicate', symbols & exports))
                symbols |= exports
                imports |= {line.split()[-1] for line in subprocess.check_output(
                    ['nm', '-u', str(obj)], text=True).splitlines() if line.split()}
                assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
                self.assertEqual(kernel['audit_disassembly'](assembly, {}), [])
            self.assertIn('gpuhist_dri_transport_upload', symbols)
            self.assertLessEqual(imports - symbols, {'memcpy', 'memset', 'memcmp', 'strcmp', 'strlen',
                                                    '__stack_chk_guard', '__stack_chk_fail'})
            print('Historical copied transport: ASan/UBSan, real server/DMA/Trident, '
                  'nm closure and canonical i686/no-FPU PASS', flush=True)

    def test_trident_shared_submission(self):
        """Real context ownership and shared DMA core, modeled outer owner.

        Every original client packet is copied/verified before the modeled
        register writes. No H1, image or physical device is executed.
        """
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        historical = ROOT / 'src/kernel/drivers/video/historical'
        sources = [ROOT / 'src/kernel/drivers/video/historical/trident_submit.c', historical / 'trident_verify.c',
                   historical / 'trident_xp_verify.c', historical / 'trident_xp_dma.c',
                   historical.parent / 'drm/dri1_dma.c', historical.parent / 'drm/dri1_server.c',
                   historical.parent / 'drm/dri1_irq.c']
        kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        with tempfile.TemporaryDirectory(prefix='gpuhist-trident-submit-', dir=parent) as temp:
            out = Path(temp)
            flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-fno-omit-frame-pointer', '-I', str(ROOT / 'src/kernel/include')]
            binary = out / 'submit'
            subprocess.run(['clang', *flags, *map(str, sources),
                            str(ROOT / 'sdk/mesa-historical/trident_render.c'),
                            str(ROOT / 'tests/host/gpuhist_trident_submit_test.c'),
                            '-lm', '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=60)
            symbols, imports = set(), set()
            for index, source in enumerate(sources):
                obj = out / f'target-{index}.o'
                subprocess.run(['clang', *kernel['CFLAGS'],
                                '-I', str(historical.parent / 'xddx/include/libc'),
                                '-I', str(ROOT / 'src/kernel/include'),
                                '-c', str(source), '-o', str(obj)], check=True)
                exports = RECIPE['strong_symbols'](obj)
                self.assertFalse(symbols & exports, ('Trident/core duplicate', symbols & exports))
                symbols |= exports
                imports |= {line.split()[-1] for line in subprocess.check_output(
                    ['nm', '-u', str(obj)], text=True).splitlines() if line.split()}
                assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
                self.assertEqual(kernel['audit_disassembly'](assembly, {}), [])
            self.assertIn('gpuhist_trident_dma_submit', symbols)
            self.assertLessEqual(imports - symbols, {'memcpy', 'memset', 'memcmp', 'strcmp', 'strlen',
                                                    '__stack_chk_guard', '__stack_chk_fail'})
            print('Trident submission: shared DMA/context core, ASan/UBSan, '
                  'nm closure and canonical i686/no-FPU PASS', flush=True)

    def test_native_dri_device_binding(self):
        """Original server -> all actual imports -> shared DMA/SAREA core.

        Only the outer kernel owner/platform is modeled. No test-defined
        DRM functions, client-granted fd authority, raw VRAM MAP or section
        GC; the fixture must never execute a GPU write.
        """
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        historical = ROOT / 'src/kernel/drivers/video/historical'
        xddx = runpy.run_path(str(historical.parent / 'xddx/build.py'))
        generator = runpy.run_path(str(historical / 'dri_server.py'))
        kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        with tempfile.TemporaryDirectory(prefix='gpuhist-native-dri-', dir=parent) as temp:
            out = Path(temp)
            view = generator['generate'](out, native_backend=True)
            trident_ddx = generator['generate_trident'](view)
            s3v_ddx = generator['generate_s3v'](view)
            dma_recipe = runpy.run_path(str(historical / 'build.py'))
            flags = ['-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                     '-I', str(view), '-I', str(historical),
                     '-I', str(ROOT / 'src/kernel/include'), *xddx['includes']([], False)]
            sources = [view / name for name in ('dri.c', 'xf86dri.c', 'drimodule.c')]
            sources += [historical / 'dri_frontend.c', historical / 'dri_transport.c',
                        historical / 'dri_owner.c', historical / 'dma_pool.c',
                        historical / 'trident_submit.c', historical / 'trident_verify.c',
                        historical / 'trident_xp_verify.c', historical / 'trident_xp_dma.c',
                        ROOT / 'src/kernel/drivers/video/historical/dri_backend.c',
                        ROOT / 'src/kernel/drivers/video/drm/dri1_server.c', historical.parent / 'drm/dri1_dma.c',
                        historical.parent / 'drm/dri1_irq.c', trident_ddx,
                        ROOT / 'src/kernel/drivers/video/historical/trident_ddx.c',
                        s3v_ddx, ROOT / 'src/kernel/drivers/video/historical/s3v_ddx.c']
            objects, symbols = [], set()
            for index, source in enumerate([*sources, *xddx['SHARED']]):
                obj = out / f'native-{index}.o'
                compile_flags = flags if index < len(sources) else flags[:6] + xddx['includes']([], False)
                diagnostics = ['-Wall', '-Wextra', '-Werror'] if 3 <= index < len(sources) and source not in (trident_ddx, s3v_ddx) else ['-Wno-everything']
                subprocess.run(['clang', *compile_flags, *diagnostics, '-c', str(source), '-o', str(obj)], check=True)
                exports = {n for n in RECIPE['strong_symbols'](obj) if not n.startswith('__odr_asan_gen_')}
                self.assertFalse(symbols & exports, ('DRI/native duplicate', symbols & exports))
                symbols |= exports
                objects.append(obj)
            # Original DMA .c inclusion is built exactly once, localized by
            # its recipe. The common core above is the only linked instance.
            dma_out = out / 'dma-native'
            dma_out.mkdir()
            _, dma_module = dma_recipe['build'](dma_out, flags)
            exports = {n for n in RECIPE['strong_symbols'](dma_module) if not n.startswith('__odr_asan_gen_')}
            self.assertFalse(symbols & exports, ('DRI/DMA duplicate', symbols & exports))
            objects.append(dma_module)
            binary = out / 'native-dri'
            subprocess.run(['clang', *flags, '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'tests/host/gpuhist_dri_backend_test.c'),
                            str(ROOT / 'tests/host/gpuhist_dri_backend_device.c'),
                            str(ROOT / 'tests/host/gpuhist_dri_owner_test.c'),
                            str(ROOT / 'tests/host/gpuhist_dri_owner_native_test.c'),
                            str(ROOT / 'src/kernel/drivers/video/historical/trident_3d_owner.c'),
                            str(ROOT / 'src/kernel/drivers/video/historical/trident_layout.c'),
                            str(ROOT / 'src/kernel/drivers/video/historical/dri_alias.c'),
                            *map(str, objects), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=60)
            target_symbols = set()
            for index, source in enumerate(sources):
                obj = out / f'target-{index}.o'
                subprocess.run(['clang', *kernel['CFLAGS'], '-Wno-everything',
                                '-I', str(view), '-I', str(historical), *xddx['includes']([], True),
                                '-I', str(ROOT / 'src/kernel/include'), '-c', str(source),
                                '-o', str(obj)], check=True)
                exports = RECIPE['strong_symbols'](obj)
                self.assertFalse(target_symbols & exports)
                target_symbols |= exports
                assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
                self.assertEqual(kernel['audit_disassembly'](assembly, {}), [])
            self.assertEqual(len([n for n in target_symbols if n.startswith('gpuhist_drm')]), 28)
            print('Actual 28-import DRI1 device binding: ASan/UBSan, nm no duplicates, '
                  'whole-server no-GC link, canonical i686/no-FPU PASS', flush=True)

    def test_whole_historical_dri_server(self):
        """Three complete original units, native frontend, explicit DRM model.

        This does not register a GPU provider or turn modeled fd 17 into a
        runtime device. No section GC hides missing original definitions.
        """
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        historical = ROOT / 'src/kernel/drivers/video/historical'
        xddx = runpy.run_path(str(historical.parent / 'xddx/build.py'))
        generator = runpy.run_path(str(historical / 'dri_server.py'))
        kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        with tempfile.TemporaryDirectory(prefix='gpuhist-dri-', dir=parent) as temp:
            out = Path(temp)
            view = generator['generate'](out)
            native_flags = ['-std=gnu99', '-O1', '-g', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                            *xddx['includes']([], False)]
            flags = ['-I', str(view), '-I', str(historical), *native_flags]
            modules, symbols = [], set()
            sources = [view / name for name in ('dri.c', 'xf86dri.c', 'drimodule.c')]
            sources.append(ROOT / 'src/kernel/drivers/video/historical/dri_frontend.c')
            for index, source in enumerate(sources):
                module = out / f'dri-{index}.o'
                subprocess.run(['clang', *flags, '-c', str(source), '-o', str(module)], check=True)
                exports = {n for n in RECIPE['strong_symbols'](module) if not n.startswith('__odr_asan_gen_')}
                self.assertFalse(symbols & exports, ('DRI duplicate', symbols & exports))
                symbols |= exports
                modules.append(module)
            self.assertTrue(all(name.startswith('gpuhist_') for name in symbols), symbols)
            self.assertIn('gpuhist_XFree86DRIExtensionInit', symbols)
            self.assertIn('gpuhist_driModuleData', symbols)
            for name in ('ScreenInit', 'FinishScreenInit', 'CloseScreen', 'CreateContext',
                         'DestroyContext', 'CreateDrawable', 'DestroyDrawable', 'GetDrawableInfo',
                         'OpenFullScreen', 'CloseFullScreen', 'SwapContext', 'WindowExposures',
                         'ClipNotify', 'CopyWindow', 'ValidateTree', 'PostValidateTree'):
                self.assertIn('gpuhist_DRI' + name, symbols)
            objects = list(modules)
            all_symbols = set(symbols)
            for index, source in enumerate(xddx['SHARED']):
                obj = out / f'native-{index}.o'
                subprocess.run(['clang', *native_flags, '-Wno-everything', '-c', str(source), '-o', str(obj)], check=True)
                # fx-intelops rounds 5-6: the shared server also defines libdrm 2.4.110 xf86drm.c's legacy
                # calls (xddx/drm_legacy.c) and 1.7.7 dri.c's drmInstallSIGIOHandler/drmRemoveSIGIOHandler
                # (xddx/dri.c), so the model takes precedence over every xddx unit's drm* definitions.
                if source.parent.name == 'xddx':
                    # The server's libdrm personality (xddx/drm.c, fx-ddxnouveau) serves the current DDX drivers;
                    # this test's explicit DRM model (gpuhist_dri_server_test.c) stands in for the device the
                    # original dri.c opens, so the model's drm* entry points take precedence here. In the image
                    # the historical modules call their localized gpuhist_drm* backend instead (dri_backend.c).
                    entries = [n for n in RECIPE['strong_symbols'](obj) if n.startswith('drm')]
                    subprocess.run(['llvm-objcopy', *(f'--weaken-symbol={n}' for n in entries), str(obj)], check=True)
                native_symbols = RECIPE['strong_symbols'](obj)
                self.assertFalse(all_symbols & native_symbols, ('DRI/native duplicate', all_symbols & native_symbols))
                all_symbols |= native_symbols
                objects.append(obj)
            binary = out / 'dri-server'
            subprocess.run(['clang', *flags, '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'tests/host/gpuhist_dri_server_test.c'),
                            *map(str, objects), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=60)
            target_symbols = set()
            for index, source in enumerate(sources):
                target = out / f'dri-i686-{index}.o'
                subprocess.run(['clang', *kernel['CFLAGS'], '-Wno-everything', '-I', str(view),
                                '-I', str(historical), *xddx['includes']([], True),
                                '-I', str(ROOT / 'src/kernel/include'), '-c', str(source),
                                '-o', str(target)], check=True)
                assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(target)], text=True)
                self.assertEqual(kernel['audit_disassembly'](assembly, {}), [])
                exports = RECIPE['strong_symbols'](target)
                self.assertFalse(target_symbols & exports)
                target_symbols |= exports
            self.assertEqual(target_symbols, symbols)
            print(f'Whole original DRI server: {len(symbols)} exports, nm no duplicates, '
                  'no-section-GC link and canonical i686/no-FPU PASS', flush=True)

    def test_trident_i1_scene(self):
        """fx-tridentxp: documented i1 Z/alpha/texture grammar, builder -> verifier -> chip model."""
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='gpuhist-i1scene-', dir=parent) as temp:
            out = Path(temp)
            flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-fno-omit-frame-pointer', '-I', str(ROOT / 'src/kernel/include')]
            binary = out / 'i1scene'
            subprocess.run(['clang', *flags,
                            str(ROOT / 'src/kernel/drivers/video/historical/trident_verify.c'),
                            str(ROOT / 'sdk/mesa-historical/trident_render.c'),
                            str(ROOT / 'tests/host/gpuhist_trident_i1scene_test.c'),
                            '-lm', '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=120)

    def test_trident_xp_scene(self):
        """fx-tridentxp round 2: Blade XP command-DMA grammar, builder -> kernel verifier -> executor -> chip model,
        mutation sweep, and the new kernel units as canonical i686 without FPU/SIMD."""
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        historical = ROOT / 'src/kernel/drivers/video/historical'
        with tempfile.TemporaryDirectory(prefix='gpuhist-xpscene-', dir=parent) as temp:
            out = Path(temp)
            flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-fno-omit-frame-pointer', '-I', str(ROOT / 'src/kernel/include')]
            binary = out / 'xpscene'
            subprocess.run(['clang', *flags, str(historical / 'trident_xp_verify.c'),
                            str(historical / 'trident_xp_dma.c'),
                            str(ROOT / 'sdk/mesa-historical/trident_xp.c'),
                            str(ROOT / 'tests/host/gpuhist_trident_xpscene_test.c'),
                            '-lm', '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=600)
            kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
            for name, symbols in (('trident_xp_verify.c', {'gpuhist_trident_xp_verify', 'gpuhist_trident_xp_record_words'}),
                                  ('trident_xp_dma.c', {'gpuhist_trident_xp_idle', 'gpuhist_trident_xp_submit'})):
                obj = out / (name + '.o')
                subprocess.run(['clang', *kernel['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'),
                                '-c', str(historical / name), '-o', str(obj)], check=True)
                self.assertEqual(RECIPE['strong_symbols'](obj), symbols)
                assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
                self.assertEqual(kernel['audit_disassembly'](assembly, {}), [], name)
                self.assertFalse(re.search(r'\b(?:xmm\d+|mm[0-7]|st\([0-7]\)|fld\w*|fst\w*|fadd\w*|fmul\w*)\b', assembly))
            print('Trident XP command-DMA units: canonical i686, no FPU/SIMD PASS', flush=True)

    def test_trident_unified_owner(self):
        """fx-tridentxp round 3: ONE Trident owner for every 3D chip. The real owner providers on the real DRI1
        core with the Blade pair executor and the XP command-DMA submission (independent XP chip model), and every
        unit of the Trident 3D path (owner, submissions, frontend, session glue, wired driver) as canonical i686."""
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        video = ROOT / 'src/kernel/drivers/video'
        historical = video / 'historical'
        with tempfile.TemporaryDirectory(prefix='gpuhist-tridentowner-', dir=parent) as temp:
            out = Path(temp)
            flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-fno-omit-frame-pointer', '-I', str(ROOT / 'src/kernel/include')]
            binary = out / 'owner'
            subprocess.run(['clang', *flags, *(str(historical / n) for n in (
                                'trident_3d_owner.c', 'trident_layout.c', 'dri_alias.c', 'trident_submit.c',
                                'trident_verify.c', 'trident_xp_verify.c', 'trident_xp_dma.c')),
                            str(video / 'drm/dri1_dma.c'), str(video / 'drm/dri1_server.c'),
                            str(video / 'drm/dri1_irq.c'),
                            str(ROOT / 'sdk/mesa-historical/trident_render.c'),
                            str(ROOT / 'sdk/mesa-historical/trident_xp.c'),
                            str(ROOT / 'tests/host/gpuhist_trident_unified_test.c'),
                            '-lm', '-o', str(binary)], check=True)
            done = subprocess.run([str(binary)], text=True, capture_output=True, timeout=600)
            sys.stdout.write(done.stdout[-4000:])
            sys.stderr.write(done.stderr[-4000:])
            self.assertEqual(done.returncode, 0)
            self.assertIn('gpuhist_trident_unified_test PASS', done.stdout)
            kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
            for name in ('historical/trident_3d_owner.c', 'historical/trident_layout.c', 'historical/trident_submit.c',
                         'historical/trident_xp_dma.c', 'trident/trident_3d_drm.c', 'trident/dri_session.c',
                         'trident/driver.c'):
                obj = out / (Path(name).name + '.o')
                subprocess.run(['clang', *kernel['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'),
                                '-I', str(video / 'xddx/include/libc'), '-I', str(video),
                                '-c', str(video / name), '-o', str(obj)], check=True)
                assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
                self.assertEqual(kernel['audit_disassembly'](assembly, {}), [], name)
            print('Trident unified owner: ASan/UBSan owner+core+XP model test and canonical i686/no-FPU objects of '
                  'the owner, submissions, frontend, session glue and the wired driver PASS', flush=True)

    def test_trident_kernel_verifier(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='gpuhist-verifier-', dir=parent) as temp:
            out = Path(temp)
            source = ROOT / 'src/kernel/drivers/video/historical/trident_verify.c'
            flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-fno-omit-frame-pointer', '-I', str(ROOT / 'src/kernel/include')]
            binary = out / 'verifier'
            historical = ROOT / 'src/kernel/drivers/video/historical'
            subprocess.run(['clang', *flags, str(source),
                            str(historical / 'trident_3d_owner.c'), str(historical / 'trident_layout.c'),
                            str(historical / 'dri_alias.c'),
                            # fx-tridentxp round 7 (merge of gpuhist round 23): the unified owner's verify provider
                            # also calls the XP verifier
                            str(historical / 'trident_xp_verify.c'),
                            str(ROOT / 'sdk/mesa-historical/trident_render.c'),
                            str(ROOT / 'tests/host/gpuhist_trident_verify_test.c'),
                            '-lm', '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
            obj = out / 'trident_verify_i686.o'
            kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
            subprocess.run(['clang', *kernel['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'),
                            '-c', str(source), '-o', str(obj)], check=True)
            self.assertEqual(RECIPE['strong_symbols'](obj), {'gpuhist_trident_verify', 'gpuhist_trident_record_pairs'})
            imports = subprocess.check_output(['nm', '-u', str(obj)], text=True)
            self.assertLessEqual({line.split()[-1] for line in imports.splitlines()},
                                 {'__stack_chk_guard', '__stack_chk_fail'})
            assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
            self.assertFalse(re.search(r'\b(?:xmm\d+|mm[0-7]|st\([0-7]\)|fld\w*|fst\w*|fadd\w*|fmul\w*)\b', assembly))
            print('Trident kernel decoder: canonical i686, nm closure, no FPU/SIMD PASS', flush=True)

    def test_sources(self):
        for root in (MESA, DRM / 's3v', DRM / 'trident', DDX / 's3v', DDX / 'trident'):
            for line in (root / 'SHA256SUMS').read_text().splitlines():
                digest, name = line.split('  ', 1)
                self.assertEqual(hashlib.sha256((root / name).read_bytes()).hexdigest(), digest, name)
            self.assertTrue((root / 'NOTICE.txt').is_file())
            self.assertTrue((root / 'PATCHES.md').is_file())
        with tarfile.open(MESA / 'MesaLib-6.5.3.tar.gz') as archive:
            # Every exposed upstream file is an exact original archive member.
            for path in (MESA / 'upstream').rglob('*'):
                if path.is_file():
                    name = 'Mesa-6.5.3/' + path.relative_to(MESA / 'upstream').as_posix()
                    self.assertEqual(path.read_bytes(), archive.extractfile(name).read(), name)
            names = archive.getnames()
            for absent in ('i740', 'sis315', 'sis330'):
                self.assertFalse(any('/drivers/dri/' + absent + '/' in name for name in names))
        for root in (DRM / 's3v', DRM / 'trident', DDX / 's3v', DDX / 'trident'):
            manifest = json.loads((root / 'UPSTREAM.json').read_text())
            self.assertIsNone(manifest['original_release_archive'])
            with tarfile.open(root / manifest['snapshot_archive']) as archive:
                self.assertEqual(sorted(archive.getnames()), sorted(e['path'] for e in manifest['files']))
                for entry in manifest['files']:
                    data = (root / 'upstream' / entry['path']).read_bytes()
                    blob = b'blob ' + str(len(data)).encode() + b'\0' + data
                    self.assertEqual(hashlib.sha1(blob).hexdigest(), entry['git_blob'])
                    self.assertEqual(len(data), entry['size'])
                    self.assertEqual(data, archive.extractfile(entry['path']).read())
        print('Original Mesa archive, complete exposed drivers, DRM Git blobs and snapshots PASS', flush=True)

    def test_sis315_no_public_3d_grammar(self):
        """fx-sis315 (docs/design/gpu-historical-ports.md Rounds 17 and 18).

        Offline-checkable facts behind "no public source defines the SiS
        315/330 3D command grammar": the DDX switch for 315 DRI is off, the
        retained 2D/queue header only names a 3D function and flags, the
        Mesa 6.5.3 SiS client has no 315/XGI code. Round 18 derived the
        grammar from the vendor ICD (docs/design/sis315-3d-commands.md,
        tests/host/test_sis315.py); round 3 (lead decision 2026-11-28) admits
        the descriptor as R3D_UNQUALIFIED with the 3D attempt file guarding 3D
        only (ledger partial, no exact-chip evidence) and the ledger names the
        specification's exact-chip items E1-E13.
        """
        sis = ROOT / 'third_party/xf86-video-sis-0.12.0/upstream/src'
        header = (sis / 'sis.h').read_text(errors='replace')
        self.assertRegex(header, r'(?m)^#undef SIS315DRI\b')
        self.assertNotRegex(header, r'(?m)^#define SIS315DRI\b')
        dri = (sis / 'sis_dri.c').read_text(errors='replace')
        self.assertIn('static char SISClientDriverNameSiS315[] = "sis315"', dri)
        self.assertIn('static char SISClientDriverNameXGI[]    = "xgi"', dri)
        accel = (sis / 'sis310_accel.h').read_text(errors='replace')
        self.assertIn('A3D_FUNCTION', accel)
        self.assertIn('A_3DFULLSCENE', accel)
        # Only a flag and a command number are named: no vertex, texture or
        # 3D register definition exists in the 315 header.
        self.assertIsNone(re.search(r'(?im)^#define\s+\w*(VERTEX|TEXTURE|ZBUF|TRIANGLE)\w*', accel))
        with tarfile.open(MESA / 'MesaLib-6.5.3.tar.gz') as archive:
            names = archive.getnames()
            self.assertFalse(any('/drivers/dri/xgi' in name for name in names))
            screen = archive.extractfile('Mesa-6.5.3/src/mesa/drivers/dri/sis/sis_screen.c').read().decode()
            reg = archive.extractfile('Mesa-6.5.3/src/mesa/drivers/dri/sis/sis_reg.h').read().decode()
        self.assertNotRegex(screen, r'0x0?(310|315|325|330|5315|6325|6330)\b')
        self.assertNotRegex(screen, r'(?i)xabre|SIS315')
        self.assertNotRegex(reg, r'(?i)xabre|\b315\b')
        module = (ROOT / 'src/kernel/drivers/video/sis/module.c').read_text()
        self.assertIn('.id = "sis315"', module)
        self.assertRegex(module, r'\.id = "sis315".*\.attempt_3d_mask = 1u<<2\)', )
        register = (ROOT / 'src/kernel/drivers/video/sis/register.c').read_text()
        self.assertIn('.status=R3D_UNQUALIFIED, .potential_units=2, .potential_texture_size=2048,\n    .backend=sis315_3d_backend',
                      register)
        ledger = json.loads((ROOT / 'config/hardware-support.json').read_text())
        family = next(f for f in ledger['families'] if f['id'] == 'display.sis.315')
        self.assertEqual(family['functions']['opengl']['tier'], 'partial')
        for item in ('sis315-3d-commands.md', 'E1 ', 'E2 the engine\'s VM base', 'E5 that the clip rectangle',
                     'E8 3D idle/reset', 'E11 near/far clipping', 'E13 the unit +0x14', '0x800 = 330/660/760'):
            self.assertIn(item, family['notes'])

    def test_utah_glx_sources(self):
        manifest = json.loads((UTAH / 'UPSTREAM.json').read_text())
        for line in (UTAH / 'SHA256SUMS').read_text().splitlines():
            digest, name = line.split('  ', 1)
            self.assertEqual(hashlib.sha256((UTAH / name).read_bytes()).hexdigest(), digest, name)
        archives = {a['id']: a for a in manifest['archives']}
        for entry in archives.values():
            data = (UTAH / entry['file']).read_bytes()
            self.assertEqual(len(data), entry['size'])
            self.assertEqual(hashlib.sha256(data).hexdigest(), entry['sha256'])
            self.assertEqual(hashlib.md5(data).hexdigest(), entry['md5'])
        # The Debian source control file is the independent origin of the two Debian MD5 values.
        dsc = (UTAH / archives['debian-dsc']['file']).read_text()
        for key, name in (('debian-cvs-20010702', 'debian-cvs-20010702'), ('debian-diff', 'debian-diff')):
            self.assertIn(archives[key]['md5'] + ' ' + str(archives[key]['size']) + ' ' + archives[key]['file'], dsc)
        roots = {'debian-cvs-20010702': 'utah-glx-0.0-cvs-20010702/', 'levent-20030220': 'glx-xf4/'}
        for key, prefix in roots.items():
            self.assertEqual(archives[key]['root'], prefix)
            with tarfile.open(UTAH / archives[key]['file']) as archive:
                exposed = list((UTAH / 'upstream' / key).rglob('*'))
                self.assertGreater(len(exposed), 40)
                for path in exposed:
                    if path.is_file():
                        name = prefix + path.relative_to(UTAH / 'upstream' / key).as_posix()
                        self.assertEqual(path.read_bytes(), archive.extractfile(name).read(), name)
            nv = UTAH / 'upstream' / key / 'servGL/hwglx/nv'
            for unit in ('riva_ctx.c', 'riva_glx.c', 'riva_tex.c'):
                text = (nv / unit).read_text(errors='replace')
                # The NV03 (Riva 128) branches live next to the NV04/NV05 ones in both generations.
                self.assertIn('NV_ARCH_03', text, key + '/' + unit)
            # riva_prim.c has separate NV03 entry points instead of branches.
            prim = (nv / 'riva_prim.c').read_text(errors='replace')
            for entry in ('RivaTriangle3D03', 'RivaLine3D03', 'RivaPoints3D03'):
                self.assertIn(entry, prim, key)
        notice = (UTAH / 'NOTICE.txt').read_text()
        for header in (UTAH / 'upstream').rglob('riva_*'):
            if header.suffix in ('.c', '.h') and header.name not in ('riva_symbols.c', 'riva_symbols.h', 'riva_tex.h'):
                self.assertIn('Copyright 1993-1999 NVIDIA, Corporation.  All rights reserved.',
                              header.read_text(errors='replace'), str(header))
        self.assertIn('Copyright 1993-1999 NVIDIA, Corporation. All rights reserved.', notice)
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='utah-glx-', dir=parent) as temp:
            out = Path(temp)
            with tarfile.open(UTAH / archives['debian-cvs-20010702']['file']) as archive:
                archive.extractall(out / 'src', filter='data')
            tree = out / 'src/utah-glx-0.0-cvs-20010702'
            (out / 'shim').mkdir()
            (out / 'shim/mesaglx').symlink_to(tree / 'mesa/src')
            xs = tree / 'xc-headers/programs/Xserver'
            xf = xs / 'hw/xfree86'
            includes = [tree / 'servGL/hwglx', tree / 'servGL/serverglx', tree / 'include', tree / 'mesa/include',
                        xf / 'vga256/drivers/nv', xf / 'common_hw', xf / 'common', xf / 'os-support',
                        xf / 'vga256/vga', xf / 'xaa', xf, xs / 'include', tree / 'xc-headers/include/fonts',
                        tree / 'xc-headers/include', tree / 'servGL/hwglx/common', tree / 'mesa/src', out / 'shim']
            flags = ['-m32', '-O2', '-fno-pic', '-fno-stack-protector', '-std=gnu89', '-w', '-DMESA_PATCH',
                     '-DMESA31', '-DGLXEXT', '-D__i386__']
            for directory in includes:
                flags += ['-I', str(directory)]
            makefile = (tree / 'servGL/hwglx/nv/Makefile.in').read_text()
            units = re.search(r'^SRCS = (.*)$', makefile, re.M).group(1).split()
            self.assertEqual(units, ['riva_glx.c', 'riva_ctx.c', 'riva_tex.c', 'riva_prim.c', 'riva_symbols.c'])
            objects = []
            for unit in units:
                obj = out / (unit + '.o')
                subprocess.run(['clang', *flags, '-c', str(tree / 'servGL/hwglx/nv' / unit), '-o', str(obj)],
                               check=True)
                objects.append(str(obj))
            symbols = subprocess.check_output(['nm', *objects], text=True).splitlines()
            defined = {line.split()[2] for line in symbols if len(line.split()) == 3 and line.split()[1] in 'TDBCRtdbr'}
            undefined = {line.split()[1] for line in symbols if len(line.split()) == 2 and line.split()[0] == 'U'}
            self.assertEqual(sorted(undefined - defined), UTAH_EXTERNALS)
        print('Utah-GLX archives, exposed members, NVIDIA notices, NV_ARCH_03 branches and the five nv units '
              'compiled i386 against their matching Mesa 3.2 tree with 24 pinned externals PASS', flush=True)

    def test_whole_driver_compile_and_primitives(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='gpuhist-', dir=parent) as temp:
            out = Path(temp)
            mesa = RECIPE['extract'](out)
            RECIPE['patch_build_copy'](mesa)
            oracle = out / 'interface_test'
            subprocess.run(['clang', *RECIPE['flags'](mesa),
                            '-I', str(mesa / 'src/mesa/drivers/dri/s3v'),
                            str(ROOT / 'tests/host/gpuhist_interface_test.c'),
                            str(ROOT / 'sdk/mesa-historical/s3v_records.c'),
                            '-o', str(oracle)], check=True)
            subprocess.run([str(oracle)], check=True)
            subprocess.run(['clang', *RECIPE['flags'](mesa), '-m32',
                            '-I', str(mesa / 'src/mesa/drivers/dri/s3v'),
                            '-c', str(ROOT / 'sdk/mesa-historical/s3v_records.c'),
                            '-o', str(out / 's3v-records-i386.o')], check=True)
            subprocess.run(['clang', *RECIPE['flags'](mesa), '-m32',
                            '-I', str(mesa / 'src/mesa/drivers/dri/s3v'),
                            '-c', str(ROOT / 'sdk/mesa-historical/s3v_transport.c'),
                            '-o', str(out / 's3v-transport-i386.o')], check=True)
            print('Private ViRGE transport/extent guards i386 object compile PASS', flush=True)
            for name in ('trident_render.c', 'trident_probe.c', 'trident_span.c'):
                subprocess.run(['clang', *RECIPE['flags'](mesa), '-m32',
                                '-I', str(mesa / 'src/mesa/drivers/dri/trident'),
                                '-c', str(ROOT / 'sdk/mesa-historical' / name),
                                '-o', str(out / (name + '-i386.o'))], check=True)
            print('CiukiOS Trident i1/XP additions and complete original triangle unit: '
                  'i386 object compile PASS (no target execution)', flush=True)
            libraries = []
            drivers = {}
            all_symbols = set()
            for family, expected in (('s3v', 14), ('trident', 5)):
                library, count = RECIPE['build'](out, mesa, family)
                self.assertEqual(count, expected)
                libraries.append(library)
                drivers[family] = library
                listing = subprocess.check_output(['nm', '-g', '--defined-only', str(library)], text=True)
                symbols = {fields[2] for line in listing.splitlines()
                           if len(fields := line.split()) == 3 and fields[1] not in ('W', 'V')
                           and not (fields[1] == 'C' and fields[2] == '___asan_globals_registered')}
                self.assertFalse(all_symbols & symbols, ('external symbol collision', all_symbols & symbols))
                all_symbols.update(symbols)
                print(f'{family}: all {count} upstream units compiled; nm namespace/collision check PASS', flush=True)
            binary = out / 'gpuhist_test'
            flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-fno-omit-frame-pointer', '-ffunction-sections', '-fdata-sections',
                     '-fuse-ld=lld']
            # Keep both entire cores in the primitive executable too. With
            # ld -r + localized ASan string records, lld section GC can
            # discard a live _mesa_error string. Whole-core links above
            # already prove closure without discarded sections.
            # Compile the only new kernel unit with canonical target flags;
            # this is object compilation, never an image build or H1 run.
            kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
            subprocess.run(['clang', *kernel['CFLAGS'], '-I', str(ROOT / 'src/kernel/include'),
                            '-c', str(ROOT / 'src/kernel/drivers/video/historical/s3v_verify.c'),
                            '-o', str(out / 's3v_verify_i686.o')], check=True)
            print('Colour-packet verifier canonical i686 compile PASS', flush=True)
            core, count = RECIPE['build_core'](out, mesa)
            self.assertEqual(count, 187)  # 180 matching core + seven common DRI units.
            platform = RECIPE['build_platform'](out, mesa)
            utilities = RECIPE['build_utilities'](out, mesa)
            whole_symbols = set()
            whole_groups = set()
            modules = []
            for family in ('s3v', 'trident'):
                module = RECIPE['whole_module'](out, family, drivers[family], core, platform, utilities)
                modules.append(module)
                if family == 's3v':
                    self.assertNotIn('ioctl', (out / (family + '-undefined.txt')).read_text().splitlines())
                symbols = RECIPE['strong_symbols'](module)
                self.assertFalse(whole_symbols & symbols,
                                 ('whole-core namespace collision', whole_symbols & symbols))
                whole_symbols.update(symbols)
                groups = RECIPE['comdat_symbols'](module)
                self.assertFalse(whole_groups & groups, ('COMDAT collision', whole_groups & groups))
                whole_groups.update(groups)
                self.assertTrue(all(s.startswith('gpuhist_' + family + '_') for s in symbols))
                self.check_module(out, mesa, family, module)
            print('Both complete historical cores isolated; nm all-definition and COMDAT collision checks PASS', flush=True)
            # Primitive capture now uses the same bounded staging transport
            # and matching error service as the complete client. No empty
            # core/libdrm replacement is linked into the smaller probe.
            subprocess.run(['clang', *flags, str(ROOT / 'tests/host/gpuhist_test.c'),
                            str(ROOT / 'src/kernel/drivers/video/historical/s3v_verify.c'),
                            *map(str, modules), '-lm', '-lexpat', '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
            self.check_kernel_dma(out, modules)
            self.check_ddx_layouts(out, mesa)
            # The default shared source still compiles against Mesa 7 and
            # retains both drawable wrappers; the DRI6 guard is additive.
            shared = runpy.run_path(str(ROOT / 'sdk/mesa/build.py'))
            cc, common, env = shared['compile_flags'](sanitize=False)
            obj = out / 'dri-platform-mesa7.o'
            subprocess.run([cc, '-std=gnu99', *common, '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-c',
                            str(ROOT / 'sdk/mesa/dri_platform.c'), '-o', str(obj)],
                           check=True, env=env)
            definitions = RECIPE['strong_symbols'](obj)
            self.assertTrue({'cm_dri_open', 'cm_dri_swap_interval', 'cm_dri_wait_swap'} <= definitions)
            print('Unchanged default Mesa 7 shared DRI personality and drawable wrappers compile PASS', flush=True)

    def check_kernel_dma(self, out, modules):
        recipe = runpy.run_path(str(ROOT / 'src/kernel/drivers/video/historical/build.py'))
        self.assertEqual([p.relative_to(ROOT).as_posix() for p in recipe['sources']()],
                         ['src/kernel/drivers/video/drm/dri1_dma.c',
                          'src/kernel/drivers/video/historical/s3v_dma.c'])
        native = out / 'dma-native'
        native.mkdir()
        flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                 '-Wno-unused-parameter', '-fsanitize=address,undefined',
                 '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
        objects = recipe['build'](native, flags)
        all_symbols = set()
        for path in (*objects, *modules):
            names = RECIPE['strong_symbols'](path)
            self.assertFalse(all_symbols & names, ('kernel/client duplicate symbols', all_symbols & names))
            all_symbols.update(names)
        binary = native / 'dma-test'
        subprocess.run(['clang', *flags, '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/gpuhist_dma_test.c'), *map(str, objects),
                        str(ROOT / 'src/kernel/drivers/video/drm/dri1_irq.c'),
                        str(ROOT / 'src/kernel/drivers/video/drm/dri1_server.c'),
                        str(ROOT / 'src/kernel/drivers/video/historical/s3v_verify.c'),
                        str(ROOT / 'src/kernel/drivers/video/historical/s3v_layout.c'),
                        str(ROOT / 'src/kernel/drivers/video/historical/s3v_3d_owner.c'),
                        str(ROOT / 'src/kernel/drivers/video/historical/dri_alias.c'),
                        str(modules[0]), '-lm', '-lexpat', '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
        target = out / 'dma-target'
        target.mkdir()
        kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        for obj in recipe['build'](target, kernel['CFLAGS'], target=True):
            assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(obj)], text=True)
            self.assertEqual(kernel['audit_disassembly'](assembly, {}), [], obj)
        print('Complete original s3v DMA + shared DRI1 ownership: ASan/UBSan, '
              'client/kernel nm collision check and canonical i686/no-FPU objects PASS; runtime admission OPEN', flush=True)

    def check_module(self, out, mesa, family, module):
        header = out / (family + '-namespace.h')
        entries = []
        names = {}
        driver_names = dict(line.split() for line in (out / (family + '-symbols.txt')).read_text().splitlines())
        for suffix in ('-symbols.txt', '-whole-symbols.txt'):
            for line in (out / (family + suffix)).read_text().splitlines():
                old, new = line.split()
                entries.append(f'#define {old} {new}\n')
                names[old] = new
        header.write_text(''.join(entries))
        extra = ['-DGPUHIST_TRIDENT'] if family == 'trident' else []
        wrappers = ['_swrast_CreateContext', '_vbo_CreateContext', '_tnl_CreateContext',
                    '_swsetup_CreateContext', '_mesa_create_context', 'mmInit',
                    '_mesa_init_extensions', '_mesa_init_texture',
                    'tridentInitVB' if family == 'trident' else 's3vInitVB']
        wrap_flags = ['-Wl,' + ','.join('--wrap=' + names[name] for name in wrappers)]
        # Relocatable aggregation resolves internal references. Install fault
        # wrappers while the same input objects still have undefined helper
        # references, before that aggregation. The ordinary complete module
        # above stays independently linked/checked with no test dependencies.
        fault_module = out / (family + '-fault.o')
        subprocess.run(['ld', '-r', *('--wrap=' + driver_names.get(n, n) for n in wrappers),
                        '--whole-archive', str(out / (family + '.a')), str(out / 'core.a'),
                        str(out / 'libdrm-utilities.a'), '--no-whole-archive',
                        str(out / 'dri-platform.o'), '-o', str(fault_module)], check=True)
        for suffix in ('-symbols.txt', '-whole-symbols.txt'):
            subprocess.run(['objcopy', '--redefine-syms=' + str(out / (family + suffix)),
                            str(fault_module)], check=True)
        subprocess.run(['objcopy', '--redefine-syms=' + str(out / (family + '-comdat-symbols.txt')),
                        str(fault_module)], check=True)
        wrap_map = out / (family + '-fault-symbols.txt')
        wrap_map.write_text(''.join(f'__wrap_{driver_names.get(n, n)} __wrap_{names[n]}\n'
                                    for n in wrappers))
        subprocess.run(['objcopy', '--redefine-syms=' + str(wrap_map), str(fault_module)], check=True)
        self.assertEqual(RECIPE['strong_symbols'](fault_module), RECIPE['strong_symbols'](module))
        for linked, args in ((module, ['--direct']), (fault_module, [])):
            binary = out / (family + ('-direct-test' if args else '-module-test'))
            subprocess.run(['clang', *RECIPE['flags'](mesa), *extra,
                            '-I', str(mesa / 'src/mesa/drivers/dri' / family),
                            '-I', str(ROOT / 'sdk/mesa'), '-idirafter', str(ROOT / 'src/kernel/include'),
                            '-include', str(header), str(ROOT / 'tests/host/gpuhist_module_test.c'),
                            str(linked),
                            str(ROOT / 'src/kernel/drivers/video/historical/s3v_verify.c'),
                            str(ROOT / 'src/kernel/drivers/video/historical/trident_verify.c'),
                            '-lm', '-lexpat',
                            *wrap_flags,
                            '-Wl,--wrap=malloc,--wrap=calloc,--wrap=free,--wrap=ioctl',
                            '-o', str(binary)], check=True)
            # No --gc-sections: every original unit and compiled section is
            # retained. The ordinary module runs too; only targeted helper
            # faults need the additional wrappers installed before ld -r.
            subprocess.run([str(binary), *args], check=True)
        print(f'{family}: complete client + matching 187 core/common units + shared DRI services link PASS; '
              'complete original libdrm utilities; no hardware/WGL admission claimed', flush=True)

    def check_ddx_layouts(self, out, mesa):
        source = ROOT / 'tests/host/gpuhist_ddx_layout_test.c'
        for family in ('s3v', 'trident'):
            name = 's3virge' if family == 's3v' else family
            ddx = DDX / family / 'upstream/xc/programs/Xserver/hw/xfree86/drivers' / name
            client = mesa / 'src/mesa/drivers/dri' / family
            host, target = [], []
            for index, directory in enumerate((client, ddx)):
                binary = out / f'{family}-layout-{index}'
                flags = ['-std=gnu99', '-I', str(ROOT / 'third_party/libdrm-headers'),
                         '-I', str(directory)]
                if index == 1:
                    flags = ['-DGPUHIST_DDX', '-I', str(DDX / family /
                        'upstream/xc/programs/Xserver/hw/xfree86/os-support'), *flags]
                if family == 'trident': flags += ['-DGPUHIST_TRIDENT']
                subprocess.run(['clang', *flags, '-fsanitize=address,undefined',
                                '-fno-sanitize-recover=all', str(source), '-o', str(binary)], check=True)
                host.append(subprocess.check_output([str(binary)], text=True))
                assembly = subprocess.check_output(['clang', *flags, '-m32', '-S',
                                                    str(source), '-o', '-'], text=True)
                offsets = {}
                for field, kind, value in re.findall(
                        r'^(layout_\w+):[^\n]*\n\s*\.(long|zero)\s+(\d+)', assembly, re.M):
                    offsets[field] = int(value) if kind == 'long' else 0
                self.assertEqual(len(offsets), 38 if family == 's3v' else 16)
                target.append(offsets)
            # Old drmHandle is unsigned long; the client now uses a 32-bit
            # drm_handle_t. Only the actual 32-bit target is wire-compatible.
            self.assertNotEqual(host[0], host[1], family + ' expected native LP64 mismatch')
            if family == 's3v':
                self.assertEqual([line for line in host[0].splitlines() if line.startswith('sarea.')],
                                 [line for line in host[1].splitlines() if line.startswith('sarea.')],
                                 'every original client/DDX SAREA field')
            self.assertEqual(target[0], target[1], family + ' i386 original client/DDX layout')
            print(f'{family}: every original client/DDX field matches on i386; '
                  'native LP64 mismatch detected (target assembly oracle; no i386 execution) PASS', flush=True)
        # The kernel submission snapshot must match BOTH independent
        # original 608-byte records, including nested fields/array extents.
        source = ROOT / 'tests/host/gpuhist_sarea_layout_test.c'
        host, target = [], []
        for index, directory in enumerate((mesa / 'src/mesa/drivers/dri/s3v',
                DDX / 's3v/upstream/xc/programs/Xserver/hw/xfree86/drivers/s3virge', None)):
            flags = ['-std=gnu99']
            if directory is None:
                flags += ['-DGPUHIST_KERNEL_SAREA']
            else:
                if index == 1:
                    flags += ['-I', str(DDX / 's3v/upstream/xc/programs/Xserver/hw/xfree86/os-support')]
                flags += ['-I', str(ROOT / 'third_party/libdrm-headers'), '-I', str(directory)]
            binary = out / f's3v-sarea-layout-{index}'
            subprocess.run(['clang', *flags, '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', str(source), '-o', str(binary)], check=True)
            host.append(subprocess.check_output([str(binary)], text=True))
            assembly = subprocess.check_output(['clang', *flags, '-m32', '-S',
                                                str(source), '-o', '-'], text=True)
            offsets = {field: int(value) if kind == 'long' else 0
                       for field, kind, value in re.findall(
                           r'^(layout_\w+):[^\n]*\n\s*\.(long|zero)\s+(\d+)', assembly, re.M)}
            self.assertEqual(len(offsets), 16)
            self.assertEqual(offsets['layout_size'], 608)
            target.append(offsets)
        self.assertEqual(host[0], host[1])
        self.assertEqual(host[0], host[2])
        self.assertEqual(target[0], target[1])
        self.assertEqual(target[0], target[2])
        print('ViRGE copied SAREA: every kernel/client/DDX and nested field/extent '
              'matches on host and i386 (no target execution) PASS', flush=True)


if __name__ == '__main__':
    unittest.main()
