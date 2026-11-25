"""Shared strong-export scan for audio namespace oracles.

Own objects are mandatory evidence. Foreign scratch/unsupported objects may
be unreadable by nm; report their count without treating them as link evidence.
"""
from collections import defaultdict
import subprocess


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
