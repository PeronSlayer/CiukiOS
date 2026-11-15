#!/usr/bin/env python3
"""Physical placement of a layout-1 image (docs/validation/fx-layout.md R3-1, R3-4, R3-8).

The builder's payload map, SFC list, Setup catalogue and manifest keep their
logical (legacy) spellings: the kernel reaches every one of them through the
view table. Only the bytes move. This module turns the logical map into the
physical one, proves that the kernel rule resolves every logical path to the
placed file, and writes the baseline marker with the views the built-in table
does not already give (bundled program entries, native commands, short names).
SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MARKER = '/System/Update/NATIVE.LAY'
HEADER = 'CIUKI-NATIVE-LAYOUT 1\n'
ANCHOR = '/System'
# Created even when the build stages nothing below them.
REQUIRED = ('/CiukiOS', '/CiukiOS/Users', '/CiukiOS/Shared', '/CiukiOS/Shared/Desktop', '/CiukiOS/Shared/Documents',
            '/CiukiOS/Shared/Start Menu', '/CiukiOS/Shared/Start Menu/Programs', '/CiukiOS/System',
            '/CiukiOS/System/Commands', '/CiukiOS/System/Applications', '/CiukiOS/System/Compat',
            '/CiukiOS/System/Compat/Windows', '/CiukiOS/System/Compat/Windows/TEMP', '/CiukiOS/System/Temp',
            '/CiukiOS/System/Profiles', '/CiukiOS/System/Profiles/Default', '/Programs', '/System', '/System/Update')
# Logical names that no longer exist physically keep their first 8.3 alias.
SHORT = (('/PROGRA~1', '/Program Files'), ('/DOCUME~1', '/Documents'), ('/Windows/STARTM~1', '/Windows/Start Menu'),
         ('/Program Files/COMMON~1', '/Program Files/Common Files'))
# Shared media folders are siblings of the shared Documents on layout 1
# (folder IDs 39-41; src/shared/native_machine_locations.inc).
MEDIA = (('/Documents/Pictures', '/CiukiOS/Shared/Pictures'), ('/Documents/Music', '/CiukiOS/Shared/Music'),
         ('/Documents/Videos', '/CiukiOS/Shared/Videos'))


def _load(name):
    spec = importlib.util.spec_from_file_location('nli_' + name, ROOT / 'scripts' / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


views = _load('native_layout_views')
payloads = _load('native_layout_payloads')


def config_layout():
    """0 or 1: the layout new images are built in (config/native-layout-image.json)."""
    value = json.loads((ROOT / 'config/native-layout-image.json').read_text())
    if set(value) != {'schema', 'image_layout'} or value['schema'] != 1 or value['image_layout'] not in (0, 1):
        raise ValueError('config/native-layout-image.json: unsupported content')
    return value['image_layout']


def _pinned(path):
    folded = path.casefold()
    for name in views.PINNED:
        base = (ANCHOR + '/' + name).casefold()
        if folded == base or folded.startswith(base + '/'):
            return True
    return False


def _canonical_case(path):
    """Builder lanes spell /system, /System and /WINDOWS; one spelling on disk."""
    for old, new in (('/system', '/System'), ('/windows', '/Windows'), ('/programs', '/Programs'),
                     ('/documents', '/Documents'), ('/program files', '/Program Files')):
        if path.casefold() == old or path.casefold().startswith(old + '/'):
            return new + path[len(old):]
    return path


def place(path, *, bundled=(), native=False):
    """Physical path of one logical builder path."""
    path = _canonical_case(path)
    if _pinned(path):
        return ANCHOR + path[len(ANCHOR):]
    if path.casefold() == '/programs':
        return '/Programs'
    # img53L: a directory that is exactly the source of a built-in machine
    # view (the builder's provisioning set names /WINDOWS/Profiles, the
    # profiles container, not a personal payload) is placed at that view's
    # target, which the kernel rule already resolves it to.
    for source, target, scope in views.views():
        if scope == views.MACHINE and '{' not in target and path.casefold() == source.casefold():
            return target
    for old, new in MEDIA:
        if path.casefold() == old.casefold() or path.casefold().startswith(old.casefold() + '/'):
            return new + path[len(old):]
    return payloads.destination(path, bundled=bundled, native_command=native)[1]


def _resolves(rows, logical, physical):
    return views.resolve(rows, _canonical_case(logical)).casefold() == physical.casefold()


def plan(sources, directories, *, bundled=(), is_native=lambda source: False):
    """(physical sources, physical directories, marker bytes, report)."""
    bundled = tuple(sorted(set(bundled), key=str.casefold))
    rows = [tuple(r) for r in views.views()]
    extra = []

    def add(source, target):
        key = source.casefold()
        for s, t in extra:
            if s.casefold() == key:
                if t.casefold() != target.casefold():
                    raise ValueError('conflicting views for ' + source)
                return
        if any(s.casefold() == key and scope == views.MACHINE for s, _, scope in rows):
            raise ValueError('view would replace a built-in one: ' + source)
        extra.append((source, target))
        rows.append((source, target, views.MACHINE))

    for old, new in MEDIA:
        add(old, new)
    for entry in bundled:  # one view per bundled program entry
        add(_canonical_case(entry), '/CiukiOS/System/Applications' + entry[len('/Programs'):])
    placed, targets = {}, {}
    for logical in sorted(sources, key=str.casefold):
        physical = place(logical, bundled=bundled, native=is_native(sources[logical]))
        if physical.casefold() in targets:
            raise ValueError('native placement collision: %s and %s' % (logical, targets[physical.casefold()]))
        targets[physical.casefold()] = logical
        placed[logical] = physical
        if not _resolves(rows, logical, physical):
            add(_canonical_case(logical), physical)  # e.g. a native command out of /Windows/COMMAND
    physical_directories = set(REQUIRED)
    for logical in directories:
        physical = place(logical, bundled=bundled)
        if not _resolves(rows, logical, physical):
            add(_canonical_case(logical), physical)
        physical_directories.add(physical)
    for physical in list(placed.values()) + list(physical_directories):
        parts = physical.split('/')
        for i in range(2, len(parts)):
            physical_directories.add('/'.join(parts[:i]))
    folded = {}
    for directory in physical_directories:  # one spelling per directory, the first in sorted order
        folded.setdefault(directory.casefold(), directory)
    physical_directories = set(folded.values())
    for directory in physical_directories:
        if directory.casefold() in targets:
            raise ValueError('directory and file share a native path: ' + directory)
    # Session views must not hide a staged file from SYSTEM-less callers.
    for short, long in SHORT:
        target = views.resolve(rows, long)
        if '{profile}' not in target and not any(s.casefold() == short.casefold() for s, _, _ in rows):
            add(short, target)
    for logical, physical in placed.items():
        if not _resolves(rows, logical, physical):
            raise ValueError('logical path does not reach its file: %s -> %s' % (logical, physical))
    if any(_pinned(p) is False and p.casefold().startswith('/system/') for p in placed.values()):
        raise ValueError('only pinned loader inputs may stay in the /System anchor')
    extra.sort(key=lambda r: r[0].casefold())
    marker = (HEADER + ''.join('view\t%s\t%s\n' % row for row in extra) + 'end\n').encode('ascii')
    if len(marker) > 65536 or len(rows) > 320:
        raise ValueError('too many build views for the kernel table')
    for source, target in extra:
        if len(source) >= 160 or len(target) >= 160 or '\t' in source + target or '\n' in source + target:
            raise ValueError('view does not fit the kernel table: ' + source)
    physical_sources = {placed[logical]: source for logical, source in sources.items()}
    report = dict(active_layout=1, generation=1, marker=MARKER, views=len(extra), files=len(placed),
                  moved=sum(1 for l, p in placed.items() if _canonical_case(l).casefold() != p.casefold()))
    return physical_sources, physical_directories, marker, dict(report, placed=placed)
