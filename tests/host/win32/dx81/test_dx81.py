"""fx-d3d89 round 2: the DirectX 8.1 runtime lane (scripts/win32/wine_dx81.py).

SPDX-License-Identifier: LGPL-2.1-or-later
The record, wiring and registration-table checks run offline. The build,
import, staging, H0 and H1 checks run when the lane's build output
(build/win32/dx81, `python3 scripts/win32/wine_dx81.py build`) and the
providers exist; the tests never rebuild the lane or the image. Providers are
read-only and default to this tree's outputs; CIUKI_DX81_CORE (core
builtins), CIUKI_DX81_STAGED (the staged store the image's earlier stages
wrote), CIUKI_DX81_UPPER and CIUKI_DX81_D3D name another tree's.
"""
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import unittest

from scripts.win32 import census, upper_dlls, wine_dx81 as wd, wine_upper as wu

ROOT = wd.ROOT
CORE = Path(os.environ.get('CIUKI_DX81_CORE', ROOT / 'build/apps/win32')).resolve()
STAGED = Path(os.environ.get('CIUKI_DX81_STAGED', CORE / 'staged')).resolve()
UPPER = Path(os.environ.get('CIUKI_DX81_UPPER', wu.CACHE)).resolve()
D3D = Path(os.environ.get('CIUKI_DX81_D3D', ROOT / 'build/win32/d3d9')).resolve()
OUT = ROOT / 'build/host/win32/dx81'
HERE = Path(__file__).resolve().parent
NAMES = [wu.module_filename(m) for m in wd.MODULES]
# DLLs without a WINE_REGISTRY resource in Wine 10.0 (no DllRegisterServer
# rows): forwarders to dpnet, the DirectMusic 6 helper, the NAT helper stubs
# and Retained Mode (created with Direct3DRMCreate, not through COM).
UNREGISTERED = {'dpnaddr.dll', 'dpnlobby.dll', 'dmusic32.dll', 'dpnhpast.dll', 'dpnhupnp.dll', 'd3drm.dll'}


def table_rows(text):
    rows = []
    for m in re.finditer(r'^\s*\{("(?:[^"\\]|\\.)*"), ("(?:[^"\\]|\\.)*"), (NULL|"(?:[^"\\]|\\.)*")\},$', text, re.M):
        rows.append((json.loads(m[1]), json.loads(m[2]), None if m[3] == 'NULL' else json.loads(m[3])))
    return rows


class RecordTests(unittest.TestCase):
    """Offline: config/wine-dx81.json, patches, wiring and the table."""

    def test_record_describes_this_recipe(self):
        data = json.loads(wd.RECORD.read_text())
        pin = json.loads((ROOT / 'config/wine-pin.json').read_text())
        self.assertEqual((data['wine_commit'], data['archive_sha256']), (pin['commit'], pin['archive_sha256']))
        self.assertEqual(data['recipe_sha256'], wd.recipe_key())
        self.assertEqual(data['patches'], {n: wu.sha(ROOT / 'third_party/wine/patches' / n) for n in wd.PATCHES})
        patches = list(wd.PATCHES)  # application order, not sorted JSON object keys
        required = ['0055-directx81-msvcrt.patch', '0056-directx81-win98-kernel32.patch']
        self.assertTrue(all(name in patches for name in required))
        self.assertLess(patches.index(required[0]), patches.index(required[1]))
        self.assertEqual(sorted(data['dlls']), sorted(NAMES))
        self.assertGreaterEqual(data['identical_runs'], 2)
        self.assertFalse(data['runtime_qualified'])
        self.assertTrue(data['image_staged'])
        self.assertEqual(set(data['pending_qualification']), set(NAMES))
        self.assertEqual(data['registration_sha256'], wu.sha(wd.REGISTRATION))
        spans = sorted((r['base'], r['base'] + r['size_of_image'], n) for n, r in data['dlls'].items())
        for low, high, name in spans:
            self.assertFalse(data['dlls'][name]['qualified'], name)
            self.assertEqual(data['dlls'][name]['license'], 'LGPL-2.1-or-later')
            self.assertTrue(wd.BASE <= low < high <= wd.LIMIT, name)
            self.assertEqual(low & 0xffff, 0, name)
        self.assertTrue(all(a[1] <= b[0] for a, b in zip(spans, spans[1:])))
        for low, high, name in wd.reserved_spans():
            self.assertFalse(low < wd.LIMIT and high > wd.BASE, name)
        print(f'PASS DirectX 8.1 record: {len(NAMES)} PEs, {data["identical_runs"]} identical runs, '
              f'{wd.BASE:#x}-{wd.LIMIT:#x} disjoint from the upper, Wine 9 and Help lanes, not runtime-qualified')

    def test_numbered_patches_are_listed_changes_to_upstream(self):
        listing = (ROOT / 'third_party/wine/PATCHES.md').read_text()
        offer = (ROOT / 'third_party/wine/SOURCE-OFFER.txt').read_text()
        for name in wd.PATCHES[len(wu.PATCHES):]:
            text = (ROOT / 'third_party/wine/patches' / name).read_text()
            self.assertIn('patches/' + name, listing)
            self.assertIn('Pinned base: b073859675060c9211fcbccfd90e4e87520dc2c2', text)
            self.assertIn('LGPL-2.1-or-later', text.split('\n\n')[0])
        self.assertIn('patches 0055 and 0056', offer)
        for name in wd.NOTICES:
            self.assertTrue((ROOT / 'third_party/wine' / name).is_file())

    def test_image_wiring(self):
        self.assertIn('wine_dx81', upper_dlls.STAGED_FLAGS)
        self.assertIn('wine_dx81.stage(staged_dir, staged, core=folder)', (ROOT / 'scripts/build_image.py').read_text())
        self.assertIn('python3 scripts/win32/wine_dx81.py cached-build', (ROOT / 'Makefile').read_text())
        defaults = (ROOT / 'apps/w32srv/defaults.c').read_text()
        self.assertIn('#include "dx81_defaults.inc"', defaults)
        self.assertIn('COMPONENT_INSTALL_AT(dx81_install,"Software\\\\CiukiOS\\\\Components\\\\DirectX81",dx81_defaults,"",1)',
                      defaults)
        # fx-dxextras: the DirectMusic GM collection path follows the DirectX 8.1 component
        self.assertIn('||!dx81_install(s)||!dmusic_gm_install(s))return 0;', defaults)
        self.assertIn('COMPONENT_INSTALL_AT(dmusic_gm_install,"Software\\\\CiukiOS\\\\Components\\\\DirectMusicGM",'
                      'dmusic_gm_defaults,"",1)', defaults)

    def test_registration_table(self):
        rows = table_rows(wd.REGISTRATION.read_text())
        self.assertEqual(len(rows), wd.REGISTRATION.read_text().count('\n    {'))
        values = {(k.casefold(), n.casefold()): v for k, n, v in rows}
        servers = {}
        for key, name, value in rows:
            m = re.fullmatch(r'Software\\Classes\\CLSID\\(\{[0-9A-F-]{36}\})\\InprocServer32', key, re.I)
            if m and name == '':
                self.assertRegex(value, r'^C:\\WINDOWS\\SYSTEM\\[a-z0-9]+\.dll$')
                servers.setdefault(value.rsplit('\\', 1)[1], []).append(m[1])
        self.assertEqual(set(servers), set(NAMES) - UNREGISTERED)
        self.assertEqual(values[('software\\microsoft\\directmusic\\defaults', 'defaultoutputport')],
                         '{58C2B4D0-46E7-11D1-89AC-00A0C9054129}')
        self.assertEqual(values[('software\\microsoft\\directplay8\\service providers\\dpnspwinsocktcp', 'guid')],
                         '{EBFE7BA0-628D-11D2-AE0F-006097B01411}')
        self.assertNotIn(('software\\microsoft\\directmusic', 'gmfilepath'), values)
        print('PASS DirectX 8.1 registration: ' + ', '.join(f'{d} {len(c)}' for d, c in sorted(servers.items())) +
              ' classes in C:\\WINDOWS\\SYSTEM; DirectPlay 8 TCP/IP provider; DirectMusic default port; no GMFilePath')


def require_build(test):
    if not (wd.OUTPUT / 'build.json').is_file():
        test.skipTest('DirectX 8.1 lane not built (python3 scripts/win32/wine_dx81.py build); tests do not rebuild')
    data = json.loads(wd.RECORD.read_text())
    if not wd.pes_match(wd.OUTPUT, data):
        test.skipTest('build/win32/dx81 does not hold the recorded PEs (stale build)')
    return wd.verify_candidates(wd.OUTPUT)


class BuildTests(unittest.TestCase):
    def test_build_reproduces_record_and_registration(self):
        built = require_build(self)
        data = json.loads(wd.RECORD.read_text())
        for name, row in data['dlls'].items():
            for key in ('sha256', 'file_bytes', 'base', 'size_of_image', 'memory'):
                self.assertEqual(built['dlls'][name][key], row[key], name + ' ' + key)
        self.assertEqual(wd.registration(wd.OUTPUT), wd.REGISTRATION.read_text())
        print('PASS DirectX 8.1 build: every PE equals config/wine-dx81.json; '
              'apps/w32srv/dx81_defaults.inc reproduces from the PEs')

    def test_system_crt_and_windows_98_kernel32(self):
        require_build(self)
        nt_only = {'AcquireSRWLockExclusive', 'ReleaseSRWLockExclusive', 'SleepConditionVariableSRW',
                   'K32EnumProcesses', 'K32EnumProcessModules', 'K32GetModuleBaseNameW', 'SetThreadDescription'}
        for name in NAMES:
            pe = census.PE((wd.OUTPUT / 'pe' / name).read_bytes())
            imports = [i for d in (False, True) for i in pe.imports(d)]
            dlls = {i['dll'].lower() for i in imports}
            self.assertFalse({d for d in dlls if re.match(r'ucrtbase|api-ms-|msvcr\d', d)}, name)
            self.assertFalse(nt_only & {s for i in imports if i['dll'].lower() == 'kernel32.dll' for s in i['symbols']}, name)
        print('PASS DirectX 8.1 PEs: MSVCRT only, no SRW locks, PSAPI or NT thread names')


def providers_present():
    return all((p / 'builtin-store.json').is_file() for p in (CORE, STAGED)) and \
        (UPPER / 'pe').is_dir() and (D3D / 'pe').is_dir()


def staged_copy(directory):
    """The staged store of the image's earlier stages, as a private folder:
    PEs linked (the stage writes only its own files). A completed image's
    store also contains this lane; reconstruct its input by excluding only
    explicitly DX81-owned entries, never a genuine same-named builtin."""
    directory = Path(directory)
    store = json.loads((STAGED / 'builtin-store.json').read_text())
    deployed = {d['path'] for d in store['dlls'] if d.get('wine_dx81')}
    deployed |= {Path(name).stem + '.map' for name in deployed}
    store = {k: v for k, v in store.items() if k != 'wine_dx81'}
    store['dlls'] = [d for d in store['dlls'] if not d.get('wine_dx81')]
    for path in STAGED.iterdir():
        if path.name in deployed or path.name in ('builtin-store.json', 'BUILTIN.BIN'):
            continue
        if path.suffix.lower() in ('.json', '.bin'):
            shutil.copyfile(path, directory / path.name)
        elif path.is_file():
            (directory / path.name).symlink_to(path)
    wu.dump(directory / 'builtin-store.json', store)
    raw = struct.pack('<II', 1, len(store['dlls']))
    for d in store['dlls']:
        raw += struct.pack('<64s65s3xII4H', d['name'].encode(), d['sha256'].encode(),
                           d['base'], d['size'], *d['version'])
    (directory / 'BUILTIN.BIN').write_bytes(raw)
    return store


def store_rows(directory, store, ntdll=None):
    rows = []
    for d in store['dlls']:
        path = Path(directory) / d['path']
        if not path.is_file():
            path = CORE / d['path']
        if d['name'] == 'ntdll.dll' and ntdll:
            pe = census.PE(Path(ntdll).read_bytes())
            rows.append((d['name'], str(ntdll), wu.sha(ntdll), pe.base, pe.size, [0, 0, 0, 0]))
        else:
            rows.append((d['name'], str(path), d['sha256'], d['base'], d['size'], d['version']))
    return rows


class DeploymentTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)

    def setUp(self):
        require_build(self)
        if not providers_present():
            self.skipTest('core, staged store, upper or Wine 9 providers absent (set CIUKI_DX81_*)')

    def test_imports_resolve_against_the_real_providers(self):
        result = wd.audit(wd.OUTPUT, CORE, UPPER, D3D)
        missing = {n: [(i['dll'], i['missing']) for i in r['imports'] if i['missing']]
                   for n, r in result['images'].items()}
        self.assertTrue(result['binding_passed'], {n: m for n, m in missing.items() if m})
        self.assertEqual(result['w21_bound'], [])
        count = sum(len(i['required']) for r in result['images'].values() for i in r['imports'])
        print(f'PASS DirectX 8.1 import closure: {count} imports of {len(NAMES)} PEs resolve against the real '
              'core, upper and Wine 9 PEs; none ends at a W21 stub')

    def test_stage_into_the_staged_store(self):
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            directory = Path(name)
            store = staged_copy(directory)
            before = len(store['dlls'])
            merged, payloads = wd.stage(directory, store, CORE)
            rows = {d['name']: d for d in merged['dlls']}
            self.assertEqual(len(rows), before + len(NAMES))
            self.assertEqual(merged['wine_dx81']['replaced'], {})
            self.assertFalse(merged['wine_dx81']['runtime_qualified'])
            data = json.loads(wd.RECORD.read_text())
            for dll in NAMES:
                self.assertTrue(rows[dll]['wine_dx81'] and upper_dlls.staged_entry(rows[dll]))
                self.assertEqual(rows[dll]['sha256'], data['dlls'][dll]['sha256'])
                self.assertEqual(wu.sha(payloads['/WINDOWS/SYSTEM/' + dll]), data['dlls'][dll]['sha256'])
                self.assertEqual(wu.sha(directory / dll), data['dlls'][dll]['sha256'])
            raw = (directory / 'BUILTIN.BIN').read_bytes()
            self.assertEqual(struct.unpack_from('<II', raw), (1, len(rows)))
            self.assertEqual(len(raw), 8 + 148 * len(rows))
            names = {raw[8 + 148 * i:8 + 148 * i + 64].rstrip(b'\0').decode() for i in range(len(rows))}
            self.assertIn('dpnhpast.dll', names)
            self.assertEqual(json.loads((directory / 'builtin-store.json').read_text()), merged)
            spans = sorted((d['base'], d['base'] + d['size']) for d in rows.values())
            self.assertTrue(all(a[1] <= b[0] for a, b in zip(spans, spans[1:])))
            for notice in wd.NOTICES:
                self.assertTrue(payloads['/system/licenses/WINE-' + notice].is_file())
            self.assertEqual(payloads['/system/licenses/WINE-DX81-build.json'], wd.RECORD)
        print(f'PASS DirectX 8.1 staging: {len(NAMES)} PEs join the staged store ({before} -> {len(rows)}), '
              'BUILTIN.BIN and manifest agree, dpnhpast.dll in the store and C:\\WINDOWS\\SYSTEM, disjoint bases')

    def test_stage_refuses_a_shadowed_builtin_and_a_changed_provider(self):
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            directory = Path(name)
            store = staged_copy(directory)
            original = (directory / 'builtin-store.json').read_bytes()
            changed = json.loads(json.dumps(store))
            kernel32 = next(d for d in changed['dlls'] if d['name'] == 'kernel32.dll')
            shadow = dict(kernel32, name='dsdmo.dll', origin='an authored implementation')
            changed['dlls'].append(shadow)
            (directory / 'dsdmo.dll').symlink_to(CORE / kernel32['path'])
            shadow['path'] = 'dsdmo.dll'
            with self.assertRaisesRegex(ValueError, 'shadows a builtin'):
                wd.stage(directory, changed, CORE)
            changed['dlls'].pop()
            (directory / 'dsdmo.dll').unlink()
            next(d for d in changed['dlls'] if d['name'] == 'kernel32.dll')['sha256'] = '0' * 64
            with self.assertRaisesRegex(ValueError, 'changed deployment provider'):
                wd.stage(directory, changed, CORE)
            self.assertEqual((directory / 'builtin-store.json').read_bytes(), original)
            self.assertFalse(any((directory / n).exists() for n in NAMES))
        print('PASS DirectX 8.1 staging refuses a shadowed builtin and a changed provider before writing')

    def test_production_loader_h0_binding(self):
        from tests.host.win32.adapter import build as adapter
        from tests.host.win32.wine import test_wine_upper as upper
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            directory = Path(name)
            store, _ = wd.stage(directory, staged_copy(directory), CORE)
            (directory / 'upper_store.h').write_text(
                upper.store_header('upper_store', store_rows(directory, store)) +
                'static const char *const upper_names[] = {' + ', '.join(json.dumps(n) for n in NAMES) + '};\n')
            main = directory / 'main.c'
            main.write_bytes((ROOT / 'tests/host/win32/wine/upper_adapter.c').read_bytes())
            program = adapter.build_model(directory / 'model', main)
            result = subprocess.run([program], capture_output=True, text=True, timeout=300)
        (OUT / 'h0-load.log').write_text(result.stdout[-200000:] + result.stderr[-20000:])
        self.assertEqual(result.returncode, 0, result.stdout[-3000:] + result.stderr[-2000:])
        lines = [line.split() for line in result.stdout.splitlines() if line.startswith('RESULT ')]
        self.assertEqual([line[1] for line in lines], NAMES)
        for line in lines:
            self.assertEqual(line[2], 'OK', line)
            attach, detach = int(line[3].split('=')[1]), int(line[4].split('=')[1])
            self.assertGreater(attach, 0, line)
            self.assertEqual(attach, detach, line)
        print('PASS DirectX 8.1 H0: the production loader binds every lane PE in the staged store; '
              'DllMain attach/detach balanced; resources released (no PE instructions executed)')

    def h1_program(self, directory, store, installers, audio=False):
        from tests.host.win32.adapter import build as adapter
        from tests.host.win32.wine import test_wine_upper as upper
        ntdll = upper.build_h1_ntdll(directory / 'ntdll')
        (directory / 'upper_h1_store.h').write_text(upper.store_header('h1_store', store_rows(directory, store, ntdll)))
        (directory / 'h1_shared.h').write_bytes((ROOT / 'tests/host/win32/wine/h1_shared.h').read_bytes())
        (directory / 'upper_fixture_src.h').write_text('#include "' + str(ROOT / 'src/probes/win32_upper/exercise.c') + '"\n')
        (directory / 'upper_table.h').write_text(upper.upper_fixture.table_header(upper.upper_fixture.staged_table()))
        main = directory / 'upper_h1.c'
        main.write_bytes((ROOT / 'tests/host/win32/wine/upper_h1.c').read_bytes())
        here = ROOT / 'tests/host/win32/installers'
        extra = dict(extra_sources=[here / 'h1_services.c', here / 'h1_game.c'],
                     extra_flags=['-DH1_INSTALLERS', '-I' + str(here)]) if installers else {}
        if audio:   # the CiukiOS audio path model: /dev/audio and /dev/mixer (tests/host/win32/audio)
            extra['extra_sources'].append(ROOT / 'tests/host/win32/audio/h1_audio.c')
            extra['extra_flags'].append('-DH1_AUDIO')
        program = adapter.build(directory / 'adapter', main, windows=False, **extra)
        upper.require_h1_sandbox(self, program)
        return program

    def test_h1_dllmain_attach_detach_of_each_lane_dll(self):
        from tests.host.win32.wine import test_wine_upper as upper
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            directory = Path(name)
            store, _ = wd.stage(directory, staged_copy(directory), CORE)
            program = self.h1_program(directory, store, installers=False)
            results = {dll: upper.h1_run(program, dll) for dll in NAMES}
        wu.dump(OUT / 'h1-load.json', {'pe_sha256': {n: wu.sha(wd.OUTPUT / 'pe' / n) for n in NAMES}, 'dlls': results})
        if all(r['outcome'] == 'sandbox-unavailable' for r in results.values()):
            self.skipTest('seccomp filter refused: PE code cannot be confined on this host')
        for dll, r in results.items():
            with self.subTest(dll=dll):
                self.assertEqual(r['outcome'], 'loaded', r)
                self.assertTrue(r['attach'] and all(v == 1 for _, v in r['attach']), r)
                self.assertIn(dll, [n for n, _ in r['attach']])
                self.assertEqual(sorted(n for n, _ in r['attach']), sorted(n for n, _ in r['detach']), r)
                self.assertIn(' mappings=0', r['resources'])
        print(f'PASS DirectX 8.1 H1: every DllMain of the {len(NAMES)} lane PEs and their closures runs '
              '(i386, confined) and returns TRUE; attach and detach balanced; every image view released')

    def test_h1_runtime_probe_loads_registers_and_activates(self):
        from tests.host.win32.installers import host_services as hs
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            directory = Path(name)
            store, payloads = wd.stage(directory, staged_copy(directory), CORE)
            program = self.h1_program(directory, store, installers=True)
            probe = build_probe(directory / 'probe')
            library, _, _ = hs.build_bridge(directory / 'services')
            service = hs.Services(directory / 'runtime', library, program=program)
            try:
                root = service.root / 'C'
                for destination, source in payloads.items():
                    if destination.startswith('/WINDOWS/SYSTEM/'):
                        shutil.copyfile(source, root / destination.lstrip('/'))
                target = root / 'System/Win32/Fixtures/dx81probe.exe'
                shutil.copyfile(probe, target)
                image = 'C:\\System\\Win32\\Fixtures\\dx81probe.exe'
                child = service.start(image, '"' + image + '"')
                code, output = child.finish(300)
                failures = list(service.failures)
            finally:
                service.close()
        (OUT / 'h1-probe.log').write_text(output[-400000:])
        lines = [line for line in output.splitlines() if line.startswith('DX81 ')]
        self.assertIn('DX81 DONE PASS 0x00000000', lines, output[-6000:])
        self.assertEqual(code, 0, output[-6000:])
        self.assertEqual(failures, [])
        self.assertEqual(sum(line.startswith('DX81 load ') for line in lines), len(NAMES))
        self.assertEqual(sum(line.startswith('DX81 class ') for line in lines), len(NAMES) - len(UNREGISTERED) + 2)
        # Upstream Wine 10.0 stubs, recorded as they are (not CiukiOS defects):
        # the DirectPlay NAT helper and DirectPlay 8 address URL parsing.
        self.assertIn('DX81 export dpnhpast.dll!DirectPlayNATHelpCreate hr=0x80004001', lines)
        self.assertIn('DX81 call IDirectPlay8Address::GetSP(after-stub) hr=0x80158180', lines)
        self.assertIn('DX81 class unregistered-control hr=0x80040154', lines)
        print('\n'.join(lines))
        print('PASS DirectX 8.1 H1 runtime: every lane DLL loads by name (dpnhpast.dll included), every '
              'registering DLL activates through the registry the w32srv defaults seeded (an unregistered '
              'class does not), the X file template parser, the DirectPlay 8 address provider/URL builder and '
              'Direct3DRMCreate work; NAT helper and URL parsing are upstream stubs')

    def dmusic_runs(self, modes):
        """dmusic_probe.c on the H1 runtime with the audio path model, one
        confined game-exec process (real worker threads) per mode; the GM
        collection is staged where GMFilePath names it except in "absent"."""
        from tests.host.win32.installers import host_services as hs
        dls = ROOT / 'assets/audio/soundfonts/FluidR3_Ciuki.dls'
        if not dls.is_file():
            self.skipTest('GM collection absent (python3 assets/audio/soundfonts/sf2dls.py)')
        self.assertEqual(wu.sha(dls), json.loads(DLS_RECORD.read_text())['sha256'])
        runs = {}
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            directory = Path(name)
            store, payloads = wd.stage(directory, staged_copy(directory), CORE)
            program = self.h1_program(directory, store, installers=True, audio=True)
            probe = build_probe(directory / 'probe', 'dmusic_probe.c', 'dmusicprobe.exe',
                                ('Sleep@4', 'GetCommandLineA@0', 'CreateFileA@28', 'CloseHandle@4', 'CreateEventA@16',
                                 'GetTickCount@0'))
            library, _, _ = hs.build_bridge(directory / 'services')
            for mode in modes:
                service = hs.Services(directory / ('runtime-' + mode), library, program=program)
                try:
                    root = service.root / 'C'
                    for destination, source in payloads.items():
                        if destination.startswith('/WINDOWS/SYSTEM/'):
                            shutil.copyfile(source, root / destination.lstrip('/'))
                    if mode != 'absent':
                        target = root / 'System/SoundFonts/FluidR3_Ciuki.dls'
                        target.parent.mkdir(parents=True, exist_ok=True)
                        shutil.copyfile(dls, target)
                    shutil.copyfile(probe, root / 'WINDOWS/TEMP/dmusicprobe.exe')
                    image = 'C:\\WINDOWS\\TEMP\\dmusicprobe.exe'
                    child = service.start_adapter(['game-exec', image, '"' + image + '" ' + mode], 'dmusic-' + mode)
                    try:
                        code, output = child.finish(DMUS_SECONDS)
                    except subprocess.TimeoutExpired:
                        child.log.seek(0)
                        code, output = None, child.log.read(LOG_LIMIT).decode('utf-8', errors='replace')
                    runs[mode] = (code, output, list(service.failures))
                finally:
                    service.close()
        with (OUT / 'h1-dmusic.log').open('a') as log:
            for mode, (code, output, _) in runs.items():
                log.write(f'==== {mode} exit={code}\n' + output[-LOG_LIMIT:] + '\n')
        return runs

    def test_h1_directmusic_plays_midi_with_the_gm_collection(self):
        """fx-dxextras item 2: the free General MIDI collection
        (assets/audio/soundfonts/dls.json) is GUID_DefaultGMCollection through
        the GMFilePath value the w32srv defaults seed; Wine 10.0 dmusic parses
        it, a MIDI segment downloads its instrument to dmsynth and a
        DirectMusic performance plays it through DirectSound into the CiukiOS
        audio path model (nonzero PCM on /dev/audio). Negative control: the
        same runtime without the collection file refuses the default
        collection and writes no nonzero PCM. fx-dsnotify: DirectSound
        accepts the sink's 100 notification positions, so the sink renders
        every subdivision (nonzero frames well beyond one subdivision) and
        the performance's final Release returns (no hang)."""
        record = json.loads(DLS_RECORD.read_text())
        (OUT / 'h1-dmusic.log').unlink(missing_ok=True)
        runs = self.dmusic_runs(('present', 'absent'))
        code, output, failures = runs['present']
        lines = [line for line in output.splitlines() if line.startswith('DMUS ')]
        print('\n'.join(lines))
        self.assertEqual(code, 0, output[-6000:])
        self.assertEqual(failures, [])
        self.assertIn('DMUS DONE', lines, output[-6000:])
        # Wine 10.0 upstream behaviour, recorded as it is (not CiukiOS defects):
        # a MIDI file as DMUS_OBJ_MEMORY is DMUS_E_UNSUPPORTED_STREAM and
        # IDirectMusicPerformance::IsPlaying is a stub answering S_FALSE.
        self.assertIn('DMUS memory-segment hr=0x88781150', lines)
        self.assertIn('DMUS playing hr=0x00000001', lines)
        for item in ('loader', 'collection', 'write-midi', 'segment', 'connect', 'performance', 'InitAudio', 'download',
                     'play', 'stop', 'unload', 'CloseDown'):
            self.assertIn(f'DMUS {item} hr=0x00000000', lines, output[-6000:])
        counts = next(line for line in lines if line.startswith('DMUS instruments '))
        values = {k: int(v, 16) for k, v in (field.split('=') for field in counts.split()[2:])}
        self.assertEqual(values, {'count': record['instruments'], 'bank0': record['gm_programs'],
                                  'drums': record['drum_kits']})
        self.assertIn('AUDIO playback open', output)
        self.assertIn('AUDIO nonzero playback', output)
        self.assertIn('DMUS dsound-notify-100 hr=0x00000000', lines)
        for item in ('performance', 'segment', 'collection', 'loader'):
            self.assertTrue(any(line.startswith(f'DMUS release-{item} refs=') for line in lines), (item, lines))
        # Continuous playback (fx-dsnotify): the sink renders a subdivision
        # (1/100 of its buffer, Wine 10.0 synthsink.c BUFFER_SUBDIVISIONS) per
        # DirectSound notification. Without them the device heard only
        # +-1 LSB noise (936 nonzero frames, peak 1, on the img53L core);
        # the two-quarter-note chord at 120 BPM sounds for about a second
        # of the 48-kHz device, so at least half a second of nonzero frames
        # and a real signal.
        closes = [dict(field.split('=') for field in line.split()[3:])
                  for line in output.splitlines() if line.startswith('AUDIO playback close ')]
        self.assertTrue(closes, output[-6000:])
        nonzero = max(int(c['nonzero'], 16) for c in closes)
        peak = max(int(c['peak'], 16) for c in closes)
        print(f'DMUS playback: {closes}')
        self.assertGreater(nonzero, 48000 // 2, closes)
        self.assertGreater(peak, 64, closes)
        code, output, failures = runs['absent']
        lines = [line for line in output.splitlines() if line.startswith('DMUS ')]
        self.assertEqual(code, 0, output[-6000:])
        self.assertIn('DMUS DONE', lines, output[-6000:])
        refused = next(line for line in lines if line.startswith('DMUS absent-collection '))
        self.assertEqual(refused, 'DMUS absent-collection hr=0x88781186')   # DMUS_E_LOADER_FAILEDOPEN
        self.assertNotIn('AUDIO nonzero playback', output)
        print(f'PASS DirectMusic GM: GUID_DefaultGMCollection resolves through GMFilePath to the free collection '
              f'({values}), a MIDI file segment downloads to dmsynth and a performance writes nonzero PCM into the '
              f'audio path model; without the file the loader answers DMUS_E_LOADER_FAILEDOPEN and nothing sounds')

    def test_h1_dsound_accepts_the_synth_sink_notifications(self):
        """fx-dsnotify (the fx-dxextras defect, fixed): the production
        DirectSound takes notification positions per buffer up to dsound.h
        DSBNOTIFICATIONS_MAX = 100000 with no per-process total; Wine 10.0
        dmsynth's sink sets 100 (BUFFER_SUBDIVISIONS). The old cap of 64 per
        process made every DirectMusic performance render one subdivision,
        loop it and hang at Release."""
        runs = self.dmusic_runs(('notify',))
        code, output, failures = runs['notify']
        lines = [line for line in output.splitlines() if line.startswith('DMUS ')]
        print('\n'.join(lines))
        self.assertEqual(code, 0, output[-6000:])
        self.assertIn('DMUS dsound-notify-64 hr=0x00000000', lines)
        self.assertIn('DMUS dsound-notify-100 hr=0x00000000', lines)
        self.assertIn('DMUS dsound-notify-100000 hr=0x00000000', lines)
        self.assertIn('DMUS DONE', lines)

    def test_h1_upstream_conformance_units(self):
        """Wine 10.0's own conformance units of the lane (wine_dx81.CONFORMANCE),
        each in its own confined i386 process on the H1 runtime with the
        w32srv registry the defaults seed. The runtime is not the CiukiOS
        kernel (no sound device, display or network), so outcomes are
        recorded per unit, not asserted to pass; every unit must bind."""
        from tests.host.win32.installers import host_services as hs
        from tests.host.win32.wine import test_wine_upper as upper
        programs_path = wd.OUTPUT / 'tests-pe/programs.json'
        if not programs_path.is_file():
            self.skipTest('conformance programs absent (python3 scripts/win32/wine_dx81.py conformance-build)')
        programs = json.loads(programs_path.read_text())
        self.assertEqual({m: tuple(r['units']) for m, r in programs.items()}, wd.CONFORMANCE)
        results = {}
        (OUT / 'conformance.log').unlink(missing_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as name:
            directory = Path(name)
            store, payloads = wd.stage(directory, staged_copy(directory), CORE)
            program = self.h1_program(directory, store, installers=True)
            library, _, _ = hs.build_bridge(directory / 'services')
            service = hs.Services(directory / 'runtime', library, program=program)
            try:
                root = service.root / 'C'
                for destination, source in payloads.items():
                    if destination.startswith('/WINDOWS/SYSTEM/'):
                        shutil.copyfile(source, root / destination.lstrip('/'))
                for module, info in sorted(programs.items()):
                    exe = wd.OUTPUT / 'tests-pe' / info['program']
                    self.assertEqual(wu.sha(exe), info['sha256'])
                    shutil.copyfile(exe, root / 'WINDOWS/TEMP' / info['program'])
                    image = 'C:\\WINDOWS\\TEMP\\' + info['program']
                    for unit in info['units']:
                        child = service.start(image, '"' + image + '" ' + unit)
                        try:
                            code, output = child.finish(UNIT_SECONDS)
                        except subprocess.TimeoutExpired:
                            child.log.seek(0)
                            code, output = None, child.log.read(LOG_LIMIT).decode('utf-8', errors='replace')
                            child.log.close()
                        results[f'{module}:{unit}'] = conformance_record(upper, code, output)
                        with (OUT / 'conformance.log').open('a') as log:
                            log.write(f'==== {module}:{unit} exit={code}\n' + output[-LOG_LIMIT:] + '\n')
            finally:
                service.close()
        wu.dump(OUT / 'conformance.json', {'pe_sha256': {n: wu.sha(wd.OUTPUT / 'pe' / n) for n in NAMES},
                                           'programs': programs, 'units': results})
        self.assertEqual(set(results), {f'{m}:{u}' for m, units in wd.CONFORMANCE.items() for u in units})
        self.assertFalse([k for k, r in results.items() if r['outcome'] == 'refused'], results)
        for key, r in sorted(results.items()):
            print(key, r['outcome'], {k: v for k, v in r.items() if k in ('executed', 'failures', 'skipped', 'todo')})
        print(f'PASS DirectX 8.1 conformance: {len(results)} upstream units bound and ran on H1; outcomes recorded '
              'in build/host/win32/dx81/conformance.json')


UNIT_SECONDS = 40
LOG_LIMIT = 200000
DMUS_SECONDS = 120
DLS_RECORD = ROOT / 'assets/audio/soundfonts/dls.json'


def conformance_record(upper, code, output):
    """One unit's outcome, parsed as wine_upper's conformance_run does."""
    lines = output.splitlines()
    record = {'exit': code, 'failed_checks_reported': sum('Test failed' in l for l in lines)}
    summary = next((m for m in map(upper.SUMMARY.match, lines) if m), None)
    if summary:
        record.update(dict(zip(('executed', 'todo', 'flaky', 'failures', 'skipped'), map(int, summary.groups()[1:]))))
    terminate = next((l.split()[1] for l in lines if l.startswith('TERMINATE ')), None)
    crash = next((re.search(r'unhandled exception ([0-9a-f]+) at ([0-9A-Fa-f]+)', l) for l in lines
                  if 'unhandled exception' in l), None)
    if code is None:
        record['outcome'] = 'timeout'
    elif any(l.startswith('REFUSE ') for l in lines):
        record['outcome'] = 'refused'
        record['refusal'] = next(l for l in lines if l.startswith('REFUSE '))
    elif summary and terminate == str(record['failures']):
        record['outcome'] = 'completed'
    elif crash:
        record['outcome'] = 'crashed'
        record['exception'] = crash.group(1)
    elif summary:
        record['outcome'] = 'completed-then-faulted'
    else:
        record['outcome'] = 'exited'
        record['exit_code'] = terminate
    return record


def build_probe(directory, source='dx81_probe.c', name='dx81probe.exe', imports=()):
    """A probe source of this directory as an i386 PE importing only KERNEL32 (llvm-dlltool)."""
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    definition = directory / 'kernel32.def'
    definition.write_text('LIBRARY kernel32.dll\nEXPORTS\n' + ''.join(
        f' {n}\n' for n in ('LoadLibraryA@4', 'GetProcAddress@8', 'FreeLibrary@4', 'GetStdHandle@4',
                            'WriteFile@20', 'ExitProcess@4', *imports)))
    subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', definition, '-l', directory / 'kernel32.lib'],
                   check=True, timeout=120)
    obj, exe = directory / (Path(source).stem + '.obj'), directory / name
    subprocess.run(['clang', '--target=i686-pc-windows-msvc', '-O1', '-ffreestanding', '-fno-builtin',
                    '-fno-stack-protector', '-mno-sse', '-march=pentiumpro', '-Wall', '-Wextra', '-Werror',
                    '-c', HERE / source, '-o', obj], check=True, timeout=120)
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
                    '/subsystem:console,4.0', '/fixed', '/base:0x400000', '/timestamp:0',
                    '/out:' + str(exe), obj, directory / 'kernel32.lib'], check=True, timeout=120)
    return exe


if __name__ == '__main__':
    unittest.main()
