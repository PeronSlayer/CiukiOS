# fx-mplayer: Media Player for MIDI, AVI and CD audio (MM-6)

- **Written:** 2026-10-29 13:56 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-mplayer`, branch `wt/fx-mplayer` from `main`.
- **Inventory:** MM-6 is partial. "Music Player plays WAV, MP3 and Ogg Vorbis (`apps/music/*`). MIDI and AVI exist only as Win32 MCI for programs (`sdk/win32/audio/midi.c`, `mciavi.c`). Missing: a user program for MIDI and video."

## Required behaviour

Research first, and record the sources in `docs/design/music-player.md` or a new media-player note:
- the Windows 98 Media Player (`MPLAYER.EXE`): Device menu, selection bar with Mark In/Out, Scale (time, frames, tracks), Copy Object, Options (auto rewind, auto repeat);
- the MCI devices it drives: sequencer, avivideo, cdaudio, waveaudio.

Pick the design that reuses the most existing code: either extend the native Music Player with MIDI, AVI and CD audio and a Media Player mode, or add a native `/Programs/mplayer` on the same audio path.

1. **MIDI** (`.MID`, `.RMI`). Playback through the existing MIDI synthesis (the soundfont path, with the OPL fallback when the soundfont is absent), with seek, pause and position, as `sdk/win32/audio/midi.c` provides to Win32 programs. Share the code, never duplicate the synth.
2. **AVI.** A video window with the codecs already in the tree (`third_party/wine/codecs`: msvidc32, msrle32, iccvid, the ACM audio codecs), synchronised audio and frame-accurate seek. Decoding stays bounded on a Pentium III, so a 320x240 Cinepak at 15 fps must play without dropped audio; drop video frames first.
3. **CD audio.** Play audio CD tracks through the existing optical/CD-DA path where the drive and the driver support it, and say so clearly when they do not.
4. **UI.** The selection bar, Mark In/Out, Scale, Auto rewind/repeat, Copy Object (copy a reference to the clip to the clipboard for pasting into WordPad, as an OLE package if WordPad supports it, otherwise as a file drop), file associations for `.mid`, `.rmi` and `.avi` (default action), and Start ▸ Programs ▸ Accessories ▸ Entertainment ▸ Media Player.
5. Keep idle CPU at zero, with no polling timers while paused or stopped (the fx-w32idle principle).

## Tests

- Host tests:
  - MIDI render of a generated SMF with a position and seek check;
  - AVI decoding of generated MSRLE and uncompressed clips with A/V sync bounds;
  - the selection bar model;
  - the associations;
  - the Copy Object clipboard format.
- Generate the fixtures; download nothing.
- Update MM-6.
- Run the affected host tests sequentially with `nice -n 19`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-mplayer-report.md`.
