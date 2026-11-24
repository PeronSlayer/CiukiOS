#!/usr/bin/env python3
"""Resolve acceptance PE imports against actual builtin exports and coverage.

Metadata only: never download or execute a title or rebuild providers. Missing
media, dynamic observations and unclassified exports keep the lead gate open.
"""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import census, upper_dlls, workloads

RESOLUTIONS = ('implemented', 'W21 stub', 'W24 refusal', 'unsupported', 'unresolved')
DIRECTIVES = {
    'ntdll': 'f5-03/f5-04/f5-05B', 'kernel32': 'f5-06/f5-20A',
    'advapi32': 'f5-07A/f5-20A', 'version': 'f5-07A/f5-20A', 'lz32': 'f5-07A/f5-20A',
    'user32': 'f5-10/f5-20B', 'gdi32': 'f5-10/f5-20B', 'ddraw': 'f5-11',
    'dsound': 'f5-12', 'winmm': 'f5-12B', 'dinput': 'f5-13', 'dinput8': 'f5-13',
    'wsock32': 'f5-06 (offline)', 'dsetup': 'f5-15A', 'dsetup32': 'f5-15A',
    'mciavi32': 'f5-12B', 'msacm32': 'f5-12B', 'avifil32': 'f5-12B',
    'msvfw32': 'f5-12B',
    'imaadp32': 'f5-12B', 'msadp32': 'f5-12B', 'msrle32': 'f5-12B',
    'msvidc32': 'f5-12B', 'iccvid': 'f5-12B',
}


def sha(path):
    return workloads.hash_file(path)['sha256']


def status(value):
    if value.startswith('unsupported'):
        return 'unsupported'
    if value.startswith('W21') or 'W21 stub' in value:
        return 'W21 stub'
    if value.startswith('W24'):
        return 'W24 refusal'
    if value in ('implemented', 'constant'):
        return 'implemented'
    return 'unresolved'


def coverage_rows(data, dll=None):
    """Normalize the existing builders' coverage and stubs.json formats."""
    if 'dlls' in data:
        for entry in data['dlls']:
            # Codec inventories describe real implementations and clean-error
            # fallbacks. They are not the generated stubs.json export list.
            if 'coverage' in entry:
                for name, value in entry['coverage'].items():
                    yield entry['name'].lower(), name, status(value), entry.get('directive')
            for export in entry.get('exports', []):
                if export.get('implementation'):
                    continue  # actual PE forwarder resolves the target
                for name in (export.get('name'), '#' + str(export['ordinal']) if export.get('ordinal') else None):
                    if name:
                        yield entry['name'].lower(), name, 'W21 stub', 'f5-08'
    elif isinstance(data.get('exports'), list):
        for row in data['exports']:
            yield dll, row['name'], status(row['status']), row.get('directive')
    else:
        for name, value in data.items():
            if isinstance(value, str) and dll:
                yield dll, name, status(value), None
            elif isinstance(value, dict):
                yield from coverage_rows(value, name.lower())
            elif isinstance(value, list):
                for row in value:
                    yield name.lower(), row['name'], status(row.get('status', '')), row.get('directive')


# fx-bc-q3gate: the image publishes the staged store when reused Wine PEs are
# qualified (the image builder's win32_payloads, upper_dlls.stage_reused,
# wsh.stage, wine_help.stage and wine9_d3d.stage): entries flagged with one of
# upper_dlls.STAGED_FLAGS come from FOLDER/staged, every other builtin from
# FOLDER. A census W21 placeholder replaced there is not in the image.
STAGED = 'staged'
CLASSIFICATION = 'tests/win32/export-classification.json'
PROVIDER_KINDS = ('ciukios', 'wine-reused', 'census-placeholder', 'absent-stub', 'unpinned')
ABSENT_STUB_ORIGIN = 'CiukiOS W21 stub for an absent delay-loaded DLL'
CLASSIFICATION_KEYS = {'dll', 'provider', 'resolution', 'directive', 'symbols', 'symbols_from', 'sources',
                       'wine_spec', 'ordinal_spec', 'evidence'}


def relative(path):
    return str(path.relative_to(ROOT)) if path.is_relative_to(ROOT) else path.name


def provider_layout(folder):
    """(manifest, staged directory or None, base folder) of a provider folder.

    A base folder with `staged/builtin-store.json` resolves the staged store,
    as the image builder installs it; the staged folder itself falls back to
    its parent for the builtins that were not staged.
    """
    folder = Path(folder)
    if (folder / STAGED / 'builtin-store.json').is_file() and (folder / 'builtin-store.json').is_file():
        return folder / STAGED / 'builtin-store.json', folder / STAGED, folder
    if folder.name == STAGED and (folder / 'builtin-store.json').is_file() and (folder.parent / 'builtin-store.json').is_file():
        return folder / 'builtin-store.json', folder, folder.parent
    store = folder / 'builtin-store.json'
    return (store if store.is_file() else None), None, folder


def provider_kind(record, base, digest):
    """What a provider PE is: a CiukiOS builtin, a qualified reused Wine PE,
    a generated census placeholder or absent-DLL stub, or an unpinned file."""
    if record is None:
        return 'unpinned'
    if upper_dlls.staged_entry(record):
        return 'wine-reused'
    if record.get('origin') == ABSENT_STUB_ORIGIN:
        return 'absent-stub'
    generated = Path(base) / 'generated' / record['name']
    if generated.is_file() and sha(generated) == digest:
        return 'census-placeholder'
    return 'ciukios'


def defined(text, symbol, assembly=False):
    """A definition of SYMBOL in tracked source text, not a declaration."""
    if assembly:
        macros = re.findall(r'^#define\s+(\w+)\s+_?' + re.escape(symbol) + r'(?:@\d+)?\s*$', text, re.M)
        return any(re.search(r'^' + re.escape(label) + r'(?:@\d+)?:', text, re.M)
                   for label in (symbol, '_' + symbol, *macros))
    pattern = r'\b(?:W32API|WINAPI|API)\s+\**\s*' + re.escape(symbol) + r'\s*\('
    return any(re.search(pattern, line) and not line.rstrip().endswith(';') for line in text.splitlines())


def spec_rows(path):
    """name -> (ordinal or None, forward target or None) of a Wine .spec file;
    `stub` entries are not implementations and are left out."""
    rows = {}
    for line in Path(path).read_text().splitlines():
        match = re.match(r'^\s*(@|\d+)\s+(stdcall|cdecl|thiscall|varargs|extern|stub)\s+(?:-\S+\s+)*'
                         r'([A-Za-z_][A-Za-z0-9_]*)(?:\([^)]*\))?(?:\s+(\S+))?', line)
        if match and match[2] != 'stub':
            rows[match[3]] = (None if match[1] == '@' else int(match[1]), match[4])
    return rows


def load_classification(path, root=ROOT):
    """Reviewed per-export classification. Each entry is verified against the
    tracked source (or the pinned Wine 10.0 spec of a qualified reused PE)
    and later applies only to a provider PE of the same kind."""
    root = Path(root)
    data = json.loads(Path(path).read_text())
    if not isinstance(data, dict) or data.get('schema') != 1 or not isinstance(data.get('entries'), list):
        raise ValueError('export classification schema')
    classified = {}
    for entry in data['entries']:
        if not isinstance(entry, dict) or not set(entry) <= CLASSIFICATION_KEYS:
            raise ValueError('export classification entry fields')
        dll, provider = entry.get('dll'), entry.get('provider')
        if not (isinstance(dll, str) and dll == dll.lower() and dll.endswith(('.dll', '.drv', '.acm', '.ocx'))):
            raise ValueError('export classification DLL name')
        if provider not in ('ciukios', 'wine-reused') or entry.get('resolution') != 'implemented':
            raise ValueError('only implemented CiukiOS or qualified reused-Wine exports are classified: ' + dll)
        if not (isinstance(entry.get('directive'), str) and entry['directive'] and
                isinstance(entry.get('evidence'), str) and entry['evidence'].strip()):
            raise ValueError('export classification needs a directive and evidence: ' + dll)
        listed = list(entry.get('symbols', []))
        symbols = list(listed)
        if 'symbols_from' in entry:
            # Generated GL entry points: every name of the ABI table must be a
            # generated stdcall dispatcher into the engine, not a hand stub.
            source = entry['symbols_from']
            if provider != 'ciukios' or set(source) != {'abi', 'dispatch', 'count'}:
                raise ValueError('generated export source fields: ' + dll)
            abi = json.loads((root / source['abi']).read_text())['functions']
            dispatch = (root / source['dispatch']).read_text()
            if len(abi) < source['count']:
                raise ValueError('ABI table shorter than declared: ' + dll)
            for row in abi[:source['count']]:
                name = row['name']
                line = re.search(r'^.*\bW32API\s+w32_' + re.escape(name) + r'\(.*$', dispatch, re.M)
                if not line or 'w32_gl_dispatch(ID_' + name + ',' not in line[0]:
                    raise ValueError('generated dispatcher absent: ' + dll + '!' + name)
                symbols.append(name)
        if not symbols or len(set(symbols)) != len(symbols):
            raise ValueError('export classification symbols: ' + dll)
        if provider == 'ciukios' and listed:
            texts = [(source, (root / source).read_text()) for source in entry.get('sources', [])]
            for symbol in listed:
                if not any(defined(text, symbol, source.endswith('.S')) for source, text in texts):
                    raise ValueError('classified export has no definition in its sources: ' + dll + '!' + symbol)
        if provider == 'wine-reused':
            upper = json.loads((root / 'config/wine-upper.json').read_text())['dlls']
            if upper.get(dll, {}).get('qualified') is not True:
                raise ValueError('reused Wine DLL is not qualified: ' + dll)
            rows = spec_rows(root / entry['wine_spec'])
            for symbol in symbols:
                if symbol not in rows or rows[symbol][1]:
                    raise ValueError('Wine spec does not implement the export in this DLL: ' + dll + '!' + symbol)
        ordinals = {}
        if 'ordinal_spec' in entry:
            rows = spec_rows(root / entry['ordinal_spec'])
            for symbol in symbols:
                if symbol not in rows or rows[symbol][0] is None:
                    raise ValueError('ordinal specification lacks ' + dll + '!' + symbol)
                ordinals[symbol] = rows[symbol][0]
        for symbol in symbols:
            if (dll, symbol) in classified:
                raise ValueError('duplicate export classification: ' + dll + '!' + symbol)
            classified[dll, symbol] = {'resolution': 'implemented', 'directive': entry['directive'],
                                       'provider': provider, 'ordinal': ordinals.get(symbol)}
    return classified


class Resolver:
    def __init__(self, providers=(), coverage=(), classifications=(), root=ROOT):
        self.exports, self.annotations, self.inputs = {}, {}, []
        self.local_errors = {}
        self.kinds, self.stores, self.classified = {}, [], {}
        for folder in providers:
            folder = Path(folder)
            if not folder.is_dir():
                continue
            store, staged, base = provider_layout(folder)
            declared = json.loads(store.read_text())['dlls'] if store is not None else None
            if store is not None:
                self.stores.append({'path': relative(store), 'sha256': sha(store), 'staged': staged is not None})
            if declared is None:
                entries = [(path, None) for path in sorted(folder.iterdir())]
            else:
                entries = []
                for record in declared:
                    from_staged = staged is not None and upper_dlls.staged_entry(record)
                    entries.append(((staged if from_staged else base) / record['path'], record))
            for path, record in entries:
                if path.suffix.lower() not in ('.dll', '.drv', '.acm', '.ocx') or not path.is_file():
                    if record is not None and staged is not None:
                        raise ValueError('staged builtin missing: ' + record['path'])
                    continue
                digest = sha(path)
                if record is not None and record['sha256'] != digest:
                    raise ValueError('builtin hash mismatch: ' + path.name)
                name = path.name.lower()
                if name in self.exports:
                    raise ValueError('duplicate provider: ' + name)
                pe = census.PE(path.read_bytes())
                if not pe.flags & 0x2000:
                    raise ValueError('provider is not a DLL: ' + path.name)
                symbols = {}
                for entry in pe.exports():
                    for symbol in ['#' + str(entry['ordinal']), *entry['names']]:
                        symbols[symbol] = entry
                self.exports[name] = symbols
                self.kinds[name] = provider_kind(record, base, digest)
                self.inputs.append({'path': relative(path), 'sha256': digest})
        # Explicit coverage order permits replacement facades to supersede the
        # old generated placeholder table. Still require a real matching export.
        for path in coverage:
            path = Path(path)
            if not path.is_file():
                continue
            stem = path.name.removesuffix('-coverage.json')
            dll = stem if stem.endswith(('.dll', '.drv', '.acm')) else stem + '.dll'
            for library, name, resolution, directive in coverage_rows(json.loads(path.read_text()), dll):
                if library:
                    self.annotations[library.lower(), name] = (resolution, directive)
            self.inputs.append({'path': relative(path), 'sha256': sha(path)})
        for path in classifications:
            path = Path(path)
            for key, value in load_classification(path, root).items():
                if key in self.classified:
                    raise ValueError('duplicate export classification: ' + '!'.join(key))
                self.classified[key] = value
            self.inputs.append({'path': relative(path), 'sha256': sha(path)})

    def application_local(self, path, expected, relative):
        """A private application binary, identified by bytes rather than name.

        The play plan owns directory/fixture checks. Unknown/changed local
        providers shadow no trusted classification and remain explicit holes.
        """
        name = path.name.lower()
        if name in self.exports or name in self.local_errors:
            raise ValueError('application-local provider collision: ' + name)
        if expected is None:
            self.local_errors[name] = 'application-local-hash-unrecorded'
            return
        if not path.is_file():
            self.local_errors[name] = 'application-local-file-absent'
            return
        digest = sha(path)
        self.inputs.append({'path': relative, 'sha256': digest, 'expected_sha256': expected,
                            'provider': 'application-local'})
        if digest != expected:
            self.local_errors[name] = 'application-local-hash-mismatch'
            return
        try:
            pe = census.PE(path.read_bytes())
        except census.PEError:
            self.local_errors[name] = 'application-local-invalid-PE'
            return
        if not pe.flags & 0x2000:
            self.local_errors[name] = 'application-local-not-a-DLL'
            return
        symbols = {}
        for entry in pe.exports():
            for symbol in ['#' + str(entry['ordinal']), *entry['names']]:
                symbols[symbol] = entry
        self.exports[name] = symbols
        self.kinds[name] = 'application-local'

    def resolve(self, dll, symbol, chain=()):
        dll = dll.lower()
        key = dll + '!' + symbol
        if key in chain or len(chain) >= 16:
            return {'resolution': 'unresolved', 'directive': None, 'reason': 'forwarder-cycle-or-depth', 'chain': [*chain, key]}
        chain = (*chain, key)
        if dll in self.local_errors:
            return {'resolution': 'unresolved', 'directive': 'fx-cxplayproof',
                    'reason': self.local_errors[dll], 'chain': list(chain)}
        entry = self.exports.get(dll, {}).get(symbol)
        annotation = self.annotations.get((dll, symbol))
        if entry is None:
            # W24 is an explicit policy refusal, never guessed from an absent
            # DLL or from a filename/NE header. A decision needs its directive.
            if annotation and annotation[0] == 'W24 refusal' and annotation[1]:
                return {'resolution': annotation[0], 'directive': annotation[1], 'chain': list(chain)}
            return {'resolution': 'unresolved', 'directive': None, 'reason': 'provider-or-export-absent', 'chain': list(chain)}
        if entry.get('forwarder'):
            target, _, name = entry['forwarder'].partition('.')
            if not target or not name:
                return {'resolution': 'unresolved', 'directive': None, 'reason': 'invalid-forwarder', 'chain': list(chain)}
            return self.resolve(target + '.dll', name, chain)
        if self.kinds.get(dll) == 'application-local':
            return {'resolution': 'implemented', 'directive': 'fx-cxplayproof',
                    'provider': 'application-local', 'chain': list(chain)}
        # The ordinal and named import must receive the same classification.
        aliases = [symbol, *entry['names'], '#' + str(entry['ordinal'])]
        values = [self.annotations[dll, n] for n in aliases if (dll, n) in self.annotations]
        resolution, directive = values[0] if values else ('unresolved', None)
        if any(v[0] != resolution for v in values):
            resolution, directive = 'unresolved', None
        classes = [self.classified[dll, n] for n in aliases if (dll, n) in self.classified]
        if classes:
            # A reviewed classification applies only to the provider kind it
            # was verified for (never to a census placeholder of that name),
            # at the ordinal of its specification, and never overrides a
            # different generated classification of the same export.
            c, reason = classes[0], None
            if self.kinds.get(dll) != c['provider']:
                reason = 'classification-provider-mismatch'
            elif c['ordinal'] is not None and entry['ordinal'] != c['ordinal']:
                reason = 'classification-ordinal-mismatch'
            elif any(v[0] != c['resolution'] for v in values) or any(o != c for o in classes):
                reason = 'classification-conflict'
            if reason:
                return {'resolution': 'unresolved', 'directive': None, 'reason': reason, 'chain': list(chain)}
            resolution, directive = c['resolution'], c['directive']
        directive = directive or (DIRECTIVES.get(dll.rsplit('.', 1)[0]) if resolution != 'unresolved' else None)
        if not directive:
            resolution = 'unresolved'
        return {'resolution': resolution, 'directive': directive, 'chain': list(chain),
                **({'reason': 'export-classification-pending'} if resolution == 'unresolved' else {})}


def generate(root=ROOT, resolver=None):
    root = Path(root)
    resolver = resolver or Resolver()
    for folder in (ROOT / 'scripts/test', root / 'scripts/test'):  # this checkout's helpers, then the target's
        if str(folder) not in sys.path:
            sys.path.insert(0, str(folder))
    from win32_fixtures import source_directory
    result = {'schema_version': 1, 'scope': 'acceptance-set', 'runtime_evidence': 'pending by the lead',
              'providers': resolver.inputs, 'workloads': [], 'imports': []}
    for row in workloads.load(root / 'tests/win32/workloads.json')['workloads']:
        if row['gate'] != 'F5':
            continue
        item = {'id': row['id'], 'title': row['title'], 'executables': [], 'missing': [], 'dynamic_census': 'pending'}
        for source in ('extracted', 'installed'):
            directory = source_directory(row, {'source': source}, root)
            if not directory.is_dir():
                item['missing'].append(source + '_tree_absent')
                continue
            if directory.is_symlink() or not directory.resolve().is_relative_to(root.resolve()):
                raise ValueError('acceptance tree escapes the worktree')
            for path in sorted(directory.rglob('*')):
                if path.is_symlink():
                    raise ValueError('symlink in acceptance census: ' + path.name)
                if not path.is_file() or path.suffix.lower() not in ('.exe', '.dll', '.drv', '.acm'):
                    continue
                binary = {'source': source, 'path': path.relative_to(directory).as_posix(), 'sha256': sha(path)}
                try:
                    metadata = census.inspect(path.read_bytes())
                except census.PEError as error:
                    binary.update(status='unresolved', reason=str(error))
                else:
                    binary['status'] = 'inspected'
                    for imported in metadata['imports']:
                        for symbol in imported['symbols']:
                            result['imports'].append({'workload': row['id'], 'source': source, 'path': binary['path'],
                                                      'binary_sha256': binary['sha256'], 'kind': imported['kind'],
                                                      'dll': imported['dll'].lower(), 'symbol': symbol,
                                                      **resolver.resolve(imported['dll'], symbol)})
                item['executables'].append(binary)
        if not item['executables']:
            item['missing'].append('acceptance_executables_absent')
        result['workloads'].append(item)
    counts = Counter(r['resolution'] for r in result['imports'])
    result['counts'] = {key: counts[key] for key in RESOLUTIONS}
    result['complete'] = False  # static imports alone never close the dynamic/opaque-child gate
    result['unresolved'] = [r for r in result['imports'] if r['resolution'] == 'unresolved']
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--providers', type=Path, action='append', default=[])
    parser.add_argument('--coverage', type=Path, action='append', default=[])
    parser.add_argument('--classification', type=Path, action='append', default=None,
                        help='reviewed export classification (default: ' + CLASSIFICATION + ')')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    classifications = args.classification if args.classification is not None else [ROOT / CLASSIFICATION]
    data = generate(resolver=Resolver(args.providers, args.coverage, classifications))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(data, indent=2, sort_keys=True) + '\n')
    print(json.dumps({'counts': data['counts'], 'workloads': len(data['workloads']), 'complete': data['complete']}))


if __name__ == '__main__':
    main()
