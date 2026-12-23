"""OpenChrome source/target checks and actual upstream/kernel-owner models.

Operational UMS 2D nomination is tested separately from still-open complete
DRI1/XvMC, rotation, recovery and board qualification. No image, H1 adapter,
emulator or repository leak-detection override is used here.
"""
from pathlib import Path
import hashlib
import os
import json
import runpy
import re
import subprocess
import sys
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
DDX = ROOT / 'third_party/xf86-video-openchrome-0.6.0'
VIDEO = ROOT / 'src/kernel/drivers/video'
RECIPE = runpy.run_path(str(VIDEO / 'unichrome/build.py'))
SHA256 = 'da2975c6379358de52c1257710c67eb59139a7f0a1cd28d00cc64cc3e1c02f75'
SANITIZE = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']


def run(args, **kwargs):
    return subprocess.run(list(map(str, args)), check=True, **kwargs)


class OpenChromeDdxTests(unittest.TestCase):
    def test_original_drawable_cache(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='chrome-drawable-', dir=folder) as tmp:
            binary=Path(tmp)/'cache'
            run(['clang','-std=gnu99','-O1','-g','-ffunction-sections','-fdata-sections',
                 '-Wno-everything','-Werror=implicit-function-declaration',*SANITIZE,
                 *RECIPE['includes'](False),ROOT/'tests/host/openchrome_xvmc_drawable_test.c',
                 '-Wl,--gc-sections','-o',binary])
            # Review r1 finding 6: measure the first snapshot's allocations,
            # then cut each one (the fixture asserts every cut is hit).
            counted=subprocess.run([str(binary),'0','count'],check=True,timeout=30,capture_output=True,text=True).stdout
            allocations=int(re.search(r'allocations=(\d+)',counted).group(1))
            self.assertGreater(allocations,0)
            run([binary,'0'],timeout=30)
            retried=0
            for cut in range(1,allocations+1):
                out=subprocess.run([str(binary),str(cut),str(allocations)],check=True,timeout=30,
                                   capture_output=True,text=True).stdout
                result=re.search(r'cut=(\d+) result=(refused|retried)',out)
                self.assertTrue(result and int(result.group(1))==cut,out[-500:])
                retried+=result.group(2)=='retried'
            self.assertEqual(retried,1)   # the first-use scatter state only

    def test_native_application_sdk(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        source = ROOT / 'sdk/libciuki/xvmc.c'
        with tempfile.TemporaryDirectory(prefix='chrome-sdk-', dir=folder) as tmp:
            binary = Path(tmp) / 'sdk'
            paths = [ROOT / 'sdk/sysroot-overlay/include', ROOT / 'src/kernel/include']
            includes = [v for p in paths for v in ('-I', p)]
            run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *SANITIZE,
                 *includes, source, ROOT / 'tests/host/openchrome_xvmc_sdk_test.c', '-o', binary])
            run([binary], timeout=30)
            build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
            target = Path(tmp) / 'sdk.o'
            run(['clang', *build['CFLAGS'], *includes,
                 '-I', VIDEO / 'xddx/include/libc', '-c', source, '-o', target])
            dis = subprocess.check_output(['llvm-objdump', '-d', str(target)], text=True)
            self.assertNotRegex(dis, r'\b(?:xmm|ymm|zmm|mm[0-7])\b|\b(?:fld|fst|fadd|fmul|fdiv)\w*\b')
            fixture = Path(tmp) / 'sdk-i386.o'
            run(['clang', *build['CFLAGS'], *includes,
                 '-I', VIDEO / 'xddx/include/libc', '-c', ROOT / 'tests/host/openchrome_xvmc_i386_test.c', '-o', fixture])
            native = Path(tmp) / 'sdk-i386'
            run(['ld.lld', '-m', 'elf_i386', '-static', '-e', '_start', target, fixture, '-o', native])
            if os.environ.get('CIUKI_SKIP_I386') == '1':
                self.skipTest('sandbox i386 SDK execution omitted: rerun test_native_application_sdk with CIUKI_SKIP_I386 unset')
            run([native], timeout=30)

    def test_upstream_mpeg_packets(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='chrome-mpeg-', dir=folder) as tmp:
            out = Path(tmp)
            objects = []
            for source in (DDX / 'ciuki/via_xvmc_packets.c', ROOT / 'tests/host/openchrome_xvmc_packets_test.c'):
                obj = out / f'packets-{len(objects)}.o'
                run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                     '-Wno-unused-parameter', *SANITIZE, *RECIPE['includes'](False), '-c', source, '-o', obj])
                objects.append(obj)
            # Audit before collection, including functions compiled from the
            # complete generated normal/Pro upstream definitions.
            names = set()
            for obj in objects:
                exported = {p[-1] for row in subprocess.check_output(
                    ['nm', '-g', '--defined-only', str(obj)], text=True).splitlines()
                    if len(p := row.split()) == 3 and p[1] in 'TDBRSC'
                    and p[-1] != '___asan_globals_registered'}
                self.assertFalse(names & exported, sorted(names & exported))
                names |= exported
            run(['clang', *SANITIZE, *objects, '-o', out / 'model'])
            run([out / 'model'], timeout=30)

    def test_existing_master_transport(self):
        from via_drm_build import host_library
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        shared = RECIPE['XDDX']
        with tempfile.TemporaryDirectory(prefix='chrome-master-transport-', dir=folder) as tmp:
            out = Path(tmp)
            library = host_library(out, master=True, replay=True, owner=True)
            objects = []
            for source in shared['server_sources']():
                obj = out / f'server-{len(objects)}.o'
                run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                     '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                     '-mllvm', '-asan-globals-live-support=0',
                     *shared['SERVER_DEFINES'], *shared['server_includes'](False),
                     '-c', source, '-o', obj])
                objects.append(obj)
            # The master includes a whole generated .c; inspect every server
            # object before gc/localization can hide a duplicate definition.
            def symbols(path):
                return {p[-1] for row in subprocess.check_output(
                    ['nm', '-g', '--defined-only', str(path)], text=True).splitlines()
                    if len(p := row.split()) == 3 and p[1] in 'TDBRSC'}
            exports = symbols(library)
            for obj in objects:
                self.assertFalse(exports & symbols(obj))
                exports |= symbols(obj)
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                 '-D__user=',
                 *shared['SERVER_DEFINES'], *shared['server_includes'](False),
                 '-I', ROOT, '-I', ROOT / 'tests/host', '-I', DDX / 'upstream/src',
                 ROOT / 'tests/host/openchrome_master_transport_test.c',
                 VIDEO / 'unichrome/mesa_drm.c', *objects, library,
                 '-I', ROOT / 'src/kernel/include', '-Wl,--gc-sections', '-lm', '-o', out / 'model'])
            run([out / 'model'], timeout=30)

    def test_real_platform_ddx_seam(self):
        # Review r1 finding 6 (fx-chromefin part 9): the production
        # via_platform.c under the DDX's bind/DMA/unbind seam, with the
        # complete module, master and transport (no replay owner).
        from via_drm_build import host_library
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='chrome-platform-', dir=folder) as tmp:
            out = Path(tmp)
            library = host_library(out, master=True)
            binary = out / 'platform'
            run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *SANITIZE,
                 '-I', ROOT / 'src/kernel/include', '-I', ROOT / 'third_party/libdrm-2.4.110/include/drm',
                 ROOT / 'tests/host/openchrome_platform_test.c',
                 VIDEO / 'unichrome/via_platform.c', VIDEO / 'drm/dri1_irq.c', VIDEO / 'unichrome/mesa_drm.c',
                 library, '-o', binary])
            run([binary], timeout=60)

    def test_upstream_xvmc_resources(self):
        protocol = ROOT / 'third_party/videoproto-2.3.2'
        record = json.loads((protocol / 'UPSTREAM.json').read_text())
        self.assertEqual(record['version'], '2.3.2')
        for name, digest in record['files'].items():
            data = (protocol / name).read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest(), digest)
            self.assertEqual(hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest(),
                             record['sources'][name]['git_blob'])
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        shared = RECIPE['XDDX']
        with tempfile.TemporaryDirectory(prefix='chrome-xvmc-', dir=folder) as tmp:
            run(['clang', '-std=gnu99', '-Wno-everything', '-Werror=sign-compare',
                 '-Werror=typedef-redefinition', *shared['SERVER_DEFINES'],
                 *shared['server_includes'](False), '-fsyntax-only', VIDEO / 'xddx/xvmc.c'])
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                 *shared['SERVER_DEFINES'], *shared['server_includes'](False),
                 ROOT / 'tests/host/xddx_xvmc_test.c', *shared['server_sources'](),
                 '-Wl,--gc-sections', '-lm', '-o', binary])
            run([binary], timeout=30)

    def test_shared_legacy_drm(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        shared = RECIPE['XDDX']
        with tempfile.TemporaryDirectory(prefix='chrome-legacy-drm-', dir=folder) as tmp:
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                 *shared['SERVER_DEFINES'], *shared['server_includes'](False),
                 # fx-vialand: fx-chromefin's legacy wrapper test, renamed beside
                 # fx-intelops' tests/host/xddx_drm_legacy_test.c.
                 ROOT / 'tests/host/xddx_drm_legacy_core_test.c', *shared['server_sources'](),
                 '-Wl,--gc-sections', '-lm', '-o', binary])
            run([binary], timeout=30)

    def test_dri_missing_screen_retention(self):
        self.build_dri_lifecycle(False)

    def test_dri_existing_master_lifecycle(self):
        self.build_dri_lifecycle(True)

    def build_dri_lifecycle(self, master):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        shared = RECIPE['XDDX']
        with tempfile.TemporaryDirectory(prefix='chrome-dri-vt-', dir=folder) as tmp:
            objects = []
            library = []
            if master:
                from via_drm_build import host_library
                library = [host_library(Path(tmp), master=True, replay=True, owner=True)]
            # The fixture includes the actual private VT/CloseScreen functions.
            # DRI services remain the real server's refusals, never positive
            # fake ScreenInit/lock/SAREA callbacks.
            for files, flags, includes in (
                    (shared['server_sources'](), shared['SERVER_DEFINES'], shared['server_includes'](False)),
                    (shared['driver_sources'](RECIPE['sources'](False)),
                     ['-DHAVE_DRI', '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H', '-DNDEBUG', '-DCIUKI_NO_FPU'], RECIPE['includes'](False)),
                    ([DDX / 'ciuki/gen/via_dri.c', DDX / 'ciuki/gen/via_xvmc.c'],
                     ['-DHAVE_DRI', '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H'], RECIPE['includes'](False))):
                for source in files:
                    if source in (DDX / 'ciuki/gen/via_driver.c', DDX / 'ciuki/chrome_port.c'):
                        continue
                    unit_flags = [f for f in flags if f != '-DHAVE_DRI'] if source == DDX / 'ciuki/gen/via_kms.c' else flags
                    obj = Path(tmp) / f'{len(objects)}.o'
                    run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                         '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                         *unit_flags, *includes, '-c', source, '-o', obj])
                    objects.append(obj)
            # Select whole actual functions, without the unrelated global
            # VIA DriverRec (its ASan global table roots all PreInit/KMS).
            lifecycle = Path(tmp) / 'lifecycle.c.inc'
            text = (DDX / 'ciuki/gen/via_driver.c').read_text()
            functions = []
            for name in ('viaNativeVTDRIReady', 'VIAEnterVT_core', 'VIAEnterVT_internal',
                         'VIAEnterVT', 'VIALeaveVT_core', 'VIALeaveVT', 'VIACloseScreen'):
                matches = list(re.finditer(r'(?m)^static (?:Bool|void)\s+' + name + r'\([^;{]*\)\s*\{.*?^\}', text, re.S))
                self.assertEqual(len(matches), 1, name)
                functions.append(matches[0].group())
            lifecycle.write_text('\n\n'.join(functions) + '\n')
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-Wno-everything', '-DHAVE_DRI', *SANITIZE,
                 *RECIPE['includes'](False), ROOT / 'tests/host/openchrome_dri_vt_test.c',
                 '-DCHROME_DRIVER_SOURCE="' + str(lifecycle) + '"',
                 *(['-DCHROME_DRI_MASTER=1', '-I', ROOT, '-I', ROOT / 'tests/host',
                    '-I', ROOT / 'src/kernel/include', VIDEO / 'unichrome/mesa_drm.c'] if master else []),
                 *objects, *library, '-Wl,--gc-sections', '-Wl,--wrap=drmModeRmFB', '-lm', '-o', binary])
            run([binary], timeout=30)

    def test_dri_offscreen(self):
        from via_drm_build import host_library
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        recipe = runpy.run_path(str(VIDEO / 'unichrome/via_drm/ddx_build.py'))
        with tempfile.TemporaryDirectory(prefix='chrome-dri-offscreen-', dir=folder) as tmp:
            out = Path(tmp)
            library = host_library(out, master=True, replay=True, owner=True)
            flags = ['-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                     '-Wno-everything', '-Werror=implicit-function-declaration',
                     *SANITIZE, '-DHAVE_DRI', '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H',
                     '-I', DDX / 'ciuki/gen', *recipe['includes'](False),
                     '-I', ROOT, '-I', ROOT / 'tests/host']
            objects = []
            for source in (DDX / 'ciuki/gen/via_dri.c', DDX / 'ciuki/via_screen.c'):
                obj = out / (source.stem + '.o')
                run(['clang', *flags, '-c', source, '-o', obj])
                objects.append(obj)
            # master ddx.c includes the complete generated via_dri.c. Its private
            # symbols must not collide with the full generated DDX unit.
            def symbols(path):
                return {p[-1] for line in subprocess.check_output(
                    ['nm', '-g', '--defined-only', str(path)], text=True).splitlines()
                    if len(p := line.split()) == 3 and p[1] in 'TDBRSC'}
            self.assertFalse(symbols(library) & symbols(objects[0]))
            self.assertNotIn('xddx_current', subprocess.check_output(
                ['nm', '-u', str(library)], text=True))
            build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
            for source in ('via_dri.c', 'via_driver.c', 'via_xvmc.c', 'via_kms.c'):
                target = out / (source + '-i386.o')
                run(['clang', *build['CFLAGS'], *recipe['flags'](),
                     '-I', DDX / 'ciuki/gen', *recipe['includes'](),
                     '-c', DDX / 'ciuki/gen' / source, '-o', target])
                disassembly = subprocess.check_output(
                    ['llvm-objdump', '-d', '--no-show-raw-insn', str(target)], text=True)
                self.assertEqual(build['audit_disassembly'](disassembly, {}), [])
            binary = out / 'model'
            run(['clang', *flags, ROOT / 'tests/host/openchrome_dri_offscreen_test.c',
                 *objects, library, VIDEO / 'unichrome/mesa_drm.c',
                 '-I', ROOT / 'src/kernel/include', '-Wl,--gc-sections', '-lm', '-o', binary])
            run([binary], timeout=30)

    def test_upstream_output_modes(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        shared = RECIPE['XDDX']
        with tempfile.TemporaryDirectory(prefix='chrome-output-modes-', dir=folder) as tmp:
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                 *shared['SERVER_DEFINES'], *shared['server_includes'](False),
                 ROOT / 'tests/host/xddx_output_modes_test.c', *shared['server_sources'](),
                 '-Wl,--gc-sections', '-lm', '-o', binary])
            run([binary], timeout=30)

    def build_owner_model(self, kernel=False, dri=False, wgl=False, dos=False, platform=False):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        shared = RECIPE['XDDX']
        with tempfile.TemporaryDirectory(prefix='chrome-owner-', dir=folder) as tmp:
            objects = []
            libraries = []
            if platform:
                # Both units include production .c files. Localize the
                # surrounding harness services, after checking their raw
                # global symbols, so there is exactly one of each export.
                source=(ROOT/'tests/host/display_commands_test.c').read_text()
                signature='int main(void)'
                self.assertEqual(source.count(signature),1)
                command_fixture=Path(tmp)/'command-fixture.c'
                command_fixture.write_text(source.replace(signature,'int chrome_command_regression_main(void)'))
                # fx-chromefin part 14 (review r6 finding 1): the production
                # driver.c adapter (resident heap, resident_release,
                # stop_adapter, module exit) and the owner's module-exit hooks.
                # fx-recland: the fbdev unit's g_current is the composition's
                # one running task (display_test.c); production via_platform.c
                # may_sleep (fx-chromerec Part 7) reads it through task_current.
                for name,kept in (
                    ('fbdev',['chrome_recovery_*','g_current']),
                    ('owner',['chrome_owner_*','uc3d_owner_stop','uc3d_media_enter','uc3d_media_leave',
                              'uc3d_probe_join','unichrome3d_module_release']),
                    ('driver',['chrome_driver_*'])):
                    obj=Path(tmp)/f'recovery-{name}.o';private=Path(tmp)/f'recovery-{name}-private.o'
                    run(['clang','-std=c17','-O1','-g','-ffunction-sections','-fdata-sections',*SANITIZE,
                         '-mllvm','-asan-globals-live-support=0',
                         '-DCHROME_COMMAND_SOURCE="'+str(command_fixture)+'"',
                         '-I',ROOT,'-I',ROOT/'tests/host','-I',ROOT/'src/kernel/include',
                         '-c',ROOT/f'tests/host/openchrome_recovery_{name}.c','-o',obj])
                    run(['llvm-objcopy','--wildcard',*[f'--keep-global-symbol={s}' for s in kept],
                         '--keep-global-symbol=___asan_globals_registered',obj,private])
                    libraries.append(private)
            if dos:
                # The existing BIOS harness contains the production broker,
                # V86 monitor and registry. Export only the composition seam;
                # its CPU/scheduler mocks must not replace the DDX mocks.
                broker_objects=[]
                for source in (ROOT/'tests/host/openchrome_dos_broker.c',
                               ROOT/'src/kernel/core/apm.c',VIDEO/'vesa/ddx.c'):
                    obj=Path(tmp)/f'broker-{len(broker_objects)}.o'
                    run(['clang','-std=c17','-O1','-g','-ffunction-sections','-fdata-sections',
                         *SANITIZE,'-mllvm','-asan-globals-live-support=0',
                         '-I',ROOT/'src/kernel/include','-c',source,'-o',obj])
                    broker_objects.append(obj)
                names=set()
                for obj in broker_objects:
                    exported={p[-1] for row in subprocess.check_output(
                        ['nm','-g','--defined-only',str(obj)],text=True).splitlines()
                        if len(p:=row.split())==3 and p[1] in 'TDBRSC'
                        and p[-1]!='___asan_globals_registered'}
                    self.assertFalse(names&exported,sorted(names&exported));names|=exported
                whole=Path(tmp)/'broker-whole.o';private=Path(tmp)/'broker-private.o'
                run(['ld.lld','-r',*broker_objects,'-o',whole])
                run(['llvm-objcopy','--wildcard','--keep-global-symbol=chrome_bios_*',
                     '--keep-global-symbol=___asan_globals_registered',whole,private])
                libraries.append(private)
                # Reuse the display harness, replacing only its hardware
                # registry and BIOS fakes. The production included .c files
                # are never edited or reimplemented by this fixture.
                source=(ROOT/'tests/host/display_test.c').read_text()
                def body(name, replacement):
                    nonlocal source
                    matches=list(re.finditer(r'^\w[^;{}\n]*\b'+name+r'\([^;{}]*\)\s*\{',source,re.M))
                    self.assertEqual(len(matches),1,name)
                    start=matches[0].end();end=start;depth=1
                    while depth:
                        depth += {'{':1,'}':-1}.get(source[end],0);end+=1
                    source=source[:start]+replacement+source[end-1:]
                for name,args in {
                    'registry_count':'', 'registry_get':'i', 'registry_valid':'h,g',
                    'registry_claim_reserved':'h,g,o', 'registry_activate':'h,g',
                    'registry_quiesce_cancel':'h,g',
                    'registry_quarantine':'h,g', 'registry_quiesce':'h,g,proof',
                    'registry_release':'h,g', 'registry_claim':'type,start,end,owner_name,share'
                }.items():
                    call=('i<chrome_bios_registry_count()?&chrome_bios_registry_entries()[i]:NULL' if name=='registry_get' else None)
                    body(name, ' return '+call+'; ' if call else
                         ' return chrome_bios_'+name+'('+args+'); ')
                body('biosvm_video_prepare',' return chrome_bios_prepare(); ')
                body('biosvm_video_switch',' return chrome_bios_switch(id,m); ')
                # fx-chromerec Part 8: the text step and its VGA guard run
                # the production broker (an injected text_error still wins).
                # fx-chromerec Part 10 (review r7 finding 8): a refusal is
                # counted (the broker's video_owner answer), never asserted
                # here, so a reverted fix fails at its own row.
                body('biosvm_video_text',
                     ' if (!fbdev_firmware_ready()) { text_refusals++; return -EBUSY; } '
                     'assert(text_calls<TEXT_CALL_CAP); text_calls++; return text_error ? text_error : chrome_bios_text(); ')
                body('biosvm_video_vga_free',' return chrome_bios_vga_free(); ')
                body('biosvm_video_fullscreen_begin',
                     ' return chrome_bios_begin_info(!fbdev_firmware_ready(),mode,info); ')
                body('biosvm_video_fullscreen_end',' return chrome_bios_end_info(mode,info); ')
                old='static struct resource resources[16];'
                self.assertEqual(source.count(old),1)
                source=source.replace(old,'static struct resource *resources;')
                display_fixture=Path(tmp)/'display-fixture.c';display_fixture.write_text(source)
                obj=Path(tmp)/'display-dos.o';private=Path(tmp)/'display-private.o'
                run(['clang','-std=c17','-O1','-g','-ffunction-sections','-fdata-sections',*SANITIZE,
                     '-mllvm','-asan-globals-live-support=0',
                     '-DCHROME_DOS_DISPLAY_SOURCE="'+str(display_fixture)+'"',
                     '-I',ROOT/'tests/host','-I',ROOT/'src/kernel/include',
                     '-c',ROOT/'tests/host/openchrome_dos_display.c','-o',obj])
                run(['llvm-objcopy','--wildcard','--keep-global-symbol=chrome_display_*',
                     '--keep-global-symbol=___asan_globals_registered',obj,private])
                libraries.append(private)
            if dri:
                import importlib.util
                from via_drm_build import host_library
                libraries.append(host_library(Path(tmp), master=True, replay=True, owner=True))
                spec=importlib.util.spec_from_file_location('chrome_mesa_build',ROOT/'sdk/mesa/build.py')
                mesa=importlib.util.module_from_spec(spec);spec.loader.exec_module(mesa)
                mesa_library=mesa.build(ROOT/'build/host/mesa-savage-sanitize',sanitize='address,undefined')
                client_objects=[]
                if wgl:
                    sys.path.insert(0,str(ROOT))
                    from scripts.win32 import gdi32
                    tiny_spec=importlib.util.spec_from_file_location('chrome_tiny_build',ROOT/'sdk/libgl/build.py')
                    tiny=importlib.util.module_from_spec(tiny_spec);tiny_spec.loader.exec_module(tiny)
                    tiny_library=tiny.host_tinygl(sanitize=True)
                    client_sources=[ROOT/'tests/host/openchrome_wgl_client.c']
                    client_sources += list((ROOT/'sdk/win32/opengl32').glob('*.c'))
                    client_sources += [ROOT/'sdk/win32/gdi32'/n for n in gdi32.SOURCES if n not in ('compiler.c','compiler.S')]
                    client_sources += [ROOT/'sdk/win32/services/bytes.c',ROOT/'tests/host/win32/gdi32/support.c',
                                       ROOT/'tests/host/win32/no_environment.c']
                    # The whole TinyGL archive already owns renderer.c.
                    # Compiling it again duplicates its sw_* definitions.
                    for source in client_sources:
                        obj=Path(tmp)/f'wgl-{len(client_objects)}.o'
                        run(['clang','-std=c17','-O1','-g','-ffunction-sections','-fdata-sections',*SANITIZE,
                            '-D_GNU_SOURCE','-D__user=','-DW32_HOST_MODEL','-DCIUKI_MESA_HOST',
                            *[a for p in [ROOT,ROOT/'src/kernel/include',ROOT/'sdk/win32/include',
                               ROOT/'sdk/libgl/vendor/include',ROOT/'sdk/mesa',ROOT/'tests/host'] for a in ('-I',p)],
                            '-c',source,'-o',obj])
                        client_objects.append(obj)
                else:
                    obj=Path(tmp)/'mesa-client.o'
                    # The LOCK_HARDWARE oracle reads real Mesa private records.
                    # Use its production feature/thread defines for that layout.
                    cc,client_flags,client_env=mesa.compile_flags(sanitize='address,undefined')
                    run([cc,*client_flags,'-std=c17','-I',ROOT/'src/kernel/include','-I',ROOT,
                        '-c',ROOT/'tests/host/openchrome_dri_mesa_client.c','-o',obj],env=client_env)
                    client_objects.append(obj)
                # The native Mesa module and kernel server have independent
                # libdrm personalities, as in production's separate images.
                # Keep the complete library behind this fixture boundary.
                whole=Path(tmp)/'mesa-whole.o';private=Path(tmp)/'mesa-private.o'
                # Check the client image before its own collection too.
                seen=set()
                for path in [*client_objects,mesa_library,*([tiny_library] if wgl else [])]:
                    names={p[-1] for row in subprocess.check_output(['nm','-g','--defined-only',str(path)],text=True).splitlines()
                        if len(p:=row.split())==3 and p[1] in 'TDBRSC' and p[-1]!='___asan_globals_registered'}
                    self.assertFalse(seen&names,sorted(seen&names));seen|=names
                run(['ld.lld','-r',*client_objects,'--whole-archive',mesa_library,
                     *([tiny_library] if wgl else []),'--no-whole-archive','-o',whole])
                run(['llvm-objcopy','--wildcard','--keep-global-symbol=chrome_wgl_*' if wgl else '--keep-global-symbol=chrome_mesa_*',
                     '--keep-global-symbol=___asan_globals_registered',whole,private])
                libraries.append(private)
            for files, flags, includes in (
                    (shared['server_sources'](), shared['SERVER_DEFINES'], shared['server_includes'](False)),
                    (shared['driver_sources'](RECIPE['sources'](dri)),
                     [*(['-DHAVE_DRI'] if dri else []), '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H', '-DNDEBUG', '-DCIUKI_NO_FPU',
                      '-Werror=return-mismatch'], RECIPE['includes'](False))):
                for source in files:
                    obj = Path(tmp) / f'{len(objects)}.o'
                    if dri and source in (DDX/'ciuki/via_xvmc_client_normal.c',DDX/'ciuki/via_xvmc_client_pro.c'):
                        # The complete private unit plus host-only failure
                        # injection/ownership assertions (review r2 #2).
                        wrapper=Path(tmp)/(source.stem+'-release.c')
                        wrapper.write_text('#include "'+str(source)+'"\n#include "'+
                            str(ROOT/'tests/host/openchrome_xvmc_release_test.h')+'"\n')
                        source=wrapper
                    run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                         '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                         *flags, *includes, '-c', source, '-o', obj])
                    objects.append(obj)
            binary = Path(tmp) / 'model'
            if kernel:
                build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
                for source in ('ddx.c', 'engine.c'):
                    obj = Path(tmp) / ('kernel-' + source + '.o')
                    run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                         '-Wall', '-Wextra', '-Werror', '-DUC_HOST_TEST', *SANITIZE,
                         *(['-include',ROOT/'tests/host/openchrome_kpages_model.h'] if source=='ddx.c' else []),
                         '-I', ROOT / 'src/kernel/include', '-c', VIDEO / 'unichrome' / source, '-o', obj])
                    objects.append(obj)
                obj = Path(tmp) / 'resources.o'
                run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                     *SANITIZE, '-I', ROOT / 'src/kernel/include', '-c', VIDEO / 'xddx/resources.c', '-o', obj])
                objects.append(obj)
            if dri:
                obj=Path(tmp)/'pio.o'
                run(['clang','-std=c17','-O1','-g',*SANITIZE,
                    '-I',ROOT/'src/kernel/include','-c',VIDEO/'unichrome/mesa_drm.c','-o',obj])
                objects.append(obj)
                obj=Path(tmp)/'stop-adapter-whole.o'
                run(['clang','-std=c17','-O1','-g','-ffunction-sections','-fdata-sections',*SANITIZE,
                     '-DUC_HOST_TEST',
                     '-I',ROOT,'-I',ROOT/'src/kernel/include',
                     '-c',ROOT/'tests/host/openchrome_stop_adapter.c','-o',obj])
                private=Path(tmp)/'stop-adapter.o'
                run(['ld.lld','-r','--gc-sections','-z','start-stop-gc','-u','chrome_adapter_stop',obj,'-o',private])
                run(['llvm-objcopy','--wildcard','--keep-global-symbol=chrome_adapter_stop',
                     '--keep-global-symbol=___asan_globals_registered',private])
                objects.append(private)
                if wgl:
                    # Review r1 findings 2 and 6 (fx-chromefin part 9): the
                    # production media exclusion of unichrome3d_owner.c (its
                    # two definitions, unchanged; the rest of that owner needs
                    # the kernel's VMM, registry and probe worker) and the
                    # production drawable module behind the fake compositor.
                    owner=(VIDEO/'unichrome/unichrome3d_owner.c').read_text().splitlines()
                    media=[l for l in owner if l.startswith(('int uc3d_media_enter(','void uc3d_media_leave('))]
                    self.assertEqual(len(media),2)
                    media_slice=Path(tmp)/'uc3d-media.c'
                    media_slice.write_text('#include <stdint.h>\nint fbdev_render3d_enter(uint32_t);\n'
                                           'void fbdev_render3d_leave(void);\n'+'\n'.join(media)+'\n')
                    for source in [VIDEO/'unichrome'/f'{n}.c' for n in ('mesa_owner','unichrome3d','unichrome3d_state')]+[
                            ROOT/'tests/host/openchrome_wgl_backend.c',VIDEO/'drm/drm.c',
                            VIDEO/'render3d.c',VIDEO/'render3d_scalar.c',VIDEO/'swdib.c',VIDEO/'batch.c',
                            *([] if platform else [media_slice]),ROOT/'src/kernel/core/display_drawable.c',
                            *([VIDEO/'unichrome/via_platform.c',VIDEO/'drm/dri1_irq.c'] if platform else []),
                            ROOT/'tests/host/openchrome_wgl_display.c']:
                        obj=Path(tmp)/f'kernel-wgl-{len(objects)}.o'
                        run(['clang','-std=c17','-O1','-g','-ffunction-sections','-fdata-sections',*SANITIZE,
                             '-I',ROOT,'-I',ROOT/'src/kernel/include','-c',source,'-o',obj])
                        objects.append(obj)
                    source=(ROOT/'tests/host/openchrome_dri_kernel_test.c').read_text()
                    signature='int main(int argc,char **argv)'
                    self.assertEqual(source.count(signature),1)
                    fixture=Path(tmp)/'dri-fixture.c'
                    fixture.write_text(source.replace(signature,'int chrome_dri_regression_main(int argc,char **argv)'))
                seen=set()
                for obj in [*objects,*libraries]:
                    exported={parts[-1] for row in subprocess.check_output(
                        ['nm','-g','--defined-only',str(obj)],text=True).splitlines()
                        if len(parts:=row.split())==3 and parts[1] in 'TDBRSC'
                        and parts[-1]!='___asan_globals_registered'}
                    self.assertFalse(seen&exported,sorted(seen&exported))
                    seen|=exported
            main_object=Path(tmp)/'model-main.o'
            run(['clang', '-std=gnu99', '-O1', '-g', *SANITIZE, *RECIPE['includes'](False),
                 *(['-DHAVE_DRI','-DCHROME_DRI_KERNEL','-I',ROOT,'-I',ROOT/'sdk/mesa'] if dri else []),
                 *(['-DCHROME_WGL_CLIENT','-ffunction-sections','-fdata-sections','-I',ROOT/'tests/host',
                    '-DCHROME_DRI_MODEL_SOURCE="'+str(fixture)+'"'] if wgl else []),
                 *(['-DCHROME_REAL_PLATFORM'] if platform else []),
                 *(['-DCHROME_DOS_BROKER'] if dos else []),
                 '-I', ROOT / 'src/kernel/include',
                 '-c',
                 ROOT / ('tests/host/openchrome_wgl_kernel_test.c' if wgl else 'tests/host/openchrome_dri_kernel_test.c' if dri else 'tests/host/openchrome_kernel_test.c' if kernel else 'tests/host/openchrome_port_test.c'),
                 '-o',main_object])
            if dri:
                names={p[-1] for row in subprocess.check_output(['nm','-g','--defined-only',str(main_object)],text=True).splitlines()
                    if len(p:=row.split())==3 and p[1] in 'TDBRSC' and p[-1]!='___asan_globals_registered'}
                self.assertFalse(seen&names,sorted(seen&names))
            run(['clang',*SANITIZE,main_object,*objects,*libraries,
                 *(['-Wl,--wrap=chrome_port_resident_rows'] if dri else []),
                 *(['-Wl,--wrap=uc_ddx_xvmc_close','-Wl,--wrap=chrome_port_application_retire',
                    '-Wl,--wrap=chrome_port_destroy'] if wgl else []),
                 '-Wl,--gc-sections','-lm','-pthread','-o',binary])
            run([binary], timeout=30)
            if dri:
                run([binary, 'desktop16'], timeout=30)
                if wgl:
                    run([binary], timeout=30,
                        env={**os.environ, 'CHROME_PARKED_TEARDOWN': '1'})
                    if dos:
                        # fx-chromerec Part 7 (review r4 finding 4); Part 10
                        # (review r7 finding 4) at its contained stop.
                        run([binary], timeout=30,
                            env={**os.environ, 'CHROME_TEARDOWN_STALE': '1'})
                        # fx-chromerec Part 8 (review r5 finding 2).
                        run([binary], timeout=30,
                            env={**os.environ, 'CHROME_HELD_TEXT': '1'})
                        # fx-chromerec Part 10 (review r7 findings 1, 2, 5, 6).
                        run([binary], timeout=30,
                            env={**os.environ, 'CHROME_HELD_P10': '1'})

                    run([binary, 'desktop16'], timeout=30,
                        env={**os.environ, 'CHROME_PARKED_TEARDOWN': '1'})
                if not wgl:
                    run([binary, 'desktop32', 'pm800'], timeout=30)
                    run([binary, 'desktop16', 'pm800'], timeout=30)

    def test_owner_boundary(self):
        self.build_owner_model()

    def test_kernel_owner(self):
        self.build_owner_model(kernel=True)

    def test_canonical_dri_mesa_binding(self):
        self.build_owner_model(kernel=True,dri=True)

    def test_canonical_wgl_binding(self):
        self.build_owner_model(kernel=True,dri=True,wgl=True,dos=True)

    def test_production_quarantine_teardown(self):
        self.build_owner_model(kernel=True,dri=True,wgl=True,platform=True)

    def test_upstream_i2c_registers(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        shared = RECIPE['XDDX']
        with tempfile.TemporaryDirectory(prefix='chrome-i2c-', dir=folder) as tmp:
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-DHAVE_CONFIG_H',
                 '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                 *RECIPE['includes'](False), ROOT / 'tests/host/openchrome_i2c_test.c',
                 '-DCHROME_I2C_SOURCE="' + str(DDX / 'ciuki/gen/via_i2c.c') + '"',
                 DDX / 'ciuki/gen/via_vgahw.c', *shared['SHARED'],
                 '-Wl,--gc-sections', '-lm', '-o', binary])
            run([binary], timeout=30)

    def test_upstream_desired_modes(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        shared = RECIPE['XDDX']
        with tempfile.TemporaryDirectory(prefix='chrome-desired-modes-', dir=folder) as tmp:
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                 *shared['SERVER_DEFINES'], *shared['server_includes'](False),
                 ROOT / 'tests/host/xddx_desired_modes_test.c', *shared['server_sources'](),
                 '-Wl,--gc-sections', '-lm', '-o', binary])
            run([binary], timeout=30)

    def test_upstream_bo_engine_and_cursor_lifetime(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        shared = RECIPE['XDDX']
        with tempfile.TemporaryDirectory(prefix='chrome-bo-cursor-', dir=folder) as tmp:
            objects = []
            sets = (([*shared['SHARED'], *shared['EXTRA_SERVER']], [*shared['SERVER_DEFINES']], shared['server_includes'](False)),
                    (shared['driver_sources'](RECIPE['sources'](False)),
                     ['-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H', '-DNDEBUG', '-DCIUKI_NO_FPU'], RECIPE['includes'](False)))
            for files, flags, includes in sets:
                for source in files:
                    # Exercise static release screen-resource entry points in
                    # the fixture TU; every other release unit is linked once.
                    if source in (DDX / 'ciuki/gen/via_driver.c', DDX / 'ciuki/gen/via_xv_overlay.c',
                                  DDX / 'ciuki/gen/via_xv.c'):
                        continue
                    obj = Path(tmp) / f'{len(objects)}.o'
                    run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                         '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                         *flags, *includes, '-c', source, '-o', obj])
                    objects.append(obj)
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-Wno-everything', *SANITIZE,
                 *RECIPE['includes'](False), ROOT / 'tests/host/openchrome_bo_cursor_test.c',
                 '-DCHROME_DRIVER_SOURCE="' + str(DDX / 'ciuki/gen/via_driver.c') + '"',
                 '-DCHROME_OVERLAY_SOURCE="' + str(DDX / 'ciuki/gen/via_xv_overlay.c') + '"',
                 '-DCHROME_XV_SOURCE="' + str(DDX / 'ciuki/gen/via_xv.c') + '"',
                 *objects, '-Wl,--gc-sections', '-lm', '-o', binary])
            run([binary], timeout=30)

    def test_unified_pci_and_cursor_services(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        shared = RECIPE['XDDX']
        with tempfile.TemporaryDirectory(prefix='chrome-unified-services-', dir=folder) as tmp:
            for source in ('xddx_pci_discovery_test.c', 'xddx_crtc_cursor_test.c'):
                binary = Path(tmp) / source.removesuffix('.c')
                run(['clang', '-std=gnu99', '-O1', '-g', *shared['SERVER_DEFINES'],
                     '-ffunction-sections', '-fdata-sections', '-Wno-everything',
                     '-Werror=implicit-function-declaration', *SANITIZE,
                     *shared['server_includes'](False), ROOT / 'tests/host' / source,
                     *shared['server_sources'](), '-Wl,--gc-sections', '-o', binary])
                run([binary], timeout=30)

    def test_upstream_common_crtc_selection(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        shared = RECIPE['XDDX']
        with tempfile.TemporaryDirectory(prefix='chrome-crtc-selection-', dir=folder) as tmp:
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-DHAVE_CONFIG_H', '-Wno-everything', '-Werror=implicit-function-declaration',
                 *SANITIZE, *RECIPE['includes'](False), ROOT / 'tests/host/openchrome_crtc_selection_test.c',
                 DDX / 'ciuki/gen/via_kms.c', *shared['SHARED'], '-Wl,--gc-sections', '-o', binary])
            run([binary], timeout=30)

    def test_upstream_uma_and_mapping_lifecycle(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='chrome-uma-', dir=folder) as tmp:
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-DHAVE_CONFIG_H',
                 '-ffunction-sections', '-fdata-sections', '-Wno-everything',
                 '-Werror=implicit-function-declaration', *SANITIZE,
                 *RECIPE['includes'](False), ROOT / 'tests/host/openchrome_uma_test.c',
                 DDX / 'ciuki/gen/via_ums.c', DDX / 'ciuki/gen/via_vgahw.c', DDX / 'ciuki/gen/via_exa.c',
                 *RECIPE['XDDX']['SHARED'],
                 '-Wl,--gc-sections', '-o', binary])
            run([binary], timeout=30)

    def test_archive_and_compilation_views(self):
        run([sys.executable, '-B', DDX / 'ciuki/generate.py', '--check'])
        record = json.loads((DDX / 'UPSTREAM.json').read_text())
        archive = DDX / 'xf86-video-openchrome-0.6.0.tar.bz2'
        self.assertEqual(hashlib.sha256(archive.read_bytes()).hexdigest(), SHA256)
        self.assertEqual(record['archive_sha256'], SHA256)
        supplemental = record['supplemental_sources']
        self.assertEqual(len(supplemental), 1)
        self.assertEqual(supplemental[0]['commit'], '5063876175292aa25b2fda2b38b494fe28a0ad32')
        self.assertEqual(hashlib.sha256((DDX / supplemental[0]['path']).read_bytes()).hexdigest(),
                         supplemental[0]['sha256'])
        # Compare each extracted byte with the actual release, not just a
        # checksum list written from the same extraction.
        extracted = set()
        with tarfile.open(archive, 'r:bz2') as tar:
            for member in tar:
                if member.isdir():
                    continue
                self.assertTrue(member.isfile(), member.name)
                name = Path(member.name).relative_to('xf86-video-openchrome-0.6.0')
                self.assertNotIn('..', name.parts)
                original = tar.extractfile(member).read()
                path = DDX / 'upstream' / name
                self.assertEqual(path.read_bytes(), original, str(name))
                extracted.add(str(path.relative_to(DDX)))
        self.assertEqual(extracted | {archive.name}, set(record['files']))
        # Exactly the non-DRI C sources in the release Makefile.
        makefile = (DDX / 'upstream/src/Makefile.am').read_text()
        before_dri = makefile.split('openchrome_drv_la_SOURCES =', 1)[1].split('if DRI', 1)[0]
        expected = [word for word in before_dri.split() if word.endswith('.c')]
        self.assertEqual(list(RECIPE['UPSTREAM']), expected)
        patches = runpy.run_path(str(DDX / 'ciuki/generate.py'))['PATCHES']
        for path in (DDX / 'upstream/src').glob('*'):
            if path.suffix in ('.c', '.h') and path.name not in patches:
                self.assertEqual(path.read_bytes(), (DDX / 'ciuki/gen' / path.name).read_bytes(), path.name)
        build=runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        module=next(m for m in build['MODULES'] if m['name']=='UNICHROM.CKM')
        self.assertIn('drivers/video/unichrome/build.py',module['recipes'])

    def test_upstream_exa_model(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='openchrome-model-', dir=folder) as tmp:
            objects = []
            for name in ('via_exa.c', 'via_exa_h2.c', 'via_exa_h6.c', 'via_memcpy.c'):
                obj = Path(tmp) / (name + '.o')
                run(['clang', '-std=gnu99', '-O1', '-g', '-DCIUKI_NO_FPU',
                     '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H', '-ffunction-sections', '-fdata-sections',
                     '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                     *RECIPE['includes'](False), '-c', DDX / 'ciuki/gen' / name, '-o', obj])
                objects.append(obj)
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-DCIUKI_NO_FPU',
                 '-Wall', '-Wextra', '-Werror', *SANITIZE, *RECIPE['includes'](False),
                 ROOT / 'tests/host/openchrome_ddx_test.c', *objects, '-Wl,--gc-sections', '-o', binary])
            run([binary], timeout=30)

    def test_upstream_display_model(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='openchrome-display-', dir=folder) as tmp:
            binary = Path(tmp) / 'model'
            # This fixture calls private callbacks directly. Do not register
            # unused callback tables: ASan otherwise retains the whole RandR
            # dependency graph, including services this lane cannot admit.
            text = (DDX / 'ciuki/gen/via_display.c').read_text()
            text, count = re.subn(r'const xf86CrtcFuncsRec iga[12]_crtc_funcs = \{.*?\n\};',
                                 '/* No RandR table registration in this unit fixture. */',
                                 text, flags=re.S)
            self.assertEqual(count, 2)
            view = Path(tmp) / 'display.inc'
            view.write_text(text)
            run(['clang', '-std=gnu99', '-O1', '-g', '-DHAVE_CONFIG_H', '-ffunction-sections',
                 '-fdata-sections', '-Wno-everything', '-Werror=implicit-function-declaration',
                 *SANITIZE, *RECIPE['includes'](False), '-DCHROME_DISPLAY_SOURCE="' + str(view) + '"',
                 ROOT / 'tests/host/openchrome_display_test.c', DDX / 'ciuki/gen/via_vgahw.c',
                 '-Wl,--gc-sections', '-o', binary])
            run([binary], timeout=30)

    def test_shared_modes_and_crtc(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-crtc-', dir=folder) as tmp:
            binary = Path(tmp) / 'model'
            # The production server configuration (build.py SERVER_DEFINES:
            # RENDER and PANORAMIX as xorg-server 1.7.7's default configure)
            # and its PictureSetSubpixelOrder unit (native_helpers.c, an
            # EXTRA_SERVER source): without RENDER the pinned
            # xf86CrtcSetScreenSubpixelOrder body is compiled out.
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                 *RECIPE['XDDX']['SERVER_DEFINES'],
                 *RECIPE['XDDX']['includes']([], False), ROOT / 'tests/host/xddx_crtc_test.c',
                 # fx-xddxinteg: the production shared composition (monitor.c
                 # holds the mode/CVT/GTF/EDID-mode views, ddc.c the EDID parser).
                 *RECIPE['XDDX']['SHARED'], VIDEO / 'xddx/native_helpers.c',
                 '-Wl,--gc-sections', '-lm', '-o', binary])
            run([binary], timeout=30)

    def test_shared_exa_dispatch(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-exa-', dir=folder) as tmp:
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                 *RECIPE['XDDX']['includes']([], False), ROOT / 'tests/host/xddx_exa_test.c',
                 *RECIPE['XDDX']['SHARED'],
                 '-Wl,--gc-sections', '-o', binary])
            run([binary], timeout=30)

    def test_shared_i2c_ddc(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-i2c-', dir=folder) as tmp:
            binary = Path(tmp) / 'model'
            run(['clang', '-std=gnu99', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                 '-Wno-everything', '-Werror=implicit-function-declaration', *SANITIZE,
                 *RECIPE['XDDX']['includes']([], False), ROOT / 'tests/host/xddx_i2c_ddc_test.c',
                 *RECIPE['XDDX']['SHARED'],
                 '-Wl,--gc-sections', '-lm', '-o', binary])
            run([binary], timeout=30)

    def test_shared_service_views(self):
        generator = VIDEO / 'xddx/generate.py'
        run([sys.executable, '-B', generator, '--check'])
        shared = runpy.run_path(str(generator))
        # U0 selects whole definitions; I1 is the include-comment pass;
        # E1/E6 are the mode_helpers() selection; C5/R4 are the trailing-
        # whitespace passes on the xf86Crtc.c/rrtransform.c views (render()).
        applied = {row[0] for row in shared['PATCHES']} | {'U0', 'I1', 'E1', 'E6', 'C5', 'R4'}
        # fx-intelops round 3: the fb/mi GC layer's rows (G1-G12), applied by
        # ciuki/fbmi_generate.py and the server code its DEVIATIONS names.
        fbmi = runpy.run_path(str(ROOT / 'third_party/xorg-server-headers/ciuki/fbmi_generate.py'))
        applied |= {row[0] for row in fbmi['DEVIATIONS']}
        documented = set(re.findall(r'^\| ([A-Z][A-Z0-9]*[0-9]) \|',
                         (ROOT / 'third_party/xorg-server-headers/PATCHES.md').read_text(), re.M))
        self.assertEqual(applied, documented)

    def test_shared_binary32(self):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='xddx-binary32-', dir=folder) as tmp:
            binary = Path(tmp) / 'model'
            # The one rint (fx-xddxinteg round 2): newlib s_rint.c via xddx/math/rint.c.
            math = ROOT / 'third_party/newlib-xddx-math/upstream/newlib/libm'
            rint = Path(tmp) / 'rint.o'
            run(['clang', '-std=gnu99', '-O2', '-ffp-contract=off', '-w', *SANITIZE, '-I', VIDEO / 'xddx/math/include',
                 '-I', math / 'common', '-c', VIDEO / 'xddx/math/rint.c', '-o', rint])
            run(['clang', '-std=c11', '-O2', '-g', '-Wall', '-Wextra', '-Werror',
                 *SANITIZE, ROOT / 'tests/host/xddx_binary32_test.c', ROOT / 'tests/host/xddx_rint_bits.c',
                 VIDEO / 'xddx/softfloat.c', rint, '-lm', '-o', binary])
            run([binary], timeout=120)

    def test_target_objects_and_admission(self):
        build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='openchrome-target-', dir=folder) as tmp:
            out = Path(tmp)
            objects = []
            shared = RECIPE['XDDX']
            # The kernel's exact unified composition: server configuration
            # sees no driver config.h, compiled once; port sources see theirs.
            source_sets = ((shared['server_sources'](), shared['server_flags'](build['KERNEL_FRAME_LIMIT']), shared['server_includes']()),
                           (shared['driver_sources'](RECIPE['sources']()),
                            [*RECIPE['flags'](build['KERNEL_FRAME_LIMIT']), *shared['SECTION_FLAGS']], RECIPE['includes']()))
            for source, flags, includes in ((s, f, i) for files, f, i in source_sets for s in files):
                index = len(objects)
                obj = out / f'{index}.o'
                run(['clang', *build['CFLAGS'], *flags, *includes, '-c', source, '-o', obj])
                objects.append(obj)
            # This real link catches the upstream tentative-definition bugs;
            # accepting duplicate definitions would hide an invalid import.
            combined = out / 'sources.o'
            run(['ld.lld', '-m', 'elf_i386', '-r', *objects, '-o', combined])
            listing = run(['llvm-nm', '-u', combined], capture_output=True, text=True).stdout
            unresolved = {line.split()[-1] for line in listing.splitlines()} - RECIPE['ALLOWED_UNDEFINED']
            print('OpenChrome outstanding service symbols: ' + ', '.join(sorted(unresolved)))
            self.assertEqual(unresolved, set())
            symbols = run(['llvm-nm', '--defined-only', '--extern-only', combined], capture_output=True, text=True).stdout
            defined = [line.split()[-1] for line in symbols.splitlines()]
            self.assertEqual(len(defined), len(set(defined)))
            for index, (name, units) in enumerate((('OpenChrome driver only', objects[len(shared['server_sources']()):]),
                                                   ('Shared server', objects[:len(shared['server_sources']())]))):
                measured = out / f'measured-{index}.o'
                run(['ld.lld', '-m', 'elf_i386', '-r', *units, '-o', measured])
                sizes = run(['llvm-size', measured], capture_output=True, text=True).stdout
                rows = [line.split() for line in sizes.splitlines()[1:]]
                totals = [sum(int(row[n]) for row in rows) for n in range(3)]
                print(f'{name}: text={totals[0]} data={totals[1]} bss={totals[2]} bytes; object file={measured.stat().st_size} bytes (before collection)')
            dis = run(['llvm-objdump', '-d', '--no-show-raw-insn', combined], capture_output=True, text=True).stdout
            storage = re.search(r'(?ms)^[^\n]*<viaNativeXvMCStorage>:\n(.*?)(?=^[0-9a-f]+ <|\Z)', dis)
            self.assertIsNotNone(storage, 'copied XvMC storage must be compiled and audited before collection')
            self.assertRegex(storage[1], r'\block\b', 'WC copies need the i686 full integer barrier')
            self.assertNotRegex(storage[1], r'\b(?:mfence|sfence|lfence)\b',
                                'the i686 baseline must not acquire an SSE2 fence requirement')
            self.assertEqual(build['audit_disassembly'](dis, {}), [])
            RECIPE['combine'](run, objects, out / 'openchrome_ddxport.o')
            self.assertTrue((out / 'openchrome_ddxport.o').exists())
            self.assertFalse((out / 'openchrome_ddxport.audit.o').exists())
            # Localize the research object, then link it with all existing
            # ports. nm and the actual link catch external collisions, including
            # definitions from any included .c source. This does not admit it.
            isolated = out / 'isolated.o'
            run(['llvm-objcopy', '--wildcard', '--keep-global-symbol=chrome_port_*', combined, isolated])
            symbols = run(['llvm-nm', '--defined-only', '--extern-only', isolated], capture_output=True, text=True).stdout
            exports = [line.split()[-1] for line in symbols.splitlines()]
            self.assertIn('chrome_port_open', exports)
            self.assertTrue(all(name.startswith('chrome_port_') for name in exports))
            ports = [isolated]
            for family in ('vesa', 's3virge', 's3savage', 'mach64', 'tdfx'):
                recipe = runpy.run_path(str(VIDEO / family / 'build.py'))
                units = []
                for index, source in enumerate(recipe['sources']()):
                    obj = out / f'{family}-{index}.o'
                    run(['clang', *build['CFLAGS'], *recipe['flags'](build['KERNEL_FRAME_LIMIT']),
                         *recipe['includes'](), '-c', source, '-o', obj])
                    units.append(obj)
                ports.append(recipe['combine'](run, units, out / (family + '.o')))
            run(['ld.lld', '-m', 'elf_i386', '-r', *ports, '-o', out / 'all-ports.o'])
            spec=next(s for s in build['MODULES'] if s['name']=='UNICHROM.CKM')
            self.assertIn('drivers/video/unichrome/build.py',spec['recipes'])
            self.assertIn('drivers/video/unichrome/ddx.c',spec['sources'])
            for name in ('ddx','driver'):
                run(['clang', *build['CFLAGS'], '-I', ROOT/'src/kernel/include', '-c',
                     VIDEO/'unichrome'/f'{name}.c','-o',out/f'kernel-{name}.o'])
            print(f'OpenChrome: {len(RECIPE["UPSTREAM"])} release units + UMS common and complete supplemental mono cursor + cursor/screen lifetime glue, one unified server, no FPU/SIMD, six stacks linked; operational 2D recipe admitted')


if __name__ == '__main__':
    unittest.main()
