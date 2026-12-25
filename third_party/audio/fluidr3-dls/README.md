# FluidR3 General MIDI collection for DirectMusic (DLS)

fx-dxextras (owner decision 2026-12-08 21:30): DirectMusic's default General
MIDI collection is a free set shipped with the system, never Microsoft's
`gm.dls`. CiukiOS ships `FluidR3_Ciuki.dls`, a deterministic DLS conversion
of the reduced FluidR3 bank the MIDI synthesizer already uses.

- **Source:** Fluid (R3) SoundFont by Frank Wen, release 3, from Debian's
  [fluid-soundfont_3.1.orig.tar.gz](https://deb.debian.org/debian/pool/main/f/fluid-soundfont/fluid-soundfont_3.1.orig.tar.gz)
  (134,835,922 bytes, SHA-256
  `2621acaa1c78e4abdb24bdd163230cc577e61276936d6aa6e3180582142f0343`),
  fetched into `build/downloads/` and checked by
  `assets/audio/soundfonts/prepare.py`, as for the SoundFont banks.
- **Licence:** MIT, copyright 2000-2002, 2008 Frank Wen.
  `assets/audio/soundfonts/LICENSE-FluidR3.txt` and `AUTHORS-FluidR3.txt`
  (installed under `\system\licenses`) apply to the DLS too.
- **Derivation:** `prepare.py` makes `FluidR3_Ciuki.sf2` (decimated by 8,
  pinned in `inventory.json`); `sf2dls.py` converts it to DLS Level 1
  (recipe and output hash in `assets/audio/soundfonts/dls.json`, mapping in
  the script's docstring and `docs/validation/fx-dxextras.md`).
- **Installed:** `/system/SoundFonts/FluidR3_Ciuki.dls`
  (`C:\System\SoundFonts\FluidR3_Ciuki.dls`), named by the registry value
  `HKLM\Software\Microsoft\DirectMusic\GMFilePath` that Wine 10.0's
  dmloader reads for `GUID_DefaultGMCollection`.

`UPSTREAM.json` records the same facts for tools. The binary is generated,
never committed (`.gitignore`).
