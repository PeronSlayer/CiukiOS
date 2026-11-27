# Linux baseline audio ports

Linux **v6.12**, matching Crystal and Maestro3. `upstream/` is byte-exact;
`ciuki/` is the compile copy with changes in `ciuki.patch`. Each original
file was checked against the GitHub v6.12 contents API's git-blob SHA-1;
SHA-256 values and a deterministic selected-source archive are included.
This is a selected-file snapshot, not the complete Linux release archive.

The kernel recipe is `src/kernel/drivers/audiomore/build.py`. It builds the
complete Solo-1 root, all three Vortex roots, ISA PnP core, all EMU8000 units,
EMUX/soundfont, OPL3 and MPU401 dependencies. See `PATCHES.md` for selected
Linux configuration and native service substitutions, and
`docs/validation/fx-audiomore.md` for actual evidence and limitations.

No bank is distributed. An optional user-owned `AWE.PAT` in the system
folder is a stream of complete Linux SFNT patch records, each at most 1 MiB,
up to 32 MiB total and 4096 records. It is loaded at boot before the audio
worker. Ordinary `.sf2` files need conversion to upstream SFNT records.
