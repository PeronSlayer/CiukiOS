"""f5-19b (fx-bc-w16rt): the Win16 runtime on the mock host.

The selector manager, heaps, atoms, stubs, thunks and backends run as a C
program under ASan/UBSan (rt16_test.c); the NE loader is driven through a
ctypes binding (rt16_host.c) with fixtures laid out by scripts/win16/fixtures.py
and compared with bytes computed here from the NE relocation rules
(Windows 3.1 DDK Appendix K) and the contract's P4 tables.
"""
# SPDX-License-Identifier: MIT
import ctypes as C
import os
from pathlib import Path
import json
import shutil
import struct
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from scripts.win16 import census, fixtures  # noqa: E402

OUT = ROOT / 'build/host/win16/rt16'
RT = [ROOT / f'sdk/win16/rt/{n}.c' for n in ('sel16', 'ldt16', 'heap16', 'local16', 'thunk16', 'ldr16')]
NE = ROOT / 'sdk/win16/ne/ne.c'
U8, U16, U32 = C.c_uint8, C.c_uint16, C.c_uint32


class LoadError(C.Structure):
    _fields_ = [('error', U32), ('rule', U32), ('module_index', U16), ('ordinal', U16), ('segment', U16),
                ('module', C.c_char * 9), ('name', C.c_char * 64)]


class Regs(C.Structure):
    _fields_ = [(k, U32) for k in ('eax', 'ebx', 'ecx', 'edx', 'esi', 'edi', 'ebp', 'esp')]
    _fields_ += [(k, U16) for k in ('cs', 'ss', 'ds', 'es', 'fs', 'gs', 'ip', 'flags')]


def env():
    OUT.mkdir(parents=True, exist_ok=True)
    return dict(os.environ, TMPDIR=str(OUT))


def library():
    lib = OUT / 'rt16-host.so'
    sources = RT + [NE, ROOT / 'tests/host/win16/rt16_host.c']
    headers = list((ROOT / 'sdk/win16/rt').glob('*.h')) + [ROOT / 'sdk/win16/ne/ne.h']
    if not lib.exists() or any(s.stat().st_mtime_ns > lib.stat().st_mtime_ns for s in sources + headers):
        subprocess.run(['nice', '-n', '19', 'cc', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fPIC',
                        '-shared', '-I', str(ROOT / 'src/kernel/include'), *map(str, sources), '-o', str(lib)],
                       check=True, env=env(), timeout=120)
    h = C.CDLL(str(lib))
    h.h_new.restype = C.c_void_p
    h.h_new.argtypes = [U32]
    for name in ('h_free',):
        getattr(h, name).argtypes = [C.c_void_p]
    h.h_rule.restype = C.c_char_p
    h.h_global_flags.restype = U16
    if h.h_sizes() != (C.sizeof(LoadError) | (C.sizeof(Regs) << 16)):
        raise RuntimeError('ctypes layouts differ from rt16.h')
    for name in [n for n in dir(h) if n.startswith('h_')]:
        pass
    return h


def u16(b, at):
    return struct.unpack_from('<H', b, at)[0]


class Host:
    def __init__(self, lib, capacity=1024):
        self.lib = lib
        self.h = C.c_void_p(lib.h_new(capacity))
        assert self.h

    def close(self):
        self.lib.h_free(self.h)

    def counts(self):
        out = (U32 * 8)()
        self.lib.h_counts(self.h, out)
        return list(out)

    def baseline(self):
        c = self.counts()
        return (c[0], c[1], c[2], c[3], c[5], c[7])

    def add(self, name, data):
        self.lib.h_add_file(self.h, name.encode(), (U8 * len(data)).from_buffer_copy(data), len(data))

    def load(self, data, flags=0):
        slot, err = U32(), LoadError()
        r = self.lib.h_load(self.h, (U8 * len(data)).from_buffer_copy(data), len(data), flags, C.byref(slot), C.byref(err))
        rule = self.lib.h_rule(err.rule).decode() if r else 'ok'
        return r, slot.value, rule, err

    def module(self, slot):
        out = (U16 * 7)()
        assert self.lib.h_module(self.h, slot, out) == 0
        return dict(zip(('handle', 'usage', 'dgroup', 'instance', 'state', 'segments', 'instances'), out))

    def segment(self, slot, seg):
        info, buf, n = (U16 * 3)(), (U8 * 65536)(), U32()
        assert self.lib.h_segment(self.h, slot, seg, info, buf, 65536, C.byref(n)) == 0
        return info[0], info[1], info[2], bytes(buf[:n.value])

    def block(self, handle):
        buf, n = (U8 * 65536)(), U32()
        r = self.lib.h_block(self.h, handle, buf, 65536, C.byref(n))
        return None if r else bytes(buf[:n.value])

    def descriptor(self, sel):
        lo, hi = U32(), U32()
        r = self.lib.h_descriptor(self.h, sel, C.byref(lo), C.byref(hi))
        return None if r else (lo.value, hi.value)

    def stub(self, module, ordinal):
        far = U32()
        r = self.lib.h_stub(self.h, module.encode(), ordinal, C.byref(far))
        return far.value if r == 0 else -r

    def call(self, name, *args):
        return getattr(self.lib, name)(self.h, *args)


def far(sel, off):
    return struct.pack('<HH', off, sel)


def spec(model, **extra):
    return dict({'id': 'authored', 'model': model}, **extra)


def code(n=64):
    return '90' * n


def present(desc):
    return desc is not None and (desc[1] >> 15) & 1


I686 = ['--target=i686-unknown-elf', '-march=pentiumpro', '-ffreestanding', '-fno-builtin', '-std=c17', '-O2',
        '-Wall', '-Wextra', '-Werror', '-Wframe-larger-than=4096']


class AbiAndBuildTests(unittest.TestCase):
    def test_abi16_in_kernel_runtime_and_mock_configurations(self):
        src = str(ROOT / 'tests/host/win16/abi16_test.c')
        inc = ['-I', str(ROOT / 'src/kernel/include')]
        for extra in ([], ['-I', str(ROOT / 'sdk/win16/rt')]):
            subprocess.run(['nice', '-n', '19', 'clang', *I686, *inc, *extra, '-c', src, '-o', os.devnull],
                           check=True, env=env(), timeout=60)
        out = OUT / 'abi16_test'
        subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-Wall', '-Wextra', '-Werror', '-DW16_ABI_HOSTED',
                        '-fsanitize=address,undefined', *inc, src, '-o', str(out)], check=True, env=env(), timeout=60)
        result = subprocess.run([str(out)], capture_output=True, text=True, env=env(), timeout=30)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('abi16: static layout checks passed', result.stdout)

    def test_runtime_builds_freestanding_i686(self):
        for source in RT + [NE]:
            with self.subTest(source=source.name):
                subprocess.run(['nice', '-n', '19', 'clang', *I686, '-I', str(ROOT / 'src/kernel/include'), '-c',
                                str(source), '-o', os.devnull], check=True, env=env(), timeout=60)


def watcom():
    """Open Watcom 1.9 Win16 compiler pieces, extracted once from the pinned
    installer (build/downloads/openwatcom, or the main checkout's) into
    build/tools/ow19-win16. Returns None when the installer is absent."""
    tools = ROOT / 'build/tools/ow19-win16'
    if (tools / 'binl/wcl').exists() and (tools / 'lib286/win/clibs.lib').exists():
        return tools
    for base in (ROOT, ROOT.parent / 'CiukiOS'):
        installer = base / 'build/downloads/openwatcom/open-watcom-c-linux-1.9'
        if installer.exists():
            break
    else:
        return None
    tools.mkdir(parents=True, exist_ok=True)
    subprocess.run(['nice', '-n', '19', 'unzip', '-q', '-o', str(installer), 'binl/wcc', 'binl/wcl', 'binl/wlink',
                    'binl/wrc', 'binl/*.lnk', 'h/*', 'lib286/*', '-x', 'h/os2/*', 'h/nt/*', 'h/os21x/*',
                    'lib286/os2/*'], cwd=tools, check=True, timeout=300)
    for tool in (tools / 'binl').iterdir():
        tool.chmod(0o755)
    return tools


APPS = ROOT / 'tests/host/win16/apps'


def build_app(tools, name, libs=(), rc=None):
    """Builds tests/host/win16/apps/<name>.c as a small-model Windows 3.x NE
    (exported procedures with Windows prologs, -zW) and binds its .rc."""
    out = OUT / 'apps'
    out.mkdir(parents=True, exist_ok=True)
    exe = out / f'{name}.exe'
    environment = dict(env(), WATCOM=str(tools), INCLUDE=f"{tools / 'h'}:{tools / 'h/win'}",
                       PATH=f"{tools / 'binl'}:{os.environ['PATH']}")
    subprocess.run(['nice', '-n', '19', str(tools / 'binl/wcl'), '-q', '-bt=windows', '-l=windows', '-ms', '-0', '-zW',
                    f'-i={APPS}', f'-fe={exe}', str(APPS / f'{name}.c'), *libs], cwd=out, env=environment,
                   check=True, timeout=120)
    if rc:
        subprocess.run(['nice', '-n', '19', str(tools / 'binl/wrc'), '-q', '-bt=windows', f'-i={APPS}',
                        f"-i={tools / 'h/win'}", str(APPS / rc), str(exe)], cwd=out, env=environment,
                       check=True, timeout=120)
    return exe


def import_names(tools):
    """(module, ordinal) <-> name from the IMPDEF records of Watcom's Win16
    import libraries: an independent source for the fixtures' API names."""
    by_ordinal, by_name = {}, {}
    for lib in sorted((tools / 'lib286/win').glob('*.lib')):
        data, at = lib.read_bytes(), 0
        while (at := data.find(b'\xa0\x01', at)) >= 0:
            if at >= 4 and data[at-4] == 0x88 and data[at+2]:
                j = at + 3
                name = data[j+1:j+1+data[j]].decode('latin-1'); j += 1 + data[j]
                module = data[j+1:j+1+data[j]].decode('latin-1').upper(); j += 1 + data[j]
                ordinal = struct.unpack_from('<H', data, j)[0]
                by_ordinal[(module, ordinal)] = name.upper()
                by_name[f'{module}.{name.upper()}'] = f'{module}.{ordinal}'
            at += 2
    return by_ordinal, by_name


def manifest():
    return json.loads((APPS / 'fixtures.json').read_text())


def build_all(tools):
    spec = manifest()['fixtures']
    return {name: build_app(tools, name, f.get('libs', ()), f.get('rc')) for name, f in spec.items()}


def crt_runner():
    program = OUT / 'crt16_test'
    subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-Wno-unused-parameter', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host/win16/crt16_test.c'),
                    str(ROOT / 'tests/host/win16/x86run.c'), str(ROOT / 'tests/host/dosvm_guest_cpu.c'),
                    *map(str, RT), str(NE), '-lx86emu', '-o', str(program)], check=True, env=env(), timeout=180)
    return program


class ExecutionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tools = watcom()
        if cls.tools is None:
            raise unittest.SkipTest('Open Watcom 1.9 installer not present under build/downloads/openwatcom')
        cls.apps = build_all(cls.tools)
        cls.runner = crt_runner()
        cls.ordinals, cls.names = import_names(cls.tools)

    def test_real_watcom_program_runs_through_the_run_contract(self):
        """A real Open Watcom Win16 CRT program: loader, stubs and RUN events on libx86emu."""
        # GetVersion's low byte is 3 (Windows 3.98 to 16-bit callers); WinMain returns it + 4.
        result = subprocess.run([str(self.runner), str(self.apps['hello16']), '7'], capture_output=True, text=True,
                                env=env(), timeout=120)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for step in ('InitTask', 'WaitEvent', 'InitApp', 'int21:30', 'GetModuleFileName', 'GetVersion', 'int21:4c'):
            self.assertIn(step, result.stdout)
        print(result.stdout, end='')

    def test_fixture_manifest_resolves_and_survey_frontiers(self):
        """Every fixture builds, its CRT runs on real code to the first API the
        test dispatcher does not serve, and that API is the manifest's."""
        spec = manifest()
        needs = {}
        for name, f in spec['fixtures'].items():
            with self.subTest(fixture=name):
                for call in spec['crt_prefix'] + f['after_crt'] + f['gdi_sequence']:
                    self.assertIn(call, self.names, f'manifest call {call} has no import-library ordinal')
                result = subprocess.run([str(self.runner), str(self.apps[name]), 'survey'], capture_output=True,
                                        text=True, env=env(), timeout=120)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                for step in ('InitTask', 'WaitEvent', 'InitApp', 'GetModuleFileName'):
                    self.assertIn(step, result.stdout)
                if f['survey_frontier']:
                    self.assertIn(f"frontier {self.names[f['survey_frontier']]} ", result.stdout)
                image = census.inspect(self.apps[name].read_bytes())
                needs[name] = sorted(f"{i['dll'].upper()}.{s[1:]} {self.ordinals.get((i['dll'].upper(), int(s[1:])), '?')}"
                                     for i in image['imports'] for s in i['symbols'])
                print(result.stdout.splitlines()[0])
        (OUT / 'api-needs.json').write_text(json.dumps(needs, indent=1) + '\n')

    # The fixtures on the production host, with pinned exits, traces, GDI and
    # surface checksums, are tests/host/win16/test_apps.py (lane w16ui).


class RuntimeUnitTests(unittest.TestCase):
    def test_runtime_units_and_corpus_sweep(self):
        out = OUT / 'rt16_test'
        corpus = OUT / 'corpus'
        shutil.rmtree(corpus, ignore_errors=True)
        corpus.mkdir(parents=True)
        for s in fixtures.manifests():
            (corpus / f"{s['id']}.ne").write_bytes(fixtures.synthetic(s))
        for name, data in AUTHORED.items():
            (corpus / f'authored-{name}.ne').write_bytes(fixtures.synthetic(spec(data)))
        subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I', str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host/win16/rt16_test.c'),
                        *map(str, RT), str(NE), '-o', str(out)], check=True, env=env(), timeout=180)
        result = subprocess.run([str(out), str(corpus)], capture_output=True, text=True, env=env(), timeout=600)
        shutil.rmtree(corpus, ignore_errors=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('rt16 sweep: loaded=', result.stdout)
        self.assertIn('rt16: checks=', result.stdout)
        print(result.stdout, end='')


APP = {
    'header': {'flags': 0x0002, 'autodata': 2, 'heap': 0x100, 'stack': 0x200, 'cs': 1, 'ip': 0x30, 'ss': 2, 'sp': 0},
    'modules': ['KERNEL', 'USER'], 'import_names': ['MessageBox'],
    'resident': [['APP', 0], ['Main', 1]],
    'entries': [{'kind': 'fixed', 'segment': 1, 'offset': 0x30, 'flags': 1}],
    'segments': [
        {'flags': 0x0050, 'hex': code(), 'allocation': 64, 'relocs': [
            {'type': 3, 'flags': 1, 'source': 0, 'target1': 1, 'target2': 91},
            {'type': 5, 'flags': 1, 'source': 4, 'target1': 1, 'target2': 114},
            {'type': 3, 'flags': 2, 'source': 8, 'target1': 2, 'name': 'MessageBox'},
            {'type': 2, 'flags': 0, 'source': 12, 'target1': 2, 'target2': 0},
            {'type': 3, 'flags': 0, 'source': 16, 'target1': 1, 'target2': 0x20},
        ]},
        {'flags': 0x0051, 'hex': '0000' + '0500' + '0000' + '00' * 58, 'allocation': 64, 'relocs': [
            {'type': 2, 'flags': 0, 'source': 0x20, 'target1': 2, 'target2': 0},
        ]},
    ],
}
DLL = {
    'header': {'flags': 0x8001, 'autodata': 2, 'heap': 0x40, 'stack': 0, 'cs': 1, 'ip': 0, 'ss': 0, 'sp': 0},
    'resident': [['CIUKIDLL', 0], ['WEP', 1], ['Bark', 2], ['Answer', 3]],
    'entries': [{'kind': 'fixed', 'segment': 1, 'offset': 0x8, 'flags': 1},
                {'kind': 'movable', 'segment': 1, 'offset': 0x10, 'flags': 3},
                {'kind': 'constant', 'offset': 0x1234, 'flags': 1}],
    'segments': [{'flags': 0x0050, 'hex': code(32), 'allocation': 32},
                 {'flags': 0x0041, 'hex': '00' * 32, 'allocation': 32}],
}
USES_DLL = {
    'header': {'flags': 0x0002, 'autodata': 2, 'heap': 0x10, 'stack': 0x100, 'cs': 1, 'ip': 0, 'ss': 2, 'sp': 0},
    'modules': ['CIUKIDLL'], 'import_names': ['bark'],
    'resident': [['USER2', 0]],
    'segments': [{'flags': 0x0050, 'hex': code(32), 'allocation': 32, 'relocs': [
                    {'type': 3, 'flags': 1, 'source': 0, 'target1': 1, 'target2': 2},
                    {'type': 3, 'flags': 2, 'source': 4, 'target1': 1, 'name': 'bark'},
                    {'type': 5, 'flags': 1, 'source': 8, 'target1': 1, 'target2': 3}]},
                 {'flags': 0x0041, 'hex': '00' * 32, 'allocation': 32}],
}


def prolog_module(data_model):
    """Entries over each prolog form and flag combination (P4)."""
    raw = bytearray(b'\x90' * 96)
    entries = []
    forms = [b'\x1e\x58\x90', b'\x8c\xd8\x90', b'\x55\x8b\xec']
    for i, (form, flags) in enumerate([(f, fl) for f in forms for fl in (0, 1, 2, 3)]):
        raw[i * 8:i * 8 + 3] = form
        entries.append({'kind': 'fixed', 'segment': 1, 'offset': i * 8, 'flags': flags})
    return {'header': {'flags': data_model, 'autodata': 2, 'heap': 0x10, 'stack': 0x100, 'cs': 1, 'ip': 0x58,
                       'ss': 2, 'sp': 0},
            'resident': [['PROLOG', 0]], 'entries': entries,
            'segments': [{'flags': 0x0050, 'hex': raw.hex(), 'allocation': 96},
                         {'flags': 0x0041, 'hex': '00' * 32, 'allocation': 32}]}


AUTHORED = {
    'app': APP, 'dll': DLL, 'uses-dll': USES_DLL,
    'prolog-single': prolog_module(1), 'prolog-multiple': prolog_module(2),
}


class LoaderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = library()

    def setUp(self):
        self.host = Host(self.lib)
        self.base = self.host.baseline()

    def tearDown(self):
        self.host.close()

    def assertBaseline(self):
        self.assertEqual(self.host.baseline(), self.base, 'selectors, blocks, commitment or metadata leaked')

    def test_use32_requires_explicit_policy(self):
        model={**APP,'segments':[dict(s) for s in APP['segments']]}
        model['segments'][0]['flags'] |= 0x2000
        data=fixtures.synthetic(spec(model))
        result,slot,rule,error=self.host.load(data)
        self.assertEqual((result,rule),(11,'segment-32bit-unsupported'))
        self.assertBaseline()
        result,slot,rule,error=self.host.load(data,flags=2)
        self.assertEqual((result,rule),(0,'ok'))
        sel,_,_,_=self.host.segment(slot,1)
        self.assertTrue(self.host.descriptor(sel)[1]&0x400000)
        self.assertEqual(self.host.call('h_release',slot),0)
        self.assertBaseline()

    def test_corpus_rules_preserved(self):
        """f5-19a's 118 fixtures: the same parse, policy and relocation rule names, no leak."""
        seen = set()
        for s in fixtures.manifests():
            with self.subTest(fixture=s['id']):
                data = fixtures.synthetic(s)
                e = s['expect']
                want = e['parse'] if e['parse'] != 'ok' else e['load'] if e['load'] != 'ok' else e.get('relocate', 'ok')
                r, slot, rule, err = self.host.load(data)
                if want == 'ok':
                    self.assertEqual((r, rule), (0, 'ok'), err.module)
                    self.assertEqual(self.host.call('h_release', slot), 0)
                else:
                    self.assertNotEqual(r, 0)
                    self.assertEqual(rule, want)
                seen.add(want)
                self.assertBaseline()
        self.assertGreater(len(seen), 40)

    def test_relocation_binding_against_hand_computed_bytes(self):
        r, slot, rule, err = self.host.load(fixtures.synthetic(spec(APP)))
        self.assertEqual((r, rule), (0, 'ok'))
        stub_sel = self.host.counts()[6]
        s1, h1, st1, b1 = self.host.segment(slot, 1)
        s2, h2, st2, b2 = self.host.segment(slot, 2)
        # Builtin stubs bound in relocation order: KERNEL.91 is stub 1, USER.MessageBox stub 2.
        self.assertEqual(self.host.stub('KERNEL', 91), (stub_sel << 16) | 4)
        self.assertEqual(self.host.stub('USER', 1), (stub_sel << 16) | 8)
        self.assertEqual(b1[0:4], far(stub_sel, 4))
        self.assertEqual(b1[4:6], b'\x08\x00')                 # __AHINCR equate
        self.assertEqual(b1[8:12], far(stub_sel, 8))
        self.assertEqual(b1[12:14], struct.pack('<H', s2))     # DGROUP selector
        self.assertEqual(b1[16:20], far(s1, 0x20))
        self.assertEqual(b1[20:64], b'\x90' * 44)
        self.assertEqual(b2[0x20:0x22], struct.pack('<H', s2))
        # Code: execute/read; DGROUP: writable data of DGROUP + heap + stack bytes.
        self.assertEqual((self.host.descriptor(s1)[1] >> 8) & 0xf, 0xb)
        self.assertEqual((self.host.descriptor(s2)[1] >> 8) & 0xf, 0x3)
        self.assertEqual(len(b2), 0x340)                       # 40h + 100h heap + 200h stack, 32-byte granule
        self.assertEqual(b2[:16], bytes.fromhex('00000500000000000000000000000000'))  # INSTANCEDATA as linked
        self.assertEqual(st1, 1)
        mod = self.host.module(slot)
        self.assertEqual(h2, mod['instance'])
        self.assertEqual((h1, h2), (s1 - 1, s2 - 1))           # movable segments: handle = selector - 1
        # Module database: the NE header copied at hModule:0.
        db = self.host.block(mod['handle'])
        self.assertEqual(db[:2], b'NE')
        # Program entry registers (P4 table).
        regs = Regs()
        self.assertEqual(self.host.call('h_regs', slot, 1, mod['instance'], 0, 0x1ff, C.byref(regs)), 0)
        self.assertEqual((regs.eax, regs.ebx, regs.ecx, regs.edx, regs.esi, regs.edi, regs.ebp),
                         (0, 0x200, 0x100, 0, 0, mod['instance'], 0))
        self.assertEqual((regs.cs, regs.ip, regs.ds, regs.es, regs.ss, regs.esp), (s1, 0x30, s2, 0x1ff, s2, 0x240))
        self.assertEqual(self.host.call('h_regs', slot, 3, mod['instance'], 0, 0, C.byref(regs)), 127)  # no WEP
        self.assertEqual(self.host.call('h_release', slot), 0)
        self.assertBaseline()

    def test_dll_dependency_use_counts_and_constant_entries(self):
        self.host.add('CIUKIDLL', fixtures.synthetic(spec(DLL)))
        user = fixtures.synthetic(spec(USES_DLL))
        r, slot, rule, err = self.host.load(user)
        self.assertEqual((r, rule), (0, 'ok'))
        dll = U32()
        self.assertEqual(self.host.call('h_find', b'ciukidll', C.byref(dll)), 0)
        d1, _, _, _ = self.host.segment(dll.value, 1)
        d2, _, _, _ = self.host.segment(dll.value, 2)
        _, _, _, b1 = self.host.segment(slot, 1)
        self.assertEqual(b1[0:4], far(d1, 0x10))               # ordinal 2, movable entry
        self.assertEqual(b1[4:8], far(d1, 0x10))               # by name, any case
        self.assertEqual(b1[8:10], b'\x34\x12')                # constant entry: the value
        self.assertEqual(self.host.module(dll.value)['usage'], 1)
        r2, slot2, _, _ = self.host.load(user)
        self.assertEqual((r2, slot2), (0, slot))
        self.assertEqual(self.host.module(slot)['usage'], 2)
        self.assertEqual(self.host.module(dll.value)['usage'], 1)
        # Library entry registers and WEP (P4 table).
        regs, mod = Regs(), self.host.module(dll.value)
        self.assertEqual(self.host.call('h_regs', dll.value, 2, mod['instance'], 0, 0, C.byref(regs)), 0)
        self.assertEqual((regs.cs, regs.ip, regs.ecx, regs.edi, regs.ds, regs.es, regs.esi), (d1, 0, 0x40, mod['instance'], d2, 0, 0))
        self.assertEqual(self.host.call('h_regs', dll.value, 3, mod['instance'], 0, 0, C.byref(regs)), 0)
        self.assertEqual((regs.cs, regs.ip), (d1, 8))
        # The single-data entry's prolog would be patched; this DLL's bytes are NOPs, so unchanged.
        f = U32()
        self.assertEqual(self.host.call('h_proc', dll.value, b'#3', C.byref(f)), 0)
        self.assertEqual(f.value, 0xffff1234)
        self.assertEqual(self.host.call('h_proc', dll.value, b'BARK', C.byref(f)), 0)
        self.assertEqual(f.value, (d1 << 16) | 0x10)
        self.assertEqual(self.host.call('h_proc', dll.value, b'Missing', C.byref(f)), 127)
        self.assertEqual(self.host.call('h_release', slot), 1)
        self.assertEqual(self.host.call('h_release', slot), 0)
        self.assertNotEqual(self.host.call('h_find', b'CIUKIDLL', C.byref(dll)), 0)
        self.assertBaseline()

    def test_missing_imports_roll_back(self):
        model = dict(USES_DLL, modules=['NOPE'])
        r, _, rule, err = self.host.load(fixtures.synthetic(spec(model)))
        self.assertEqual((r, err.module, err.module_index), (126, b'NOPE', 1))
        self.assertBaseline()
        # The DLL loaded by this transaction is released with it.
        self.host.add('CIUKIDLL', fixtures.synthetic(spec(DLL)))
        bad = dict(USES_DLL, segments=[dict(USES_DLL['segments'][0], relocs=[
            {'type': 3, 'flags': 1, 'source': 0, 'target1': 1, 'target2': 9}]), USES_DLL['segments'][1]])
        r, _, rule, err = self.host.load(fixtures.synthetic(spec(bad)))
        self.assertEqual((r, rule, err.module, err.ordinal), (127, 'import-unresolved', b'CIUKIDLL', 9))
        dll = U32()
        self.assertNotEqual(self.host.call('h_find', b'CIUKIDLL', C.byref(dll)), 0)
        self.assertBaseline()
        # A builtin ordinal outside the table.
        bad = dict(APP, segments=[dict(APP['segments'][0], relocs=[
            {'type': 3, 'flags': 1, 'source': 0, 'target1': 1, 'target2': 999}]), APP['segments'][1]])
        r, _, rule, err = self.host.load(fixtures.synthetic(spec(bad)))
        self.assertEqual((r, rule, err.module, err.ordinal), (127, 'import-unresolved', b'KERNEL', 999))
        self.assertBaseline()
        # A refused builtin binds to a stub (named refusal at call time).
        ok = dict(APP, segments=[dict(APP['segments'][0], relocs=[
            {'type': 3, 'flags': 1, 'source': 0, 'target1': 1, 'target2': 500}]), APP['segments'][1]])
        r, slot, rule, _ = self.host.load(fixtures.synthetic(spec(ok)))
        self.assertEqual(r, 0)
        self.assertGreater(self.host.stub('KERNEL', 500), 0)
        self.host.call('h_release', slot)
        # Exhaustion at the selector manager: a host with a tiny LDT refuses with nothing left.
        small = Host(self.lib, 18)
        try:
            base = small.baseline()
            r, _, _, _ = small.load(fixtures.synthetic(spec(APP)))
            self.assertEqual(r, 8)
            self.assertEqual(small.baseline(), base)
        finally:
            small.close()

    def test_undefined_dynalink_policy(self):
        """fx-bc-w16c: Windows binds an import nothing exports to the "Call to
        Undefined Dynalink" handler and loads the module (The Old New Thing,
        2006-07-17; KB Q96336); an invalid ordinal of a loaded NE DLL stays a
        load error (KB Q94952). The census default keeps the refusal."""
        missing = dict(APP, segments=[dict(APP['segments'][0], relocs=[
            {'type': 3, 'flags': 1, 'source': 0, 'target1': 1, 'target2': 999},
            {'type': 3, 'flags': 1, 'source': 4, 'target1': 1, 'target2': 999}]), APP['segments'][1]])
        image = fixtures.synthetic(spec(missing))
        self.assertEqual(self.host.load(image)[:3:2], (127, 'import-unresolved'))
        self.assertBaseline()
        self.host.call('h_set_dynalink', 1)
        r, slot, rule, _ = self.host.load(image)
        self.assertEqual((r, rule), (0, 'ok'))
        kernel = 0x8000 | 0
        stub = self.host.call('h_undefined_stub', kernel, 999)
        self.assertNotEqual(stub, 0)
        # Both fixups of the same import share one stub, patched as a far pointer.
        raw = self.host.segment(slot, 1)[3]
        self.assertEqual(struct.unpack_from('<I', raw, 0)[0], stub)
        self.assertEqual(struct.unpack_from('<I', raw, 4)[0], stub)
        self.assertEqual(self.host.call('h_undefined_imports'), 2)
        self.assertEqual(self.host.call('h_release', slot), 0)
        # A name the loaded NE DLL does not export binds; an invalid ordinal still refuses.
        self.host.add('CIUKIDLL', fixtures.synthetic(spec(DLL)))
        named = dict(USES_DLL, import_names=['nothere'], segments=[dict(USES_DLL['segments'][0], relocs=[
            {'type': 3, 'flags': 2, 'source': 4, 'target1': 1, 'name': 'nothere'}]), USES_DLL['segments'][1]])
        r, slot, rule, _ = self.host.load(fixtures.synthetic(spec(named)))
        self.assertEqual((r, rule), (0, 'ok'))
        self.assertEqual(self.host.call('h_release', slot), 0)
        bad = dict(USES_DLL, segments=[dict(USES_DLL['segments'][0], relocs=[
            {'type': 3, 'flags': 1, 'source': 0, 'target1': 1, 'target2': 9}]), USES_DLL['segments'][1]])
        r, _, rule, err = self.host.load(fixtures.synthetic(spec(bad)))
        self.assertEqual((r, rule, err.module, err.ordinal), (127, 'import-unresolved', b'CIUKIDLL', 9))
        self.host.call('h_set_dynalink', 0)

    def test_cyclic_dll_imports(self):
        a = {'header': {'flags': 0x8001, 'autodata': 2, 'heap': 0, 'stack': 0, 'cs': 0, 'ip': 0, 'ss': 0, 'sp': 0},
             'modules': ['DLLB'], 'resident': [['DLLA', 0], ['A1', 1]],
             'entries': [{'kind': 'fixed', 'segment': 1, 'offset': 4, 'flags': 1}],
             'segments': [{'flags': 0x0050, 'hex': code(16), 'allocation': 16, 'relocs': [
                 {'type': 3, 'flags': 1, 'source': 8, 'target1': 1, 'target2': 1}]},
                 {'flags': 0x0041, 'hex': '00' * 16, 'allocation': 16}]}
        b = dict(a, modules=['DLLA'], resident=[['DLLB', 0], ['B1', 1]],
                 entries=[{'kind': 'fixed', 'segment': 1, 'offset': 6, 'flags': 1}])
        self.host.add('DLLB', fixtures.synthetic(spec(b)))
        r, slot, rule, _ = self.host.load(fixtures.synthetic(spec(a)))
        self.assertEqual((r, rule), (0, 'ok'))
        sb = U32()
        self.assertEqual(self.host.call('h_find', b'DLLB', C.byref(sb)), 0)
        a1, _, _, ab = self.host.segment(slot, 1)
        b1, _, _, bb = self.host.segment(sb.value, 1)
        self.assertEqual(ab[8:12], far(b1, 6))
        self.assertEqual(bb[8:12], far(a1, 4))
        self.assertEqual(self.host.call('h_release', slot), 0)
        self.assertNotEqual(self.host.call('h_find', b'DLLB', C.byref(sb)), 0)
        self.assertBaseline()

    def test_review_1025_cycle_retained_from_outside(self):
        """#4: A imports B, B imports A (back edge weak); B retained by another
        root survives A's release with A kept alive, then both go."""
        a = {'header': {'flags': 0x8001, 'autodata': 2, 'heap': 0, 'stack': 0, 'cs': 0, 'ip': 0, 'ss': 0, 'sp': 0},
             'modules': ['DLLB'], 'resident': [['DLLA', 0], ['A1', 1]],
             'entries': [{'kind': 'fixed', 'segment': 1, 'offset': 4, 'flags': 1}],
             'segments': [{'flags': 0x0050, 'hex': code(16), 'allocation': 16, 'relocs': [
                 {'type': 3, 'flags': 1, 'source': 8, 'target1': 1, 'target2': 1}]},
                 {'flags': 0x0041, 'hex': '00' * 16, 'allocation': 16}]}
        b = dict(a, modules=['DLLA'], resident=[['DLLB', 0], ['B1', 1]],
                 entries=[{'kind': 'fixed', 'segment': 1, 'offset': 6, 'flags': 1}])
        b_image = fixtures.synthetic(spec(b))
        self.host.add('DLLB', b_image)
        r, slot_a, _, _ = self.host.load(fixtures.synthetic(spec(a)))
        self.assertEqual(r, 0)
        r, slot_b, _, _ = self.host.load(b_image)               # a second root retains B
        self.assertEqual(r, 0)
        self.assertEqual(self.host.call('h_release', slot_a), 1)  # A stays: B's call into A is live
        found = U32()
        self.assertEqual(self.host.call('h_find', b'DLLA', C.byref(found)), 0)
        a1 = self.host.segment(slot_a, 1)[0]
        self.assertTrue(present(self.host.descriptor(a1)))
        self.assertEqual(self.host.segment(slot_b, 1)[3][8:12], far(a1, 4))
        self.assertEqual(self.host.call('h_release', slot_b), 0)
        self.assertNotEqual(self.host.call('h_find', b'DLLA', C.byref(found)), 0)
        self.assertNotEqual(self.host.call('h_find', b'DLLB', C.byref(found)), 0)
        self.assertBaseline()

    def test_review_1442_retained_cycle_keeps_other_imports(self):
        """A imports B and C, B imports A; B retained by a second root.
        Releasing A keeps A and C: A's relocated call into C stays valid."""
        lib = {'header': {'flags': 0x8001, 'autodata': 2, 'heap': 0, 'stack': 0, 'cs': 0, 'ip': 0, 'ss': 0, 'sp': 0},
               'entries': [{'kind': 'fixed', 'segment': 1, 'offset': 4, 'flags': 1}],
               'segments': [{'flags': 0x0050, 'hex': code(16), 'allocation': 16},
                            {'flags': 0x0041, 'hex': '00' * 16, 'allocation': 16}]}
        def relocs(*targets):
            return [{'type': 3, 'flags': 1, 'source': 8 + 4 * n, 'target1': n + 1, 'target2': 1} for n in range(len(targets))]
        a = dict(lib, modules=['DLLB', 'DLLC'], resident=[['DLLA', 0], ['A1', 1]],
                 segments=[dict(lib['segments'][0], relocs=relocs('B', 'C')), lib['segments'][1]])
        b = dict(lib, modules=['DLLA'], resident=[['DLLB', 0], ['B1', 1]],
                 segments=[dict(lib['segments'][0], relocs=relocs('A')), lib['segments'][1]])
        c = dict(lib, resident=[['DLLC', 0], ['C1', 1]])
        b_image = fixtures.synthetic(spec(b))
        self.host.add('DLLB', b_image)
        self.host.add('DLLC', fixtures.synthetic(spec(c)))
        r, slot_a, _, _ = self.host.load(fixtures.synthetic(spec(a)))
        self.assertEqual(r, 0)
        r, slot_b, _, _ = self.host.load(b_image)
        self.assertEqual(r, 0)
        self.assertEqual(self.host.call('h_release', slot_a), 1)
        slot_c = U32()
        self.assertEqual(self.host.call('h_find', b'DLLC', C.byref(slot_c)), 0)
        c1 = self.host.segment(slot_c.value, 1)[0]
        self.assertTrue(present(self.host.descriptor(c1)))
        self.assertEqual(self.host.segment(slot_a, 1)[3][12:16], far(c1, 4))
        self.assertEqual(self.host.call('h_release', slot_b), 0)
        for name in (b'DLLA', b'DLLB', b'DLLC'):
            self.assertNotEqual(self.host.call('h_find', name, C.byref(slot_c)), 0)
        self.assertBaseline()

    def test_review_1514_cycles_of_any_length(self):
        """Cycles of 2, 3 and 4 DLLs (M0 -> M1 -> ... -> M0), each member also
        importing an outside DLL X: released from their only root they unload
        completely; held from outside (the last member loaded again) every
        member and X stay with valid imports until that hold goes."""
        lib = {'header': {'flags': 0x8001, 'autodata': 2, 'heap': 0, 'stack': 0, 'cs': 0, 'ip': 0, 'ss': 0, 'sp': 0},
               'entries': [{'kind': 'fixed', 'segment': 1, 'offset': 4, 'flags': 1}],
               'segments': [{'flags': 0x0050, 'hex': code(16), 'allocation': 16},
                            {'flags': 0x0041, 'hex': '00' * 16, 'allocation': 16}]}
        def module(name, imports):
            relocs = [{'type': 3, 'flags': 1, 'source': 8 + 4 * k, 'target1': k + 1, 'target2': 1} for k in range(len(imports))]
            return fixtures.synthetic(spec(dict(lib, modules=imports, resident=[[name, 0], ['E1', 1]],
                                                segments=[dict(lib['segments'][0], relocs=relocs), lib['segments'][1]])))
        for size in (2, 3, 4):
            for held in (False, True):
                with self.subTest(size=size, held=held):
                    host = Host(self.lib)
                    try:
                        base = host.baseline()
                        names = [f'CYC{size}M{k}' for k in range(size)]
                        images = {n: module(n, [names[(k + 1) % size], 'OUTX']) for k, n in enumerate(names)}
                        for n in names[1:]:
                            host.add(n, images[n])
                        host.add('OUTX', module('OUTX', []))
                        r, root, _, _ = host.load(images[names[0]])
                        self.assertEqual(r, 0)
                        found = U32()
                        if held:
                            r, extra, _, _ = host.load(images[names[-1]])
                            self.assertEqual(r, 0)
                            self.assertGreater(host.call('h_release', root), 0)
                            x = U32()
                            self.assertEqual(host.call('h_find', b'OUTX', C.byref(x)), 0)
                            x1 = host.segment(x.value, 1)[0]
                            for k, n in enumerate(names):          # every member alive, imports valid
                                self.assertEqual(host.call('h_find', n.encode(), C.byref(found)), 0)
                                nxt = U32()
                                self.assertEqual(host.call('h_find', names[(k + 1) % size].encode(), C.byref(nxt)), 0)
                                seg = host.segment(found.value, 1)[3]
                                self.assertEqual(seg[8:12], far(host.segment(nxt.value, 1)[0], 4))
                                self.assertEqual(seg[12:16], far(x1, 4))
                            self.assertEqual(host.call('h_release', extra), 0)
                        else:
                            self.assertEqual(host.call('h_release', root), 0)
                        for n in names + ['OUTX']:
                            self.assertNotEqual(host.call('h_find', n.encode(), C.byref(found)), 0, n)
                        self.assertEqual(host.baseline(), base)
                    finally:
                        host.close()

    def test_review_1522_failed_load_rolls_back_its_cycles(self):
        """A -> B, B -> A and C, C -> B; the load of A fails (a missing
        builtin ordinal at relocation, a missing DLL after B, or B itself
        failing). Every module the failed load created goes, nothing points
        into a freed module, and the host returns to its baseline."""
        lib = {'header': {'flags': 0x8001, 'autodata': 2, 'heap': 0, 'stack': 0, 'cs': 0, 'ip': 0, 'ss': 0, 'sp': 0},
               'entries': [{'kind': 'fixed', 'segment': 1, 'offset': 4, 'flags': 1}],
               'segments': [{'flags': 0x0050, 'hex': code(32), 'allocation': 32},
                            {'flags': 0x0041, 'hex': '00' * 16, 'allocation': 16}]}
        def module(name, imports, ordinals=None):
            ordinals = ordinals or [1] * len(imports)
            relocs = [{'type': 3, 'flags': 1, 'source': 8 + 4 * k, 'target1': k + 1, 'target2': o}
                      for k, o in enumerate(ordinals)]
            return fixtures.synthetic(spec(dict(lib, modules=imports, resident=[[name, 0], ['E1', 1]],
                                                segments=[dict(lib['segments'][0], relocs=relocs), lib['segments'][1]])))
        cases = {
            'relocation': (module('RBA', ['RBB', 'KERNEL'], [1, 999]), module('RBB', ['RBA', 'RBC']), 127),
            'missing-dll': (module('RBA', ['RBB', 'NOPE']), module('RBB', ['RBA', 'RBC']), 126),
            'nested-failure': (module('RBA', ['RBB']), module('RBB', ['RBA', 'RBC', 'KERNEL'], [1, 1, 999]), 127),
        }
        for name, (a, b, error) in cases.items():
            with self.subTest(case=name):
                host = Host(self.lib)
                try:
                    base = host.baseline()
                    host.add('RBB', b)
                    host.add('RBC', module('RBC', ['RBB']))
                    r, _, _, _ = host.load(a)
                    self.assertEqual(r, error)
                    found = U32()
                    for n in (b'RBA', b'RBB', b'RBC'):
                        self.assertNotEqual(host.call('h_find', n, C.byref(found)), 0, n)
                    self.assertEqual(host.baseline(), base)
                    # A successful load afterwards reuses the slots cleanly.
                    host.add('RBD', module('RBD', []))
                    r, slot, _, _ = host.load(module('RBE', ['RBD']))
                    self.assertEqual(r, 0)
                    self.assertEqual(host.call('h_release', slot), 0)
                    self.assertEqual(host.baseline(), base)
                finally:
                    host.close()

    def test_review_1025_program_without_stack_segment(self):
        """#7: a program with SS 0 loads (structure as f5-19a) but has no
        task entry registers; never an index of segment -1."""
        app = dict(APP, header=dict(APP['header'], ss=0, sp=0))
        r, slot, rule, _ = self.host.load(fixtures.synthetic(spec(app)))
        self.assertEqual((r, rule), (0, 'ok'))
        regs = Regs()
        inst = self.host.module(slot)['instance']
        self.assertEqual(self.host.call('h_regs', slot, 1, inst, 0, 0x1ff, C.byref(regs)), 11)
        code_ss = dict(APP, header=dict(APP['header'], ss=1, sp=0x20))       # SS on a code segment
        r, slot2, _, _ = self.host.load(fixtures.synthetic(spec(dict(code_ss, resident=[['APP2', 0], ['Main', 1]]))))
        self.assertEqual(self.host.call('h_regs', slot2, 1, self.host.module(slot2)['instance'], 0, 0x1ff, C.byref(regs)), 11)
        self.host.call('h_release', slot); self.host.call('h_release', slot2)
        self.assertBaseline()

    def test_prolog_patterns_by_flags_and_data_model(self):
        forms = [b'\x1e\x58\x90', b'\x8c\xd8\x90', b'\x55\x8b\xec']
        for model in (1, 2):
            with self.subTest(data_model=model):
                r, slot, rule, _ = self.host.load(fixtures.synthetic(spec(prolog_module(model))))
                self.assertEqual((r, rule), (0, 'ok'))
                _, _, _, b = self.host.segment(slot, 1)
                dgroup = self.host.segment(slot, 2)[0]
                i = 0
                for form in forms:
                    for flags in (0, 1, 2, 3):
                        got = b[i * 8:i * 8 + 3]
                        if form[2] != 0x90:
                            want = form                                     # other prologs untouched
                        elif flags & 2:
                            want = b'\xb8' + struct.pack('<H', dgroup)      # mov ax, DGROUP
                        elif model == 2 and flags & 1:
                            want = b'\x90\x90\x90'                          # keep the thunk's AX
                        else:
                            want = form
                        self.assertEqual(got, want, (form, flags))
                        i += 1
                self.host.call('h_release', slot)
        self.assertBaseline()

    def test_instances_discard_and_reload(self):
        app = dict(APP, segments=[dict(APP['segments'][0], flags=0x1050), APP['segments'][1]])  # discardable code
        r, slot, rule, _ = self.host.load(fixtures.synthetic(spec(app)))
        self.assertEqual((r, rule), (0, 'ok'))
        s1, h1, _, before = self.host.segment(slot, 1)
        s2 = self.host.segment(slot, 2)[0]
        own = self.host.module(slot)['instance']
        # Nothing has taken the module's own DGROUP yet: it cannot be freed as an instance.
        self.assertEqual(self.host.call('h_free_instance', slot, own), 6)
        # fx-inst-win16 (Wine 10.0 ne_module.c NE_StartTask): the first task of the executable runs on the
        # module's own DGROUP, the segment its code relocations name.
        first = U16()
        self.assertEqual(self.host.call('h_new_instance', slot, C.byref(first)), 0)
        self.assertEqual(first.value, own)
        # A second instance of a MULTIPLEDATA program: its own DGROUP, relocated to itself.
        inst = U16()
        self.assertEqual(self.host.call('h_new_instance', slot, C.byref(inst)), 0)
        self.assertNotEqual(inst.value, own)
        data = self.host.block(inst.value)
        self.assertEqual(data[0x20:0x22], struct.pack('<H', inst.value | 1))
        self.assertEqual(self.host.segment(slot, 2)[3][0x20:0x22], struct.pack('<H', s2))
        self.assertEqual(self.host.call('h_free_instance', slot, inst.value), 0)
        # The module's own DGROUP lives and dies with the module: freeing the first task's instance keeps it.
        self.assertEqual(self.host.call('h_free_instance', slot, own), 0)
        self.assertEqual(self.host.module(slot)['instance'], own)
        # Discard and reload: same handle and selector, identical relocated bytes.
        self.assertEqual(self.host.call('h_discard', slot, 2), 50)       # data is never discarded
        self.assertEqual(self.host.call('h_discard', slot, 1), 0)
        self.assertFalse(present(self.host.descriptor(s1)))
        self.assertEqual(self.host.segment(slot, 1)[2], 2)
        self.assertEqual(self.host.call('h_reload', slot, 1), 0)
        s1b, h1b, st, after = self.host.segment(slot, 1)
        self.assertEqual((s1b, h1b, st), (s1, h1, 1))
        self.assertTrue(present(self.host.descriptor(s1)))
        self.assertEqual(after, before)
        self.assertEqual((self.host.descriptor(s1)[1] >> 8) & 0xf, 0xb)   # review 1025 #2: still code
        self.host.call('h_release', slot)
        self.assertBaseline()

    def test_resources(self):
        model = dict(APP, resources=[{'type': 2, 'name': 1, 'hex': '424d0102030405', 'flags': 0x1030},
                                     {'type': 'CUSTOM', 'name': 'LOGO', 'hex': '4369756b69', 'flags': 0x0030}])
        r, slot, rule, _ = self.host.load(fixtures.synthetic(spec(model)))
        self.assertEqual((r, rule), (0, 'ok'))
        h = U16()
        self.assertEqual(self.host.call('h_res_find', slot, 2, None, 1, None, C.byref(h)), 0)
        self.assertEqual(h.value, 1)
        self.assertEqual(self.host.call('h_res_find', slot, 0, b'#2', 0, b'#1', C.byref(h)), 0)
        self.assertEqual(self.host.call('h_res_find', slot, 0, b'custom', 0, b'Logo', C.byref(h)), 0)
        self.assertEqual(h.value, 2)
        self.assertEqual(self.host.call('h_res_find', slot, 0, b'CUSTOM', 0, b'NONE', C.byref(h)), 1814)
        self.assertEqual(self.host.call('h_res_find', slot, 3, None, 1, None, C.byref(h)), 1814)
        self.assertEqual(self.host.call('h_res_size', slot, 2), 5)       # resource shift 0: byte units
        g, g2, farp = U16(), U16(), U32()
        self.assertEqual(self.host.call('h_res_load', slot, 1, C.byref(g)), 0)
        self.assertEqual(self.host.call('h_res_load', slot, 1, C.byref(g2)), 0)
        self.assertEqual(g.value, g2.value)                               # one block, a use count
        self.assertEqual(self.host.block(g.value)[:7], bytes.fromhex('424d0102030405'))
        self.assertEqual(self.host.lib.h_global_flags(self.host.h, g.value) & 0x0100, 0x0100)  # discardable
        self.assertEqual(self.host.call('h_global_discard', g.value), 0)
        self.assertEqual(self.host.call('h_res_lock', slot, g.value, C.byref(farp)), 0)        # reloads
        self.assertEqual(farp.value, (g.value + 1) << 16)
        self.assertEqual(self.host.block(g.value)[:7], bytes.fromhex('424d0102030405'))
        self.assertEqual(self.host.call('h_res_free', slot, g.value), 0)
        self.assertIsNotNone(self.host.block(g.value))
        self.assertEqual(self.host.call('h_res_free', slot, g.value), 0)
        self.assertIsNone(self.host.block(g.value))
        self.assertEqual(self.host.call('h_res_free', slot, g.value), 6)
        self.host.call('h_release', slot)
        self.assertBaseline()

    def test_self_loading_module(self):
        seg1 = bytearray(64)
        seg1[0:2] = b'A0'
        model = {'header': {'flags': 0x0802, 'autodata': 3, 'heap': 0x10, 'stack': 0x100, 'cs': 2, 'ip': 0,
                            'ss': 3, 'sp': 0},
                 'resident': [['SELFLD', 0]],
                 'entries': [{'kind': 'fixed', 'segment': 2, 'offset': 0, 'flags': 1}],
                 'segments': [{'flags': 0x0050, 'hex': seg1.hex(), 'allocation': 64, 'relocs': [
                                 {'type': 3, 'flags': 0, 'source': 4, 'target1': 1, 'target2': 0x30},
                                 {'type': 3, 'flags': 0, 'source': 8, 'target1': 1, 'target2': 0x38}]},
                              {'flags': 0x0050, 'hex': '1e5890' + '90' * 13, 'allocation': 16},
                              {'flags': 0x0041, 'hex': '00' * 16, 'allocation': 16}]}
        data = fixtures.synthetic(spec(model))
        r, _, rule, _ = self.host.load(data)
        self.assertEqual(rule, 'self-loading-unsupported')
        self.assertBaseline()
        r, slot, rule, _ = self.host.load(data, 1)
        self.assertEqual((r, rule), (0, 'ok'))
        self.assertEqual(self.host.module(slot)['state'], 3)
        s1, _, _, b1 = self.host.segment(slot, 1)
        stub_sel = self.host.counts()[6]
        self.assertEqual(b1[0x10:0x14], far(stub_sel, self.host.stub('KERNEL', 668) & 0xffff))
        self.assertEqual(b1[0x14:0x18], far(stub_sel, self.host.stub('KERNEL', 667) & 0xffff))
        self.assertEqual(b1[0x24:0x28], far(stub_sel, self.host.stub('KERNEL', 403) & 0xffff))
        out = (U32 * 3)()
        self.assertEqual(self.host.call('h_selfload', slot, out), 0)
        self.assertEqual((out[0], out[1]), ((s1 << 16) | 0x30, (s1 << 16) | 0x38))
        # fx-inst-win16: Wine 10.0 NE_CreateSegment leaves segments 2..n to
        # the self-loader, which finds them in the Windows module database.
        s2, h2, st2, b2 = self.host.segment(slot, 2)
        self.assertEqual((h2, st2), (0, 0))                                 # not allocated by the kernel
        module = self.host.module(slot)['handle']
        db = self.host.block(module)
        self.assertEqual(db[:2], b'NE')
        segtab = u16(db, 0x22)
        self.assertEqual(segtab, 0x40)
        self.assertEqual(u16(db, 0x08), segtab + 2 * 10)                    # dgroup_entry: segment 3's entry
        self.assertEqual(u16(db, segtab + 8), self.host.segment(slot, 1)[1])    # segment 1's hSeg
        self.assertEqual(u16(db, segtab + 4) & 6, 6)                        # ALLOCATED|LOADED
        self.assertEqual((u16(db, segtab + 10 + 8), u16(db, segtab + 10 + 4) & 6), (0, 0))
        info = u16(db, 0x0a)
        self.assertEqual(db[info + 1], 1)                                   # OFSTRUCT.fFixedDisk
        h = U16()
        self.assertEqual(self.host.call('h_global_alloc', 0x0042, 16, module, 1, C.byref(h)), 0)
        code = h.value
        self.assertEqual(self.host.call('h_adopt', slot, 3, code, 0), 5)    # a code block for a data segment
        self.assertEqual(self.host.call('h_global_alloc', 0x0040, 16, 0x1234, 0, C.byref(h)), 0)
        foreign = h.value
        self.assertEqual(self.host.call('h_adopt', slot, 3, foreign, 0), 5)     # another owner's block
        self.assertEqual(self.host.call('h_complete', slot), 87)            # not every segment yet
        self.assertEqual(self.host.call('h_adopt', slot, 2, code, 0), 0)
        self.assertEqual(self.host.call('h_adopt', slot, 3, code, 0), 5)    # already segment 2
        self.assertEqual(self.host.call('h_adopt', slot, 3, foreign, 0x1234), 0)  # the loading task's block
        self.assertEqual(self.host.call('h_global_owner', foreign), module)
        entry = U32()
        self.assertEqual(self.host.call('h_db_entry', slot, 1, C.byref(entry)), 0)  # EntryAddrProc on the database
        self.assertEqual(entry.value >> 16, code | 1)
        self.assertEqual(self.host.call('h_complete', slot), 0)
        self.assertEqual(self.host.module(slot)['state'], 2)
        db = self.host.block(module)
        self.assertEqual(u16(db, segtab + 10 + 8), code)                    # hSeg written back
        inst = U16()
        self.assertEqual(self.host.call('h_new_instance', slot, C.byref(inst)), 0)
        self.assertEqual(inst.value, foreign)                               # the self-loaded DGROUP
        self.assertEqual(self.host.call('h_new_instance', slot, C.byref(inst)), 50)  # no second instance
        self.assertEqual(self.host.call('h_free_instance', slot, foreign), 0)
        self.host.call('h_release', slot)
        self.assertBaseline()

    def test_handle_selectors_any_rpl(self):
        """fx-inst-win16: a moveable handle (selector minus one, RPL 2) names
        its descriptor as Windows and Wine let programs load it."""
        h = U16()
        self.assertEqual(self.host.call('h_global_alloc', 0x0002, 256, 0, 0, C.byref(h)), 0)
        handle = h.value
        self.assertEqual(handle & 7, 6)
        a, b = U32(), U32()
        self.assertEqual(self.host.call('h_linear', handle, 0, C.byref(a)), 0)
        self.assertEqual(self.host.call('h_linear', handle | 1, 0, C.byref(b)), 0)
        self.assertEqual(a.value, b.value)
        self.assertEqual(self.host.call('h_pin', handle), 0)
        self.assertEqual(self.host.call('h_unpin', handle | 1), 0)
        self.assertNotEqual(self.host.call('h_linear', handle & ~4 & 0xffff, 0, C.byref(a)), 0)   # TI=0 stays refused

    def test_segment_growth_moves_pinned_block(self):
        """fx-inst-win16: LOCAL_GrowHeap's GlobalReAlloc16 moves a fixed DS
        block even while its selector is in a frame; only a page lock keeps
        it. An ordinary GlobalReAlloc of a fixed block needs GMEM_MOVEABLE."""
        h, r = U16(), U16()
        self.assertEqual(self.host.call('h_global_alloc', 0x0040, 0x1000, 0, 0, C.byref(h)), 0)
        handle = h.value
        far = U32()
        self.assertEqual(self.host.call('h_global_lock', handle, C.byref(far)), 0)
        sel = far.value >> 16
        self.assertEqual(self.host.call('h_pin', sel), 0)
        self.assertNotEqual(self.host.call('h_realloc', handle, 0x9000, 0, C.byref(r)), 0)   # the ordinary rule refuses
        self.assertEqual(self.host.call('h_grow', handle, 0x9000, C.byref(r)), 0)
        self.assertEqual(r.value, handle)
        self.assertEqual(self.host.call('h_global_lock', handle, C.byref(far)), 0)
        self.assertEqual(far.value >> 16, sel)                              # the selector stays
        self.assertGreaterEqual(len(self.host.block(handle)), 0x9000)
        self.assertEqual(self.host.call('h_unpin', sel), 0)


if __name__ == '__main__':
    unittest.main()
