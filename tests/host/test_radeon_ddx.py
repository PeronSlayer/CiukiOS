"""fx-ddxradeon source-stage tests, not full DDX lifecycle admission.

Run with ASAN_OPTIONS=detect_leaks=0 inside the Codex sandbox; the lead reruns
with leak checking outside. No H1, guest or image build. The target check
explicitly reports dependencies that still block canonical build admission.
"""
from pathlib import Path
import hashlib
import json
import runpy
import re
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

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_release_and_views(self):
        run([sys.executable, '-B', VIDEO / 'xddx/generate.py', '--check'])
        run([sys.executable, '-B', DDX / 'ciuki/generate.py', '--check'])
        run([sys.executable, '-B', RECIPE['LIBM'] / 'ciuki/generate.py', '--check'])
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
        self.assertEqual(record['archive_sha256'], SHA256)
        self.assertEqual(hashlib.sha256((DDX / record['archive']).read_bytes()).hexdigest(), SHA256)
        math_record = json.loads((RECIPE['LIBM'] / 'UPSTREAM.json').read_text())
        sdk_pin = json.loads((ROOT / 'config/sdk-pins.json').read_text())['newlib']
        self.assertEqual(math_record['archive_sha256'], sdk_pin['sha256'])
        with tarfile.open(RECIPE['LIBM'] / math_record['archive']) as archive:
            for name, original in math_record['original_paths'].items():
                self.assertEqual((RECIPE['LIBM'] / name).read_bytes(),
                                 archive.extractfile(sdk_pin['directory'] + '/' + original).read(), name)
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

    def test_shared_extended_services(self):
        binary = self.out / 'extended'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-DXDDX_EXTENDED_I2C', ROOT / 'tests/host/xddx_extended_test.c',
             VIDEO / 'xddx/extended.c', VIDEO / 'xddx/xserver.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-lm', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_shared_libm(self):
        out = self.out / 'math'
        out.mkdir()
        # Prefix only the imported math objects, so the fixture's references
        # really go to the independent host libm. No shared libc interposition.
        rename = ['-D' + n + '=xddx_math_' + n for n in RECIPE['MATH_NAMES']]
        objects = []
        for i, source in enumerate((*RECIPE['MATH'], VIDEO / 'xddx/libm.c')):
            obj = out / f'{i}.o'
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffp-contract=off', '-fno-builtin',
                 '-fsanitize=address', '-fno-omit-frame-pointer', *RECIPE['includes'](),
                 *rename, '-c', source, '-o', obj], capture_output=True, text=True)
            objects.append(obj)
        binary = out / 'model'
        run(['clang', '-std=c17', '-O1', '-g', '-ffp-contract=off', '-fno-builtin',
             *SANITIZE, ROOT / 'tests/host/xddx_libm_test.c', *objects, '-lm', '-o', binary])
        run([binary], timeout=60)

    def test_shared_modes(self):
        binary = self.out / 'modes'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-DXDDX_EXTENDED_I2C', ROOT / 'tests/host/xddx_modes_test.c',
             VIDEO / 'xddx/extended.c', VIDEO / 'xddx/xserver.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-lm', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_native_randr_screen(self):
        binary = self.out / 'randr-screen'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-DXDDX_EXTENDED_I2C', ROOT / 'tests/host/xddx_randr_test.c',
             VIDEO / 'xddx/randr.c', VIDEO / 'xddx/extended.c', VIDEO / 'xddx/xserver.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-lm', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_crtc_cursors(self):
        binary = self.out / 'crtc-cursors'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-DXDDX_EXTENDED_I2C', ROOT / 'tests/host/xddx_cursors_test.c',
             VIDEO / 'xddx/cursors.c', VIDEO / 'xddx/extended.c', VIDEO / 'xddx/xserver.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-lm', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_shared_regions(self):
        binary = self.out / 'regions'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-DXDDX_EXTENDED_I2C', ROOT / 'tests/host/xddx_regions_test.c',
             VIDEO / 'xddx/regions.c', VIDEO / 'xddx/xserver.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_native_damage_shadow(self):
        binary = self.out / 'damage-shadow'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-DXDDX_EXTENDED_I2C', ROOT / 'tests/host/xddx_shadow_test.c',
             VIDEO / 'xddx/regions.c', VIDEO / 'xddx/damage.c', VIDEO / 'xddx/shadow.c', VIDEO / 'xddx/xserver.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_initial_configuration(self):
        binary = self.out / 'initial-configuration'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-DXDDX_EXTENDED_I2C', ROOT / 'tests/host/xddx_initial_test.c',
             VIDEO / 'xddx/initial.c', VIDEO / 'xddx/dga.c', VIDEO / 'xddx/extended.c', VIDEO / 'xddx/xserver.c',
             VIDEO / 'xddx/io.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-lm', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_native_video_helpers(self):
        binary = self.out / 'video-helpers'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-DXDDX_EXTENDED_I2C', ROOT / 'tests/host/xddx_video_test.c',
             VIDEO / 'xddx/video.c', VIDEO / 'xddx/regions.c', VIDEO / 'xddx/damage.c',
             VIDEO / 'xddx/xserver.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_shared_io(self):
        binary = self.out / 'io'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             ROOT / 'tests/host/xddx_io_test.c', VIDEO / 'xddx/io.c', VIDEO / 'xddx/xserver.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_atom_failure_returns(self):
        for suffix, macros in (('crtc', ['-DTEST_ATOM_CRTC']), ('output', [])):
            binary = self.out / ('atom-' + suffix)
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 *SANITIZE, *RECIPE['includes'](False), *RECIPE['flags'](32768), *macros,
                 ROOT / 'tests/host/radeon_atom_failure_test.c', VIDEO / 'xddx/xserver.c',
                 VIDEO / 'xddx/extended.c', '-Wl,--gc-sections,-z,start-stop-gc', '-lm', '-o', binary],
                capture_output=True, text=True)
            run([binary], timeout=60)

    def test_theatre_modules(self):
        binary = self.out / 'theatre'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), *RECIPE['flags'](32768), '-I', ROOT,
             ROOT / 'tests/host/radeon_theatre_test.c', DDX / 'ciuki/gen/theatre.c',
             DDX / 'ciuki/gen/theatre_detect.c', DDX / 'ciuki/theatre_dispatch.c',
             DDX / 'ciuki/radeon_wait.c',
             VIDEO / 'xddx/xserver.c', VIDEO / 'xddx/io.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-lm', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_custom_edid_file(self):
        binary = self.out / 'edid-file'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False), *RECIPE['flags'](32768), '-I', ROOT,
             ROOT / 'tests/host/radeon_edid_file_test.c', VIDEO / 'xddx/xserver.c',
             VIDEO / 'xddx/extended.c', VIDEO / 'xddx/io.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-lm', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_native_source_model(self):
        out = self.out / 'native'
        out.mkdir()
        objects = []
        for i, source in enumerate(RECIPE['sources']()):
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
             *SANITIZE, *RECIPE['includes'](False), '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             ROOT / 'tests/host/radeon_ddx_test.c', *objects, '-Wl,--gc-sections,-z,start-stop-gc', '-lm', '-o', binary])
        run([binary], timeout=60)

    def test_dri1_refusal_and_helpers(self):
        binary = self.out / 'dri1-refusal'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False, True), *RECIPE['flags'](32768, True),
             ROOT / 'tests/host/radeon_dri1_test.c', VIDEO / 'xddx/dri.c',
             VIDEO / 'xddx/regions.c', VIDEO / 'xddx/damage.c', VIDEO / 'xddx/extended.c', VIDEO / 'xddx/xserver.c',
             '-Wl,--gc-sections,-z,start-stop-gc,--wrap=xf86LoaderCheckSymbol', '-lm', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_dri1_target_compilation_and_symbol_isolation(self):
        self._target_compilation_and_symbol_isolation(True, False)

    def test_target_compilation_and_symbol_isolation(self):
        self._target_compilation_and_symbol_isolation(False, False)

    def test_exa_source_helpers(self):
        binary = self.out / 'exa-helpers'
        run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
             *SANITIZE, *RECIPE['includes'](False, exa=True), *RECIPE['flags'](32768, exa=True),
             ROOT / 'tests/host/radeon_exa_test.c', DDX / 'ciuki/gen/radeon_exa_shared.c',
             VIDEO / 'xddx/exa.c', VIDEO / 'xddx/video.c', VIDEO / 'xddx/xserver.c',
             '-Wl,--gc-sections,-z,start-stop-gc', '-o', binary], capture_output=True, text=True)
        run([binary], timeout=60)

    def test_exa_target_compilation_and_symbol_isolation(self):
        self._target_compilation_and_symbol_isolation(True, True)

    def _target_compilation_and_symbol_isolation(self, dri1, exa):
        build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        out = self.out / ('target-exa' if exa else 'target-dri1' if dri1 else 'target')
        out.mkdir()
        objects = []
        for i, source in enumerate(RECIPE['sources'](dri1, exa)):
            obj = out / f'{i}.o'
            run(['clang', *build['CFLAGS'], *RECIPE['flags'](build['KERNEL_FRAME_LIMIT'], dri1, exa),
                 *RECIPE['includes'](dri1=dri1, exa=exa), '-c', source, '-o', obj], capture_output=True, text=True)
            objects.append(obj)
        combined = RECIPE['combine'](run, objects, out / 'radeon.o')
        strong = set()
        for obj in objects:
            raw = run(['llvm-nm', '--defined-only', '--extern-only', obj], capture_output=True, text=True).stdout
            symbols = {line.split()[-1] for line in raw.splitlines() if line.split()[-2].upper() not in {'W', 'V'}}
            self.assertFalse(strong & symbols, sorted(strong & symbols))
            strong |= symbols
        listing = run(['llvm-nm', '--defined-only', '--extern-only', combined], capture_output=True, text=True).stdout
        names = {line.split()[-1] for line in listing.splitlines()}
        self.assertEqual(names, {'radeon_ddx_card_info'})
        dis = run(['llvm-objdump', '-d', '--no-show-raw-insn', combined], capture_output=True, text=True).stdout
        self.assertEqual(build['audit_disassembly'](dis, {}), [])
        undefined = run(['llvm-nm', '-u', combined], capture_output=True, text=True).stdout
        needed = {line.split()[-1] for line in undefined.splitlines()}
        missing = needed - RECIPE['XDDX']['ALLOWED_UNDEFINED']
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
        self.assertFalse(resolved & missing, sorted(resolved & missing))
        # Every unconditional UMS import now resolves against real shared
        # bindings or upstream-faithful absent-endpoint refusals. This is not
        # lifecycle, EXA/DRI/KMS or canonical admission.
        conditional = set("""DRICloseScreen DRIFinishScreenInit DRIGetContext DRIGetDeviceInfo
            DRIGetSAREAPrivate DRILock DRIUnlock GlxSetVisualConfigs
            R600CopyToVRAM R600DisplayTexturedVideo R600LoadShaders
            drmAddBufs drmAddMap drmAgpAcquire drmAgpAlloc drmAgpBase drmAgpBind drmAgpDeviceId
            drmAgpEnable drmAgpFree drmAgpGetMode drmAgpRelease drmAgpUnbind drmAgpVendorId
            drmClose drmCommandNone drmCommandWrite drmCommandWriteRead drmCtlInstHandler
            drmCtlUninstHandler drmDMA drmFreeVersion drmGetInterruptFromBusID drmGetLibVersion
            drmGetVersion drmIoctl drmMap drmMapBufs drmOpen drmScatterGatherAlloc
            drmScatterGatherFree drmUnmap drmUnmapBufs xf86ForceHWCursor""".split())
        if exa:
            conditional -= {'R600CopyToVRAM', 'R600DisplayTexturedVideo', 'R600LoadShaders'}
            conditional |= set("""ExaOffscreenMarkUsed PictureSetSubpixelOrder PictureTransformPoint
                exaDrawableIsOffscreen exaDriverFini exaDriverInit exaGetPixmapOffset
                exaMarkSync exaMoveInPixmap exaOffscreenAlloc exaOffscreenFree exaWaitSync""".split())
        self.assertEqual(missing, conditional if dri1 else set())
        self.assertNotIn('ioctl', needed)  # always the private DRM provider, never a host syscall
        # This is a source-stage gate, never a relaxed kernel allowlist.
        self.assertNotIn('radeon_crtc_load_cursor_argb', missing)
        report = ROOT / ('build/codex/radeon-exa-dependencies.txt' if exa else 'build/codex/radeon-dri1-dependencies.txt' if dri1 else 'build/codex/radeon-ddx-dependencies.txt')
        report.parent.mkdir(parents=True, exist_ok=True)
        report.write_text(('NOT ADMITTED: unresolved services beyond the kernel C subset\n' if missing else 'No unresolved symbols beyond the kernel C subset; lifecycle qualification still required\n') +
                          ''.join(n + '\n' for n in sorted(missing)))
        ports = [combined]
        for family in ('vesa', 's3virge', 's3savage', 'mach64', 'tdfx'):
            recipe = runpy.run_path(str(VIDEO / family / 'build.py'))
            siblings = []
            for i, source in enumerate(recipe['sources']()):
                obj = out / f'{family}-{i}.o'
                run(['clang', *build['CFLAGS'], *recipe['flags'](build['KERNEL_FRAME_LIMIT']),
                     *recipe['includes'](), '-c', source, '-o', obj], capture_output=True, text=True)
                siblings.append(obj)
            port = recipe['combine'](run, siblings, out / f'{family}.o')
            exports = run(['llvm-nm', '--defined-only', '--extern-only', port], capture_output=True, text=True).stdout
            other = {line.split()[-1] for line in exports.splitlines()}
            self.assertFalse(names & other, sorted(names & other))
            names |= other
            ports.append(port)
        run(['ld.lld', '-m', 'elf_i386', '-r', *ports, '-o', out / 'six-ports.o'])
        print('raw nm: no duplicate strong definitions before localization; nm + real link: all six DDX ports, no external collisions')
        print(f'Radeon {"EXA" if exa else "DRI1" if dri1 else "UMS"}: {len(objects)} target objects, no FPU/SIMD; only inventory export; '
              f'{len(missing)} imports beyond kernel C; lifecycle not admitted')


if __name__ == '__main__':
    unittest.main()
