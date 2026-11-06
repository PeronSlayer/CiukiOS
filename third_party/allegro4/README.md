# Allegro 4 FM sound set

The unmodified `fm_instr.h`, `fm_emu.h` and `license._tx` are from
[liballeg/allegro4](https://github.com/liballeg/allegro4), fetched for fx-bc.
The melodic-bank Git blob is `31233baa974ca5e3887e579147752031726fead5`;
the melodic percussion-bank blob is `8baac715bf7076fdd5ca3d19ec9523740370e8d4`.
The giftware licence is reproduced in full in `license._tx`. Original
credits (Jorrit Rouwe, Peter Wang and SBTimbre) remain in the headers.

CiukiOS converts only these instrument records to immutable tables in
`src/kernel/include/ciuki/midi_gm_bank.h`. The original files are retained
for reproducibility. No Allegro driver, C implementation or external
linkage is included. The two-operator percussion bank is used with ordinary
melodic voices so simultaneous percussion does not steal a guest's AdLib
rhythm channels.
