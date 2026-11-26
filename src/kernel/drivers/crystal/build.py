"""The complete Crystal upstream hardware/DSP units and private platform glue."""
from pathlib import Path
HERE = Path(__file__).resolve().parent


def sources():
    return [HERE / (name + '.c') for name in ('native', 'port', 'firmware', 'cs4281', 'cs46xx', 'probe', 'dsp', 'scb')]


def includes():
    return ['-I', str(HERE / 'compat'), '-I', str(HERE.parents[1] / 'include')]
