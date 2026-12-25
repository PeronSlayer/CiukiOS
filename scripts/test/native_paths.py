#!/usr/bin/env python3
"""Layout-aware offline fixture and evidence paths (img53L, fx-harnessw32).

The harness names fixtures by their logical (Windows 98 / legacy) spelling:
/WINDOWS/Start Menu/..., /SYSTEM/MEDIA/..., /Documents/...,
/WINDOWS/Profiles/<uid>/.... A layout-1 image (baseline marker
/System/Update/NATIVE.LAY, scripts/native_layout_image.py MARKER) has no
physical /Windows: the kernel refuses a native tree that holds one
(src/kernel/fs/native_activation.c, "native marker refused ... volume
withheld"). Offline mtools writes therefore go to the physical path the
kernel's view table resolves the logical one to: the built-in views
(scripts/native_layout_views.py, the generator of
src/kernel/fs/native_namespace.inc) plus the image's marker views, longest
source wins (views.resolve, the kernel rule in Python). A committed profile
root is /CiukiOS/Users/<login> on layout 1 (src/kernel/fs/owner_layout_roots.c
native_layout_accounts) instead of /Windows/Profiles/U<uid hex>.
Post-run evidence reverses the same views to canonical logical names; byte
reads still use physical paths. See docs/validation/fx-harnessw32.md.
On a layout-0 image every path is returned unchanged.
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import struct
import subprocess
import sys; _here = str(Path(__file__).resolve().parent); sys.path.extend([] if _here in sys.path else [_here]); import runner_lifetime as lifetime  # noqa: E401,E702  fx-hostfix: host tests also load this by path or as scripts.test (cf. ntfs_fixtures.py); appended, so no sibling shadows a caller's module
import zlib

ROOT = Path(__file__).resolve().parents[2]
MARKER = '/System/Update/NATIVE.LAY'
HEADER = 'CIUKI-NATIVE-LAYOUT 1'
USERS = '/CiukiOS/Users/'
# Fixture convenience only; logical resolution never consults this table.
# The seeded accounts (scripts/build_image.py READY_RECORDS, checked by
# tests/host/test_native_paths.py): uid -> login. The legacy profile folder
# of a uid is U%08X (dos_games.nested_journal, 'U000003E8' = 1000).
ACCOUNTS = {500: 'CiukiAdministrator', 501: 'Guest', 1000: 'CiukiUser'}
PROFILE = re.compile(r'/windows/profiles/([^/]+)(/.*)?', re.IGNORECASE)
MACHINE_PROFILES = ('all users', 'default')  # machine views, not personal roots


def _load(name):
    spec = importlib.util.spec_from_file_location('np_' + name, ROOT / 'scripts' / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


_views = None


def views():
    global _views
    if _views is None:
        _views = _load('native_layout_views')
    return _views


def login_for(folder):
    """Login of a legacy profile folder: U<uid hex> or the login itself."""
    match = re.fullmatch(r'U([0-9a-f]{8})', folder, re.IGNORECASE)
    if match and int(match.group(1), 16) in ACCOUNTS:
        return ACCOUNTS[int(match.group(1), 16)]
    for login in ACCOUNTS.values():
        if login.casefold() == folder.casefold():
            return login
    raise ValueError('no layout-1 profile root for ' + folder)


def parse_marker(data):
    """Extra views of a baseline marker (scripts/native_layout_image.plan)."""
    text = data.decode('ascii')
    lines = text.split('\n')
    if lines[0] != HEADER or 'end' not in lines:
        raise ValueError('unsupported native layout marker')
    rows = []
    for line in lines[1:lines.index('end')]:
        kind, source, target = line.split('\t')
        if kind != 'view' or not source.startswith('/') or not target.startswith('/'):
            raise ValueError('native layout marker row: ' + line)
        rows.append((source, target))
    return rows


class Layout:
    """Logical/physical path mapping of one volume."""

    def __init__(self, layout=0, extra=(), profiles=None):
        self.layout = layout
        self.profiles = profiles or {}
        self.rows = []
        if layout == 1:
            v = views()
            self.rows = [tuple(r) for r in v.views()] + [(s, t, v.MACHINE) for s, t in extra]
        # Several logical aliases can reach one target. Prefer the Windows
        # evidence spelling (Desktop rather than Documents/Desktop), and keep
        # loader-pinned System paths out of the native CiukiOS spelling.
        self.reverse = sorted((r for r in self.rows if r[2] != views().SESSION_SCOPE),
                              key=lambda r: (-len(r[1]),
                                             0 if views().inside(r[0], '/Windows') else
                                             2 if views().inside(r[0], '/CiukiOS') else 1,
                                             r[0].casefold()))

    def physical(self, path, profile=None):
        """Physical spelling of a logical path; profile is a committed root
        for the session-scope views (None = a SYSTEM-less caller)."""
        if not path.startswith('/'):
            raise ValueError('absolute logical path required: ' + path)
        if self.layout == 0:
            return path
        resolved = views().resolve(self.rows, path, profile)
        if '{profile}' in resolved:
            raise ValueError('session view needs a profile: ' + path)
        return resolved

    def logical_spellings(self, path, profile=None):
        """Usable logical aliases of a physical path, for offline evidence.
        Check each inverse against forward resolution: an overridden child
        view must not invent an alias for a different object.

        fx-instexit: with `profile` (a committed profile root) the aliases
        that account's session reaches through its session-scope views are
        included (C:\\WINDOWS\\TEMP\\x for <profile>/AppData/Local/Temp/x), the
        spellings a program of that session used. acc-installer-restart
        b934bd87: the absence patterns over C:\\WINDOWS\\TEMP could match no
        file of the user's own Temp, so they passed whatever was left there.
        """
        result = {path}
        if self.layout:
            for source, target, scope in self.rows:
                if scope == views().SESSION_SCOPE:
                    if profile is None:
                        continue
                    target = target.replace('{profile}', profile)
                elif scope != views().MACHINE:
                    continue
                if not views().inside(path, target):
                    continue
                candidate = source + path[len(target):]
                if self.physical(candidate, profile if scope == views().SESSION_SCOPE else None).casefold() == path.casefold():
                    result.add(candidate)
        return result

    def logical(self, path):
        """Canonical evidence spelling of an absolute physical path.

        A profile keeps its owner and suffix, not a session-dependent alias
        such as /Windows/TEMP. Unknown account logins remain identifiable.
        """
        if not path.startswith('/'):
            raise ValueError('absolute physical path required: ' + path)
        if self.layout == 0:
            return path
        for source, target, _ in self.reverse:
            if views().inside(path, target):
                candidate = source + path[len(target):]
                # An extra/longer logical view may shadow this inverse.
                if self.physical(candidate).casefold() == path.casefold():
                    return candidate
        return path

    def profile_folders(self, folder):
        """Spellings a profile folder may have on this layout (journal lookup)."""
        if self.layout == 0:
            return {folder.upper()}
        match = re.fullmatch(r'U([0-9a-f]{8})', folder, re.IGNORECASE)
        if match:
            uid = int(match.group(1), 16)
            root = self.profiles.get(uid)
            if root is None:
                # An explicit view is also committed metadata; no seed guesses.
                logical = '/Windows/Profiles/' + folder
                mapped = self.physical(logical)
                if mapped.casefold() != (USERS + folder).casefold():
                    root = mapped
            return {folder.upper(), root.rsplit('/', 1)[-1].upper()} if root else {folder.upper()}
        return {folder.upper()}


def allocation_profiles(candidates):
    """Read ACCOUNT's CIABLOB1 slots and CTBL/CAFR allocation records.

    Like acct_blob_read, refuse damage/equal-sequence disagreement and select
    the highest durable sequence, including recovery .new/.bak slots. Never
    infer a binding from the current login or from an existing directory.
    """
    slots = {}
    for data in candidates:
        if len(data) < 64 or data[:8] != b'CIABLOB1':
            raise ValueError('invalid allocation blob')
        length, flags, sequence, reserved = struct.unpack_from('<IIQQ', data, 8)
        digest = hashlib.sha256(data[:32] + bytes(32) + data[64:]).digest()
        if length != len(data) or flags or not sequence or reserved or digest != data[32:64]:
            raise ValueError('invalid allocation blob checksum/header')
        if sequence in slots and slots[sequence] != data:
            raise ValueError('conflicting allocation blobs')
        slots[sequence] = data
    if not slots:
        return {}
    data = slots[max(slots)][64:]
    def envelope(row, magic, span):
        if len(row) != 512 or struct.unpack_from('<4sHHII', row) != (magic, 1, 64, 512, 0):
            raise ValueError('invalid allocation envelope')
        seq, volume, transaction, generation = struct.unpack_from('<4Q', row, 16)
        crc, payload = struct.unpack_from('<II', row, 48)
        if (not seq or not volume or not generation or transaction != generation or payload != span or
                any(row[56:64]) or any(row[64+span:]) or
                zlib.crc32(row[:48] + bytes(4) + row[52:]) != crc):
            raise ValueError('invalid allocation record checksum/identity')
        return seq, volume, transaction, generation
    identity = envelope(data[:512], b'CTBL', 56)
    count, size, reserved, length = struct.unpack_from('<IIIQ', data, 68)
    if (data[64:68] != b'CAFR' or count > 32 or size != 512 or reserved or length != count*512 or
            len(data) != 512+length or hashlib.sha256(data[512:]).digest() != data[88:120] or
            identity[0] != max(slots)):
        raise ValueError('invalid allocation table')
    def string(row, at, length):
        raw = row[at:at+length]
        if b'\0' not in raw or any(raw[raw.index(0):]):
            raise ValueError('invalid allocation string')
        return raw[:raw.index(0)].decode('utf-8')
    profiles, roots, previous = {}, set(), 0
    for at in range(512, len(data), 512):
        row = data[at:at+512]
        if envelope(row, b'CAFR', 288) != identity:
            raise ValueError('allocation record identity mismatch')
        uid, state, key, owner, account = struct.unpack_from('<IIQQQ', row, 64)
        root = string(row, 192, 64)
        folder = string(row, 140, 41)
        if (uid <= previous or uid not in (500, 501) and not 1000 <= uid < 0xffffffff or
                state not in (1, 2, 3) or not key or not owner or not account or
                not folder or folder in ('.', '..') or '/' in folder or '\\' in folder or
                root != USERS + folder or root.casefold() in roots):
            raise ValueError('invalid allocation binding')
        previous = uid
        roots.add(root.casefold())
        if state == 1:
            profiles[uid] = root
    return profiles



def detect(volume, strict=True):
    """Layout of an mtools volume (file or file@@offset). Only a missing
    marker selects layout 0; an unreadable volume fails closed, as the
    kernel's probe does (native_activation.c native_layout_probe). A
    reader whose next mtools step reports the same failure itself passes
    strict=False."""
    p = lifetime.run(['mtype', '-i', str(volume), '::' + MARKER], capture_output=True, timeout=120,
                       env=dict(os.environ, LC_ALL='C', TZ='UTC', MTOOLS_SKIP_CHECK='1'))
    if p.returncode:
        if b'not found' in p.stderr or not strict:
            return Layout(0)
        raise ValueError('native layout probe failed: ' + p.stderr.decode(errors='replace')[-500:])
    extra = parse_marker(p.stdout)
    candidates = []
    for suffix in ('', '.new', '.bak'):
        r = lifetime.run(['mtype', '-i', str(volume), '::/CiukiOS/System/Security/allocations' + suffix],
                           capture_output=True, timeout=120,
                           env=dict(os.environ, LC_ALL='C', TZ='UTC', MTOOLS_SKIP_CHECK='1'))
        if not r.returncode:
            candidates.append(r.stdout)
        elif b'not found' not in r.stderr:
            raise ValueError('allocation probe failed: ' + r.stderr.decode(errors='replace')[-500:])
    return Layout(1, extra, allocation_profiles(candidates))


def detect_entries(entries):
    """Layout from a FatVolume.walk() mapping (read-only callers)."""
    return 1 if ('C:' + MARKER.replace('/', '\\')).upper() in entries else 0


def from_fat(volume, files):
    """Layout of a walked win32_inventory.FatVolume (post-run host readers)."""
    record = files.get(('C:' + MARKER.replace('/', '\\')).upper())
    if record is None:
        return Layout(0)
    if record['directory']:
        raise ValueError('native layout marker is a directory')
    candidates = []
    for suffix in ('', '.new', '.bak'):
        row = files.get(('C:\\CiukiOS\\System\\Security\\allocations' + suffix).upper())
        if row:
            if row['directory']:
                raise ValueError('allocation metadata is a directory')
            candidates.append(volume.content(row))
    return Layout(1, parse_marker(volume.content(record)), allocation_profiles(candidates))


def dos_physical(layout, path, profile=None):
    """C:\\logical\\path -> C:\\physical\\path (same layout rule)."""
    if not path[:3].upper() == 'C:\\':
        return path
    return 'C:' + layout.physical('/' + path[3:].replace('\\', '/'), profile).replace('/', '\\')


def dos_logical(layout, path):
    """C:\\physical\\path -> C:\\logical\\path for post-run evidence."""
    if path[:3].upper() != 'C:\\':
        return path
    return 'C:' + layout.logical('/' + path[3:].replace('\\', '/')).replace('/', '\\')


def mtools_physical(layout, path):
    """::/logical/path -> ::/physical/path."""
    if not path.startswith('::/'):
        return path
    return '::' + layout.physical(path[2:].rstrip('/') or '/') + ('/' if path.endswith('/') and len(path) > 3 else '')
