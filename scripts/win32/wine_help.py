#!/usr/bin/env python3
"""Build the complete pinned Wine help viewers and audit their PE imports.

This is an isolated candidate recipe, not builtin-store qualification.
No source units are selected out of the upstream module build rules.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import argparse
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import census, upper_dlls, wine_upper as wu

MODULES = ('propsys', 'urlmon', 'itss', 'hhctrl.ocx')
PROGRAMS = {'winhlp32': '/WINDOWS/WINHLP32.EXE', 'hh': '/WINDOWS/HH.EXE'}
PATCHES = (*wu.PATCHES, '0026-help-msvcrt.patch', '0027-help-commands.patch',
           '0028-help-urlmon-msvcrt.patch', '0029-help-html-commands.patch',
           '0030-help-binary-index.patch', '0031-help-netsurf-view.patch',
           '0032-help-command-safety.patch', '0033-help-partial-topic.patch',
           '0034-help-control-popups.patch', '0035-help-propsys-msvcrt.patch',
           '0036-help-storage-factory.patch', '0037-help-topic-sync.patch')
OVERLAYS = {'programs/winhlp32/' + name: ROOT / 'sdk/win32/help' / name
            for name in ('winhelp_remote.c', 'winhelp_wire.h')}
OVERLAYS.update({'dlls/hhctrl.ocx/' + name: ROOT / 'sdk/win32/help' / name
                 for name in ('hhpopup.c', 'hhbinary.c', 'chm_binary.c', 'chm_binary.h', 'winhelp_wire.h',
                              'help_browser.c', 'help_bridge.h')})
OVERLAYS['dlls/hhctrl.ocx/hhprotocol.c'] = ROOT / 'apps/desktop/protocol.c'
OVERLAYS.update({'dlls/hhctrl.ocx/' + name: ROOT / 'apps/desktop' / name for name in
                 ('protocol.h', 'settings_catalog.h', 'sounds.h', 'high_contrast.h', 'appearance.h', 'classic_schemes_data.h')})
OVERLAYS.update({'include/ciuki/' + name: ROOT / 'src/kernel/include/ciuki' / name
                 for name in ('abi.h', 'input_abi.h')})
OVERLAYS['include/ciuki/present.h'] = ROOT / 'sdk/sysroot-overlay/include/ciuki/present.h'
OUTPUT = ROOT / 'build/win32/help'
# Private candidate interval only, not a new production reservation.
BASE = 0x75800000
LIMIT = wu.UPPER_LIMIT


def candidate_output(output):
    output = Path(output).resolve()
    for protected in (wu.CACHE.resolve(), wu.CORE_DIR.resolve(),
                      (ROOT / 'build/external/wine-10.0').resolve()):
        if output == protected or output in protected.parents or protected in output.parents:
            raise ValueError('help candidates must be separate from the core, upper cache and staged sources')
    return output


def build(output=OUTPUT, archive=wu.ARCHIVE):
    output = candidate_output(output)
    upper = json.loads(wu.RECORD.read_text())
    for name, row in upper['dlls'].items():
        if row['base'] < LIMIT and row['base'] + row['size_of_image'] > BASE:
            raise ValueError('help candidate region overlaps ' + name)
    return wu.build(output, archive, modules=MODULES, patches=PATCHES,
                    base=BASE, limit=LIMIT, programs=PROGRAMS, overlays=OVERLAYS)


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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=('build', 'audit'))
    parser.add_argument('--output', type=Path, default=OUTPUT)
    parser.add_argument('--archive', type=Path, default=wu.ARCHIVE)
    parser.add_argument('--core', type=Path, default=wu.CORE_DIR)
    parser.add_argument('--upper', type=Path, default=wu.CACHE)
    args = parser.parse_args()
    if args.command == 'build':
        build(args.output, args.archive)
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
