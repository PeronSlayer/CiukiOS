#!/usr/bin/env python3
"""Static import closure of every PE against the system DLLs that bind it.

fx-w32exports: the Win32 loader (sdk/win32/ldr/loader.c) refuses a program
with `missing-export` (ERROR_PROC_NOT_FOUND, 127) when one of its static
imports names a function, or an ordinal, that the providing DLL does not
export. This tool repeats that binding offline, for every PE of a canonical
image and for any extracted media tree, without executing anything:

* system DLLs are the PE files of the image's system directories
  (C:\\System\\Win32 and its layout-1 backing C:\\CiukiOS\\System\\Win32, the
  builtin subdirectory and the compatibility C:\\WINDOWS\\SYSTEM), or the
  directories given with --system;
* a DLL named in the builtin store (BUILTIN.BIN / builtin-store.json) always
  binds to the system copy, as the loader's locate() does; any other DLL
  binds to a copy next to the importer first (application-local), then to
  the system directory, like the Windows search order;
* a named import resolves when the bound DLL exports the name, an ordinal
  import when the DLL exports that ordinal; forwarders (`dll.name`,
  `dll.#ordinal`) are followed to their final export;
* delay-load imports are reported with the same rule (the delay helper binds
  them through GetProcAddress at first call).

An import of a DLL that is neither shipped by CiukiOS nor by the program is a
`missing-dll` row: it is reported, but it is not an export defect of a
supported DLL. Exit status 1 means at least one unresolved import of a
supported DLL (or of a forwarder target).

FAT reading reuses scripts/test/win32_inventory.FatVolume (Microsoft FAT
specification). Media is read in place and never copied; output carries only
DLL and symbol names, never file bytes.

    nice -n 19 python3 scripts/win32/import_closure.py --image build/f0/ciukios.img
    nice -n 19 python3 scripts/win32/import_closure.py --image build/f0/ciukios.img \
        --media build/downloads/win32 --media legacy/local --json out.json
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import argparse
from collections import defaultdict
import json
import os
from pathlib import Path, PureWindowsPath
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
for entry in (str(ROOT), str(ROOT / 'scripts/test')):
    if entry not in sys.path:
        sys.path.insert(0, entry)
from scripts.win32 import census  # noqa: E402

PE_SUFFIXES = ('.exe', '.dll', '.ocx', '.acm', '.drv', '.cpl', '.scr', '.ax', '.ime', '.tsp')
# Upper-case logical directories whose DLLs CiukiOS ships, in binding order.
SYSTEM_DIRS = ('C:\\SYSTEM\\WIN32', 'C:\\CIUKIOS\\SYSTEM\\WIN32',
               'C:\\SYSTEM\\WIN32\\BUILTIN', 'C:\\CIUKIOS\\SYSTEM\\WIN32\\BUILTIN',
               'C:\\WINDOWS\\SYSTEM', 'C:\\CIUKIOS\\SYSTEM\\COMPAT\\WINDOWS\\SYSTEM',
               'C:\\WINDOWS\\SYSTEM32', 'C:\\WINDOWS', 'C:\\CIUKIOS\\SYSTEM\\COMPAT\\WINDOWS')
MAX_PE = 64 * 1024 * 1024


def is_pe(data):
    if len(data) < 64 or data[:2] != b'MZ':
        return False
    pe = struct.unpack_from('<I', data, 60)[0]
    return pe + 24 <= len(data) and data[pe:pe + 4] == b'PE\0\0' and \
        struct.unpack_from('<H', data, pe + 4)[0] == 0x14c


class Exports:
    """Named and ordinal export table of one provider DLL."""

    def __init__(self, name, path, info):
        self.name, self.path = name, path
        self.names, self.ordinals = {}, {}
        for row in info['exports']:
            self.ordinals[row['ordinal']] = row
            for n in row['names']:
                self.names[n] = row

    def find(self, symbol):
        if symbol.startswith('#'):
            try:
                return self.ordinals.get(int(symbol[1:]))
            except ValueError:
                return None
        return self.names.get(symbol)


_PINS = {}


def ordinal_pins(dll):
    """Ordinal -> (name, ordinal-only) that Windows fixes for DLL: the explicit
    ordinals of the pinned Wine 10.0 spec plus scripts/win32/win98_exports."""
    if dll not in _PINS:
        from scripts.win32 import wine_audit, win98_exports
        pins = {}
        stem = dll if dll.endswith('.drv') else dll.rsplit('.', 1)[0]
        spec = ROOT / 'tests/host/win32/wine_specs/dlls' / stem / (stem + '.spec')
        if spec.is_file():
            for name, entry in wine_audit.parse_spec(spec.read_text()).items():
                if entry['ordinal'] is not None:
                    pins[entry['ordinal']] = (name, '-noname' in entry['flags'])
        for name, ordinal in win98_exports.ORDINALS.get(dll, {}).items():
            pins[ordinal] = (name, dll == 'kernel32.dll')
        # fx-gap61 g61w32r3: the frozen Windows 98 SE ordinals of USER32/GDI32/WINMM (named exports and
        # ordinal-only slots) override Wine's NT-era numbering of the same DLL.
        for name, ordinal in win98_exports.pins(dll).items():
            pins[ordinal] = (name, False)
        for ordinal in win98_exports.unnamed(dll):
            pins[ordinal] = ('<ordinal-only #%d>' % ordinal, True)
        _PINS[dll] = pins
    return _PINS[dll]


def read_pe(data):
    try:
        return census.inspect(data)
    except (census.PEError, ValueError, struct.error, IndexError):
        return None


class Closure:
    def __init__(self):
        self.providers = {}      # lower-case DLL name -> Exports (system copy)
        self.builtins = set()    # names the loader always binds to the system copy
        self.images = []         # (path, directory key, census info)
        self.local = defaultdict(dict)  # directory key -> lower name -> Exports
        self.system_names = set()

    # -- sources -----------------------------------------------------------
    def add_system(self, name, path, data):
        info = read_pe(data)
        if info is not None and name.lower() not in self.providers:
            self.providers[name.lower()] = Exports(name.lower(), path, info)
        return info

    def add_image(self, path, directory, data):
        info = read_pe(data)
        if info is None:
            return
        self.images.append((path, directory, info))
        name = PureWindowsPath(path).name.lower()
        if info['dll'] or name.endswith(PE_SUFFIXES[1:]):
            self.local[directory][name] = Exports(name, path, info)

    def load_builtin_store(self, text):
        try:
            data = json.loads(text)
        except ValueError:
            return
        for row in data.get('dlls', []) if isinstance(data, dict) else []:
            if isinstance(row, dict) and row.get('name'):
                self.builtins.add(row['name'].lower())

    # -- resolution --------------------------------------------------------
    def bind(self, dll, directory):
        """Provider of DLL for an importer in DIRECTORY, and whether it is ours."""
        name = dll.lower()
        if '.' not in name:
            name += '.dll'
        if name in self.builtins and name in self.providers:
            return self.providers[name], True
        local = self.local.get(directory, {}).get(name)
        if local is not None and directory not in self.system_keys:
            return local, False
        if name in self.providers:
            return self.providers[name], True
        if local is not None:
            return local, False
        return None, False

    def follow(self, provider, symbol, depth=0):
        """None when SYMBOL resolves to a final export, else the first broken link."""
        row = provider.find(symbol)
        if row is None:
            return provider.name + '!' + symbol
        if symbol.startswith('#') and provider.name in self.system_names:
            pinned = ordinal_pins(provider.name).get(int(symbol[1:]))
            if pinned and not (pinned[0] in row['names'] or (pinned[1] and not row['names'])):
                return (f"{provider.name}!{symbol} is {','.join(row['names']) or 'unnamed'}, "
                        f"Windows binds {pinned[0]} there")
        if not row['forwarder'] or depth > 16:
            return None
        target_dll, _, target = row['forwarder'].partition('.')
        target_name = target_dll.lower() + ('' if target_dll.lower().endswith(PE_SUFFIXES) else '.dll')
        nxt = self.providers.get(target_name)
        if nxt is None:
            return f'{provider.name}!{symbol} -> missing forwarder DLL {target_dll}'
        result = self.follow(nxt, target, depth + 1)
        return (f'{provider.name}!{symbol} -> {result}') if result else None

    def run(self):
        self.system_keys = {d for d in self.local if d in SYSTEM_DIRS or d.startswith('SYSTEM:')}
        self.system_names = set(self.providers)
        unresolved, missing_dll, checked = [], defaultdict(set), 0
        for path, directory, info in self.images:
            for imp in info['imports']:
                provider, ours = self.bind(imp['dll'], directory)
                if provider is None:
                    missing_dll[imp['dll'].lower()].add(path)
                    continue
                for symbol in imp['symbols']:
                    if symbol.startswith('<'):
                        continue
                    checked += 1
                    problem = self.follow(provider, symbol)
                    if problem:
                        unresolved.append({'image': path, 'dll': imp['dll'].lower(), 'symbol': symbol,
                                           'kind': imp['kind'], 'supported': ours, 'detail': problem})
        return {'images': len(self.images), 'providers': sorted(self.providers),
                'checked_imports': checked,
                'unresolved': sorted(unresolved, key=lambda r: (r['dll'], r['symbol'], r['image'])),
                'missing_dll': {k: sorted(v) for k, v in sorted(missing_dll.items())}}


# -- loaders ---------------------------------------------------------------------
def from_image(closure, image, media=False):
    import win32_inventory
    offset, _ = win32_inventory.partition(image)
    with open(image, 'rb') as stream:
        volume = win32_inventory.FatVolume(stream, offset)
        files = volume.walk()
        system = []
        for key, record in sorted(files.items()):
            if record['directory']:
                continue
            directory = key.rsplit('\\', 1)[0]
            if key.endswith(('\\BUILTIN-STORE.JSON',)) and directory in SYSTEM_DIRS:
                closure.load_builtin_store(volume.content(record).decode('utf-8', 'replace'))
            if not key.lower().endswith(PE_SUFFIXES) or record['size'] > MAX_PE:
                continue
            data = volume.content(record)
            if not is_pe(data):
                continue
            if directory in SYSTEM_DIRS:
                system.append((SYSTEM_DIRS.index(directory), record['path'], data))
            closure.add_image(record['path'], directory, data)
        for _, path, data in sorted(system, key=lambda r: (r[0], r[1].lower())):
            closure.add_system(PureWindowsPath(path).name, path, data)


def from_directory(closure, root, system=False):
    root = Path(root)
    if not root.is_dir():
        return 0
    count = 0
    for base, dirs, names in os.walk(root):
        dirs.sort()
        for name in sorted(names):
            path = Path(base) / name
            if name.lower() == 'builtin-store.json' and system:
                closure.load_builtin_store(path.read_text(errors='replace'))
            if not name.lower().endswith(PE_SUFFIXES) or path.is_symlink() and not path.exists():
                continue
            try:
                if path.stat().st_size > MAX_PE:
                    continue
                data = path.read_bytes()
            except OSError:
                continue
            if not is_pe(data):
                continue
            key = ('SYSTEM:' if system else '') + str(Path(base).resolve()).upper()
            if system:
                closure.add_system(name, str(path), data)
            closure.add_image(str(path), key, data)
            count += 1
    return count


DEFAULT_MEDIA = ('legacy/local/worms-cd', 'legacy/local/win32-play', 'build/downloads/win32')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split('\n', 1)[0])
    parser.add_argument('--image', help='canonical FAT32 image (first MBR partition)')
    parser.add_argument('--system', action='append', default=[], help='directory of system DLLs (repeatable)')
    parser.add_argument('--media', action='append', default=[], help='extra tree of PEs to check (repeatable)')
    parser.add_argument('--private', action='store_true', help='also scan ' + ', '.join(DEFAULT_MEDIA) + ' when present')
    parser.add_argument('--json', help='write the full result as JSON')
    parser.add_argument('--supported-only', action='store_true', help='print only unresolved supported imports')
    args = parser.parse_args(argv)
    closure = Closure()
    # Explicit system directories (a freshly built store) take precedence
    # over the copies inside an older image.
    for directory in args.system:
        from_directory(closure, directory, system=True)
    if args.image:
        from_image(closure, args.image)
    media = list(args.media) + ([str(ROOT / m) for m in DEFAULT_MEDIA] if args.private else [])
    for directory in media:
        from_directory(closure, directory)
    if not closure.providers:
        parser.error('no system DLLs: give --image or --system')
    result = closure.run()
    bad = [r for r in result['unresolved'] if r['supported']]
    if args.json:
        Path(args.json).write_text(json.dumps(result, indent=1) + '\n')
    print(f"images {result['images']} providers {len(result['providers'])} "
          f"imports {result['checked_imports']} unresolved-supported {len(bad)} "
          f"unresolved-app-local {len(result['unresolved']) - len(bad)} missing-dll {len(result['missing_dll'])}")
    for row in result['unresolved']:
        if row['supported'] or not args.supported_only:
            print(('UNRESOLVED ' if row['supported'] else 'APP-LOCAL ') +
                  f"{row['dll']}!{row['symbol']} ({row['kind']}) {row['image']}" +
                  (f" [{row['detail']}]" if row['detail'] != row['dll'] + '!' + row['symbol'] else ''))
    if not args.supported_only:
        for dll, users in result['missing_dll'].items():
            print(f'MISSING-DLL {dll} ({len(users)}) ' + users[0])
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
