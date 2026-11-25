"""Complete Linux v6.12 Trident and AudioPCI units plus private platform glue."""
from pathlib import Path
HERE = Path(__file__).resolve().parent
UNITS = ('native', 'port', 'trident', 'trident_main', 'trident_memory', 'ens1370', 'ens1371', 'ak4531', 'util_mem')
def sources():
    return [HERE / (name + '.c') for name in UNITS]
def includes():
    return ['-I', str(HERE / 'compat'), '-I', str(HERE.parents[1] / 'include')]
