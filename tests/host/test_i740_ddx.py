"""Whole i740 release sources on the unified X server; no image or emulator."""
from pathlib import Path
import hashlib
import os
import json
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VIDEO = ROOT / 'src/kernel/drivers/video'
DDX = ROOT / 'third_party/xf86-video-i740-1.3.6'
RECIPE = runpy.run_path(str(VIDEO / 'i740/build.py'))
XDDX = RECIPE['XDDX']
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer']


def run(args, **kwargs):
    return subprocess.run([str(a) for a in args], check=True, **kwargs)


def model_objects(out, bits=64, platform=False, owner=False):
    """The objects of the register-model fixture (the unified X server, the XFree86 i740 DDX, with platform the
    platform/ddx glue, with owner the production owner and its 3D session units) and the flags the fixture's test
    program links with. fx-i740win: shared by I740Ddx.model_build and tests/host/test_gpuhist_window_present.py
    ('i740', tests/host/i740_window_present_test.c, which includes i740_platform_test.c)."""
    objects = []
    # Production topology: one server built without the driver's config.h.
    selections = [(XDDX['server_sources'](), XDDX['server_includes'](bits == 32), list(XDDX['SERVER_DEFINES'])),
                  (XDDX['driver_sources'](RECIPE['sources']()), RECIPE['includes'](bits == 32), [])]
    for sources, includes, defines in selections:
        for source in sources:
            obj = out / f'{len(objects)}.o'
            if bits == 32:
                flags = ['-m32', '-march=pentiumpro', '-ffreestanding', '-fno-builtin', '-mno-80387',
                         '-mno-sse', '-mno-sse2', '-mno-mmx', '-fno-strict-aliasing']
            else:
                flags = SAN
            run(['clang', '-std=gnu99', '-O1', '-g', '-Wno-everything', *flags,
                 '-DHAVE_CONFIG_H', '-DHAVE_XORG_CONFIG_H', *defines, *includes, '-c', source, '-o', obj])
            objects.append(obj)
    extra = []
    if platform:
        for name in ('platform', 'ddx'):
            obj = out / f'{name}.o'
            run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *SAN,
                 '-DI740_PLATFORM_HOST_TEST', '-I', ROOT / 'src/kernel/include',
                 '-c', VIDEO / f'i740/{name}.c', '-o', obj])
            objects.append(obj)
        extra = ['-Wno-unused-function']  # the shared register model has independent DDX helpers
    if owner:
        # fx-i740 round 3: the 3D session (owner.c with its host seams for the
        # direct map and the cache write-back), its units, the DRM frontend,
        # the real shared transport and the 3D chip model behind the batch engine.
        for source in (VIDEO / 'i740/owner.c', VIDEO / 'native.c', VIDEO / 'registry.c',
                       ROOT / 'tests/host/display_driver_stubs.c',
                       *(VIDEO / f'i740/{n}.c' for n in ('i740_3d_verify', 'i740_3d_exec', 'i740_3d_owner',
                                                          'i740_3d_drm')),
                       VIDEO / 'drm/drm.c', VIDEO / 'render3d.c', ROOT / 'tests/host/i740_3d_chip.c'):
            obj = out / f'owner-{len(objects)}.o'
            run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *SAN,
                 '-ffunction-sections', '-fdata-sections', '-DI740_OWNER_3D_HOST_TEST', '-I', ROOT / 'src/kernel/include',
                 '-I', ROOT, '-c', source, '-o', obj])
            objects.append(obj)
        extra += ['-DI740_OWNER_HOST_TEST', '-Wl,--gc-sections', '-I', ROOT, '-lm']
    return objects, extra


class I740Ddx(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = ROOT / 'build/host'
        folder.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='i740-ddx-', dir=folder)
        cls.out = Path(cls.temp.name)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def test_generated_and_source_inventory(self):
        run([sys.executable, '-B', DDX / 'ciuki/generate.py', '--check'])
        record = json.loads((DDX / 'UPSTREAM.json').read_text())
        self.assertEqual(record['version'], '1.3.6')
        self.assertEqual(record['commit'], '4ec050e2c080c5b8f24b4a11912489aa515c3b27')
        self.assertEqual({str(p.relative_to(DDX)): hashlib.sha256(p.read_bytes()).hexdigest()
                          for p in (DDX / 'upstream').rglob('*') if p.is_file()}, record['files'])
        import re
        named = set(re.findall(r'\bi740_\w+\.c\b', (DDX / 'upstream/src/Makefile.am').read_text()))
        self.assertEqual(named, set(RECIPE['UPSTREAM']))
        self.assertEqual(len(named), 7)
        sums = dict(reversed(line.split('  ', 1)) for line in (DDX / 'SHA256SUMS').read_text().splitlines())
        self.assertEqual(sums, record['files'])
        tag = json.loads((DDX / 'tag-record.json').read_text())
        self.assertEqual(tag['sha'], record['annotated_tag'])
        self.assertEqual(tag['object']['sha'], record['commit'])
        self.assertTrue(tag['verification']['verified'])

    def test_release_comparison(self):
        # Synthetic archives exercise the comparator, never release provenance.
        import io
        import bz2
        import tarfile
        from unittest.mock import patch
        module = runpy.run_path(str(DDX / 'ciuki/compare_release.py'))
        compare = module['compare_release']
        record = json.loads((DDX / 'UPSTREAM.json').read_text())
        inventory_before = (DDX / 'UPSTREAM.json').read_bytes()
        members = {name: (DDX / 'upstream' / name).read_bytes()
                   for name in record['git_blobs'] if name not in module['TAG_ONLY']}
        members.update({name: b'synthetic generated fixture\n' for name in module['GENERATED']})
        archive = self.out / 'comparison-fixture.tar.bz2'

        def fixture(files=None, extra=(), tail=b''):
            with tarfile.open(archive, 'w:bz2', format=tarfile.USTAR_FORMAT) as output:
                for name, data in (members if files is None else files).items():
                    member = tarfile.TarInfo(module['PREFIX'] + '/' + name)
                    member.size = len(data)
                    output.addfile(member, io.BytesIO(data))
                for member in extra:
                    output.addfile(member)
            if tail:
                with archive.open('ab') as output:
                    output.write(tail)

        fixture()
        result = compare(archive)
        self.assertEqual(result['archive_sha256'], hashlib.sha256(archive.read_bytes()).hexdigest())
        self.assertEqual(set(result['matching_tag_files']), set(record['git_blobs']) - module['TAG_ONLY'])
        self.assertEqual(set(result['release_only_files']), module['GENERATED'])
        self.assertEqual(set(result['omitted_tag_only_files']), module['TAG_ONLY'])
        self.assertEqual(len(result['files']), len(members))
        self.assertIn('provenance still required', result['status'])
        with_optional = dict(members)
        with_optional.update({name: (DDX / 'upstream' / name).read_bytes() for name in module['TAG_ONLY']})
        fixture(with_optional)
        self.assertFalse(compare(archive)['omitted_tag_only_files'])
        for name in ('COPYING', 'src/i740_driver.c', 'configure.ac', 'configure', 'src/Makefile.in'):
            with self.subTest(missing=name):
                fixture({n: data for n, data in members.items() if n != name})
                with self.assertRaisesRegex(ValueError, 'missing release files'):
                    compare(archive)
        for name in ('COPYING', 'src/i740_cursor.c', 'configure.ac'):
            with self.subTest(mismatch=name):
                fixture(dict(members, **{name: members[name] + b'changed'}))
                with self.assertRaisesRegex(ValueError, 'release/tag mismatch'):
                    compare(archive)
        for name in ('../escape', '/absolute', module['PREFIX'] + '/../escape',
                     module['PREFIX'] + '//alias', module['PREFIX'] + '/./alias',
                     module['PREFIX'] + '/back\\slash', module['PREFIX'] + '/COPYING'):
            with self.subTest(path=name):
                fixture(extra=[tarfile.TarInfo(name)])
                with self.assertRaisesRegex(ValueError, 'noncanonical or duplicate'):
                    compare(archive)
        for kind in (tarfile.SYMTYPE, tarfile.LNKTYPE, tarfile.FIFOTYPE, tarfile.CHRTYPE):
            with self.subTest(kind=kind):
                member = tarfile.TarInfo(module['PREFIX'] + '/extra')
                member.type = kind
                member.linkname = 'COPYING'
                fixture(extra=[member])
                with self.assertRaisesRegex(ValueError, 'unsupported member type'):
                    compare(archive)
        for limit in ('MAX_ARCHIVE_BYTES', 'MAX_TAR_BYTES', 'MAX_MEMBER_BYTES',
                      'MAX_TOTAL_BYTES', 'MAX_MEMBERS'):
            with self.subTest(limit=limit):
                fixture()
                with patch.dict(compare.__globals__, {limit: 1}):
                    with self.assertRaisesRegex(ValueError, 'bound'):
                        compare(archive)
        fixture(tail=b'trailing data')
        with self.assertRaisesRegex(ValueError, 'trailing bzip2'):
            compare(archive)
        fixture()
        expanded = bz2.decompress(archive.read_bytes())
        archive.write_bytes(bz2.compress(expanded + b'hidden tar payload'))
        with self.assertRaisesRegex(ValueError, 'trailing tar payload'):
            compare(archive)
        fixture()
        archive.write_bytes(archive.read_bytes()[:-1])
        with self.assertRaisesRegex(ValueError, 'incomplete'):
            compare(archive)
        self.assertEqual((DDX / 'UPSTREAM.json').read_bytes(), inventory_before)
        done = subprocess.run([sys.executable, '-B', DDX / 'ciuki/compare_release.py', archive],
                              capture_output=True, text=True)
        self.assertEqual(done.returncode, 1)
        self.assertFalse(done.stdout)
        self.assertIn('release comparison refused', done.stderr)

    def model_build(self, bits=64, platform=False, owner=False):
        out = self.out / f'host{bits}{"-platform" if platform else ""}{"-owner" if owner else ""}'
        out.mkdir(exist_ok=True)
        objects, extra = model_objects(out, bits, platform, owner)
        binary = out / 'model'
        run(['clang', *(['-m32'] if bits == 32 else SAN), '-std=c17', '-O1', '-g',
             '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', *extra,
             *XDDX['SERVER_DEFINES'], *RECIPE['includes'](False),
             '-I', ROOT / 'src/kernel/include', ROOT / ('tests/host/i740_platform_test.c' if platform else 'tests/host/i740_ddx_test.c'),
             VIDEO / 'swdib.c', *objects, '-o', binary])
        return binary

    def test_model(self):
        run([self.model_build()], timeout=60)

    def test_platform(self):
        run([self.model_build(platform=True)], timeout=60)

    def test_owner(self):
        binary = self.model_build(platform=True, owner=True)
        run([binary, '--owner-marker'], timeout=60)
        run([binary, '--owner'], timeout=60)

    def test_owner_3d(self):
        """fx-i740 round 3: the DRM id 19 frontend on the production owner (adapter test)."""
        binary = self.model_build(platform=True, owner=True)
        result = run([binary, '--owner-3d'], timeout=120, capture_output=True, text=True)
        self.assertIn('i740 3D owner:', result.stdout)
        self.assertIn('agp 2x PASS', result.stdout)
        # fx-i740 round 5: display3d.cfg agp_rate=1x, Intel's Force1XRate.
        result = run([binary, '--owner-3d', '1x'], timeout=120, capture_output=True, text=True)
        self.assertIn('agp 1x PASS', result.stdout)

    def test_owner_3d_band(self):
        """fx-gpuedges E1/E6: the 3D OPEN retires the desktop's resident band through the presenter's prepare step."""
        binary = self.model_build(platform=True, owner=True)
        result = run([binary, '--owner-3d-band'], timeout=120, capture_output=True, text=True)
        self.assertIn('fx-gpuedges E1 i740:', result.stdout)
        print(result.stdout.strip().splitlines()[-1])

    def test_publication(self):
        binary = self.model_build(platform=True, owner=True)
        for scenario in range(13):
            with self.subTest(scenario=scenario):
                run([binary, '--owner-publish', scenario], timeout=60)

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 runtime: lead reruns outside sandbox")
    def test_i386_model(self):
        # H1 execution is for the lead outside the sandbox. Select other
        # methods in the sandbox; no test skips or sanitizer overrides here.
        run([self.model_build(32)], timeout=60)

    def test_target_and_unified_symbols(self):
        build = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))
        out = self.out / 'target'
        out.mkdir(exist_ok=True)
        quiet = lambda a: run(a, capture_output=True, text=True)
        server = build['xddx_server_objects'](out, quiet)
        # The canonical server now includes the historical DMA services.
        # Its queue waits import the kernel's one DRI1 IRQ core. In the
        # no-driver baseline link all server globals are retained, so link
        # that actual core here as well; do not weaken undefined checks or
        # replace its queue operations with fixture stubs.
        irq = out / 'dri1-irq.o'
        run(['clang', *build['CFLAGS'], '-I', ROOT / 'src/kernel/include',
             '-c', VIDEO / 'drm/dri1_irq.c', '-o', irq])
        server = [*server, irq]
        objects, exports, native = build['ddx_port_objects']('drivers/video/i740/build.py', out, quiet)
        self.assertTrue(native)
        glue = []
        # fx-i740 round 3: the owner's 3D session units are in the same INTEL.CKM link.
        for name in ('platform', 'ddx', 'owner', 'i740_3d_verify', 'i740_3d_exec', 'i740_3d_owner', 'i740_3d_drm'):
            obj = out / f'{name}.o'
            run(['clang', *build['CFLAGS'], '-I', ROOT / 'src/kernel/include', '-c', VIDEO / f'i740/{name}.c', '-o', obj])
            audit = quiet(['llvm-objdump', '-d', '--no-show-raw-insn', obj]).stdout
            self.assertEqual(build['audit_disassembly'](audit, {}), [])
            glue.append(obj)
        self.assertEqual(len(objects), 8)  # seven upstream units, one glue unit
        self.assertFalse({o.name for o in objects} & {o.name for o in server})
        port = XDDX['link_ports'](quiet, server, [(objects, exports)], out / 'i740.o')
        listing = quiet(['llvm-nm', '--extern-only', '--defined-only', port]).stdout
        names = {line.split()[-1] for line in listing.splitlines()}
        self.assertTrue(names and all(n.startswith('i740_port_') for n in names), sorted(names))
        undefined = {line.split()[-1] for line in quiet(['llvm-nm', '-u', port]).stdout.splitlines()}
        self.assertLessEqual(undefined, XDDX['ALLOWED_UNDEFINED'])
        integrated = out / 'i740-kernel-glue.o'
        quiet(['ld.lld', '-m', 'elf_i386', '-r', port, *glue, '-o', integrated])
        unresolved = {line.split()[-1] for line in quiet(['llvm-nm', '-u', integrated]).stdout.splitlines()}
        self.assertFalse({name for name in unresolved if name.startswith('i740_')}, unresolved)
        dis = quiet(['llvm-objdump', '-d', '--no-show-raw-insn', port]).stdout
        self.assertEqual(build['audit_disassembly'](dis, {}), [])
        # Compile the other native ports without another server copy and
        # actually link them together; link_ports refuses server overrides.
        peers = runpy.run_path(str(ROOT / 'tests/host/test_xddx.py'))['KERNEL_RECIPES']
        all_ports = [(objects, exports)]
        for path in peers:
            if path in build['MODULE_RECIPES']:
                continue
            own, prefix, uses = build['ddx_port_objects'](path, out, quiet)
            if uses:
                all_ports.append((own, prefix))
        bundle = XDDX['link_ports'](quiet, server, all_ports, out / 'all.o')
        symbols = quiet(['llvm-nm', bundle]).stdout.splitlines()
        for name in ('xddx_open', 'xf86Screens', 'vgaHWInit', '__adddf3'):
            self.assertEqual(sum(line.split()[-1] == name for line in symbols), 1, name)
        # This no-i740 baseline retains the whole historical server too.
        # Its pool binds to the kernel's ONE existing LinuxDRM page service;
        # permit exactly the same kernel import as the production server
        # link, rather than supplying a fake platform or broad prefix rule.
        baseline = XDDX['link_ports'](quiet, server, all_ports[1:], out / 'baseline.o',
            allowed=XDDX['ALLOWED_UNDEFINED'] | {'linuxdrm_kernel_platform'})
        owned_bundle = out / 'all-with-owner.o'
        quiet(['ld.lld', '-m', 'elf_i386', '-r', bundle, *glue, '-o', owned_bundle])
        run(['llvm-size', *glue, *objects, port, integrated, baseline, bundle, owned_bundle])
        size = lambda obj: [int(x) for x in quiet(['llvm-size', obj]).stdout.splitlines()[-1].split()[:3]]
        marginal = [a-b for a,b in zip(size(bundle), size(baseline))]
        print(f'i740 unified marginal text/data/bss: {marginal}; total {sum(marginal)} bytes')
        owned_marginal = [a-b for a,b in zip(size(owned_bundle), size(baseline))]
        print(f'i740 with candidate owner marginal text/data/bss: {owned_marginal}; total {sum(owned_marginal)} bytes')
        print('i740 target: seven upstream files + glue; one server; symbol/FPU/frame audits PASS')


if __name__ == '__main__':
    unittest.main()
