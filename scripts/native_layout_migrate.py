#!/usr/bin/env python3
"""Deterministic layout-0 -> layout-1 move plan of an installed system volume.

Host planner and reference executor (docs/validation/fx-layout.md, lane L6).
It reads the current tree, never the wish: applied to a partly migrated tree
it yields the remaining moves, so a cut after any step resumes by planning
again. Directories move whole (one directory entry) where their entire
subtree keeps its relative names; otherwise the target directory is created
and the children move. Nothing is overwritten: an occupied target is a
blocker and the plan is then empty. The kernel executor uses the same map
with the journalled relocation of lane L2; this module is its oracle and the
fixture driver, with mtools as the executor.
SPDX-License-Identifier: GPL-2.0-only
"""
import importlib.util
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
PROFILES = '/Windows/Profiles'
USERS = '/CiukiOS/Users'
FIRST = ('/programs', '/system', '/windows')  # bundled and system objects leave before merges into them


def _load(name):
    spec = importlib.util.spec_from_file_location('nlm_' + name, ROOT / 'scripts' / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


image = _load('native_layout_image')
views = image.views


def _suffixes():
    rows = []
    for folder in views.folders():
        if 4 <= folder['id'] <= 32:
            for spelling in folder['compatibility']:
                if spelling.startswith('OLD/'):
                    rows.append((spelling[3:], folder['path'][1:]))
    return sorted(rows, key=lambda r: -len(r[0]))


SUFFIXES = _suffixes()


def _inside(path, base):
    a, b = path.casefold(), base.casefold()
    return a == b or a.startswith(b + '/')


class Plan:
    """accounts: {old root: (uid, login folder)}; bundled: legacy /Programs entries of the build."""

    def __init__(self, entries, accounts, bundled):
        self.kind = {}  # folded path -> (spelling, is_directory)
        for path, directory in entries:
            self.kind[path.casefold()] = (path, directory)
        self.accounts = {old.casefold(): (old, USERS + '/' + folder) for old, (uid, folder) in accounts.items()}
        self.bundled = tuple(sorted(bundled, key=str.casefold))
        self.operations, self.blockers, self.rows = [], [], []

    # ---- the map -------------------------------------------------------
    def target(self, path):
        if _inside(path, USERS) or path.casefold() == '/ciukios':
            return path
        for old, new in self.accounts.values():
            if _inside(path, old):
                rest = path[len(old):]
                # Only the shell's managed file moves. An unrelated directory
                # with this name and its children retain their relative names.
                if rest.casefold() == '/documents/recent.lst' and not self.kind.get(path.casefold(), (None, True))[1]:
                    return new + '/Recent/recent.lst'
                for legacy, native in SUFFIXES:
                    if _inside(rest, legacy):
                        return new + native + rest[len(legacy):]
                return new + rest
        if _inside(path, PROFILES) and path.casefold() != PROFILES.casefold() and not (
                _inside(path, PROFILES + '/Default') or _inside(path, PROFILES + '/All Users')):
            return None  # a profile directory without a committed account
        if path.casefold() == PROFILES.casefold():
            return USERS
        if path.casefold() == '/programs':
            return '/Programs'
        try:
            return image.place(path, bundled=self.bundled)
        except ValueError:
            # A name the builder would never stage (user data): it follows its directory.
            parent, _, leaf = path.rpartition('/')
            if not parent:
                return path
            above = self.target(parent)
            return None if above is None else above + '/' + leaf

    # ---- simulated tree ------------------------------------------------
    def children(self, directory):
        prefix = directory.casefold().rstrip('/') + '/'
        return sorted((spelling for folded, (spelling, _) in self.kind.items()
                       if folded.startswith(prefix) and '/' not in folded[len(prefix):]), key=str.casefold)

    def descendants(self, directory):
        prefix = directory.casefold() + '/'
        return [spelling for folded, (spelling, _) in self.kind.items() if folded.startswith(prefix)]

    def _ensure(self, directory):
        parts = directory.split('/')
        for i in range(2, len(parts) + 1):
            path = '/'.join(parts[:i])
            found = self.kind.get(path.casefold())
            if found is None:
                self.kind[path.casefold()] = (path, True)
                self.operations.append(('mkdir', path))
            elif not found[1]:
                self.blockers.append(dict(code='file-in-the-way', path=path))
                return False
        return True

    def _move(self, source, target):
        moved = [(folded, value) for folded, value in self.kind.items() if _inside(folded, source)]
        for folded, (spelling, directory) in moved:
            del self.kind[folded]
        for folded, (spelling, directory) in moved:
            new = target + spelling[len(source):]
            self.kind[new.casefold()] = (new, directory)
        self.operations.append(('move', source, target))

    def _view(self, source, target):
        source = image._canonical_case(source)
        rows = [tuple(r) for r in views.views()] + [(s, t, views.MACHINE) for s, t in self.rows]
        if views.resolve(rows, source).casefold() != target.casefold() and not any(s.casefold() == source.casefold() for s, _ in self.rows):
            self.rows.append((source, target))

    def visit(self, path):
        spelling, directory = self.kind[path.casefold()]
        target = self.target(spelling)
        if target is None:
            self.blockers.append(dict(code='unowned-profile', path=spelling))
            return
        same = target.casefold() == spelling.casefold()
        if not directory:
            if same:
                return
            if target.casefold() in self.kind:
                self.blockers.append(dict(code='occupied', path=spelling, target=target))
            elif self._ensure(target.rsplit('/', 1)[0] or '/'):
                self._view(spelling, target)
                self._move(spelling, target)
            return
        if not same:
            self._view(spelling, target)
            whole = all(self.target(d) is not None and self.target(d).casefold() == (target + d[len(spelling):]).casefold()
                        for d in self.descendants(spelling))
            if whole and target.casefold() not in self.kind:
                if self._ensure(target.rsplit('/', 1)[0] or '/'):
                    self._move(spelling, target)
                return
            if not self._ensure(target):
                return
        for child in self.children(spelling):
            self.visit(child)
        if not same and not self.children(spelling):
            del self.kind[spelling.casefold()]
            self.operations.append(('rmdir', spelling))

    def run(self):
        top = self.children('/')
        for path in sorted(top, key=lambda p: (0 if p.casefold() in FIRST else 1, p.casefold())):
            self.visit(path)
        for short, long in image.SHORT:
            rows = [tuple(r) for r in views.views()] + [(s, t, views.MACHINE) for s, t in self.rows]
            target = views.resolve(rows, long)
            if '{profile}' not in target and not any(s.casefold() == short.casefold() for s, _, _ in rows):
                self.rows.append((short, target))
        for entry in self.bundled:
            self._view(entry, '/CiukiOS/System/Applications' + entry[len('/Programs'):])
        for required in image.REQUIRED:
            self._ensure(required)
        if len(self.rows) + len(views.views()) > 320:
            self.blockers.append(dict(code='too-many-views', path='/'))
        if self.blockers:
            self.operations = []
        return self


def marker(rows, previous=b''):
    """Marker bytes for the views of this and of earlier (resumed) runs."""
    known = {}
    for line in previous.decode('ascii').splitlines():
        if line.startswith('view\t'):
            _, source, target = line.split('\t')
            known[source.casefold()] = (source, target)
    for source, target in rows:
        known.setdefault(source.casefold(), (source, target))
    ordered = sorted(known.values(), key=lambda r: r[0].casefold())
    return (image.HEADER + ''.join('view\t%s\t%s\n' % row for row in ordered) + 'end\n').encode('ascii')


def inverse(operations):
    """Undo executed operations, last first. A directory this run created is
    removed only if it is empty then (files made after the trial stay)."""
    result = []
    for operation in reversed(operations):
        if operation[0] == 'move':
            result.append(('move', operation[2], operation[1]))
        elif operation[0] == 'mkdir':
            result.append(('rmdir-if-empty', operation[1]))
        elif operation[0] == 'rmdir':
            result.append(('mkdir', operation[1]))
    return result


# ---- reference executor: a FAT volume through mtools -------------------
def scan(volume):
    text = subprocess.run(['mdir', '-/', '-a', '-b', '-i', str(volume), '::/'], check=True, capture_output=True, text=True).stdout
    entries = []
    for line in text.splitlines():
        if line.startswith('::/'):
            path = line[2:]
            entries.append((path.rstrip('/'), path.endswith('/')))
    return entries


def apply(volume, operation):
    quiet = dict(check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if operation[0] == 'mkdir':
        subprocess.run(['mmd', '-i', str(volume), '::' + operation[1]], **quiet)
    elif operation[0] == 'move':
        subprocess.run(['mmove', '-i', str(volume), '::' + operation[1], '::' + operation[2]], **quiet)
    elif operation[0] == 'rmdir':
        subprocess.run(['mrd', '-i', str(volume), '::' + operation[1]], **quiet)
    elif operation[0] == 'rmdir-if-empty':
        subprocess.run(['mrd', '-i', str(volume), '::' + operation[1]], check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    else:
        raise ValueError(operation)


def plan_volume(volume, accounts, bundled):
    return Plan(scan(volume), accounts, bundled).run()


def report(plan):
    return json.dumps(dict(schema='nlmove-1', operations=[list(o) for o in plan.operations], views=[list(r) for r in plan.rows],
                           blockers=plan.blockers), sort_keys=True, separators=(',', ':'), ensure_ascii=True) + '\n'


STAGED = '/System/Update/NATIVE.NEW'


def _read(volume, path):
    result = subprocess.run(['mcopy', '-i', str(volume), '::' + path, '-'], capture_output=True)
    return result.stdout if result.returncode == 0 else None


def _write(volume, path, data, scratch):
    scratch = Path(scratch)
    scratch.write_bytes(data)
    subprocess.run(['mcopy', '-o', '-i', str(volume), str(scratch), '::' + path], check=True, stdout=subprocess.DEVNULL)


def migrate(volume, accounts, bundled, scratch, stop_after=None, journal=None):
    """Run or resume the migration; stop_after cuts after that many steps of
    this run. Returns True when the volume is committed layout 1. journal
    collects the executed tree operations (the inverse needs them)."""
    steps = 0

    def cut():
        return stop_after is not None and steps >= stop_after

    if cut():
        return False
    if _read(volume, image.MARKER) is not None:
        return True  # committed
    plan = plan_volume(volume, accounts, bundled)
    if plan.blockers:
        raise ValueError('migration blocked: ' + json.dumps(plan.blockers, sort_keys=True))
    # The views are durable before the first move: a resumed run no longer
    # sees the directories that are already gone.
    previous = _read(volume, STAGED) or b''
    staged = marker(plan.rows, previous)
    if staged != previous:
        if not any(path.casefold() == '/system/update' for path, _ in scan(volume)):
            apply(volume, ('mkdir', '/System/Update'))
        _write(volume, STAGED, staged, scratch)
        steps += 1
        if cut():
            return False
    for operation in plan.operations:
        apply(volume, operation)
        if journal is not None:
            journal.append(operation)
        steps += 1
        if cut():
            return False
    # The switch: one directory-entry rename, then the anchor's attributes.
    subprocess.run(['mmove', '-i', str(volume), '::' + STAGED, '::' + image.MARKER], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(['mattrib', '-i', str(volume), '+h', '+s', '::' + image.ANCHOR], check=True, stdout=subprocess.DEVNULL)
    return True


def rollback(volume, journal):
    """Back to layout 0 from any point: the switch is undone first."""
    quiet = dict(check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run(['mattrib', '-i', str(volume), '-h', '-s', '::' + image.ANCHOR], **quiet)
    subprocess.run(['mdel', '-i', str(volume), '::' + image.MARKER], **quiet)
    subprocess.run(['mdel', '-i', str(volume), '::' + STAGED], **quiet)
    for operation in inverse(journal):
        apply(volume, operation)


# ---- the kernel planner's tables (src/kernel/fs/native_plan.inc) --------
PLAN_INC = ROOT / 'src/kernel/fs/native_plan.inc'


def static_rules():
    """(source prefix, target prefix): the map above as longest-prefix rules.
    Pinned loader inputs are rules onto themselves; they beat /System."""
    candidates = {PROFILES, '/Windows/COMMAND'}
    for folder in views.folders():
        for spelling in folder['compatibility']:
            if '<' not in spelling and spelling.startswith('/') and spelling != '/':
                candidates.add(spelling)
    for old, _ in image.MEDIA:
        candidates.add(old)
    rows = []
    for candidate in sorted(candidates, key=str.casefold):
        target = USERS if candidate == PROFILES else image.place(candidate)
        if target.casefold() != candidate.casefold():
            rows.append((candidate, target))
    for name in views.PINNED:
        rows.append((image.ANCHOR + '/' + name, image.ANCHOR + '/' + name))
    return rows


def render_rules():
    lines = ['/* Generated by scripts/native_layout_migrate.py --rules; checked by',
             ' * tests/host/test_native_layout_migrate.py. SPDX-License-Identifier: GPL-2.0-only */',
             '#ifdef NL_PLAN_RULE']
    lines += ['NL_PLAN_RULE("%s","%s")' % row for row in static_rules()]
    lines += ['#endif', '#ifdef NL_PLAN_SUFFIX']
    lines += ['NL_PLAN_SUFFIX("%s","%s")' % row for row in SUFFIXES]
    lines += ['#endif', '#ifdef NL_PLAN_SHORT']
    lines += ['NL_PLAN_SHORT("%s","%s")' % row for row in image.SHORT]
    lines += ['#endif', '#ifdef NL_PLAN_REQUIRED']
    lines += ['NL_PLAN_REQUIRED("%s")' % path for path in image.REQUIRED]
    lines += ['#endif']
    return '\n'.join(lines) + '\n'


def main(argv=None):
    import argparse
    import sys
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rules', action='store_true', help='write the kernel planner tables')
    parser.add_argument('--check', action='store_true', help='fail if the kernel planner tables are stale')
    args = parser.parse_args(argv)
    if args.check:
        if PLAN_INC.read_text() != render_rules():
            print('stale ' + str(PLAN_INC.relative_to(ROOT)), file=sys.stderr)
            return 1
    elif args.rules:
        PLAN_INC.write_text(render_rules())
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
