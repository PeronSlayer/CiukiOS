"""fx-ddxintel host gates; no image/guest. H1 execution belongs to the lead."""
from pathlib import Path
import hashlib
import os
import json
import tarfile
import runpy
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
DDX = ROOT / 'third_party/xf86-video-intel-2.21.15'
R = runpy.run_path(str(VIDEO / 'intelddx/build.py'))
X = runpy.run_path(str(VIDEO / 'xddx/build.py'))
# Production composition: the driver owns no server source and the server
# has its default configuration and includes, independent of Intel's config.
MODEL_SOURCES = [(s, True) for s in X['driver_sources'](R['sources']())] + [
                (s, False) for s in X['server_sources']()]
def run(args, **kwargs):
    return subprocess.run([str(a) for a in args], check=True, **kwargs)
def gtt_chips():
    """The Intel graphics device ids (i810, i810-DC100, i810E, i815) test_gtt_provider sweeps.

    fx-hostred2b: tests/host/suite_groups.json partitions the test with
    CIUKI_INTEL_GTT_CHIPS over this universe (each group sweeps one chip at
    both apertures); one sanitized sweep takes 115-190 s under nice 19, so the
    eight default sweeps and the sanitized Mesa build do not fit one 900 s
    host command, nor four sweeps a 600 s group on a loaded workstation."""
    return ['7121', '7123', '7125', '1132']
class IntelDdx(unittest.TestCase):
    def test_gtt_provider(self):
        """The actual DDX binds/draws through the one kernel GTT provider."""
        agp = runpy.run_path(str(ROOT / 'src/kernel/drivers/agp/build.py'))
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='intel-gtt-', dir=folder) as temp:
            out = Path(temp); objects = []
            for i, (src, driver) in enumerate(MODEL_SOURCES):
                obj = out / f'ddx-{i}.o'
                inc = R['includes']() if driver else X['server_includes']()
                config = [] if driver else X['SERVER_DEFINES']
                upstream = bool({'gen', 'upstream', 'xorg-server-headers', 'newlib-xddx-math'} & set(src.parts))
                sanitizer = 'address' if upstream else 'address,undefined'
                run(['clang', '-std=gnu99', '-O1', '-g', '-fno-strict-aliasing',
                     '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all',
                     '-Wno-everything', *inc, *config, '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H',
                     '-c', src, '-o', obj]); objects.append(obj)
            provider = []
            for i, src in enumerate(agp['sources']()):
                obj = out / f'agp-{i}.o'
                run(['clang', '-std=c17', '-O1', '-g', '-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all', '-mllvm', '-asan-globals-live-support=0',
                     *agp['flags'](), *agp['includes'](),
                     '-c', src, '-o', obj]); provider.append(obj)
            combined = agp['combine'](run, provider, out / 'agp.o', linker=('ld.lld',))
            binary = out / 'intel-gtt'
            run(['clang', '-std=c17', '-O1', '-g', '-fsanitize=address,undefined',
                 '-fno-sanitize-recover=all', *R['includes'](False),
                 '-I', ROOT / 'src/kernel/include', ROOT / 'tests/host/intel_ddx_gtt_test.c',
                 VIDEO / 'xddx/agp_kernel.c', *objects, combined, '-o', binary])
            run([binary])
            # fx-intelops round 4 item 3: the whole i810 DRM module (combined by its
            # recipe: only ci810_* global), its owner glue and the libdrm provider.
            i810 = runpy.run_path(str(VIDEO / 'i810/i810_drm/build.py'))
            module = []
            for i, src in enumerate(i810['sources']()):
                obj = out / f'i810-drm-{i}.o'
                run(['clang', '-std=gnu17', '-O1', '-g', '-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all', '-mllvm', '-asan-globals-live-support=0',
                     *i810['flags'](), *i810['includes'](), '-c', src, '-o', obj]); module.append(obj)
            module = [i810['combine'](run, module, out / 'i810_drm.o', linker=('ld.lld',))]
            for name in ('drm_owner.c', 'drm_provider.c', 'mesa_module.c'):
                obj = out / ('i810-' + name[:-2] + '.o')
                run(['clang', '-std=gnu17', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                     '-DI810_DRM_OWNER_HOST', '-c', VIDEO / 'i810' / name, '-o', obj]); module.append(obj)
            # fx-intelops round 6 item D: Mesa 7.11.2 i810 (the host library
            # test_mesa_i810.py builds) as the module's client. A partial link
            # keeps only the two intel_owner_mesa_* test entries global, so Mesa's libdrm
            # personality (sdk/mesa/dri_platform.c) never meets the server's.
            mesa = runpy.run_path(str(ROOT / 'sdk/mesa/build.py'))
            library = mesa['build'](ROOT / 'build/host/mesa-i810-sanitize', sanitize='address,undefined')
            client = out / 'owner-mesa.o'
            run(['clang', '-std=c17', '-D_GNU_SOURCE', '-DPTHREADS', '-DHAVE_PTHREAD', '-DIN_DRI_DRIVER', '-D__user=',
                 '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                 *[a for d in [ROOT, ROOT / 'sdk/mesa', *mesa['includes']()] for a in ('-I', d)],
                 '-c', ROOT / 'tests/host/intel_ddx_owner_mesa.c', '-o', client])
            bridge = out / 'owner-mesa-bridge.o'
            run(['ld', '-r', client, library, '-o', bridge])
            run(['objcopy', '--keep-global-symbol=intel_owner_mesa_frame', '--keep-global-symbol=intel_owner_mesa_device_frame', bridge])
            module.append(bridge)
            for i, src in enumerate((ROOT / 'tests/host/i810_module_backend_test.c',
                                     VIDEO / 'i810/mesa_drm.c', VIDEO / 'drm/drm.c')):
                obj = out / f'module-backend-{i}.o'
                run(['clang', '-std=gnu17', '-O1', '-g', '-Wno-everything',
                     '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all', '-I', ROOT / 'src/kernel/include', '-c', src, '-o', obj])
                module.append(obj)

            # Keep each allocation sweep within the host command bound on
            # a busy workstation. Two sequential 32/64 shards cover the
            # same default cases; this selects no image/build variant.
            apertures = tuple(int(a) for a in os.environ.get('CIUKI_INTEL_GTT_APERTURES', '32,64').split(','))
            self.assertTrue(apertures and set(apertures) <= {32, 64} and len(set(apertures)) == len(apertures))
            chips = tuple(os.environ.get('CIUKI_INTEL_GTT_CHIPS', ','.join(gtt_chips())).split(','))
            self.assertTrue(chips and set(chips) <= set(gtt_chips()) and len(set(chips)) == len(chips))
            for aperture in apertures:
                owner_binary = out / f'intel-owner-{aperture}'
                run(['clang', '-std=c17', '-O1', '-g', '-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all', '-DINTEL_DDX_OWNER_HOST', f'-DAPERTURE=({aperture}u<<20)',
                     *R['includes'](False), '-I', ROOT / 'src/kernel/include',
                     ROOT / 'tests/host/intel_ddx_owner_test.c', VIDEO / 'intelddx/owner.c',
                     ROOT / 'tests/host/intel_ddx_record_host.c',     # fx-intelops round 10: driver.c's record()
                     VIDEO / 'xddx/agp_kernel.c', *objects, combined, *module, '-Wl,--gc-sections', '-lm', '-pthread', '-o', owner_binary])
                for chip in chips:
                    print(f'Intel DDX allocation sweep: {aperture} MiB, chip {chip}', flush=True)
                    run([owner_binary, chip])

    def test_object_layout(self):
        # Independent oracle from the pristine pinned record declarations.
        # Neither a public SDK record nor a host's assumed pointer width.
        text = (ROOT / 'third_party/xorg-server-headers/reference/pixmapstr.h').read_text()
        record = text[text.index('typedef struct _Drawable {'):text.index('#endif /* PIXMAPSTRUCT_H */')]
        record = record.replace('DrawableRec', 'OracleDrawableRec').replace('PixmapRec', 'OraclePixmapRec')
        record = record.replace('struct _Drawable', 'struct _OracleDrawable').replace('struct _Pixmap', 'struct _OraclePixmap')
        checks = ['#include "xddx_objects.h"\n', record,
                  '_Static_assert(__builtin_types_compatible_p(xPoint, DDXPointRec), "pinned miscstruct point alias");\n']
        for native, oracle, fields in (
            ('DrawableRec', 'OracleDrawableRec', 'type class depth bitsPerPixel id x y width height pScreen serialNumber'),
            ('PixmapRec', 'OraclePixmapRec', 'drawable devPrivates refcnt devKind devPrivate usage_hint')):
            checks.append(f'_Static_assert(sizeof({native}) == sizeof({oracle}), "{native} size");\n')
            for field in fields.split():
                checks.append(f'_Static_assert(offsetof({native}, {field}) == offsetof({oracle}, {field}), "{native}.{field}");\n')
        gc = (ROOT / 'third_party/xorg-server-headers/reference/gcstruct.h').read_text()
        gc = gc[gc.index('typedef struct _GCFuncs'):gc.index('#endif /* GCSTRUCT_H */')]
        import re
        gc = re.sub(r'\b(GCFuncs|GCOps|GC)\b', lambda m: 'Oracle' + m[0], gc)
        for tag in ('_GCFuncs', '_GCOps', '_GC'):
            gc = gc.replace('struct ' + tag, 'struct _Oracle' + tag[1:])
        checks.append(gc)
        for native, fields in (
            ('GCFuncs', 'ValidateGC ChangeGC CopyGC DestroyGC ChangeClip DestroyClip CopyClip devPrivate'),
            ('GCOps', 'FillSpans SetSpans PutImage CopyArea CopyPlane PolyPoint Polylines PolySegment PolyRectangle PolyArc FillPolygon PolyFillRect PolyFillArc PolyText8 PolyText16 ImageText8 ImageText16 ImageGlyphBlt PolyGlyphBlt PushPixels devPrivate'),
            ('GC', 'pScreen depth alu lineWidth dashOffset numInDashList dash planemask fgPixel bgPixel tile stipple patOrg font clipOrg lastWinOrg clientClip stateChanges serialNumber funcs ops devPrivates pRotatedPixmap pCompositeClip')):
            checks.append(f'_Static_assert(sizeof({native}) == sizeof(Oracle{native}), "{native} size");\n')
            for field in fields.split():
                checks.append(f'_Static_assert(offsetof({native}, {field}) == offsetof(Oracle{native}, {field}), "{native}.{field}");\n')
        # Bitfields cannot appear in offsetof; compare their byte placement
        # in the executable model separately, using the original record.
        checks.append('int main(void) { GC a; OracleGC b; unsigned bits=~0u;\n')
        for field in 'lineStyle capStyle joinStyle fillStyle fillRule arcMode subWindowMode graphicsExposures clientClipType miTranslate tileIsPixel fExpose freeCompClip unused'.split():
            checks.append(f'memset(&a,0,sizeof(a)); memset(&b,0,sizeof(b)); a.{field}=bits; b.{field}=bits; if (memcmp(&a,&b,sizeof(a))) return 1;\n')
        checks.append('return 0;}\n')
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-layout-', dir=folder) as temp:
            source = Path(temp) / 'layout.c'; source.write_text(''.join(checks))
            for width in (32, 64):
                run(['clang', f'-m{width}', '-std=c17', '-Wall', '-Wextra', '-Werror',
                     *R['includes'](False), '-fsyntax-only', source])
            binary = Path(temp) / 'layout'
            run(['clang', '-std=c17', '-Wall', '-Wextra', '-Werror',
                 '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                 *R['includes'](False), source, '-o', binary])
            run([binary])
    def test_inventory(self):
        run(['python3', DDX / 'ciuki/generate.py', '--check'])
        run(['python3', ROOT / 'third_party/xorg-server-headers/ciuki/generate.py', '--check'])
        MATH = ROOT / 'third_party/newlib-xddx-math'  # the one newlib import (fx-xddxinteg)
        for base in (DDX, MATH):
            for line in (base / 'SHA256SUMS').read_text().splitlines():
                digest, name = line.split('  ', 1)
                self.assertEqual(hashlib.sha256((base / name).read_bytes()).hexdigest(), digest, name)
        for base, archive_name, expected in (
            (DDX, 'xf86-video-intel-2.21.15.tar.bz2', '7d5a140f82a72fd1cbc8a664d66c3d4eca47ee240ca4927b8a98d7af6f65d6fc'),
            (MATH, 'newlib-4.5.0.20241231.tar.gz', '33f12605e0054965996c25c1382b3e463b0af91799001f5bb8c0630f2ec8c852')):
            archive = base / archive_name
            self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), expected)
            record = json.loads((base / 'UPSTREAM.json').read_text())
            with tarfile.open(archive) as tar:
                prefix = tar.getmembers()[0].name.split('/')[0] + '/'
                if base == DDX:
                    paths = {str(p.relative_to(base)):str(p.relative_to(base / 'upstream'))
                             for p in (base / 'upstream').rglob('*') if p.is_file()}
                    self.assertEqual(set(paths.values()), {m.name.removeprefix(prefix) for m in tar.getmembers() if m.isfile()})
                else:
                    paths = {'upstream/' + name: name for name in record['files']}
                    self.assertIn('newlib/libm/math/e_log.c', record['files'])
                for dest, original in paths.items():
                    self.assertEqual((base / dest).read_bytes(), tar.extractfile(prefix + original).read(), dest)
    def test_model(self):
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='intel-ddx-', dir=folder) as temp:
            out = Path(temp); objects = []
            san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']
            for i, (src, driver) in enumerate(MODEL_SOURCES):
                obj = out / f'{i}.o'
                # Upstream uses historical signed shifts; address-sanitize it,
                # and UBSan all platform glue (same policy as existing DDX gates).
                upstream = bool({'gen', 'upstream', 'xorg-server-headers', 'newlib-xddx-math'} & set(src.parts))
                checked = src.name.startswith('native_fb') or src.name in ('native_regions.c', 'native_region16.c', 'native_xvclip.c', 'native_migc.c', 'native_fbfillrect.c', 'native_fbfillsp.c')
                flags = ['-w', *san] if checked else ['-w', '-fsanitize=address'] if upstream else ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', *san]
                inc = R['includes'](False) if driver else X['server_includes'](False)
                config = [] if driver else X['SERVER_DEFINES']
                run(['clang', '-std=gnu99', '-O1', '-g', *inc, *config, '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H',
                     *flags, '-c', src, '-o', obj]); objects.append(obj)
            for test in ('intel_ddx_test.c', 'xddx_agp_test.c', 'xddx_vbe_ddc_test.c', 'xddx_objects_test.c', 'xddx_regions_test.c', 'xddx_fb_test.c', 'xddx_gc_test.c'):
                binary = out / test.removesuffix('.c')
                run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *san,
                     *R['includes'](False), ROOT / 'tests/host' / test, *objects, '-lm', '-o', binary])
                done = subprocess.run([str(binary)], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                print(done.stdout, end='')
                print(done.stderr, end='')
                if test == 'intel_ddx_test.c':
                    self.assertEqual(done.stdout, (ROOT / 'tests/host/intel_ddx_golden.txt').read_text())
    def test_log(self):
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-log-', dir=folder) as temp:
            binary = Path(temp) / 'log'
            san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
            # The pristine newlib e_log.c with the shared math configuration,
            # the private xddx_log entry and the one rint (newlib s_rint.c through
            # xddx/math/rint.c since fx-xddxinteg round 2).
            math = ROOT / 'third_party/newlib-xddx-math/upstream/newlib/libm'
            elog = Path(temp) / 'e_log.o'
            rint = Path(temp) / 'rint.o'
            run(['clang', '-std=gnu99', '-O2', '-ffp-contract=off', '-w', *san, '-I', VIDEO / 'xddx/math/include',
                 '-I', math / 'common', '-c', math / 'math/e_log.c', '-o', elog])
            run(['clang', '-std=gnu99', '-O2', '-ffp-contract=off', '-w', *san, '-I', VIDEO / 'xddx/math/include',
                 '-I', math / 'common', '-c', VIDEO / 'xddx/math/rint.c', '-o', rint])
            run(['clang', '-std=c17', '-O2', '-ffp-contract=off', *san, ROOT / 'tests/host/xddx_log_test.c',
                 VIDEO / 'xddx/math/log.c', VIDEO / 'xddx/softfloat.c', elog, rint, '-lm', '-o', binary])
            run([binary])
    def test_single(self):
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-single-', dir=folder) as temp:
            binary = Path(temp) / 'single'
            run(['clang', '-std=c17', '-O2', '-ffp-contract=off', '-fsanitize=address,undefined',
                 '-fno-sanitize-recover=all', ROOT / 'tests/host/xddx_single_test.c',
                 VIDEO / 'xddx/softfloat.c', '-o', binary])
            run([binary])
    @unittest.skipIf(os.environ.get('CIUKI_SKIP_H1') == '1', 'i386 H1 execution requires lead outside sandbox')
    def test_h1(self):
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='intel-ddx-h1-', dir=folder) as temp:
            out = Path(temp); objects = []
            for i, (src, driver) in enumerate(MODEL_SOURCES):
                obj = out / f'{i}.o'
                inc = R['includes']() if driver else X['server_includes']()
                config = [] if driver else X['SERVER_DEFINES']
                run(['clang', '-m32', '-march=pentiumpro', '-ffreestanding', '-fno-builtin', '-mno-80387',
                     '-mno-sse', '-mno-sse2', '-mno-mmx', '-fno-strict-aliasing', '-std=gnu99', '-O2',
                     '-Wno-everything', *inc, *config, '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H',
                     '-c', src, '-o', obj]); objects.append(obj)
            for test in ('intel_ddx_test.c', 'xddx_agp_test.c', 'xddx_vbe_ddc_test.c', 'xddx_objects_test.c', 'xddx_regions_test.c', 'xddx_fb_test.c', 'xddx_gc_test.c'):
                binary = out / test.removesuffix('.c')
                run(['clang', '-m32', '-std=c17', '-O1', *R['includes'](False),
                     ROOT / 'tests/host' / test, *objects, '-o', binary])
                done = run([binary], capture_output=True, text=True)
                if test == 'intel_ddx_test.c':
                    self.assertEqual(done.stdout, (ROOT / 'tests/host/intel_ddx_golden.txt').read_text())
                print(done.stdout, end='')
    def test_target(self):
        k = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='intel-ddx-target-', dir=folder) as temp:
            out = Path(temp); objects = []
            for i, src in enumerate(R['sources']()):
                obj = out / f'{i}.o'
                run(['clang', *k['CFLAGS'], *R['flags'](k['KERNEL_FRAME_LIMIT']), *R['includes'](),
                     '-Werror=implicit-function-declaration', '-c', src, '-o', obj]); objects.append(obj)
            port = R['combine'](run, objects, out / 'intel.o')
            names = {l.split()[-1] for l in run(['llvm-nm', '--defined-only', '--extern-only', port], capture_output=True, text=True).stdout.splitlines()}
            self.assertTrue(names); self.assertTrue(all(n.startswith('intel_ddx_') for n in names))
            undefined = {l.split()[-1] for l in run(['llvm-nm', '-u', port], capture_output=True, text=True).stdout.splitlines()}
            self.assertLessEqual(undefined, R['ALLOWED_UNDEFINED'])
            dis = run(['llvm-objdump', '-d', '--no-show-raw-insn', port], capture_output=True, text=True).stdout
            self.assertEqual(k['audit_disassembly'](dis, {}), [])
            owner = out / 'owner.o'
            run(['clang', *k['CFLAGS'], '-I', ROOT / 'src/kernel/include', '-c',
                 VIDEO / 'intelddx/owner.c', '-o', owner])
            owner_names = {l.split()[-1] for l in run(['nm', '-g', '--defined-only', owner],
                           capture_output=True, text=True).stdout.splitlines() if len(l.split()) == 3}
            self.assertEqual(owner_names, {'intel_ddx_owner_begin', 'intel_ddx_owner_end', 'intel_ddx_owner_port',
                                           'intel_ddx_owner_publish', 'intel_ddx_owner_end_in_change'})
            self.assertFalse(owner_names & names)
            run(['ld.lld', '-m', 'elf_i386', '-r', '-o', out / 'owned.o', port, owner])
            dis = run(['llvm-objdump', '-d', '--no-show-raw-insn', owner], capture_output=True, text=True).stdout
            self.assertEqual(k['audit_disassembly'](dis, {}), [])
            registration = out / 'registration.o'
            run(['clang', *k['CFLAGS'], '-I', ROOT / 'src/kernel/include', '-c',
                 VIDEO / 'intelddx/driver.c', '-o', registration])
            run(['ld.lld', '-m', 'elf_i386', '-r', '-o', out / 'registered.o', port, owner, registration])
    def test_unified_target(self):
        """The production link machinery, with Intel beside another port;
        no Intel copy of the server and no canonical image admission."""
        k = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        x = runpy.run_path(str(VIDEO / 'xddx/build.py'))
        def quiet(argv):
            return run(argv, capture_output=True, text=True)
        def sizes(obj):
            return tuple(map(int, quiet(['llvm-size', obj]).stdout.splitlines()[-1].split()[:3]))
        folder = ROOT / 'build/host'; folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='intel-ddx-unified-', dir=folder) as temp:
            out = Path(temp)
            server = k['xddx_server_objects'](out, quiet)
            gc_sizes = [sizes(o) for o in server if o.stem in ('xddxsrv_xddx_gc', 'xddxsrv_xddx_gcstate', 'xddxsrv_ciuki_native_migc', 'xddxsrv_ciuki_native_fbfillrect', 'xddxsrv_ciuki_native_fbfillsp', 'xddxsrv_ciuki_native_fbbitmap')]
            self.assertEqual(len(gc_sizes), 6)
            gc_total = tuple(sum(v[i] for v in gc_sizes) for i in range(3))
            bitmap = next(o for o in server if o.stem == 'xddxsrv_ciuki_native_fbbitmap')
            print(f'Pinned bitmap converter before section GC (text/data/bss): {sizes(bitmap)}')
            objects, exports, native = k['ddx_port_objects']('drivers/video/intelddx/build.py', out, quiet)
            self.assertTrue(native)
            self.assertEqual(len(objects), len(R['UPSTREAM']) + 2)
            own = out / 'intel-driver.o'
            quiet(['ld.lld', '-m', 'elf_i386', '-r', '-o', own, *objects])
            alone = x['link_ports'](quiet, server, [(objects, exports)], out / 'intel-shared.o')
            other, other_exports, native = k['ddx_port_objects']('drivers/video/s3virge/build.py', out, quiet)
            self.assertTrue(native)
            bundle = x['link_ports'](quiet, server, [(objects,exports),(other,other_exports)], out / 'both.o')
            symbols = quiet(['llvm-nm', '--defined-only', bundle]).stdout.splitlines()
            for name in ('xddx_current', 'xddx_open', 'xf86Screens', 'vgaHWInit', '__adddf3'):
                self.assertEqual(sum(l.split()[-1] == name for l in symbols), 1, name)
            names = {l.split()[-1] for l in quiet(['llvm-nm', '-g', '--defined-only', bundle]).stdout.splitlines()}
            self.assertTrue(names and all(n.startswith(('intel_ddx_', 's3v_port_')) for n in names))
            self.assertLessEqual({l.split()[-1] for l in quiet(['llvm-nm', '-u', bundle]).stdout.splitlines()}, x['ALLOWED_UNDEFINED'])
            dis = quiet(['llvm-objdump', '-d', '--no-show-raw-insn', bundle]).stdout
            self.assertEqual(k['audit_disassembly'](dis, {}), [])
            print(f'Shared GC slice before section GC (text/data/bss): {gc_total}; '
                  'unreferenced native services are dropped from the current Intel port')
            print(f'Intel unified target footprint (text/data/bss): driver={sizes(own)}, '
                  f'with shared server={sizes(alone)}, Intel+ViRGE={sizes(bundle)}; '
                  'one server, exports, unresolved symbols and no-FPU PASS')
if __name__ == '__main__':
    os.environ.setdefault('ASAN_OPTIONS', 'detect_leaks=1')
    unittest.main()
