"""Linux v6.12 EMU10K1/Audigy core, P16V, EMU10K1X and private native glue."""
from pathlib import Path
HERE = Path(__file__).resolve().parent
UNITS = ('native', 'port', 'firmware', 'up_emu10k1', 'up_emu10k1_main', 'up_irq', 'up_memory',
         'up_voice', 'up_emumpu401', 'up_emupcm', 'up_io', 'up_emumixer',
         'up_emufx', 'up_timer', 'up_p16v', 'up_emu10k1x', 'up_util_mem',
         'up_emuproc', 'up_emu10k1_synth', 'up_emu10k1_callback', 'up_emu10k1_patch',
         'optional')
def sources():
    return [HERE / (unit + '.c') for unit in UNITS]
def includes():
    return ['-I', str(HERE / 'compat'), '-I', str(HERE.parents[1] / 'include')]
