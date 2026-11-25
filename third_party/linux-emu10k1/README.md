# Linux EMU10K1/Audigy source pin

Complete Linux v6.12 `sound/pci/emu10k1/`, including EMU10K1X and optional
sequencer/procfs sources. All C units in its Makefile, including procfs and
sequencer synth, compile through private native registration glue. The exact kernel/UAPI definitions, PCM indirect helper
generic sound memory allocator and matching synth/SoundFont/MIDI headers
accompany it.

`sha256sum -c third_party/linux-emu10k1/SHA256SUMS` checks every input and the
deterministic archive. `python3 src/kernel/drivers/emu10k1/sources.py --check`
checks the minimal build-copy safety patches. See NOTICE.txt and PATCHES.md.
