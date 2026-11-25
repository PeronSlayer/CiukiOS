"""Complete Linux v6.12 Solo-1, three Vortex builds, ISA PnP and EMU8000."""
from pathlib import Path
HERE = Path(__file__).resolve().parent
UNITS = ("native", "port", "alsa", "solo1", "au8820", "au8830", "au8810",
         "mpu401", "opl3_lib", "opl3_synth", "isapnp", "pnp_port", "pnp_card",
         "awe_native", "awe_bank", "emu8000", "emu8000_synth", "emu8000_callback",
         "emu8000_patch", "emu8000_pcm", "emux_core", "emux_synth", "emux_seq",
         "emux_nrpn", "emux_effect", "emux_hwdep", "soundfont", "util_mem",
         "seq_midi_emul", "seq_midi_event")
def sources():
    return [HERE / (name + ".c") for name in UNITS]
def includes():
    return ["-I", str(HERE / "compat"), "-I", str(HERE.parents[1] / "include")]
