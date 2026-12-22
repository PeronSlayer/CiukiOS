"""fx-ddxradeon source-stage tests, not full DDX lifecycle admission.

Run with ASAN_OPTIONS=detect_leaks=0 inside the Codex sandbox; the lead reruns
with leak checking outside. No H1, guest or image build. The target check
explicitly reports dependencies that still block canonical build admission.
"""
from pathlib import Path
import hashlib
import json
import os
import runpy
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
DDX = ROOT / 'third_party/xf86-video-ati-6.14.6'
RECIPE = runpy.run_path(str(VIDEO / 'radeon2d/ddx_build.py'))
SHA256 = 'aa5286b3e4f0187d7df14785c06dd800255d9405205dbf061da5d77df86bec36'
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
# The one legacy libdrm view of the shared server (xddx/drm_legacy_generate.py).
SHARED_LEGACY_DRM = set(runpy.run_path(str(VIDEO / 'xddx/drm_legacy_generate.py'))['LEGACY_DRM'])


def run(argv, **kwargs):
    try:
        return subprocess.run([str(a) for a in argv], check=True, **kwargs)
    except subprocess.CalledProcessError as error:
        if error.stderr:
            print(error.stderr, file=sys.stderr)
        raise


class RadeonDdxTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix='radeon-ddx-', dir=folder)
        cls.out = Path(cls.tmp.name)
        cls.siblings = {}

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def _server_objects(self, target=False):
        """Compile the one server without the ATI config/include directory."""
        out = self.out / ('server-target' if target else 'server-native')
        if (out / 'complete').exists():
            return sorted(out.glob('*.o'))
        if out.exists():
            shutil.rmtree(out)
        out.mkdir()
        kernel = runpy.run_path(str(ROOT / 'scripts/build_kernel.py')) if target else None
        objects = []
        for i, source in enumerate(RECIPE['XDDX']['server_sources']()):
            obj = out / f'{i:03d}.o'
            upstream = bool({'gen', 'upstream', 'xorg-server-headers'} & set(source.parts))
            sanitizer = SANITIZE if not upstream or source.name in (
                'native_regions.c', 'native_region16.c', 'native_xvclip.c') else [
                '-fsanitize=address', '-fno-omit-frame-pointer']
            flags = kernel['CFLAGS'] if target else ['-O1', '-g', '-ffp-contract=off',
                *sanitizer, '-ffunction-sections', '-fdata-sections']
            run(['clang', *flags, *RECIPE['XDDX']['server_flags'](4096 if target else 32768),
                 *RECIPE['XDDX']['server_includes'](target), '-c', source, '-o', obj], capture_output=True, text=True)
            objects.append(obj)
        (out / 'complete').touch()
        return objects

    def _sibling_target(self, family, build):
        if family in self.siblings:
            return self.siblings[family]
        recipe = runpy.run_path(str(VIDEO / family / 'build.py'))
        out = self.out / ('sibling-' + family)
        out.mkdir()
        files, objects = recipe['sources'](), []
        for i, source in enumerate(files):
            obj = out / f'{i}.o'
            run(['clang', *build['CFLAGS'], *recipe['flags'](build['KERNEL_FRAME_LIMIT']),
                 *RECIPE['XDDX']['SECTION_FLAGS'], *recipe['includes'](), '-c', source, '-o', obj],
                capture_output=True, text=True)
            objects.append(obj)
        port = recipe['combine'](run, objects, out / (family + '.o'))
        own_files = set(RECIPE['XDDX']['driver_sources'](files))
        own = [obj for source, obj in zip(files, objects) if source in own_files]
        self.siblings[family] = port, own
        return port, own

    def test_release_and_views(self):
        run([sys.executable, '-B', VIDEO / 'xddx/generate.py', '--check'])
        run([sys.executable, '-B', DDX / 'ciuki/generate.py', '--check'])
        server = ROOT / 'third_party/xorg-server-headers'
        server_record = json.loads((server / 'UPSTREAM.json').read_text())
        self.assertEqual(set(server_record['files']), set(server_record['original_paths']))
        self.assertEqual(hashlib.sha256((server / server_record['archive']).read_bytes()).hexdigest(),
                         server_record['archive_sha256'])
        with tarfile.open(server / server_record['archive']) as archive:
            for name, original in server_record['original_paths'].items():
                self.assertEqual((server / name).read_bytes(),
                                 archive.extractfile('xorg-server-1.7.7/' + original).read(), name)
        # Reuse the existing declaration-only libdrm input, without silently
        # changing its version or confusing its patched ABI header with pristine
        # upstream bytes. This is not a native DRM provider/archive claim.
        drm = ROOT / 'third_party/libdrm-headers'
        drm_record = json.loads((drm / 'UPSTREAM.json').read_text())
        for name in ('xf86drm.h', 'drm_mode.h', 'drm_sarea.h'):
            self.assertEqual(hashlib.sha256((drm / name).read_bytes()).hexdigest(),
                             drm_record['original_files'][name], name)
        self.assertEqual(hashlib.sha256((drm / 'drm.h').read_bytes()).hexdigest(),
                         'f086fb56203269b2b9b9de41fdccfcad62557acc65050749eaf7c92df2422ac9')
        # This pre-existing pristine core is reused with a private 16-bit
        # instantiation. Guard its exact bytes independently of server inputs.
        self.assertEqual(hashlib.sha256((ROOT / 'third_party/pixman/pixman-region.c').read_bytes()).hexdigest(),
                         'd1b9ed3adfbc7565eda1c18e00490bc705b0d8fbe595c869827dfbf0487429e4')
        record = json.loads((DDX / 'UPSTREAM.json').read_text())
        modern = ROOT / 'third_party/libdrm-2.4.110'
        modern_pin = json.loads((modern / 'UPSTREAM.json').read_text())
        self.assertEqual(hashlib.sha256((modern / modern_pin['retained_archive']).read_bytes()).hexdigest(),
                         modern_pin['archive_sha256'])
        with tarfile.open(modern / modern_pin['retained_archive']) as archive:
            for name in modern_pin['paths']:
                self.assertEqual((modern / name).read_bytes(),
                                 archive.extractfile('libdrm-2.4.110/' + name).read(), name)
        self.assertEqual(record['archive_sha256'], SHA256)
        self.assertEqual(hashlib.sha256((DDX / record['archive']).read_bytes()).hexdigest(), SHA256)
        math_record = json.loads((RECIPE['LIBM'] / 'UPSTREAM.json').read_text())
        sdk_pin = json.loads((ROOT / 'config/sdk-pins.json').read_text())['newlib']
        self.assertEqual(math_record['archive_sha256'], sdk_pin['sha256'])
        with tarfile.open(RECIPE['LIBM'] / 'newlib-4.5.0.20241231.tar.gz') as archive:
            for original in math_record['files']:
                self.assertEqual((RECIPE['LIBM'] / 'upstream' / original).read_bytes(),
                                 archive.extractfile(sdk_pin['directory'] + '/' + original).read(), original)
        inventory = set()
        with tarfile.open(DDX / record['archive']) as archive:
            for member in archive:
                if not member.isfile():
                    continue
                relative = Path(*Path(member.name).parts[1:])
                inventory.add(str(Path('upstream') / relative))
                self.assertEqual(archive.extractfile(member).read(), (DDX / 'upstream' / relative).read_bytes(), str(relative))
        self.assertEqual(inventory, set(record['files']))
        for name in (*RECIPE['UPSTREAM'], *RECIPE['DRI1'], *RECIPE['KMS'], *RECIPE['EXA']):
            self.assertTrue((DDX / 'upstream/src' / name).is_file(), name)
        self.assertEqual(len(RECIPE['UPSTREAM']), 26)
        makefile = (DDX / 'upstream/src/Makefile.am').read_text().replace('\\\n', ' ')
        for variable, group in (('RADEON_DRI_SRCS', 'DRI1'), ('RADEON_EXA_SOURCES', 'EXA'),
                                ('RADEON_KMS_SRCS', 'KMS')):
            listed = re.search(r'^' + variable + r'\s*=\s*(.*)$', makefile, re.M).group(1).split()
            self.assertEqual(set(listed), set(RECIPE[group]), variable)
        self.assertIn('No upstream file is modified', (DDX / 'PATCHES.md').read_text())
        # Both included-C families are preserved. The target link below
        # catches duplicate definitions before the symbol-localizing step.
        accel = (DDX / 'ciuki/gen/radeon_accel.c').read_text()
        for included in ('radeon_commonfuncs.c', 'radeon_accelfuncs.c'):
            self.assertIn(f'#include "{included}"', accel)

    def test_shared_single_runtime(self):
        binary = self.out / 'single'
        run(['clang', '-std=c17', '-O2', '-g', '-ffp-contract=off', *SANITIZE,
             '-Wall', '-Wextra', '-Werror', ROOT / 'tests/host/xddx_single_test.c',
             VIDEO / 'xddx/softfloat.c', '-lm', '-o', binary])
        run([binary], timeout=60)

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 runtime: lead reruns outside sandbox")
    def test_shared_int64_conversions(self):
        # fx-r300 continuation 17 (design 21.27): the runtime's 64-bit
        # integer conversions (__fixdfdi, __floatdisf, __floatdidf) that
        # pixman's kernel profile calls, against the host's own conversions.
        binary = self.out / 'int64'
        run(['clang', '-m32', '-std=c17', '-O2', '-g', '-ffp-contract=off', *SANITIZE,
             '-Wall', '-Wextra', '-Werror', ROOT / 'tests/host/xddx_int64_test.c',
             VIDEO / 'xddx/softfloat.c', '-o', binary])
        run([binary], timeout=120)

    def test_shared_libm(self):
        out = self.out / 'math'
        out.mkdir()
        shared = RECIPE['XDDX']
        sources = [*shared['libm'](), *shared['LOG'], VIDEO / 'xddx/math/rint.c',
                   shared['MATH'] / 'math/s_fabs.c']
        objects = []
        for i, source in enumerate(sources):
            obj = out / f'{i}.o'
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffp-contract=off', '-fno-builtin',
                 '-fsanitize=address', '-fno-omit-frame-pointer', *shared['server_includes'](False),
                 '-c', source, '-o', obj], capture_output=True, text=True)
            objects.append(obj)
        # Rename all definitions AND their references after compilation, so
        # libc/math.h aliases cannot undo a preprocessor rename. The fixture
        # calls the independent host libm for its reference results.
        symbols = set()
        for obj in objects:
            listing = run(['llvm-nm', '-g', '--defined-only', obj], capture_output=True, text=True).stdout
            symbols |= {line.split()[-1] for line in listing.splitlines()}
        names = {n: 'xddx_math_' + n for n in symbols if not n.startswith('__asan')}
        names['xddx_log'] = 'xddx_math_log'
        names['xddx_rint'] = 'xddx_math_rint'
        mapping = out / 'rename.txt'
        mapping.write_text(''.join(a + ' ' + b + '\n' for a, b in sorted(names.items())))
        for obj in objects:
            run(['llvm-objcopy', '--redefine-syms=' + str(mapping), obj])
        binary = out / 'model'
        run(['clang', '-std=c17', '-O1', '-g', '-ffp-contract=off', '-fno-builtin',
             *SANITIZE, ROOT / 'tests/host/xddx_libm_test.c', *objects, '-lm', '-o', binary])
        run([binary], timeout=60)

    def _fixture(self, name, source, definitions=(), extra=(), link=(), dri1=False, exa=False, kms=False,
                 runtime_env=None):
        binary = self.out / name
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffp-contract=off',
             '-ffunction-sections', '-fdata-sections', *SANITIZE,
             *RECIPE['includes'](False, dri1, exa, kms), *RECIPE['flags'](32768, dri1, exa, kms),
             '-I', ROOT, *definitions, ROOT / 'tests/host' / source, *extra,
             *self._server_objects(), '-Wl,--gc-sections,-z,start-stop-gc', *link, '-lm', '-o', binary],
            capture_output=True, text=True)
        run([binary], timeout=60, env=runtime_env)

    def test_dri2_v3_event_handlers(self):
        # Design 21.22: the unbound-reference outcome of the two handlers.
        self._fixture('dri2-events', 'radeon_dri2_events_test.c', kms=True,
                      extra=[DDX / 'ciuki/radeon_dri2_events.c'])

    def _dri2_v3_event_audit(self, objects):
        """Design 21.22: with the pinned DRI2 v3 server the KMS composition
        requests no vblank or page-flip event, so drmmode_display.c's vblank
        and flip callbacks (the only callers of the two handlers) cannot run:
        no object references drmWaitVBlank (ATI's only DRM_VBLANK_EVENT
        requester, radeon_dri2.c's compiled-out scheduler), radeon_do_pageflip
        (the only DRM_MODE_PAGE_FLIP_EVENT requester) has no caller, and
        drmModePageFlip is referenced only from radeon_do_pageflip. The two
        handlers have exactly one strong definition each, the composition's
        (radeon_dri2.c defines them only with USE_DRI2_SCHEDULING)."""
        import re
        referencing = {}
        definitions = {}
        for obj in objects:
            listing = run(['llvm-objdump', '-r', obj], capture_output=True, text=True).stdout
            section = None
            for line in listing.splitlines():
                m = re.match(r'RELOCATION RECORDS FOR \[(.+)\]:', line)
                if m:
                    section = m.group(1)
                    continue
                words = line.split()
                if section and section.startswith(('.debug', '.eh_frame')):
                    continue  # DWARF/unwind records name code, they never call it
                if len(words) >= 3 and words[1].startswith('R_386'):
                    target = re.sub(r'[+-]0x[0-9a-f]+$', '', words[2])
                    referencing.setdefault(target, set()).add((obj.name, section))
            raw = run(['llvm-nm', '--defined-only', '--extern-only', obj], capture_output=True, text=True).stdout
            for line in raw.splitlines():
                if line.split()[-2].upper() not in {'W', 'V'}:
                    definitions.setdefault(line.split()[-1], []).append(obj.name)
        self.assertNotIn('drmWaitVBlank', referencing)
        self.assertNotIn('ciuki_ddx_libdrm_drmWaitVBlank', referencing)
        self.assertNotIn('radeon_do_pageflip', referencing)
        self.assertIn('radeon_do_pageflip', definitions)
        for name in ('drmModePageFlip', 'drmModePageFlipTarget', 'ciuki_ddx_libdrm_drmModePageFlip',
                     'ciuki_ddx_libdrm_drmModePageFlipTarget'):
            for _, section in referencing.get(name, ()):
                self.assertEqual(section, '.text.radeon_do_pageflip', (name, section))
        for name in ('radeon_dri2_frame_event_handler', 'radeon_dri2_flip_event_handler'):
            self.assertEqual(len(definitions.get(name, [])), 1, (name, definitions.get(name)))
        print('DRI2 v3 composition: no vblank/flip event requester; handler definitions unique PASS')

    def test_kms_present(self):
        drm = ROOT / 'third_party/libdrm-2.4.110'
        # fx-gpumerge round 6: only libdrm_radeon is namespaced; the core
        # names are the server's one libdrm core (generate.py).
        symbols = (drm / 'radeon/radeon-symbols.txt').read_text().split()
        namespace = [f'-D{n}=ciuki_ddx_libdrm_{n}' for n in symbols]
        objects = []
        for name in RECIPE['LIBDRM_KMS']:
            obj = self.out / (name + '.o')
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-fsanitize=address', '-fno-omit-frame-pointer', '-DHAVE_LIBDRM_ATOMIC_PRIMITIVES=1',
                 *namespace,
                 '-I', drm, '-I', drm / 'include/drm', '-I', drm / 'radeon',
                 '-c', drm / 'radeon' / name, '-o', obj], capture_output=True, text=True)
            objects.append(obj)
        strong = set()
        for obj in [*objects, *self._server_objects()]:
            raw = run(['llvm-nm', '-g', '--defined-only', obj], capture_output=True, text=True).stdout
            symbols = {line.split()[-1] for line in raw.splitlines()
                       if line.split()[-2].upper() not in {'W', 'V', 'C'}}
            self.assertFalse(strong & symbols, sorted(strong & symbols))
            strong |= symbols
        # fx-gpumerge round 6: the model replaces the shared libdrm core's
        # entries ATI calls (link-time wraps, as the dri1/exa fixtures).
        self._fixture('kms-present', 'radeon_ddx_present_test.c', kms=True,
            link=['-Wl,--wrap=drmIsMaster,--wrap=drmIoctl,--wrap=drmCloseBufferHandle,--wrap=drmCommandWrite,'
                  '--wrap=drmCommandWriteRead,--wrap=drmCommandNone,--wrap=drmDMA'],  # drmDMA: xddx/drm_legacy.c
            extra=[DDX / 'ciuki/radeon_present.c', DDX / 'ciuki/gen/radeon_kms.c',
                   DDX / 'ciuki/gen/radeon_accel.c', DDX / 'upstream/src/radeon_vbo.c', *objects],
            runtime_env=dict(os.environ, R300_DDX_PRESENT_DUMP=str(self.out / 'present.cs')))
        # fx-gpumerge round 6 (lead decision 1 of round 4): the present CS
        # dump is a diagnostic of the one X.Org CopyArea path, pinned on it,
        # never a gate. A difference is reported; the fixture's own wire
        # checks (relocations, coordinates, sizes, throttle) above gate.
        golden = ROOT / 'tests/host/radeon_kms_r300_present_ddx.cs'
        dump = (self.out / 'present.cs').read_bytes()
        if dump != golden.read_bytes():
            print(f'DIAGNOSTIC: present CS differs from the pinned {golden.name} '
                  f'({len(dump)} bytes, sha256 {hashlib.sha256(dump).hexdigest()})')
        else:
            print(f'DIAGNOSTIC: present CS equals the pinned {golden.name}')

    def test_shared_regions(self):
        # These authoritative fixtures use the i810 model only to create a
        # real shared-server instance. Run their own recipe/configuration.
        run([sys.executable, '-B', ROOT / 'tests/host/test_intel_ddx.py', 'IntelDdx.test_model'])

    def test_unified_crtc(self):
        self._fixture('crtc', 'xddx_crtc_test.c')

    def test_crtc_cursors(self):
        self._fixture('cursors', 'xddx_cursors_test.c')

    def test_crtc_cursor_transforms(self):
        self._fixture('cursor-transforms', 'xddx_cursor_transform_test.c')

    def test_native_randr_screen(self):
        self._fixture('randr', 'xddx_randr_test.c')

    def test_native_damage_shadow(self):
        self._fixture('shadow', 'xddx_shadow_test.c')

    def test_native_rotated_shadow(self):
        self._fixture('rotated-shadow', 'xddx_shadow_rotate_test.c')

    def test_native_helpers(self):
        self._fixture('native-helpers', 'xddx_native_helpers_test.c')

    def test_render_transform(self):
        self._fixture('render-transform', 'xddx_transform_test.c')

    def test_randr_transform_composition(self):
        self._fixture('randr-transform', 'xddx_randr_transform_test.c')

    def test_unified_exa(self):
        self._fixture('exa', 'xddx_exa_test.c')

    def test_exa_driver_storage(self):
        self._fixture('exa-storage', 'xddx_exa_storage_test.c')

    def test_native_dri2_storage(self):
        self._fixture('dri2-storage', 'xddx_dri2_storage_test.c')

    def test_native_events(self):
        self._fixture('events', 'xddx_events_test.c')

    def test_native_legacy_drm(self):
        # fx-gpumerge round 6: the view calls the server's one libdrm core;
        # the model replaces its transport-facing entries.
        self._fixture('legacy-drm', 'radeon_ddx_legacy_drm_test.c', kms=True,
                      link=['-Wl,--wrap=drmIoctl,--wrap=xddx_mmap,--wrap=xddx_munmap'])

    def test_shared_io(self):
        self._fixture('io', 'xddx_io_test.c')

    def test_atom_failure_returns(self):
        for suffix, macros in (('crtc', ['-DTEST_ATOM_CRTC']), ('output', [])):
            self._fixture('atom-' + suffix, 'radeon_atom_failure_test.c', macros)

    def test_theatre_modules(self):
        self._fixture('theatre', 'radeon_theatre_test.c', extra=[DDX / 'ciuki/gen/theatre.c',
            DDX / 'ciuki/gen/theatre_detect.c', DDX / 'ciuki/theatre_dispatch.c', DDX / 'ciuki/radeon_wait.c'])

    def test_custom_edid_file(self):
        self._fixture('edid-file', 'radeon_edid_file_test.c')

    def test_native_source_model(self):
        out = self.out / 'native'
        out.mkdir()
        objects = self._server_objects()
        for i, source in enumerate(RECIPE['XDDX']['driver_sources'](RECIPE['sources']())):
            obj = out / f'{i}.o'
            own = not {'upstream', 'gen', 'xorg-server-headers'} & set(source.parts)
            flags = ['-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                     *RECIPE['includes'](False), *RECIPE['flags'](32768)]
            flags += SANITIZE if own else ['-fsanitize=address', '-fno-omit-frame-pointer']
            if own:
                flags += ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter']
            run(['clang', *flags, '-c', source, '-o', obj], capture_output=True, text=True)
            objects.append(obj)
        binary = out / 'model'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), *RECIPE['flags'](32768), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             ROOT / 'tests/host/radeon_ddx_test.c', *objects, '-Wl,--gc-sections,-z,start-stop-gc', '-lm', '-o', binary])
        run([binary], timeout=60)

    def test_dri1_refusal_and_helpers(self):
        # Design 21.21: the server's no-DRI1-screen entry points are real;
        # the DDX's references stay trapped so refusal reaches none of them.
        wraps = ('xf86LoaderCheckSymbol', 'GlxSetVisualConfigs', 'DRICloseScreen', 'DRIFinishScreenInit',
                 'DRIScreenInit',  # fx-intelops round 6: refusal model (radeon_dri1_test.c)
                 'DRIGetContext', 'DRIGetDeviceInfo', 'DRIGetSAREAPrivate', 'DRILock', 'DRIUnlock',
                 'xf86ForceHWCursor',  # design 21.22: the shared ramdac service
                 # fx-gpumerge round 3: the core entry points the shared server's libdrm
                 # personality (xddx/drm.c) defines; the DDX's references stay trapped.
                 'drmClose', 'drmCommandNone', 'drmCommandWrite', 'drmCommandWriteRead', 'drmFreeVersion',
                 'drmGetLibVersion', 'drmGetVersion', 'drmIoctl', 'drmOpen',
                 # fx-intelops round 6: the legacy entry points the server's libdrm 2.4.110
                 # xf86drm.c view (xddx/drm_legacy.c) defines; trapped the same way.
                 'drmAddBufs', 'drmAddMap', 'drmAgpAcquire', 'drmAgpAlloc', 'drmAgpBase', 'drmAgpBind', 'drmAgpDeviceId', 'drmAgpEnable',
                 'drmAgpFree', 'drmAgpGetMode', 'drmAgpRelease', 'drmAgpUnbind', 'drmAgpVendorId', 'drmCtlInstHandler', 'drmCtlUninstHandler',
                 'drmGetInterruptFromBusID', 'drmMap', 'drmMapBufs', 'drmScatterGatherAlloc', 'drmScatterGatherFree', 'drmUnmap', 'drmUnmapBufs',
                 'drmDMA')  # fx-chromefin: RADEONCPGetBuffer's DMA request, trapped too (fx-vialand)
        # Complete legacy wrappers now live in that same core. Keep every
        # forbidden DDX reference trapped without defining its real symbol.
        # (fx-vialand: the explicit list above, the DDX's references, never the
        # server's own; fx-chromefin's ATI LEGACY_DRM tuple is retired.)
        self._fixture('dri1-refusal', 'radeon_dri1_test.c', dri1=True,
                      link=['-Wl,' + ','.join('--wrap=' + name for name in wraps)])

    def test_dri1_target_compilation_and_symbol_isolation(self):
        self._target_compilation_and_symbol_isolation(True, False)

    def test_target_compilation_and_symbol_isolation(self):
        self._target_compilation_and_symbol_isolation(False, False)

    def test_exa_source_helpers(self):
        self._fixture('exa-helpers', 'radeon_exa_test.c', exa=True,
            extra=[DDX / 'ciuki/gen/radeon_exa_shared.c'],
            link=['-Wl,--wrap=exaDriverInit,--wrap=exaGetPixmapOffset,--wrap=exaMarkSync,--wrap=exaWaitSync,--wrap=exaMoveInPixmap,--wrap=exaDrawableIsOffscreen,--wrap=PictureTransformPoint'])

    def test_exa_target_compilation_and_symbol_isolation(self):
        self._target_compilation_and_symbol_isolation(True, True)

    def test_kms_target_compilation_and_symbol_isolation(self):
        self._target_compilation_and_symbol_isolation(True, True, kms=True)

    def _target_compilation_and_symbol_isolation(self, dri1, exa, kms=False):
        build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        out = self.out / ('target-kms' if kms else 'target-exa' if exa else 'target-dri1' if dri1 else 'target')
        out.mkdir()
        objects = self._server_objects(True)
        driver_objects = []
        for i, source in enumerate(RECIPE['XDDX']['driver_sources'](RECIPE['sources'](dri1, exa, kms))):
            obj = out / f'{i}.o'
            run(['clang', *build['CFLAGS'], *RECIPE['flags'](build['KERNEL_FRAME_LIMIT'], dri1, exa, kms),
                 *RECIPE['includes'](dri1=dri1, exa=exa, kms=kms), '-c', source, '-o', obj], capture_output=True, text=True)
            objects.append(obj)
            driver_objects.append(obj)
        combined = RECIPE['combine'](run, objects, out / 'radeon.o')
        strong = set()
        for obj in objects:
            raw = run(['llvm-nm', '--defined-only', '--extern-only', obj], capture_output=True, text=True).stdout
            symbols = {line.split()[-1] for line in raw.splitlines() if line.split()[-2].upper() not in {'W', 'V'}}
            self.assertFalse(strong & symbols, sorted(strong & symbols))
            strong |= symbols
        listing = run(['llvm-nm', '--defined-only', '--extern-only', combined], capture_output=True, text=True).stdout
        names = {line.split()[-1] for line in listing.splitlines()}
        self.assertEqual(names, {'radeon_ddx_card_info'} | ({'radeon_ddx_present_pixmaps',
            'radeon_ddx_present_acquire', 'radeon_ddx_present_submit', 'radeon_ddx_present_release',
            # fx-r300 c22 (design 21.36): DRI2 of a GL window on the KMS provider
            'radeon_ddx_window_acquire', 'radeon_ddx_window_copy', 'radeon_ddx_window_release',
            'radeon_ddx_shadow_access', 'radeon_ddx_shadow_window'} if kms else set()))
        dis = run(['llvm-objdump', '-d', '--no-show-raw-insn', combined], capture_output=True, text=True).stdout
        self.assertEqual(build['audit_disassembly'](dis, {}), [])
        undefined = run(['llvm-nm', '-u', combined], capture_output=True, text=True).stdout
        needed = {line.split()[-1] for line in undefined.splitlines()}
        missing = needed - RECIPE['XDDX']['ALLOWED_UNDEFINED']
        dependency_file = ROOT / ('build/codex/radeon-kms-dependencies.txt' if kms else 'build/codex/radeon-exa-dependencies.txt' if exa else 'build/codex/radeon-dri1-dependencies.txt' if dri1 else 'build/codex/radeon-ddx-dependencies.txt')
        dependency_file.write_text('NOT ADMITTED: unified-server source-stage dependencies\n' +
                                   ''.join(n + '\n' for n in sorted(missing)))
        print('Unified-server missing imports:', ' '.join(sorted(missing)))
        # These were genuine unresolved imports in round 1. Keep the
        # source-admission progress checked even though unrelated server/
        # DRM services still prevent linking a runnable full DDX.
        resolved = set('''__addsf3 __divsf3 __eqsf2 __fixsfsi __fixunsdfsi
            __fixunssfsi __floatunsisf __mulsf3 __nesf2 __subsf3 __truncdfsf2
            xf86I2CReadByte xf86I2CWriteByte xf86InterpretEDID xf86MonitorIsHDMI
            xf86CVTMode xf86ModeWidth xf86ModeHeight xf86ModeBandwidth
            xf86ModesAdd xf86ModesEqual xstrdup xf86VDrvMsgVerb RADEONCopySwap
            strcmp strncmp strcpy strcat strstr pci_device_cfg_read
            pci_device_cfg_write
            xf86AllocateEntityPrivateIndex xf86GetEntityPrivate xf86IsEntityShared
            xf86IsPrimInitDone xf86SetPrimInitDone xf86ClearPrimInitDone
            xf86GetNumEntityInstances xf86SetEntityInstanceForScreen xf86SetEntitySharable
            xf86GetDepth GetScratchPixmapHeader FreeScratchPixmapHeader
            xf86EnableDisableFBAccess xf86CrtcConfigInit xf86CrtcConfigPrivateIndex
            xf86CrtcCreate xf86CrtcSetSizeRange xf86DPMSSet LoadSubModule LoaderErrorMsg
            DetectMSP3430 Detect_FI1236 Detect_tda9885 Detect_uda1380 FI1236_set_tuner_type
            InitMSP3430 MSP3430SetSAP MSP3430SetVolume ResetMSP3430 TUNER_get_afc_hint
            TUNER_set_frequency fi1236_dump_status tda9885_dumpstatus tda9885_getstatus
            tda9885_setparameters uda1380_init uda1380_mute uda1380_setvolume exit TimerSet
            floor ceil fabs frexpf lrint rint sin cos log pow fmod
            RRConfigureOutputProperty RRChangeOutputProperty
            RRCrtcGammaSet RRFirstOutput
            xf86OutputCreate xf86OutputDestroy xf86OutputGetEDIDModes xf86OutputGetEDID xf86OutputSetEDID
            DetectTheatre InitTheatre RT_SetBrightness RT_SetConnector RT_SetContrast
            RT_SetInterlace RT_SetOutputVideoSize RT_SetSaturation RT_SetSharpness RT_SetStandard
            RT_SetTint ResetTheatreRegsForNoTVout open read close sscanf
            xf86CrtcSetMode xf86SetDesiredModes xf86SetSingleMode xf86RandR12PreInit
            xf86CrtcScreenInit xf86_cursors_init xf86_hide_cursors xf86_reload_cursors
            exaGetPixmapDriverPrivate xf86XVFillKeyHelperDrawable xf86XvMCCreateAdaptorRec xf86XvMCScreenInit
            xf86DiDGAInit xf86InitialConfiguration DamageDamageRegion shadowAdd shadowSetup shadowUpdatePackedWeak xddx_region_intersect'''.split())
        # fx-ddxnouveau (5c9dbd247): the unified xddx server provides libdrm's device and command entry points
        # (xddx/drm.c) and EXA's PictureTransformPoint/exaMoveInPixmap (xddx/exa.c, native_helpers.c).
        server_resolved = set('''drmClose drmCommandNone drmCommandWrite drmCommandWriteRead drmFreeVersion
            drmGetLibVersion drmGetVersion drmIoctl drmOpen PictureTransformPoint exaMoveInPixmap'''.split())
        resolved |= server_resolved
        unified_missing = set()
        self.assertFalse((resolved - unified_missing) & missing, sorted((resolved - unified_missing) & missing))
        # Source links resolve; full lifecycle/DRI/KMS admission remains a
        # separate gate. No source-stage import may broaden the kernel ABI.
        # Design 21.21: DRICloseScreen, DRIFinishScreenInit, DRIGetContext,
        # DRIGetDeviceInfo, DRIGetSAREAPrivate, DRILock, DRIUnlock and
        # GlxSetVisualConfigs resolve to the shared server's entry points
        # without a DRI1 screen; they must never reappear as imports.
        no_dri1_screen = set("""DRICloseScreen DRIFinishScreenInit DRIGetContext DRIGetDeviceInfo
            DRIGetSAREAPrivate DRILock DRIUnlock GlxSetVisualConfigs""".split())
        self.assertFalse(no_dri1_screen & missing, sorted(no_dri1_screen & missing))
        # Design 21.22: xf86ForceHWCursor is the shared server's ramdac
        # service; the two DRI2 scheduler handlers that the pinned DRI2 v3
        # server compiles out bind to the composition's unbound-reference
        # definitions. None may reappear as an import.
        shared_services = {'xf86ForceHWCursor', 'radeon_dri2_frame_event_handler', 'radeon_dri2_flip_event_handler'}
        self.assertFalse(shared_services & missing, sorted(shared_services & missing))
        if kms:
            self._dri2_v3_event_audit(driver_objects)
        conditional = set("""R600CopyToVRAM R600DisplayTexturedVideo R600LoadShaders
            drmAddBufs drmAddMap drmAgpAcquire drmAgpAlloc drmAgpBase drmAgpBind drmAgpDeviceId
            drmAgpEnable drmAgpFree drmAgpGetMode drmAgpRelease drmAgpUnbind drmAgpVendorId
            drmClose drmCommandNone drmCommandWrite drmCommandWriteRead drmCtlInstHandler
            drmCtlUninstHandler drmDMA drmFreeVersion drmGetInterruptFromBusID drmGetLibVersion
            drmGetVersion drmIoctl drmMap drmMapBufs drmOpen drmScatterGatherAlloc
            drmScatterGatherFree drmUnmap drmUnmapBufs xf86ForceHWCursor""".split())
        conditional.discard('xf86ForceHWCursor')  # design 21.22: the shared ramdac service
        # fx-gpumerge round 3: resolved by the shared server's libdrm personality (xddx/drm.c,
        # fx-ddxnouveau) over the provider's DRM transport.
        conditional -= set('drmClose drmCommandNone drmCommandWrite drmCommandWriteRead drmFreeVersion '
                           'drmGetLibVersion drmGetVersion drmIoctl drmOpen'.split())
        # fx-chromefin: the exact whole-wrapper inventory is provided by
        # xddx too. Unexpected missing or extra imports still fail equality.
        conditional -= SHARED_LEGACY_DRM
        if exa:
            conditional -= {'R600CopyToVRAM', 'R600DisplayTexturedVideo', 'R600LoadShaders'}
            conditional |= set("""ExaOffscreenMarkUsed PictureTransformPoint
                exaDrawableIsOffscreen exaDriverFini exaDriverInit exaGetPixmapOffset
                exaMarkSync exaMoveInPixmap exaOffscreenAlloc exaOffscreenFree exaWaitSync""".split())
        if exa:
            # Shared resident locked allocations now resolve too; migration
            # and DRM providers remain explicit source-stage dependencies.
            conditional -= set("exaDriverAlloc exaDriverInit exaDriverFini exaGetPixmapOffset exaMarkSync exaWaitSync exaOffscreenAlloc exaOffscreenFree".split())
            conditional -= {'exaDrawableIsOffscreen', 'exaMoveInPixmap'}
            conditional -= {'ExaOffscreenMarkUsed', 'PictureTransformPoint'}
        conditional -= server_resolved
        if kms:
            # Explicit source-stage imports, NOT a production allowlist.
            expected = set("""AddGeneralSocket DRI2CloseScreen DRI2ScreenInit ExaOffscreenMarkUsed FlushCallback
                PictureTransformPoint RegisterBlockAndWakeupHandlers ciuki_ddx_libdrm_drmAddBufs ciuki_ddx_libdrm_drmAddMap ciuki_ddx_libdrm_drmAgpAcquire
                ciuki_ddx_libdrm_drmAgpAlloc ciuki_ddx_libdrm_drmAgpBase ciuki_ddx_libdrm_drmAgpBind ciuki_ddx_libdrm_drmAgpDeviceId ciuki_ddx_libdrm_drmAgpEnable ciuki_ddx_libdrm_drmAgpFree
                ciuki_ddx_libdrm_drmAgpGetMode ciuki_ddx_libdrm_drmAgpRelease ciuki_ddx_libdrm_drmAgpUnbind ciuki_ddx_libdrm_drmAgpVendorId ciuki_ddx_libdrm_drmCtlInstHandler ciuki_ddx_libdrm_drmCtlUninstHandler
                ciuki_ddx_libdrm_drmDMA ciuki_ddx_libdrm_drmGetInterruptFromBusID ciuki_ddx_libdrm_drmMap ciuki_ddx_libdrm_drmMapBufs ciuki_ddx_libdrm_drmScatterGatherAlloc ciuki_ddx_libdrm_drmScatterGatherFree
                ciuki_ddx_libdrm_drmUnmap ciuki_ddx_libdrm_drmUnmapBufs exaDrawableIsOffscreen exaMoveInPixmap radeon_dri2_flip_event_handler radeon_dri2_frame_event_handler
                radeon_kms_ddx_close radeon_kms_ddx_end radeon_kms_ddx_ioctl radeon_kms_ddx_map radeon_kms_ddx_master radeon_kms_ddx_open
                radeon_kms_ddx_read radeon_kms_ddx_unmap xf86CrtcRotate xf86CrtcSetScreenSubpixelOrder xf86ForceHWCursor xf86OutputFindClosestMode
                xf86_crtc_clip_video_helper xorgGetVersion""".split())
            expected -= {'DRI2CloseScreen', 'DRI2ScreenInit', 'exaDrawableIsOffscreen', 'exaMoveInPixmap', 'FlushCallback',
                         'AddGeneralSocket', 'RegisterBlockAndWakeupHandlers'}
            expected.add('radeon_kms_ddx_ready')
            expected |= {'radeon_kms_ddx_map_bo', 'radeon_kms_ddx_unmap_bo'}
            # fx-gpumerge round 6: the server's one libdrm core serves ATI's
            # drmIsMaster (AUTH_MAGIC 0) and maps every view by lease
            # (radeon_drm_transport.c), so the plain map and master queries
            # are no longer transport imports.
            expected -= {'radeon_kms_ddx_map', 'radeon_kms_ddx_unmap', 'radeon_kms_ddx_master'}
            expected -= {'ciuki_ddx_libdrm_' + n for n in runpy.run_path(str(DDX / 'ciuki/generate.py'))['LEGACY_DRM']}
            expected -= {'xf86OutputFindClosestMode', 'xf86CrtcSetScreenSubpixelOrder', 'xf86_crtc_clip_video_helper'}
            expected.discard('xorgGetVersion')
            expected.discard('xf86CrtcRotate')
            expected -= {'ExaOffscreenMarkUsed', 'PictureTransformPoint'}
            # Design 21.22: the ramdac's xf86ForceHWCursor and the DRI2 v3
            # composition's two event handler definitions.
            expected -= {'xf86ForceHWCursor', 'radeon_dri2_frame_event_handler', 'radeon_dri2_flip_event_handler'}
            self.assertEqual(missing, expected)
            # fx-r300 continuation 18 (f7-family-radeon-r300.md 21.29): RADEON.CKM's port recipe is
            # this composition; module_port_object links it against the kernel's one server
            # (imported names) with the transport imports resolved inside the module.
            production = runpy.run_path(str(VIDEO / 'radeon2d/build.py'))
            self.assertEqual(set(production['MODULE_IMPORTS']), missing)
            self.assertEqual([Path(s) for s in production['sources']()], [Path(s) for s in RECIPE['sources'](kms=True)])
            self.assertEqual(production['flags'](4096), RECIPE['flags'](4096, kms=True))
            server_names = RECIPE['XDDX']['server_globals'](self._server_objects(True))
            port = RECIPE['XDDX']['link_ports'](run, [], [(driver_objects, production['EXPORTS'])],
                out / 'radeon2d_ddxport.o', allowed=set(RECIPE['XDDX']['ALLOWED_UNDEFINED']) | missing,
                imported=server_names)
            port_listing = run(['llvm-nm', '--defined-only', '--extern-only', port], capture_output=True, text=True).stdout
            self.assertEqual({line.split()[-1] for line in port_listing.splitlines()},
                             {'ciuki_radeon_kms_activate', 'ciuki_radeon_kms_deactivate', 'ciuki_radeon_kms_idle',
                              'ciuki_radeon_kms_scanout', 'ciuki_radeon_kms_driver',
                              # fx-r300 c21 (design 21.34): production PRESENT through the server's DRI2
                              'ciuki_radeon_kms_authenticate', 'ciuki_radeon_kms_present_acquire',
                              'ciuki_radeon_kms_present_submit', 'ciuki_radeon_kms_present_release',
                              # fx-r300 c22 (design 21.36): DRI2 of a GL window
                              'ciuki_radeon_kms_window_acquire', 'ciuki_radeon_kms_window_submit',
                              'ciuki_radeon_kms_window_release',
                              # fx-r300 c23 (design 21.38): a lease's mode on the CRTC (RRSetCrtcConfig)
                              'ciuki_radeon_kms_crtc_valid', 'ciuki_radeon_kms_crtc_set',
                              # fx-r300 c24 (design 21.44): the screen resize (RRSetScreenConfig)
                              'ciuki_radeon_kms_screen_valid', 'ciuki_radeon_kms_screen_set'})
            port_undefined = {line.split()[-1] for line in run(['llvm-nm', '-u', port], capture_output=True,
                                                                  text=True).stdout.splitlines()}
            self.assertLessEqual(port_undefined, server_names | set(RECIPE['XDDX']['ALLOWED_UNDEFINED']) | missing)
            self.assertLessEqual(missing, port_undefined)
            self.assertEqual(build['audit_disassembly'](run(['llvm-objdump', '-d', '--no-show-raw-insn', port],
                             capture_output=True, text=True).stdout, {}), [])
            fields = run(['llvm-size', port], capture_output=True, text=True).stdout.splitlines()[-1].split()
            module_port = dict(zip(('text', 'data', 'bss'), map(int, fields[:3])))
            module_port['server_imports'] = len(port_undefined & server_names)
            (ROOT / 'build/codex/radeon-kms-module-port-size.json').write_text(json.dumps(module_port, indent=2) + '\n')
            print('RADEON.CKM port (radeon2d/build.py): exports ciuki_radeon_kms_*, transport imports inside the '
                  'module, server imported, no FPU/SIMD; size', json.dumps(module_port))
        else:
            self.assertEqual(missing, unified_missing | (conditional if dri1 else set()))
        self.assertNotIn('ioctl', needed)  # always the private DRM provider, never a host syscall
        # This is a source-stage gate, never a relaxed kernel allowlist.
        self.assertNotIn('radeon_crtc_load_cursor_argb', missing)
        report = dependency_file
        report.parent.mkdir(parents=True, exist_ok=True)
        report.write_text(('NOT ADMITTED: unresolved services beyond the kernel C subset\n' if missing else 'No unresolved symbols beyond the kernel C subset; lifecycle qualification still required\n') +
                          ''.join(n + '\n' for n in sorted(missing)))
        ports = [combined]
        for family in ('vesa', 's3virge', 's3savage', 'mach64', 'tdfx'):
            port, _ = self._sibling_target(family, build)
            exports = run(['llvm-nm', '--defined-only', '--extern-only', port], capture_output=True, text=True).stdout
            other = {line.split()[-1] for line in exports.splitlines()}
            self.assertFalse(names & other, sorted(names & other))
            names |= other
            ports.append(port)
        run(['ld.lld', '-m', 'elf_i386', '-r', *ports, '-o', out / 'six-ports.o'])
        # The old six-port check above localizes a server in each library.
        # Also exercise the actual unified link: ONE server, Radeon and three
        # native sibling drivers. The allowlist is only this explicit source
        # stage's dependencies; the kernel allowlist remains unchanged.
        native = [(driver_objects, 'radeon_ddx_*')]
        for family, exports in (('s3virge', 's3v_port_*'), ('mach64', 'm64_port_*'), ('tdfx', 'tdfx_port_*')):
            _, own = self._sibling_target(family, build)
            native.append((own, exports))
        server = self._server_objects(True)
        unified = RECIPE['XDDX']['link_ports'](run, server, native, out / 'one-server.o',
            allowed=RECIPE['XDDX']['ALLOWED_UNDEFINED'] | missing)
        all_symbols = run(['llvm-nm', unified], capture_output=True, text=True).stdout.splitlines()
        self.assertEqual(sum(line.split()[-1] == 'xddx_current' for line in all_symbols), 1)
        own = out / 'radeon-driver.o'
        run(['ld.lld', '-m', 'elf_i386', '-r', *driver_objects, '-o', own])
        # A host-only size witness keeps the real DriverRec graph reachable.
        # The production port still exports only inventory and is not admitted.
        witness = out / 'size-witness.c'
        witness.write_text('#include "xddx.h"\nextern DriverRec RADEON;\n'
                           'DriverPtr radeon_ddx_size_witness(void) { return &RADEON; }\n')
        witness_obj = out / 'size-witness.o'
        run(['clang', *build['CFLAGS'], *RECIPE['flags'](4096, dri1, exa, kms),
             *RECIPE['includes'](dri1=dri1, exa=exa, kms=kms), '-c', witness, '-o', witness_obj],
            capture_output=True, text=True)
        rooted = RECIPE['XDDX']['link_ports'](run, server,
            [([*driver_objects, witness_obj], 'radeon_ddx_*')], out / 'radeon-rooted.o',
            allowed=RECIPE['XDDX']['ALLOWED_UNDEFINED'] | missing)
        def footprint(path):
            fields = run(['llvm-size', path], capture_output=True, text=True).stdout.splitlines()[-1].split()
            return dict(zip(('text', 'data', 'bss'), map(int, fields[:3])))
        profile = 'kms' if kms else 'exa' if exa else 'dri1' if dri1 else 'ums'
        sizes = {'driver': footprint(own), 'driver_and_server_uncollected': footprint(combined),
                 'driver_record_rooted_with_server': footprint(rooted),
                 'unified_four_ports_inventory_root': footprint(unified),
                 'driver_objects': len(driver_objects), 'server_objects': len(server),
                 'imports': sorted(missing)}
        (ROOT / f'build/codex/radeon-{profile}-size.json').write_text(json.dumps(sizes, indent=2) + '\n')
        print('one server / four native ports: PASS; target sizes', json.dumps(sizes))
        print('raw nm: no duplicate strong definitions before localization; nm + real link: all six DDX ports, no external collisions')
        exports = 'copy + inventory exports' if kms else 'only inventory export'
        # Continuation 18: the KMS profile is RADEON.CKM's port; the display owner's call is design 21.29.
        state = 'RADEON.CKM port linked, owner call pending (design 21.29)' if kms else 'lifecycle not admitted'
        print(f'Radeon {profile.upper()}: {len(objects)} target objects, no FPU/SIMD; {exports}; '
              f'{len(missing)} imports beyond kernel C; {state}')


if __name__ == '__main__':
    unittest.main()
