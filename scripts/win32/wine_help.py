#!/usr/bin/env python3
"""Build the complete pinned Wine help viewers and audit their PE imports.

Production staging retains static and runtime evidence separately.
No source units are selected out of the upstream module build rules.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import argparse
import json
import shutil
import struct
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import census, upper_dlls, wine_upper as wu
from scripts.win32 import registry_names

MODULES = ('propsys', 'urlmon', 'wininet', 'itss', 'hhctrl.ocx')
PROGRAMS = {'winhlp32': '/WINDOWS/WINHLP32.EXE', 'hh': '/WINDOWS/HH.EXE'}
PATCHES = (*wu.PATCHES, '0026-help-msvcrt.patch', '0027-help-commands.patch',
           '0028-help-urlmon-msvcrt.patch', '0029-help-html-commands.patch',
           '0030-help-binary-index.patch', '0031-help-netsurf-view.patch',
           '0032-help-command-safety.patch', '0033-help-partial-topic.patch',
           '0034-help-control-popups.patch', '0035-help-propsys-msvcrt.patch',
           '0036-help-storage-factory.patch', '0037-help-topic-sync.patch',
           '0038-help-wininet-thread-name.patch',
           # fx-redswin32: WINHLP32's keyword index copies are freed with the help file.
           '0048-help-keyword-buffers.patch',
           # fx-triwin32: the Search edit's saved procedure goes through CallWindowProcW.
           '0058-help-edit-subclass.patch',
           # fx-triwin32: an open help window that is shown again keeps its tabs' identifiers.
           '0059-help-reused-window-tabs.patch')
OVERLAYS = {'programs/winhlp32/' + name: ROOT / 'sdk/win32/help' / name
            for name in ('winhelp_remote.c', 'winhelp_wire.h')}
OVERLAYS.update({'dlls/hhctrl.ocx/' + name: ROOT / 'sdk/win32/help' / name
                 for name in ('hhpopup.c', 'hhbinary.c', 'chm_binary.c', 'chm_binary.h', 'winhelp_wire.h',
                              'help_browser.c', 'help_bridge.h')})
OVERLAYS['dlls/hhctrl.ocx/hhprotocol.c'] = ROOT / 'apps/desktop/protocol.c'
OVERLAYS.update({'dlls/hhctrl.ocx/' + name: ROOT / 'apps/desktop' / name for name in
                 ('protocol.h', 'settings_catalog.h', 'sounds.h', 'high_contrast.h', 'appearance.h', 'classic_schemes_data.h',
                  # fx-xprocwin round 5: protocol.c parses DESK_APPEARANCE_SPI with appearance_spi.h.
                  'appearance_spi.h')})
OVERLAYS.update({'include/ciuki/' + name: ROOT / 'src/kernel/include/ciuki' / name
                 for name in ('abi.h', 'input_abi.h')})
OVERLAYS['include/ciuki/present.h'] = ROOT / 'sdk/sysroot-overlay/include/ciuki/present.h'
OUTPUT = ROOT / 'build/win32/help'
# Private candidate interval only, not a new production reservation.
BASE = 0x75800000
LIMIT = wu.UPPER_LIMIT
REGISTRATION = ROOT / 'apps/w32srv/help_defaults.inc'


def candidate_output(output):
    absolute = Path(output).absolute()
    resolved = absolute.resolve()
    for configured in (wu.CACHE, wu.CORE_DIR, ROOT / 'build/external/wine-10.0'):
        # A cache may be a symlink to another worktree. Its configured
        # ancestors still contain that cache and must not be deleted either.
        for candidate, protected in ((absolute, configured.absolute()), (resolved, configured.resolve())):
            if candidate == protected or candidate in protected.parents or protected in candidate.parents:
                raise ValueError('help candidates must be separate from the core, upper cache and staged sources')
    return resolved


def build(output=OUTPUT, archive=wu.ARCHIVE):
    output = candidate_output(output)
    prior = output / 'build.json'
    if prior.is_file():
        old = json.loads(prior.read_text())
        expected = {wu.module_filename(n) for n in MODULES} | {n + '.exe' for n in PROGRAMS}
        for name, row in {**old.get('dlls', {}), **old.get('programs', {})}.items():
            if name in expected:
                continue
            path = output / 'pe' / name
            if Path(name).name != name or (path.exists() and wu.sha(path) != row['sha256']):
                raise ValueError('refusing to remove changed retired Help output: ' + name)
            path.unlink(missing_ok=True)
    upper = json.loads(wu.RECORD.read_text())
    for name, row in upper['dlls'].items():
        if row['base'] < LIMIT and row['base'] + row['size_of_image'] > BASE:
            raise ValueError('help candidate region overlaps ' + name)
    record = wu.build(output, archive, modules=MODULES, patches=PATCHES,
                      base=BASE, limit=LIMIT, programs=PROGRAMS, overlays=OVERLAYS)
    from scripts.win32 import help_fixture
    help_fixture.build(output)
    return record


def verify_candidates(output):
    """Never audit a core forwarder in place of a missing Wine control."""
    output = Path(output)
    record = json.loads((output / 'build.json').read_text())
    pin = json.loads((ROOT / 'config/wine-pin.json').read_text())
    if (record['wine_commit'], record['archive_sha256']) != (pin['commit'], pin['archive_sha256']):
        raise ValueError('help candidate source pin differs')
    patches = {name: wu.sha(ROOT / 'third_party/wine/patches' / name) for name in PATCHES}
    if record['patches'] != patches:
        raise ValueError('help candidate patch set differs; rebuild required')
    if record.get('overlays') != {name: wu.sha(path) for name, path in OVERLAYS.items()}:
        raise ValueError('help candidate glue differs; rebuild required')
    expected_dlls = {wu.module_filename(name) for name in MODULES}
    if set(record['dlls']) != expected_dlls or set(record['programs']) != {name + '.exe' for name in PROGRAMS}:
        raise ValueError('help candidate module set differs')
    actual = {p.name for p in (output / 'pe').iterdir() if p.suffix.lower() in ('.dll', '.drv', '.acm', '.ocx', '.exe')}
    if actual - (set(record['dlls']) | set(record['programs'])):
        raise ValueError('unlisted Help output; rebuild in a clean candidate directory')
    for name, row in {**record['dlls'], **record['programs']}.items():
        path = output / 'pe' / name
        if not path.is_file() or wu.sha(path) != row['sha256']:
            raise ValueError('missing or changed help candidate: ' + name)
        pe = census.PE(path.read_bytes())
        if (pe.base, pe.size) != (row['base'], row['size_of_image']):
            raise ValueError('help candidate layout differs: ' + name)
    return record


def audit(output=OUTPUT, core=wu.CORE_DIR, upper=wu.CACHE):
    """Resolve DLL and EXE imports against the supplied real PE providers.

    OCX files must be included: the existing native HHCTRL forwarder would
    otherwise hide missing imports of the Wine candidate. The universe is
    private; no production manifest or qualification record is modified.
    """
    output = candidate_output(output)
    verify_candidates(output)
    folders = (Path(core).resolve(), (Path(upper) / 'pe').resolve(), output / 'pe')
    for folder in folders:
        if not folder.is_dir():
            raise ValueError('missing provider directory: ' + str(folder))
    directory = output / 'providers'
    directory.mkdir(exist_ok=True)
    for path in directory.iterdir():
        if not path.is_symlink():
            raise ValueError('unexpected non-symlink in help provider directory: ' + str(path))
        path.unlink()
    for folder in folders:
        for path in sorted(folder.iterdir()):
            if path.suffix.lower() not in ('.dll', '.drv', '.acm', '.ocx') or not path.is_file():
                continue
            if folder == folders[1] and path.name.lower() in wu.NOT_REUSED:
                continue
            target = directory / path.name.lower()
            target.unlink(missing_ok=True)
            target.symlink_to(path.resolve())
    images = upper_dlls.read_images(directory)
    index = {name: upper_dlls.export_index(metadata) for name, (_, metadata) in images.items()}
    rows = upper_dlls.audit_images(directory, [wu.module_filename(name) for name in MODULES])
    for name in PROGRAMS:
        path = output / 'pe' / (name + '.exe')
        if not path.is_file():
            rows[path.name] = {'error': 'not-built', 'imports': [], 'forwarders': []}
            continue
        pe = census.PE(path.read_bytes())
        imports = []
        for delayed in (False, True):
            for entry in pe.imports(delayed):
                required = sorted(set(entry['symbols']))
                resolutions = {s: upper_dlls.resolve(index, entry['dll'], s) for s in required}
                imports.append({'dll': entry['dll'], 'delayed': delayed, 'required': required,
                                'present': [s for s in required if not resolutions[s]['error']],
                                'missing': [s for s in required if resolutions[s]['error']],
                                'resolutions': resolutions})
        rows[path.name] = {'error': None, 'imports': imports, 'forwarders': [],
                           'sha256': wu.sha(path), 'file_bytes': path.stat().st_size,
                           'size_of_image': pe.size}
    result = {'qualified': False, 'binding_passed': upper_dlls.audit_passed(rows), 'images': rows,
              'providers': {name: wu.sha(directory / name) for name in images},
              'w21_bound': wu.w21_bound(rows, wu.core_stub_status(core)),
              'status': 'Static import evidence only; W21 stub bodies and COM activation are not runtime support'}
    wu.dump(output / 'import-audit.json', result)
    return result


def registration(output=OUTPUT):
    """Original ITSS/HHCTRL COM registration plus Windows Help file verbs."""
    from scripts.win32 import wsh_registration as reg
    rows = reg.merged(Path(output) / 'pe', ('itss.dll', 'hhctrl.ocx'))
    for key, value in (
        ('.hlp', 'hlpfile'), ('hlpfile', 'Windows Help file'),
        ('hlpfile\\shell\\open\\command', '"C:\\WINDOWS\\WINHLP32.EXE" "%1"'),
        ('.chm', 'chm.file'), ('chm.file', 'Compiled HTML Help file'),
        ('chm.file\\shell\\open\\command', '"C:\\WINDOWS\\HH.EXE" "%1"')):
        rows[(registry_names.name_key(key), '')] = (key, '', value)   # fx-regcase: the registry's rule
    lines = ['/* Generated from Wine 10.0 ITSS/HHCTRL registration and Help file verbs.',
             ' * LGPL-2.1-or-later; scripts.win32.wine_help.registration reproduces it. */',
             'static const struct { const char *key, *name, *value; } help_defaults[] = {']
    for row in sorted(rows.values(), key=lambda r: (r[0].casefold(), r[1].casefold())):
        lines.append('    {' + ', '.join('NULL' if v is None else json.dumps(v) for v in row) + '},')
    return '\n'.join([*lines, '};', ''])


def cached_build(output=OUTPUT, archive=wu.ARCHIVE, core=wu.CORE_DIR, upper=wu.CACHE):
    """Offline build once per complete recipe; re-audit actual providers."""
    output = candidate_output(output)
    key = {'recipe': wu.sha(Path(__file__)), 'upper_recipe': wu.sha(Path(wu.__file__)),
           'archive': wu.sha(archive), 'cflags': wu.CFLAGS, 'ldflags': wu.LDFLAGS}
    try:
        verify_candidates(output)
        if json.loads((output / 'cache.json').read_text()) != key:
            raise ValueError('help recipe changed')
    except (OSError, ValueError, KeyError):
        build(output, archive)
    result = audit(output, core, upper)
    if not result['binding_passed'] or any(r['kind'] != 'delay-import' for r in result['w21_bound']):
        raise ValueError('help build requires complete import closure without eager W21 bindings')
    if registration(output) != REGISTRATION.read_text():
        raise ValueError('Help registry defaults differ from the built resources')
    from scripts.win32 import help_fixture
    help_fixture.build(output)
    wu.dump(output / 'cache.json', key)
    return result


def stage(folder, store, core=wu.CORE_DIR, candidate=OUTPUT):
    """Stage complete viewers into the image's existing builtin pipeline.

    Static deployment is authorized by fx-winhelp round 3; it does not mark
    the viewer runtime qualified. Validate everything before writing files.
    """
    folder, core, candidate = Path(folder), Path(core), candidate_output(candidate)
    record = verify_candidates(candidate)
    from scripts.win32 import help_fixture
    fixture = help_fixture.verify(candidate)
    if registration(candidate) != REGISTRATION.read_text():
        raise ValueError('Help deployment registry differs from the candidate resources')
    names = set(record['dlls'])
    dlls, replaced, providers = [], {}, {}
    for entry in store['dlls']:
        name = entry['name'].lower()
        path = folder / entry['path']
        if not path.is_file():
            path = core / entry['path']
        if not path.is_file() or wu.sha(path) != entry['sha256']:
            raise ValueError('missing or changed deployment provider: ' + name)
        pe = census.PE(path.read_bytes())
        if (pe.base, pe.size) != (entry['base'], entry['size']):
            raise ValueError('Help deployment provider layout differs: ' + name)
        if name in providers or name in replaced:
            raise ValueError('duplicate deployment provider: ' + name)
        if name in names:
            if name == 'hhctrl.ocx':
                pe = census.PE(path.read_bytes())
                forwards = {n: e['forwarder'] for e in pe.exports() for n in e['names']}
                allowed = forwards == {'HtmlHelpA': 'user32.CiukiHtmlHelpA', 'HtmlHelpW': 'user32.CiukiHtmlHelpW'}
            elif name == 'urlmon.dll':
                allowed = entry.get('origin') == upper_dlls.STUB_ORIGIN
            else:
                allowed = name == 'wininet.dll' and upper_dlls.census_placeholder(core, entry)
            if not allowed:
                raise ValueError('Help provider shadows a builtin: ' + name)
            replaced[name] = entry['sha256']
        else:
            dlls.append(entry)
            providers[name] = path
    for name, entry in record['dlls'].items():
        path = candidate / 'pe' / name
        pe = census.PE(path.read_bytes())
        if not BASE <= pe.base < pe.base + pe.size <= LIMIT:
            raise ValueError('Help builtin outside reserved region: ' + name)
        dlls.append({'name': name, 'path': name, 'base': pe.base, 'size': pe.size,
                     'sha256': entry['sha256'], 'version': upper_dlls.pe_version(pe.data),
                     'license': 'LGPL-2.1-or-later', 'wine_help': True,
                     'replaces_sha256': replaced.get(name)})
        providers[name] = path
    spans = sorted((d['base'], d['base'] + d['size'], d['name']) for d in dlls)
    for a, b in zip(spans, spans[1:]):
        if a[1] > b[0]:
            raise ValueError('Help builtin address overlap: ' + a[2] + ' / ' + b[2])
    images = {name: census.PE(path.read_bytes()) for name, path in providers.items()}
    index = {name: upper_dlls.export_index({'exports': pe.exports()}) for name, pe in images.items()}
    # Check every provider's eager/delayed imports, plus new/affected export
    # forwarders. Unrelated optional exports retain their existing qualification.
    for name, pe in {**images, **{n: census.PE((candidate / 'pe' / n).read_bytes())
                               for n in record['programs']}}.items():
        for item in pe.imports() + pe.imports(True):
            for symbol in item['symbols']:
                resolution = upper_dlls.resolve(index, item['dll'], symbol)
                if resolution['error']:
                    raise ValueError('Help deployment unresolved import: ' + name + ' -> ' +
                                     item['dll'] + '!' + symbol)
        if name in images:
            for export in pe.exports():
                if export['forwarder']:
                    result = upper_dlls.resolve(index, name, '#' + str(export['ordinal']))
                    affected = name in names or any(link.split('!', 1)[0] in names for link in result['chain'])
                    if affected and result['error']:
                        raise ValueError('Help deployment unresolved forwarder: ' + name + ' -> ' + export['forwarder'])
    inventory_path = core / upper_dlls.STUB_INVENTORY
    inventory = json.loads(inventory_path.read_text())
    inventory['dlls'] = [d for d in inventory['dlls'] if d['name'] not in names]
    inventory['exports'] = {n: e for n, e in inventory['exports'].items() if n not in names}
    for name in {**record['dlls'], **record['programs']}:
        shutil.copyfile(candidate / 'pe' / name, folder / name)
    wu.dump(folder / upper_dlls.STUB_INVENTORY, inventory)
    evidence = {'build_sha256': wu.sha(candidate / 'build.json'), 'import_gate': True,
                'runtime_qualified': False, 'replaced': replaced,
                'providers': {n: wu.sha(p) for n, p in sorted(providers.items())},
                'programs': record['programs']}
    wu.dump(folder / 'help-deployment.json', evidence)
    merged = dict(store, dlls=dlls, help=evidence)
    wu.dump(folder / 'builtin-store.json', merged)
    binary = struct.pack('<II', 1, len(dlls))
    for d in dlls:
        binary += struct.pack('<64s65s3xII4H', d['name'].encode(), d['sha256'].encode(),
                              d['base'], d['size'], *d['version'])
    (folder / 'BUILTIN.BIN').write_bytes(binary)
    payloads = {entry['install']: folder / name for name, entry in record['programs'].items()}
    payloads['/System/Win32/help-deployment.json'] = folder / 'help-deployment.json'
    payloads['/System/Win32/' + upper_dlls.STUB_INVENTORY] = folder / upper_dlls.STUB_INVENTORY
    for name in record['dlls']:
        payloads['/System/Win32/' + name] = folder / name
        payloads['/WINDOWS/SYSTEM/' + name] = folder / name
    payloads['/system/licenses/WINE-HELP-build.json'] = candidate / 'build.json'
    for name in (*fixture['files'], 'manifest.json'):
        payloads[help_fixture.INSTALL + '/' + name] = candidate / 'fixtures' / name
    return merged, payloads


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=('build', 'audit', 'cached-build', 'registration'))
    parser.add_argument('--output', type=Path, default=OUTPUT)
    parser.add_argument('--archive', type=Path, default=wu.ARCHIVE)
    parser.add_argument('--core', type=Path, default=wu.CORE_DIR)
    parser.add_argument('--upper', type=Path, default=wu.CACHE)
    args = parser.parse_args()
    if args.command == 'build':
        build(args.output, args.archive)
    elif args.command == 'registration':
        print(registration(args.output), end='')
    elif args.command == 'cached-build':
        cached_build(args.output, args.archive, args.core, args.upper)
    else:
        result = audit(args.output, args.core, args.upper)
        missing = {name: {i['dll']: i['missing'] for i in row['imports'] if i['missing']}
                   for name, row in result['images'].items()}
        print(json.dumps({'binding_passed': result['binding_passed'], 'qualified': False,
                          'missing': missing,
                          'unresolved_forwarders': {name:[f for f in row['forwarders'] if f['error']]
                                                    for name,row in result['images'].items()}}, indent=2, sort_keys=True))
        return 0 if result['binding_passed'] else 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
