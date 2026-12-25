"""Shared strong-export scan for audio namespace oracles.

Own objects are mandatory evidence. Foreign scratch/unsupported objects may
be unreadable by nm; report their count without treating them as link evidence.
"""
from collections import defaultdict
import os
from pathlib import Path
import subprocess

# fx-testfix: the foreign scan is bounded. One nm call covers a batch of files
# (a per-file call over the ~36,000 scratch objects of an integration tree took
# many minutes), only the names the units under test define are kept (memory
# stays O(own globals), not O(every symbol of the tree)), and a batch that
# hangs is a failure after BATCH_TIMEOUT seconds.
BATCH_FILES = 200
BATCH_TIMEOUT = 300
ROOTS_ENV = 'CIUKI_NM_FOREIGN_ROOTS'


def defined_symbols(paths, *, foreign=False):
    """Return (strong definitions by name, unreadable foreign file count)."""
    symbols = defaultdict(list)
    skipped = 0
    for path in paths:
        result = subprocess.run(['nm', '-g', '--defined-only', str(path)],
                                text=True, capture_output=True)
        if result.returncode:
            if not foreign:
                raise subprocess.CalledProcessError(result.returncode, result.args,
                                                    result.stdout, result.stderr)
            skipped += 1
            continue
        for line in result.stdout.splitlines():
            row = line.split()
            if len(row) == 3 and row[1].upper() not in ('U', 'W', 'V'):
                symbols[row[2]].append(str(path))
    return symbols, skipped


def foreign_roots(root, out):
    """Directories scanned for foreign objects: the checked output directory,
    the host scratch tree and the canonical kernel build objects.
    CIUKI_NM_FOREIGN_ROOTS (os.pathsep list) replaces them, for the planted
    collision tests and for reading another tree's build output read-only."""
    override = os.environ.get(ROOTS_ENV)
    if override:
        return [Path(p) for p in override.split(os.pathsep) if p]
    root, out = Path(root), Path(out)
    return [out, root / 'build/host', root / 'build/f0/obj']


def own_object_filter(prefix, stems, *, extra_names=(), extra_prefixes=()):
    """Predicate for objects built from the units under test: the exact
    '<prefix>_<stem>' objects of the host build ('.o'), of the i686 check
    ('_i686.o') and of the canonical kernel build ('.o'), plus the named test
    seams. An object that merely starts with the prefix stays foreign."""
    names = {f'{prefix}_{stem}{suffix}' for stem in stems for suffix in ('.o', '_i686.o')}
    names.update(extra_names)
    prefixes = tuple(extra_prefixes)

    def is_own(path):
        name = Path(path).name
        return name in names or bool(prefixes and name.startswith(prefixes))
    return is_own


def foreign_objects(roots, *, is_own=lambda path: False, exclude_under=()):
    """Every readable-by-name .o/.a below roots (each file once, sorted), minus
    the units under test and anything below exclude_under."""
    excluded = [Path(p).resolve() for p in exclude_under]
    seen = set()
    for base in map(Path, roots):
        if not base.is_dir():
            continue
        for pattern in ('*.o', '*.a'):
            for path in base.rglob(pattern):
                if not path.is_file() or is_own(path):
                    continue
                real = path.resolve()
                if real in seen or any(parent in excluded for parent in (real, *real.parents)):
                    continue
                seen.add(real)
    return sorted(seen)


def _nm_batch(paths):
    result = subprocess.run(['nm', '-A', '-g', '--defined-only', *map(str, paths)],
                            text=True, capture_output=True, timeout=BATCH_TIMEOUT)
    return result


def foreign_hits(paths, names):
    """Return (hits, skipped): hits maps each name in `names` that some file
    strongly defines to the files defining it. Unreadable files count as
    skipped and contribute nothing, as in defined_symbols(foreign=True)."""
    wanted = set(names)
    hits = defaultdict(list)
    skipped = 0

    def take(chunk, result):
        prefixes = {str(p) + ':': str(p) for p in chunk}
        for line in result.stdout.splitlines():
            path = prefixes.get(line[:line.find(':') + 1])
            if path is None:
                continue
            row = line[len(path) + 1:].split()
            if len(row) >= 3 and row[-2].upper() not in ('U', 'W', 'V') and row[-1] in wanted:
                hits[row[-1]].append(path)

    paths = [Path(p) for p in paths]
    for start in range(0, len(paths), BATCH_FILES):
        chunk = paths[start:start + BATCH_FILES]
        # '-A' prefixes every row with its file; a path holding ':' cannot be
        # told apart from the prefix, so such files go through the slow path.
        plain = [p for p in chunk if ':' not in str(p)]
        odd = [p for p in chunk if ':' in str(p)]
        result = _nm_batch(plain) if plain else None
        if result is not None and result.returncode == 0:
            take(plain, result)
        elif result is not None:
            # At least one unreadable file: repeat this batch file by file so
            # the readable ones still count and the broken ones are skipped.
            for path in plain:
                single = _nm_batch([path])
                if single.returncode:
                    skipped += 1
                else:
                    take([path], single)
        for path in odd:
            single = subprocess.run(['nm', '-g', '--defined-only', str(path)],
                                    text=True, capture_output=True, timeout=BATCH_TIMEOUT)
            if single.returncode:
                skipped += 1
                continue
            for line in single.stdout.splitlines():
                row = line.split()
                if len(row) == 3 and row[1].upper() not in ('U', 'W', 'V') and row[2] in wanted:
                    hits[row[2]].append(str(path))
    return hits, skipped
