"""Whole Utah-GLX NV03 driver: build, host harness, kernel verifier and executor.

The upstream selection path (GlxExtensionInit -> chipset RIVA128 -> nv driver)
runs unmodified around the CiukiOS glue. See docs/design/gpu-historical-ports.md
(Round 14). One test builds the closure once; the C harness is the only runner.
"""
from pathlib import Path
import hashlib
import json
import os
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
RECIPE = runpy.run_path(str(ROOT / 'sdk/utah-historical/build.py'))
KERNEL = ROOT / 'src/kernel/drivers/video/riva128'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']


def build_closure(out, sanitize=True):
    """Whole driver closure, compiled i386 like the earlier Utah source test."""
    return RECIPE['build'](out, extra_flags=SAN if sanitize else ())


def link_harness(out, result, source, name):
    """Compile a C harness with the same include path and link the closure."""
    tree = result['tree']
    flags = (RECIPE['base_flags'](SAN) + RECIPE['includes'](tree, out, out / 'gen') +
             ['-I', str(tree / 'servGL/hwglx/nv')])
    binary = out / name
    kernel = []
    for unit in ('nv3_3d_verify', 'nv3_3d_exec', 'nv3_3d_owner'):
        obj = out / (unit + '.o')
        subprocess.run(['clang', '-m32', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', *SAN, '-I', str(ROOT / 'src/kernel/include'),
                        '-c', str(KERNEL / (unit + '.c')), '-o', str(obj)], check=True)
        kernel.append(str(obj))
    subprocess.run(['clang', *flags, '-std=gnu99', '-O1', '-g', '-I', str(ROOT / 'src/kernel/include'),
                    str(source), *kernel, *map(str, result['objects']), '-no-pie', '-lm', '-o', str(binary)],
                   check=True)
    return binary


class UtahNV03(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.mkdtemp(prefix='utah-nv03-', dir=parent)
        cls.out = Path(cls.temp)
        cls.result = build_closure(cls.out)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.temp, ignore_errors=True)

    def test_no_process_signal_handler_and_no_glx_conf_message(self):
        """Round 18 decision 6: a GL driver under WGL runs in the game process. The patched copy never
        calls signal() (and the allowed-externals list no longer admits it, so every target build
        gates it), and a missing /etc/glx.conf is silent."""
        tree = self.result['tree']
        mesa = (tree / 'servGL/serverglx/glxmesa.c').read_text()
        self.assertNotIn('signal(SIGSEGV', mesa)
        self.assertIn('OldSignalHandler = SIG_DFL;', mesa)
        config = (tree / 'servGL/serverglx/glx_config.c').read_text()
        self.assertNotIn('Cannot open', config)
        self.assertIn('return CONFIG_NOTREAD;', config)
        self.assertNotIn('signal', RECIPE['LIBC'])
        for unit in self.result['objects']:
            names = subprocess.run(['nm', '-u', str(unit)], capture_output=True, text=True, check=True).stdout
            self.assertNotRegex(names, r'\bsignal\b', unit)

    def test_module_composition(self):
        """Every unit of the selected configuration is linked; the only
        externals are libc/libm; the replaced loaders are really absent."""
        names = self.result['names']
        self.assertEqual(len(names), 93)      # round 17: + riva_gl, riva_module, the generated proc table; round 27: + riva_bufobj
        self.assertIn('ciuki_riva_bufobj', names)
        self.assertEqual(sum(n.startswith('m_') for n in names), 68)
        self.assertEqual(sum(n.startswith('n_') for n in names), 4)
        self.assertIn('ciuki_riva_glue', names)
        for gone in ('n_riva_symbols', 'c_glx_symbols', 's_glx_log'):
            self.assertNotIn(gone, names)
        self.assertEqual(sorted(set(self.result['external']) - RECIPE['LIBC'] -
                                {s for s in self.result['external'] if s.startswith(('__asan', '___asan', '__ubsan', '__sanitizer'))}), [])
        for old, new in (('GLX_MAX_CLIENTS + 1', 'GLX_MAX_CLIENTS'),):
            self.assertNotIn(old, (self.result['tree'] / 'servGL/serverglx/glx_clients.c').read_text())
        text = (self.result['tree'] / 'servGL/hwglx/nv/riva_glx.c').read_text()
        self.assertEqual(text.count('ciuki_riva_pixel('), 6)
        self.assertNotIn('|| (y >=', text)
        # The vendored originals stay untouched by the build copy.
        archive = RECIPE['UTAH'] / 'upstream/debian-cvs-20010702/servGL/hwglx/nv/riva_glx.c'
        self.assertNotIn('ciuki_riva', archive.read_text())

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 runtime: lead reruns outside sandbox")
    def test_verifier_mutations_and_executor(self):
        """nv3_3d_verify/nv3_3d_exec on their own: refusals, 4608 single-bit
        mutants executed on a guarded surface model, executor ordering."""
        binary = self.out / 'nv3-verify'
        subprocess.run(['clang', '-m32', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', '-Wno-unused-function', *SAN,
                        '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/nv3_3d_verify_test.c'), str(KERNEL / 'nv3_3d_verify.c'),
                        str(KERNEL / 'nv3_3d_exec.c'), '-lm', '-o', str(binary)], check=True)
        done = subprocess.run([str(binary)], text=True, capture_output=True)
        sys.stdout.write(done.stdout)
        sys.stderr.write(done.stderr)
        self.assertEqual(done.returncode, 0)

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 runtime: lead reruns outside sandbox")
    def test_owner_session(self):
        """nv3_3d_owner: VRAM partition/mode admission, generations, copy-once,
        quarantine, revoke and the 2D hand-back on a recording FIFO model."""
        binary = self.out / 'nv3-owner'
        subprocess.run(['clang', '-m32', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', *SAN, '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/nv3_3d_owner_test.c'), str(KERNEL / 'nv3_3d_owner.c'),
                        str(KERNEL / 'nv3_3d_verify.c'), str(KERNEL / 'nv3_3d_exec.c'), '-lm',
                        '-o', str(binary)], check=True)
        done = subprocess.run([str(binary)], text=True, capture_output=True)
        sys.stdout.write(done.stdout)
        sys.stderr.write(done.stderr)
        self.assertEqual(done.returncode, 0)

    @unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 runtime: lead reruns outside sandbox")
    def test_whole_driver_to_first_triangle(self):
        binary = link_harness(self.out, self.result, ROOT / 'tests/host/gpuhist_utah_test.c', 'utah-nv03')
        done = subprocess.run([str(binary)], cwd=self.out, text=True, capture_output=True)
        sys.stdout.write(done.stdout)
        sys.stderr.write(done.stderr)
        self.assertEqual(done.returncode, 0)
        for marker in ('riva glx enabled: 1', 'model coverage', 'software diagnostic: shared',
                       'feature scene:', 'swap: 1 blit(s)'):
            self.assertIn(marker, done.stdout)


class UtahInputs(unittest.TestCase):
    """Round 15 decisions 1 and 4: pinned X11 headers and the generated decoder."""

    def test_x11_headers_are_the_pinned_archive_members(self):
        pin = ROOT / 'third_party/xorg-client-headers'
        manifest = json.loads((pin / 'UPSTREAM.json').read_text())
        sums = dict(line.split(None, 1)[::-1] for line in (pin / 'SHA256SUMS').read_text().splitlines())
        sums = {k.strip(): v for k, v in sums.items()}
        listed = {}
        for archive in manifest['archives']:
            self.assertEqual(len(archive['sha256']), 64)
            self.assertFalse(archive['archive_vendored'])
            for rel, digest in archive['members'].items():
                listed['upstream/%s/%s' % (archive['id'], rel)] = digest
        # round 16 (decision 5): the signature files and signer keys are pinned beside the members
        keys = {rel: digest for rel, digest in sums.items() if rel.startswith('keys/')}
        sums = {rel: digest for rel, digest in sums.items() if not rel.startswith('keys/')}
        self.assertEqual(listed, sums)
        for rel, digest in {**sums, **keys}.items():
            self.assertEqual(hashlib.sha256((pin / rel).read_bytes()).hexdigest(), digest, rel)
        on_disk = {p.relative_to(pin).as_posix() for p in (pin / 'upstream').rglob('*') if p.is_file()}
        self.assertEqual(on_disk, set(sums))
        self.assertEqual({p.relative_to(pin).as_posix() for p in (pin / 'keys').rglob('*') if p.is_file()}, set(keys))
        for archive in manifest['archives']:
            self.assertTrue(archive['signature_status'].startswith('VERIFIED'), archive['id'])
            self.assertEqual(keys[archive['signature_file']], archive['signature_sha256'])
            self.assertIn(archive['signature_key_file'], keys)
            fingerprint = archive['signature_key'].split()[-1]
            if shutil.which('gpg'):
                with tempfile.TemporaryDirectory(prefix='utah-gpg-', dir=self.parent()) as home:
                    listing = subprocess.run(['gpg', '--homedir', home, '--with-colons', '--show-keys',
                                              str(pin / archive['signature_key_file'])],
                                             capture_output=True, text=True, check=True).stdout
                self.assertIn(fingerprint, listing, archive['id'])

    def test_module_reads_no_host_x11_header(self):
        with tempfile.TemporaryDirectory(prefix='utah-deps-', dir=self.parent()) as tmp:
            out = Path(tmp)
            tree = RECIPE['extract'](out)
            RECIPE['patch_build_copy'](tree)
            RECIPE['patch_server_layer'](tree)
            RECIPE['generate_decode'](tree, out / 'gen')
            flags = RECIPE['base_flags']() + RECIPE['includes'](tree, out, out / 'gen')
            used = set()
            for unit in (tree / 'servGL/hwglx/nv/riva_glx.c', tree / 'servGL/serverglx/glxcmds.c',
                         tree / 'servGL/serverglx/glx_clients.c', RECIPE['HERE'] / 'riva_glue.c',
                         tree / 'mesa/src/context.c'):
                text = subprocess.check_output(['clang', *flags, '-M', str(unit)], text=True)
                used |= {t for t in text.replace('\\\n', ' ').split() if '/X11/' in t}
            self.assertTrue(any(t.endswith('/Xlib.h') for t in used))
            self.assertTrue(all(str(RECIPE['XHEADERS']) in t for t in used), sorted(used))

    @staticmethod
    def parent():
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        return parent

    def test_generated_decoder_matches_gendecode_tcl(self):
        manifest = json.loads((RECIPE['GENERATED'] / 'GENERATED.json').read_text())
        for name in RECIPE['DECODE_FILES']:
            self.assertEqual(hashlib.sha256((RECIPE['GENERATED'] / name).read_bytes()).hexdigest(),
                             manifest['outputs'][name])
        if shutil.which('tclsh') is None:
            self.skipTest('tclsh not installed: the committed decoder is still used by the build')
        with tempfile.TemporaryDirectory(prefix='utah-gen-', dir=self.parent()) as tmp:
            out = Path(tmp)
            tree = RECIPE['extract'](out)
            gen = RECIPE['regenerate_decode'](tree, out / 'regen')
            for name in RECIPE['DECODE_FILES']:
                self.assertEqual((gen / name).read_bytes(), (RECIPE['GENERATED'] / name).read_bytes(), name)
            version = subprocess.run(['tclsh'], input='puts [info patchlevel]', text=True,
                                     capture_output=True).stdout.strip()
            self.assertEqual(version, manifest['tclsh_patchlevel'])

    def test_build_without_tclsh_uses_committed_files(self):
        with tempfile.TemporaryDirectory(prefix='utah-notcl-', dir=self.parent()) as tmp:
            out = Path(tmp)
            tree = RECIPE['extract'](out)
            real = subprocess.run
            def forbidden(args, *a, **k):
                self.assertNotEqual(args[0], 'tclsh')
                return real(args, *a, **k)
            RECIPE['generate_decode'].__globals__['subprocess'] = type('S', (), {'run': staticmethod(forbidden)})
            try:
                RECIPE['generate_decode'](tree, out / 'gen')
            finally:
                RECIPE['generate_decode'].__globals__['subprocess'] = subprocess
            self.assertTrue((out / 'gen/glxdecode.c').is_file())


class UtahTargets(unittest.TestCase):
    """Round 15: the whole module for the native SDK (ELF) and PE targets; never executed."""
    TARGET = runpy.run_path(str(ROOT / 'sdk/utah-historical/target.py'))

    def check_profile(self, profile, sdk=None):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='utah-target-', dir=parent) as tmp:
            folder = Path(tmp) / profile
            info = self.TARGET['build'](folder, profile=profile, sdk=sdk)
            self.assertEqual(info, json.loads((folder / 'manifest.json').read_text()))
            self.assertEqual(info['units'], 93 + (profile == 'pe'))   # round 27: + riva_bufobj
            flags = info['flags']
            self.assertIn('-nostdinc', flags)
            self.assertIn('-mno-sse', flags)
            self.assertFalse(any(f.startswith('-fsanitize=') for f in flags))
            self.assertNotIn('/usr/include', ' '.join(flags))
            for pin in ('xorgproto-2024.1/include', 'libX11-1.8.12/include'):
                self.assertTrue(any(f.endswith(pin) for f in flags), pin)
            decoration = '_' if profile == 'pe' else ''
            boundary = ('cm_create', 'cm_destroy', 'cm_device_can_follow', 'cm_device_close', 'cm_device_context',
                        'cm_device_follow', 'cm_device_lease_gamma', 'cm_device_open', 'cm_device_present',
                        'cm_device_present_plane', 'cm_device_present_window', 'cm_device_probe', 'cm_device_state',
                        'cm_device_window_present', 'cm_error', 'cm_finish', 'cm_flipped', 'cm_get_cost',
                        'cm_get_proc', 'cm_make_current', 'cm_platform_initialize', 'cm_platform_shutdown',
                        'cm_set_swap_interval', 'cm_share', 'cm_swap', 'cm_swap_control', 'cm_wait_swap')
            self.assertEqual(info['exports'], sorted(decoration + n for n in (
                'GlxExtensionInit', 'ciuki_riva_capture_count', 'ciuki_riva_capture_error',
                'ciuki_riva_flush', 'ciuki_riva_register', 'ciuki_riva_reset',
                'ciuki_riva_client_create', 'ciuki_riva_client_destroy', 'ciuki_riva_client_stats',
                'ciuki_riva_drm_close', 'ciuki_riva_drm_open', 'ciuki_riva_drm_query', 'ciuki_riva_glue_stats',
                *((('CgDllMain@12',) + boundary) if profile == 'pe' else ()))))
            library = folder / info['library']
            definitions = self.TARGET['defined_globals'](library)
            allowed = decoration + 'gpuhist_riva128_'
            self.assertFalse([s for s in definitions if not s.startswith(allowed) and s not in info['exports']
                              and definitions[s] not in 'WVwv'][:5])
            for sample in ('gl_create_context', 'glBegin', 'XSMesaCreateVisual', 'RivaTriangle3D03',
                           'ciuki_utah_proc', 'ciuki_utah_context_create'):
                self.assertIn(decoration + 'gpuhist_riva128_' + sample, definitions)
            if profile == 'native':   # the cm_* boundary stays inside the namespace of the ELF library
                self.assertIn('gpuhist_riva128_cm_create', definitions)
                self.assertNotIn('cm_create', definitions)
            header = subprocess.check_output(['objdump', '-f', str(library)], text=True)
            self.assertEqual(header.count('file format ' + ('pe-i386' if profile == 'pe' else 'elf32-i386')),
                             info['units'])
            assembly = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', str(library)], text=True)
            self.assertIsNone(re.search(r'%(?:xmm|ymm|zmm|mm)\d+\b', assembly))
            self.assertRegex(assembly, r'\bf(?:ld|st|add|mul)\w*\b')
            dependencies = info['runtime_dependencies']
            if profile == 'pe':
                exports = set(json.loads((ROOT / 'sdk/mesa/compat-pe/msvcrt-exports.json').read_text())['exports'])
                for name in dependencies:
                    bare = name.removeprefix('__imp_').removeprefix('_')
                    self.assertTrue(bare in exports or '_' + bare in exports, name)
                for unsupported in ('__imp____acrt_iob_func', '__imp____stdio_common_vfprintf', '__imp___fdclass',
                                    '__chkstk', '__fltused'):
                    self.assertNotIn(unsupported, dependencies)
                # the stdcall-decorated gl* names would mean a calling-convention mismatch
                self.assertFalse([s for s in dependencies if re.search(r'@\d+$', s)])
            else:
                lib = Path(sdk) / 'sysroot/lib'
                provided = set()
                for archive in ('libc.a', 'libm.a', 'libciuki.a', 'libcompiler.a'):
                    provided |= set(self.TARGET['defined_globals'](lib / archive))
                self.assertEqual(sorted(set(dependencies) - provided), [])
            if profile == 'pe':
                module = info['module']
                self.assertEqual(module['exports'], sorted(boundary))      # 26 required names + cm_flipped
                self.assertEqual(sorted(module['imports']), ['msvcrt.dll'])
                crt = set(json.loads((ROOT / 'sdk/mesa/compat-pe/msvcrt-exports.json').read_text())['exports'])
                self.assertTrue(set(module['imports']['msvcrt.dll']) <= crt)
                self.assertEqual(hashlib.sha256((folder / module['file']).read_bytes()).hexdigest(), module['sha256'])
            print(f'{profile}: {info["units"]} objects, {info["external_definitions"]} isolated definitions; '
                  f'{len(dependencies)} runtime dependencies (libc/libm only)', flush=True)

    def test_native(self):
        sdk = Path(os.environ.get('CIUKI_HISTORICAL_SDK', ROOT / 'build/tools/ciuki-sdk'))
        if not (sdk / 'manifest.json').is_file():
            self.skipTest('existing CiukiOS SDK required (CIUKI_HISTORICAL_SDK)')
        self.check_profile('native', sdk)

    def test_pe(self):
        self.check_profile('pe')


if __name__ == '__main__':
    unittest.main()
