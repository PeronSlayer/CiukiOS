#!/usr/bin/env python3
"""Export coverage of the CiukiOS system DLLs against Wine 10.0 and Windows 98 SE.

fx-w32exports inventory. For every system DLL of an image (or of --system
directories) this compares the actual PE export table with:

* the pinned Wine 10.0 `.spec` file of the same DLL
  (tests/host/win32/wine_specs/dlls, wine-10.0 b0738596; i386 names, explicit
  ordinals; parsed by scripts/win32/wine_audit.parse_spec);
* the Windows 98 SE export list where a version-by-version export table is
  available: Geoff Chappell's API tables (www.geoffchappell.com/studies/windows/
  win32/kernel32/api/, .../win32/advapi32/api/, .../shell/shell32/api/,
  .../shell/shlwapi/api/, .../shell/comctl32/api/), read from local copies
  given with --chappell DIR (gc_<dll>.htm). Windows 98 SE shipped KERNEL32
  4.10, ADVAPI32 4.80, SHELL32 4.72, SHLWAPI 5.00 and COMCTL32 5.81 (IE 5).

Missing names are listed per DLL; ordinal checks flag Wine-fixed ordinals that
the CiukiOS DLL does not export at the same number (ordinal imports bind by
number). Only names and versions are emitted; the downloaded pages stay local.

    nice -n 19 python3 scripts/win32/export_inventory.py --image build/f0/ciukios.img \
        --chappell <dir> --json inventory.json --markdown inventory.md
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import argparse
import html
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts.win32 import import_closure, wine_audit  # noqa: E402

CATALOG = ROOT / 'tests/host/win32/wine_specs/dlls'
# DLL -> (Windows 98 SE file version on Chappell's scale, the Windows-line marker).
WIN98 = {'kernel32.dll': (4.10, 'kernel32'), 'advapi32.dll': (4.80, 'advapi32'),
         'shell32.dll': (4.72, 'shell32'), 'shlwapi.dll': (5.00, 'shlwapi'),
         'comctl32.dll': (5.81, 'comctl32')}


def chappell_rows(text):
    rows = []
    for row in re.findall(r'<tr>(.*?)</tr>', text, re.S):
        cells = re.findall(r'<td[^>]*>(.*?)</td>', row, re.S)
        if len(cells) < 2:
            continue
        name = html.unescape(re.sub('<[^>]+>', '', cells[0])).strip()
        versions = html.unescape(re.sub(r'<br\s*/?>', '; ', cells[1]))
        rows.append((name, ' '.join(re.sub('<[^>]+>', '', versions).split())))
    return rows


def _num(text):
    return float(text)


def in_windows_line(versions, target):
    """True when Chappell's availability text includes the DOS-based Windows
    release whose file version is TARGET (4.10 for KERNEL32 in Windows 98).

    Segments are separated by ';'. A segment qualified "(NT ...)" or
    "NT only" covers the NT line only. Version ranges are "A and higher",
    "A to B", "A only", "A and B"; "A from <release>, and higher" starts
    inside version A at that release, so a later Windows version (4.10 after
    "4.0 from Windows NT 4.0") is included and version A itself only when the
    release is a Windows 95/98 one. Chappell writes "3.51 and higher" for
    functions present in every version of both lines.
    """
    text = ' '.join(versions.split())
    segments = [s.strip() for s in text.split(';') if s.strip()]
    nt_only = any(s == 'NT only' or s.endswith('NT only') for s in segments)
    hit = False
    for seg in segments:
        if seg.startswith(('but not', 'except', 'earlier in', 'begins in', 'some ')):
            continue
        if re.search(r'\(NT\b|NT only|NT-only|\(x64', seg):
            continue
        if nt_only and '(Windows' not in seg:
            continue
        m = re.match(r'(\d+\.\d+)(?: \(Windows\))?(?: from ([^,]+?),?)? '
                     r'(and higher|to (\d+\.\d+)|only|and (\d+\.\d+))', seg)
        if not m:
            continue
        low = _num(m[1])
        exclusive = bool(m[2]) and not re.match(r'Windows 9[58]', m[2])
        above = target > low + 1e-9 or (abs(target - low) < 1e-9 and not exclusive)
        if m[3] == 'and higher':
            ok = above
        elif m[4]:
            ok = above and target <= _num(m[4]) + 1e-9
        elif m[5]:
            ok = (abs(low - target) < 1e-9 and not exclusive) or abs(_num(m[5]) - target) < 1e-9
        else:
            ok = abs(low - target) < 1e-9 and not exclusive
        hit = hit or ok
    return hit


def win98_names(chappell, dll):
    spec = WIN98.get(dll)
    if not spec or not chappell:
        return None
    path = Path(chappell) / f'gc_{spec[1]}.htm'
    if not path.is_file():
        return None
    return {n for n, v in chappell_rows(path.read_text(errors='replace')) if in_windows_line(v, spec[0])}


def wine_spec(dll):
    stem = dll if dll.endswith('.drv') else dll.rsplit('.', 1)[0]
    path = CATALOG / stem / (stem + '.spec')
    if not path.is_file():
        return None
    return wine_audit.parse_spec(path.read_text())


def inventory(closure, chappell=None):
    result = {}
    for dll, provider in sorted(closure.providers.items()):
        spec = wine_spec(dll)
        ours = set(provider.names)
        row = {'path': provider.path, 'exports': len(provider.ordinals), 'names': len(ours)}
        if spec is not None:
            # Ordinal-only (-noname) entries are checked by ordinal below.
            wine = {n for n, e in spec.items() if not n.startswith('@') and '-noname' not in e['flags']}
            row['wine_names'] = len(wine)
            row['missing_vs_wine'] = sorted(wine - ours)
            row['missing_vs_wine_private'] = sorted(n for n in row['missing_vs_wine'] if '-private' in spec[n]['flags'])
            bad = []
            for name, entry in spec.items():
                if entry['ordinal'] is None:
                    continue
                if name in ours:
                    if provider.names[name]['ordinal'] != entry['ordinal']:
                        bad.append(f"{name}@{entry['ordinal']} (exported at @{provider.names[name]['ordinal']})")
                elif '-noname' in entry['flags']:
                    got = provider.ordinals.get(entry['ordinal'])
                    if got is None:
                        bad.append(f"{name}@{entry['ordinal']} (ordinal-only, absent)")
                    elif got['names']:
                        bad.append(f"{name}@{entry['ordinal']} (ordinal taken by {got['names'][0]})")
            row['ordinal_mismatch'] = sorted(bad)
        w98 = win98_names(chappell, dll)
        if w98 is not None:
            w98 = {re.sub(r' \(\d+\)$', '', n) for n in w98 if not re.search(r' \(\d+\)$', n)}
        if w98 is not None:
            row['win98_names'] = len(w98)
            row['missing_vs_win98'] = sorted(w98 - ours)
        result[dll] = row
    return result


def markdown(result):
    lines = ['| DLL | Exports | Missing vs Wine 10.0 (of which -private) | Ordinal issues | Missing vs Windows 98 SE |',
             '| --- | ---: | ---: | ---: | ---: |']
    for dll, row in result.items():
        wine = (f"{len(row['missing_vs_wine'])} ({len(row['missing_vs_wine_private'])}) of {row['wine_names']}"
                if 'wine_names' in row else 'no Wine spec')
        w98 = f"{len(row['missing_vs_win98'])} of {row['win98_names']}" if 'win98_names' in row else '-'
        lines.append(f"| {dll} | {row['exports']} | {wine} | {len(row.get('ordinal_mismatch', []))} | {w98} |")
    return '\n'.join(lines) + '\n'


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split('\n', 1)[0])
    parser.add_argument('--image')
    parser.add_argument('--system', action='append', default=[])
    parser.add_argument('--chappell', help='directory with gc_<dll>.htm copies of the Chappell API tables')
    parser.add_argument('--json')
    parser.add_argument('--markdown')
    args = parser.parse_args(argv)
    closure = import_closure.Closure()
    for directory in args.system:  # a fresh build overrides the image copies
        import_closure.from_directory(closure, directory, system=True)
    if args.image:
        import_closure.from_image(closure, args.image)
    if not closure.providers:
        parser.error('no system DLLs: give --image or --system')
    result = inventory(closure, args.chappell)
    if args.json:
        Path(args.json).write_text(json.dumps(result, indent=1) + '\n')
    text = markdown(result)
    if args.markdown:
        Path(args.markdown).write_text(text)
    print(text, end='')
    return 0


if __name__ == '__main__':
    sys.exit(main())
