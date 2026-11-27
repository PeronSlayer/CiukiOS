# Optional full General MIDI bank (fx-sfoptional)

Research checked on 2026-11-16 before implementation:

- Microsoft [The MIDI Mapper and Windows](https://learn.microsoft.com/en-us/windows/win32/multimedia/the-midi-mapper-and-windows)
  assigns map selection to the user through Control Panel. Installing an
  optional bank must preserve the user's MIDI map and bank selection.
- Microsoft [MIDI and DirectMusic Components](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/midi-and-directmusic-components)
  describes the Windows 98 software wavetable path into the shared PCM mixer.
  Bank distribution does not require changing the endpoint or channel map.
- The owner's Windows 98 Resource Kit, chapter 12, `wrkc12_1.htm` (WDM
  Audio) and `wrkc12_5.htm` (incorrect MIDI output device), describes the
  shared software synthesizer and Control Panel's Single Instrument choice.
  These local reference texts are research inputs, never distribution assets.
- [FluidR3 upstream licence](https://github.com/Jacalz/fluid-soundfont/blob/master/original-files/COPYING)
  permits distribution with the copyright and permission notice. Retain the
  existing pinned bank bytes, authors and MIT notice on both distribution paths.

Repository comparison and implementation decisions:

- The canonical 512 MiB disk previously installed both banks; automatic
  selection preferred the full bank with sufficient RAM. The disk now carries
  FluidR3_Ciuki only. Automatic selection uses that bank on every RAM profile.
  Explicit user selections and the custom channel map remain authoritative.
- The existing Setup component catalogue, CD digest checks and administrator
  SYSTEM file job supply the full bank. Its pinned record is catalogued even
  when its bytes are absent from the ready disk. The full bank is staged only
  into the CD's COMPONEN tree, outside the FAT boot image. Reduced-bank and
  licence files remain required system payloads. New images seed the component
  verification bitmap with the full-bank record absent, avoiding a false
  incomplete-job indication on the first scan.
- SFC and normal updates cover the reduced bank only. The full bank and
  user-added banks remain outside the mandatory baseline and normal update
  diff, including removal diffs against older images. A separate signed CUP
  payload installs the full bank through the existing update agent without
  switching SFC identity or MIDI preferences.
- Keep the existing update-only DOS/web payload coverage separate from the
  shared SFC include tuple; BUILD.TXT and SFC.LST remain identity records.

Host verification and remaining integration evidence are recorded in
`build/codex/fx-sfoptional-report.md`. No image build or guest execution is
authorized in this implementation worktree. A resulting-image mtools free-space
measurement belongs to the lead's canonical build.
