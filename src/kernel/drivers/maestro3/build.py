"""The unmodified Linux v6.12 Maestro3/Allegro unit and its private platform glue."""
from pathlib import Path
HERE = Path(__file__).resolve().parent


def sources():
    return [HERE / (name + '.c') for name in ('native', 'port', 'firmware', 'upstream')]


def includes():
    return ['-I', str(HERE / 'compat'), '-I', str(HERE.parents[1] / 'include')]
