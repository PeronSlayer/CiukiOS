#!/usr/bin/env python3
"""DirectX 8.1 runtime lane: DirectPlay 8 and DirectMusic from the pinned Wine 10.0.

fx-d3d89 round 2 (lead decision 2): a truthful DirectX 8.1 level needs the
runtime components the DirectX 8.1 redistributable installs besides Direct3D
8. They are built from the pinned Wine 10.0 archive with the upper-DLL recipe
(scripts/win32/wine_upper.py build: fresh extraction, recorded patches,
clang/lld, stripped PEs at fixed builtin bases), as a separate candidate lane
like the Help viewers (scripts/win32/wine_help.py). Every change to Wine is a
numbered patch in third_party/wine/patches. The PEs are staged statically in
the image store; static import evidence is not runtime qualification
(`runtime_qualified` stays false until the lead's guest gates pass).
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import argparse
import hashlib
import json
import shutil
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import census, upper_dlls, wine_upper as wu
from scripts.win32 import registry_names

# DirectX 8.1 redistributable (Windows 98/Me, DirectX.cab of DX81Redist.exe):
# dxdllreg.inf [DPLAY_RegisterDll] and [DirectX8_Retail] register these with
# DllRegisterServer; dsdmo.dll is [DSound_RegisterDll]. Wine 10.0 has them as
# complete modules (dpnaddr and dpnlobby forward to dpnet). Order is the
# packing order of the fixed bases: append only.
DIRECTPLAY8 = ('dpnet', 'dpnaddr', 'dpnhpast', 'dpnhupnp', 'dpnlobby', 'dpvoice')
DIRECTMUSIC = ('dmusic', 'dmusic32', 'dmime', 'dmloader', 'dmstyle', 'dmsynth', 'dmband',
               'dmcompos', 'dswave', 'dmscript')
# Further DirectX 8.1 redistributable files that Wine 10.0 implements and that
# the image lacked: the DirectSound 8 effect DMOs (IDirectSoundBuffer8::SetFX
# instantiates them), Direct3D Retained Mode with its X file loader (in
# Windows 98 since DirectX 5), DirectDraw Ex and the DxDiag provider.
OTHERS = ('dsdmo', 'd3dxof', 'd3drm', 'ddrawex', 'dxdiagn')
MODULES = DIRECTPLAY8 + DIRECTMUSIC + OTHERS
GROUPS = {**{m + '.dll': 'DirectPlay 8' for m in DIRECTPLAY8},
          **{m + '.dll': 'DirectMusic' for m in DIRECTMUSIC},
          'dsdmo.dll': 'DirectSound effects (DMO)', 'd3dxof.dll': 'DirectX file (X file) loader',
          'd3drm.dll': 'Direct3D Retained Mode', 'ddrawex.dll': 'DirectDraw Ex',
          'dxdiagn.dll': 'DxDiag provider'}
PATCHES = (*wu.PATCHES,
           # fx-d3d89 round 2: the lane's modules (and FluidSynth for dmsynth)
           # link the one system MSVCRT; dmime gets an exact round().
           '0055-directx81-msvcrt.patch',
           # ...and stay on the Windows 98 KERNEL32 surface (no SRW locks,
           # PSAPI process enumeration or NT thread names).
           '0056-directx81-win98-kernel32.patch')
OUTPUT = ROOT / 'build/win32/dx81'
RECORD = ROOT / 'config/wine-dx81.json'
REGISTRATION = ROOT / 'apps/w32srv/dx81_defaults.inc'
# Private builtin interval between the Wine 9 graphics lane (0x75000000,
# packed upwards; its record ends below 0x752f0000) and the Help lane
# (0x75800000). Overlaps with any recorded lane are refused, at build time
# against the records and at staging time against the whole store.
BASE = 0x75400000
LIMIT = 0x75800000
ORIGIN = 'Wine 10.0 DirectX 8.1 runtime lane (fx-d3d89, config/wine-dx81.json)'
LICENSE = 'LGPL-2.1-or-later'
# Wine 10.0 loader/wine.inf.in [DirectX] rows for the components this lane
# adds (HKLM paths). DirectMusic's IDirectMusic8::GetDefaultPort reads
# DefaultOutputPort (dlls/dmusic/dmusic.c); the DirectX 8.1 dmusic.inf writes
# the same SoftwareSynths description. Not written here: GMFilePath (wine.inf
# names %12%\gm.dls; fx-dxextras: apps/w32srv/defaults.c dmusic_gm_install
# points it at the shipped free FluidR3 DLS, never Microsoft's gm.dls) and
# the classic DirectPlay TCP/IP "NATHelp" value (absent from the DirectX 8.1
# INFs and read by no Wine 10.0 module).
WINE_INF_ROWS = (
    ('Software\\Microsoft\\DirectMusic\\Defaults', 'DefaultOutputPort',
     '{58C2B4D0-46E7-11D1-89AC-00A0C9054129}'),
    ('Software\\Microsoft\\DirectMusic\\SoftwareSynths\\{58C2B4D0-46E7-11D1-89AC-00A0C9054129}',
     'Description', 'Microsoft Software Synthesizer'))
NOTICES = ('fluidsynth-AUTHORS.txt', 'fluidsynth-COPYING.md')
PENDING = ('fx-d3d89 round 2: built twice identically, import closure, H0 binding and H1 DllMain '
           'host evidence; the guest gate on the trial machine qualifies it')


def candidate_output(output):
    absolute = Path(output).absolute()
    resolved = absolute.resolve()
    for configured in (wu.CACHE, wu.CORE_DIR, ROOT / 'build/external/wine-10.0'):
        for candidate, protected in ((absolute, configured.absolute()), (resolved, configured.resolve())):
            if candidate == protected or candidate in protected.parents or protected in candidate.parents:
                raise ValueError('DirectX 8.1 candidates must be separate from the core, upper cache and staged sources')
    return resolved


def reserved_spans():
    """Recorded fixed bases of the other Wine lanes (upper, Wine 9 graphics,
    Help) that this lane must not overlap."""
    spans = []
    for path in (wu.RECORD, ROOT / 'config/wine9-d3d.json'):
        for name, row in json.loads(path.read_text())['dlls'].items():
            spans.append((row['base'], row['base'] + row['size_of_image'], path.name + ':' + name))
    from scripts.win32 import wine_help
    spans.append((wine_help.BASE, wine_help.LIMIT, 'help lane'))
    return spans


def check_region():
    for low, high, name in reserved_spans():
        if low < LIMIT and high > BASE:
            raise ValueError('DirectX 8.1 lane region overlaps ' + name)


def recipe_key():
    """SHA-256 of what shapes the PE bytes: the patch set in order, the
    modules, flags, region, strip and map (as wine_upper.recipe_key)."""
    parts = {'patches': [[name, wu.sha(ROOT / 'third_party/wine/patches' / name)] for name in PATCHES],
             'modules': list(MODULES), 'cflags': wu.CFLAGS, 'ldflags': wu.LDFLAGS,
             'base_region': [BASE, LIMIT], 'strip': 'llvm-objcopy --strip-all', 'map': wu.MAP}
    return hashlib.sha256(json.dumps(parts, sort_keys=True).encode()).hexdigest()


def build(output=OUTPUT, archive=wu.ARCHIVE):
    output = candidate_output(output)
    check_region()
    return wu.build(output, archive, modules=MODULES, patches=PATCHES, base=BASE, limit=LIMIT, programs={})


def verify_candidates(output=OUTPUT):
    """The build output: pinned source, this patch set, exactly MODULES,
    unchanged PEs at their recorded layout inside the lane region."""
    output = Path(output)
    record = json.loads((output / 'build.json').read_text())
    pin = json.loads((ROOT / 'config/wine-pin.json').read_text())
    if (record['wine_commit'], record['archive_sha256']) != (pin['commit'], pin['archive_sha256']):
        raise ValueError('DirectX 8.1 candidate source pin differs')
    if record['patches'] != {name: wu.sha(ROOT / 'third_party/wine/patches' / name) for name in PATCHES}:
        raise ValueError('DirectX 8.1 candidate patch set differs; rebuild required')
    if set(record['dlls']) != {wu.module_filename(name) for name in MODULES} or record['programs']:
        raise ValueError('DirectX 8.1 candidate module set differs')
    actual = {p.name for p in (output / 'pe').iterdir() if p.suffix.lower() in ('.dll', '.drv', '.acm', '.ocx', '.exe')}
    if actual != set(record['dlls']):
        raise ValueError('unlisted or missing DirectX 8.1 output; rebuild in a clean candidate directory')
    for name, row in record['dlls'].items():
        path = output / 'pe' / name
        if wu.sha(path) != row['sha256']:
            raise ValueError('changed DirectX 8.1 candidate: ' + name)
        pe = census.PE(path.read_bytes())
        if (pe.base, pe.size) != (row['base'], row['size_of_image']) or not BASE <= pe.base < pe.base + pe.size <= LIMIT:
            raise ValueError('DirectX 8.1 candidate layout differs: ' + name)
    return record


def provider_folders(core=wu.CORE_DIR, upper=wu.CACHE, d3d=None):
    """Real PE providers: the core, the reused upper PEs (minus the measured
    but not reused ones) and the Wine 9 graphics lane under its staged names
    (dxdiagn imports d3d9)."""
    from scripts.win32 import wine9_d3d
    return ((Path(core).resolve(), None), ((Path(upper) / 'pe').resolve(), set(wu.NOT_REUSED)),
            ((Path(d3d or wine9_d3d.OUTPUT) / 'pe').resolve(), wine9_d3d.STAGED_NAMES))


def audit(output=OUTPUT, core=wu.CORE_DIR, upper=wu.CACHE, d3d=None):
    """Resolve every eager and delayed import and export forwarder of the
    lane's PEs against the supplied real providers (symlinks in
    OUTPUT/providers); W21-bound imports are listed. Static evidence only."""
    output = candidate_output(output)
    verify_candidates(output)
    directory = output / 'providers'
    directory.mkdir(exist_ok=True)
    for path in directory.iterdir():
        if not path.is_symlink():
            raise ValueError('unexpected non-symlink in DirectX 8.1 provider directory: ' + str(path))
        path.unlink()
    for folder, rule in (*provider_folders(core, upper, d3d), (output / 'pe', None)):
        if not folder.is_dir():
            raise ValueError('missing provider directory: ' + str(folder))
        for path in sorted(folder.iterdir()):
            if path.suffix.lower() not in ('.dll', '.drv', '.acm', '.ocx') or not path.is_file():
                continue
            name = path.name.lower()
            if isinstance(rule, set) and name in rule:
                continue
            if isinstance(rule, dict):
                if name not in rule:
                    continue
                name = rule[name]
            target = directory / name
            target.unlink(missing_ok=True)
            target.symlink_to(path.resolve())
    rows = upper_dlls.audit_images(directory, [wu.module_filename(name) for name in MODULES])
    result = {'qualified': False, 'binding_passed': upper_dlls.audit_passed(rows), 'images': rows,
              'providers': {p.name: wu.sha(p) for p in sorted(directory.iterdir())},
              'w21_bound': wu.w21_bound(rows, wu.core_stub_status(core)),
              'status': 'Static import evidence only; W21 stub bodies and COM activation are not runtime support'}
    wu.dump(output / 'import-audit.json', result)
    return result


def registration_rows(output=OUTPUT):
    """HKLM-relative rows (key, value name, value) of the PEs' own
    WINE_REGISTRY resources (what DllRegisterServer writes through
    __wine_register_resources; HKCR is HKLM\\Software\\Classes) plus
    WINE_INF_ROWS. dpnaddr, dpnlobby, dmusic32, dpnhpast, dpnhupnp and d3drm
    have no registration resource in Wine 10.0."""
    from scripts.win32 import wsh_registration as reg
    rows = {}
    for module in MODULES:
        dll = wu.module_filename(module)
        for script in reg.resources(census.PE((Path(output) / 'pe' / dll).read_bytes())):
            for root, key, name, value in reg.parse(script, dll, ('HKCR', 'HKLM')):
                path = ('Software\\Classes\\' + key) if root == 'HKCR' else key
                identity = (registry_names.name_key(path), registry_names.name_key(name))   # fx-regcase: the registry's rule
                if identity in rows and value is not None and rows[identity][2] not in (None, value):
                    raise ValueError('conflicting DirectX 8.1 registration: ' + path + ' ' + name)
                if value is not None or identity not in rows:
                    rows[identity] = (path, name, value)
    for key, name, value in WINE_INF_ROWS:
        rows[(registry_names.name_key(key), registry_names.name_key(name))] = (key, name, value)
    return sorted(rows.values(), key=lambda r: (r[0].casefold(), r[1].casefold()))


def registration(output=OUTPUT):
    lines = ['/* Generated from the Wine 10.0 WINE_REGISTRY resources of the DirectX 8.1 lane',
             ' * (' + ', '.join(wu.module_filename(m) for m in MODULES) + ')',
             ' * and the matching loader/wine.inf.in [DirectX] rows. LGPL-2.1-or-later;',
             ' * notices in third_party/wine. Keys are HKLM paths. Do not edit:',
             ' * scripts.win32.wine_dx81.registration reproduces this table. */',
             'static const struct { const char *key, *name, *value; } dx81_defaults[] = {']
    for row in registration_rows(output):
        lines.append('    {' + ', '.join('NULL' if v is None else json.dumps(v) for v in row) + '},')
    return '\n'.join([*lines, '};', ''])


def pes_match(output, data):
    pe_dir = Path(output) / 'pe'
    return all((pe_dir / name).is_file() and wu.sha(pe_dir / name) == entry['sha256']
               for name, entry in data['dlls'].items())


def record(output=OUTPUT, runs=()):
    """Write config/wine-dx81.json from a finished build whose PEs equal those
    of the other RUNS (build outputs of the same recipe). Runtime
    qualification stays false: the lead's guest gate sets it."""
    output = Path(output)
    built = verify_candidates(output)
    for other in runs:
        again = verify_candidates(other)
        if {n: r['sha256'] for n, r in again['dlls'].items()} != {n: r['sha256'] for n, r in built['dlls'].items()}:
            raise ValueError('DirectX 8.1 builds differ: ' + str(other))
    if registration(output) != REGISTRATION.read_text():
        raise ValueError('apps/w32srv/dx81_defaults.inc differs from the built resources')
    data = {'schema': 1, 'version': 'wine-10.0', 'wine_commit': built['wine_commit'],
            'archive_sha256': built['archive_sha256'], 'recipe_sha256': recipe_key(),
            'patches': built['patches'], 'cflags': built['cflags'], 'ldflags': built['ldflags'],
            'strip': built['strip'], 'map': built['map'], 'base_region': [BASE, LIMIT],
            'modules': list(MODULES), 'identical_runs': 1 + len(runs),
            'dlls': {name: {'sha256': r['sha256'], 'file_bytes': r['file_bytes'], 'base': r['base'],
                            'size_of_image': r['size_of_image'], 'memory': r['memory'],
                            'license': r['license'], 'component': GROUPS[name], 'qualified': False}
                     for name, r in sorted(built['dlls'].items())},
            'registration_sha256': wu.sha(REGISTRATION),
            'pending_qualification': {wu.module_filename(m): PENDING for m in MODULES},
            'image_staged': True, 'runtime_qualified': False,
            'status': 'Built identically from the pinned Wine 10.0 archive with the recorded patches; '
                      'staged in the image builtin store and C:\\WINDOWS\\SYSTEM with registration '
                      'defaults; not runtime-qualified (static import closure and host H0/H1 evidence '
                      'only, tests/host/win32/dx81)'}
    wu.dump(RECORD, data)
    return data


def cached_build(output=OUTPUT, archive=wu.ARCHIVE, keep=False, log=print):
    """Build once per recipe; refuse output that does not reproduce
    config/wine-dx81.json. Never downloads. Returns the actions taken."""
    output, archive = candidate_output(output), Path(archive)
    data = json.loads(RECORD.read_text())
    key = {'archive_sha256': data['archive_sha256'], 'recipe_sha256': recipe_key()}
    if data['recipe_sha256'] != key['recipe_sha256']:
        raise ValueError('config/wine-dx81.json does not describe the current recipe '
                         '(build twice and run wine_dx81.py record)')
    cache_path = output / 'cache.json'
    cache = json.loads(cache_path.read_text()) if cache_path.is_file() else {}
    if cache == key and pes_match(output, data):
        actions = ['cached DirectX 8.1 PEs current']
    elif pes_match(output, data) and (output / 'build.json').is_file():
        actions = ['the reproduced DirectX 8.1 PEs already present are adopted']
    else:
        wu.archive_key(archive)
        if not archive.is_file():
            raise ValueError('DirectX 8.1 PEs absent and the pinned Wine archive is missing (' + str(archive) +
                             '); the build never downloads')
        log('[dx81] rebuilding the DirectX 8.1 runtime lane')
        build(output, archive)
        if not pes_match(output, data):
            raise ValueError('the DirectX 8.1 build does not reproduce config/wine-dx81.json')
        actions = ['rebuilt ' + str(len(MODULES)) + ' PEs']
    verify_candidates(output)
    if registration(output) != REGISTRATION.read_text():
        raise ValueError('DirectX 8.1 registry defaults differ from the built resources')
    if not keep:
        for name in ('source', 'objects'):
            shutil.rmtree(output / name, ignore_errors=True)
    wu.dump(cache_path, key)
    return actions


def stage(folder, store, core=wu.CORE_DIR, candidate=OUTPUT):
    """Add the recorded DirectX 8.1 PEs to the staged builtin store FOLDER
    (after the upper, WSH, Help and Wine 9 graphics stages): verified copies,
    manifest, BUILTIN.BIN; payloads for C:\\WINDOWS\\SYSTEM and the notices.
    A same-named builtin is replaced only when it is a W21 absent-DLL stub or
    a census placeholder. Everything is validated before a file is written."""
    folder, core, candidate = Path(folder), Path(core), candidate_output(candidate)
    data = json.loads(RECORD.read_text())
    if data['recipe_sha256'] != recipe_key():
        raise ValueError('config/wine-dx81.json does not describe the current recipe')
    if not pes_match(candidate, data):
        raise ValueError('DirectX 8.1 PEs missing or changed (run make upper: scripts/win32/wine_dx81.py cached-build)')
    verify_candidates(candidate)
    if wu.sha(REGISTRATION) != data['registration_sha256'] or registration(candidate) != REGISTRATION.read_text():
        raise ValueError('DirectX 8.1 registry defaults differ from the recorded candidate resources')
    names = set(data['dlls'])
    dlls, replaced, providers = [], {}, {}
    for entry in store['dlls']:
        name = entry['name'].lower()
        path = folder / entry['path']
        if not path.is_file():
            path = core / entry['path']
        if not path.is_file() or wu.sha(path) != entry['sha256']:
            raise ValueError('missing or changed deployment provider: ' + name)
        if name in providers or name in replaced:
            raise ValueError('duplicate deployment provider: ' + name)
        if name in names:
            if not (entry.get('origin') == upper_dlls.STUB_ORIGIN or upper_dlls.census_placeholder(core, entry)):
                raise ValueError('DirectX 8.1 PE shadows a builtin: ' + name)
            replaced[name] = entry['sha256']
            continue
        dlls.append(entry)
        providers[name] = path
    for name, entry in sorted(data['dlls'].items()):
        path = candidate / 'pe' / name
        raw = path.read_bytes()
        pe = census.PE(raw)
        if pe.base != entry['base'] or not BASE <= pe.base < pe.base + pe.size <= LIMIT:
            raise ValueError('DirectX 8.1 builtin outside its reserved region: ' + name)
        dlls.append({'name': name, 'path': name, 'base': pe.base, 'size': pe.size, 'sha256': entry['sha256'],
                     'version': upper_dlls.pe_version(raw), 'license': entry['license'], 'wine_dx81': True,
                     'origin': ORIGIN, 'replaces_sha256': replaced.get(name)})
        providers[name] = path
    spans = sorted((d['base'], d['base'] + d['size'], d['name']) for d in dlls)
    for a, b in zip(spans, spans[1:]):
        if a[1] > b[0]:
            raise ValueError('DirectX 8.1 builtin address overlap: ' + a[2] + ' / ' + b[2])
    if len(dlls) > 256:   # sdk/win32/include/w32/ldr.h W32_MAX_MODULES, the BUILTIN.BIN bound
        raise ValueError('builtin store exceeds W32_MAX_MODULES')
    images = {name: census.PE(path.read_bytes()) for name, path in providers.items()}
    index = {name: upper_dlls.export_index({'exports': pe.exports()}) for name, pe in images.items()}
    for name in names:
        pe = images[name]
        for item in pe.imports() + pe.imports(True):
            for symbol in item['symbols']:
                if upper_dlls.resolve(index, item['dll'], symbol)['error']:
                    raise ValueError('DirectX 8.1 deployment unresolved import: ' + name + ' -> ' +
                                     item['dll'] + '!' + symbol)
        for export in pe.exports():
            if export['forwarder'] and upper_dlls.resolve(index, name, '#' + str(export['ordinal']))['error']:
                raise ValueError('DirectX 8.1 deployment unresolved forwarder: ' + name + ' -> ' + export['forwarder'])
    inventory = None
    if replaced:
        source = folder / upper_dlls.STUB_INVENTORY
        inventory = json.loads((source if source.is_file() else core / upper_dlls.STUB_INVENTORY).read_text())
        inventory['dlls'] = [d for d in inventory['dlls'] if d['name'] not in names]
        inventory['exports'] = {n: e for n, e in inventory['exports'].items() if n not in names}
    for name in sorted(names):
        shutil.copyfile(candidate / 'pe' / name, folder / name)
        upper_dlls.copy_link_map(candidate / 'pe' / name, folder / name)
    if inventory is not None:
        wu.dump(folder / upper_dlls.STUB_INVENTORY, inventory)
    evidence = {'record_sha256': wu.sha(RECORD), 'import_gate': True,
                'runtime_qualified': data['runtime_qualified'], 'replaced': replaced}
    merged = dict(store, dlls=dlls, wine_dx81=evidence)
    wu.dump(folder / 'builtin-store.json', merged)
    binary = struct.pack('<II', 1, len(dlls))
    for d in dlls:
        binary += struct.pack('<64s65s3xII4H', d['name'].encode(), d['sha256'].encode(), d['base'], d['size'],
                              *d['version'])
    (folder / 'BUILTIN.BIN').write_bytes(binary)
    # The builtins themselves reach /System/Win32 through build_image.py's
    # staged-entry loop; the DirectX redistributable installs the same files
    # in the Windows 98 system directory, where installers and games look.
    payloads = {'/WINDOWS/SYSTEM/' + name: folder / name for name in sorted(names)}
    if inventory is not None:
        payloads['/System/Win32/' + upper_dlls.STUB_INVENTORY] = folder / upper_dlls.STUB_INVENTORY
    payloads['/system/licenses/WINE-DX81-build.json'] = RECORD
    # dmsynth.dll links Wine's bundled FluidSynth (libs/fluidsynth, LGPL-2.1-or-later).
    for name in NOTICES:
        payloads['/system/licenses/WINE-' + name] = ROOT / 'third_party/wine' / name
    return merged, payloads


# Wine 10.0's own conformance units of the lane's modules (dlls/<m>/tests).
# They need what each test needs (COM registry, DirectSound, windows,
# sockets); tests/host/win32/dx81 runs them on the H1 runtime and records
# each unit's outcome; the guest run is the gate.
CONFORMANCE = {
    'dpnet': ('address', 'client', 'server', 'thread'),
    'dpvoice': ('voice',),
    'dmusic': ('dmusic',), 'dmime': ('dmime',), 'dmloader': ('loader',), 'dmstyle': ('dmstyle',),
    'dmsynth': ('dmsynth',), 'dmband': ('dmband',), 'dmcompos': ('dmcompos',), 'dswave': ('dswave',),
    'dmscript': ('dmscript',), 'dsdmo': ('dsdmo',), 'd3dxof': ('d3dxof',), 'd3drm': ('d3drm', 'vector'),
    'ddrawex': ('ddrawex', 'surface'), 'dxdiagn': ('container', 'provider')}


def conformance_build(output=OUTPUT):
    """The upstream test programs of CONFORMANCE, built from the lane's
    patched source exactly as wine_upper.conformance_build builds the upper
    ones (test-runtime imports the providers lack become recorded stubs).
    Needs the build's source and the audit's providers."""
    output = candidate_output(output)
    verify_candidates(output)
    saved = wu.CONFORMANCE
    wu.CONFORMANCE = CONFORMANCE
    try:
        return wu.conformance_build(output)
    finally:
        wu.CONFORMANCE = saved


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=('build', 'audit', 'registration', 'record', 'cached-build',
                                            'conformance-build'))
    parser.add_argument('--output', type=Path, default=OUTPUT)
    parser.add_argument('--archive', type=Path, default=wu.ARCHIVE)
    parser.add_argument('--core', type=Path, default=wu.CORE_DIR)
    parser.add_argument('--upper', type=Path, default=wu.CACHE)
    parser.add_argument('--d3d', type=Path, default=None)
    parser.add_argument('--run', type=Path, action='append', default=[],
                        help='record: another build output of the same recipe that must be identical')
    parser.add_argument('--keep', action='store_true', help='cached-build: keep source/objects')
    args = parser.parse_args()
    if args.command == 'build':
        build(args.output, args.archive)
    elif args.command == 'registration':
        print(registration(args.output), end='')
    elif args.command == 'record':
        print(json.dumps(record(args.output, args.run), indent=2, sort_keys=True))
    elif args.command == 'conformance-build':
        print(json.dumps(conformance_build(args.output), indent=2, sort_keys=True))
    elif args.command == 'cached-build':
        for action in cached_build(args.output, args.archive, args.keep):
            print('[dx81] ' + action)
    else:
        result = audit(args.output, args.core, args.upper, args.d3d)
        missing = {name: {i['dll']: i['missing'] for i in row['imports'] if i['missing']}
                   for name, row in result['images'].items()}
        print(json.dumps({'binding_passed': result['binding_passed'], 'qualified': False,
                          'missing': {n: m for n, m in missing.items() if m},
                          'unresolved_forwarders': {name: [f for f in row['forwarders'] if f['error']]
                                                    for name, row in result['images'].items()
                                                    if any(f['error'] for f in row['forwarders'])},
                          'w21_bound': result['w21_bound']}, indent=2, sort_keys=True))
        return 0 if result['binding_passed'] else 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
