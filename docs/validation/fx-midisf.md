# fx-midisf: system MIDI synthesizer with user-installable SoundFonts

Directive: `docs/directives/fx-midisf.md` (owner, 2026-11-14: "MIDI synthesizer,
and then the possibility to add a SoundFont"). Host-tested; QEMU and hardware
evidence is listed at the end.

## Sources

Windows 98 behaviour:

- Microsoft Windows 98 Resource Kit, chapter 12 (owner's media, extracted
  under `build/rskt/`, never redistributed):
  - `wrkc12_2.htm`, "Windows 98 Support for MIDI": General MIDI, MIDI
    streams, and the device classes FM synthesis, hardware wavetable,
    software wavetable and MPU-401. Media Player plays WAV and MIDI files.
  - `wrkc12_5.htm`, "Correcting Problems with Playing MIDI Files": the MIDI
    line in Volume Control (mute and slider); the MIDI Sequencer MCI device;
    "Control Panel > Multimedia > MIDI tab: choose the proper MIDI playback
    device under MIDI output so that it appears in the box under Single
    Instrument".
  - `wrkc12_4.htm`: DLS wavetable synthesis is recommended for PC 98
    systems.
- Microsoft KB 188511, "Static or Computer Hangs Playing MIDI Files in
  Windows 98": the Microsoft GS Wavetable SW Synth is new in Windows 98, needs
  WDM drivers, and "is very CPU intensive, and may not perform well if you
  have a slower CPU". The workaround is choosing another device under Single
  Instrument.
  <https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/188/511.HTM>
- Microsoft, "Kernel-Mode WDM Audio Components": SWMidi (swmidi.sys) is the
  KS filter for software General MIDI and Roland GS wavetable synthesis,
  used when no hardware synthesizer is registered; it needs only a wave
  rendering device.
  <https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/kernel-mode-wdm-audio-components>
  and "MIDI and DirectMusic Components"
  <https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/midi-and-directmusic-components>
- `MIDIOUTCAPS` (wTechnology `MOD_SWSYNTH` = 7, wVoices, wNotes,
  wChannelMask, `MIDICAPS_VOLUME | MIDICAPS_LRVOLUME`):
  <https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/ns-mmeapi-midioutcapsa>
- The Microsoft Software Synthesizer's port defaults of 32 voices and
  22,050 Hz, as Wine's reimplementation opens it (`dlls/dmsynth/synth.c`,
  `synth_Open`: `.dwVoices = 32`, `.dwSampleRate = 22050`):
  <https://github.com/wine-mirror/wine/blob/master/dlls/dmsynth/synth.c>

SoundFont:

- E-mu Systems, SoundFont 2.01 Technical Specification, 23 July 1998
  (<https://github.com/bradhowes/SF2Lib/blob/main/SoundFont%20Spec%202.01.pdf>):
  3.3 (structurally unsound files "in general should be rejected"), 4 (RIFF
  levels; the INFO, sdta and pdta order is fixed, and so is the order of
  the nine pdta sub-chunks), 5.1 (ifil mandatory, four bytes, else reject),
  5.3 (INAM missing or unterminated: ignore the field), 6.1 (smpl, 16-bit
  little-endian, 46 zero points after each sample), 7.2-7.10 (record sizes
  38/4/10/4/22/4/10/4/46, terminal records, monotonic bag indices matching
  the next table's size, instrument/sample indices below the terminal
  record, sample header fields; ROM samples need irom; a zero sample rate is
  illegal), 10.2 (unknown INFO sub-chunks are ignored, other unknown chunks
  are structural errors), 10.3 (unknown generator enumerators are ignored).
  The 2.04 revision's `sm24` sub-chunk is accepted and ignored.

DOS:

- Creative Sound Blaster Hardware Programming Guide: DSP command 38h (MIDI
  output, one data byte) and 34h-37h (MIDI UART mode until a DSP reset).
- DOSBox `src/hardware/sblaster.cpp`, `DSP_DoCommand` case 0x38 and the UART
  branch of `DSP_DoWrite`: both write the byte with `MIDI_RawOutByte`, the
  same MIDI output as the MPU-401 (`src/hardware/mpu401.cpp`).
  <https://sourceforge.net/p/dosbox/code-0/HEAD/tree/dosbox/trunk/src/hardware/sblaster.cpp>
- These are Windows 95/98 V86 DOS sessions: the VM's virtual SB16/MPU-401
  feed the Windows-side synthesizer, as a Windows 98 VxD/WDM sound driver
  serves DOS boxes; nothing here follows NT's NTVDM.

## Inventory before fx-midisf

| Client | Path before | Problem |
| --- | --- | --- |
| Win32 `midiOut`/`midiStream`/MCI sequencer | `sdk/win32/audio/midi.c` + `synth.c`: each process loaded TinySoundFont from the fixed `C:\WINDOWS\SYSTEM\FluidR3_*.sf2` (64 voices, float render per sample), else the native FM endpoint | one bank per process; no choice of bank; unbounded CPU per process |
| Native apps (Music, Media Player, Control Panel test) | `AUDIO_MIDI_WRITE` → kernel `midi.c` (two software OPL3 with the GM→FM bank) | FM only |
| DOS MPU-401 UART | `vm_source.c` → in-VM FM converter, or a physical ES137x UART | FM only |
| DOS SB DSP MIDI (38h, UART 34h-37h) | counted, never played | silent |
| Mixer | `CIUKI_MIXER_MIDI` line applied to FM and to streams routed to it | - |
| Control Panel > Multimedia | Audio tab with a "Preferred MIDI" combo; no MIDI tab | no SoundFont management |
| Files | `.mid` = MIDI Sequence | `.rmi` and `.sf2` unknown |
| Image | FluidR3 banks in `/WINDOWS/SYSTEM/` | system data under the Windows compatibility tree |

## Design

**One service, two halves.** `src/kernel/audio/midi_service.c` is the kernel
endpoint "CiukiOS Wavetable Synth": a bounded queue (2,048 events, 64
sources) of copied bytes, serialized by `audio_lock.service`. The renderer is
one thread of the desktop process (`apps/desktop/midi_runtime.c`), which
claims the service on its `/dev/mixer` handle with `MIXER_SYNTH_CONTROL`
(desktop/system identity only, like `MIXER_SET_MASTER`). While it is claimed:

- every native MIDI stream (`audio_midi_mix`) forwards its bytes instead of
  driving its OPL3 pair; Win32 `midiOut`/`midiStream`/the MCI sequencer reach
  the kernel through that native endpoint (`load_bank` in production always
  opens it), and so do Music/Media Player and the Control Panel test;
- every DOS VM's MPU-401 and SB DSP MIDI bytes (`events_due`) go to the same
  queue, timestamp-ordered as before, with the MPU reset as `RESET`;
- each source first sends its volume as a `GAIN` event: the stream's own
  gain (`midiOutSetVolume` → `AUDIO_SET_GAIN`) or the VM's volume/mute times
  the SB master and FM levels (the same factors the FM fallback hears). The
  renderer's PCM stream is routed to `CIUKI_MIXER_MIDI`, so the MIDI line in
  Volume Control applies once;
- a stream close, VM end or detach purges that source's queued bytes and
  queues `CLOSE`, which the renderer turns into all-sound-off.

When nobody claims the service (no SoundFont, too little memory, a failed
load, the desktop restarting), `midi_service_ready()` is false and every
client renders FM exactly as before: the FM renderer is the fallback. A
reload claims `enabled=0` first (clients switch to FM), then `enabled=1`
with a new generation, so each client resends its volume.

**Renderer.** TinySoundFont (already in the tree for Win32) runs once, at
22,050 Hz with 32 voices (the Microsoft Software Synthesizer's defaults),
16 channels per source, samples used in place from the loaded bank
(`TSF_CIUKI_S16`). MIDI semantics follow `sdk/win32/audio/synth.c`
(fx-bc-ax9): SoundFont 2.01 8.4.3/8.4.4 vibrato modulators, RP-015 Reset All
Controllers, data increment/decrement, GM System On/Off, GS reset, XG System
On and GM Master Volume. CPU budget: a soft polyphony cap steals the oldest
voice at note-on; if a 256-frame block takes more than a quarter of its
11.6 ms, half the oldest voices are shed and the cap drops by a quarter
(minimum 8); 200 cheap blocks (under an eighth) give one voice back. Reverb
(a 4-comb/2-allpass network) and chorus (10-25 ms modulated delay) are
integer, global on/off settings with a 2 s tail.

**Lazy bank, bounded memory.** The worker validates the chosen bank with a
header-only probe and claims the service; it reads the bank at the first MIDI
event and frees it after 30 s with no client and no sound, as the Windows 98
synthesizer holds its sample set only while the device is open. Admission
compares the resident need (file size + 384 bytes per preset region + 64 per
preset + 16 MiB headroom; the `_Static_assert`s in `midi_synth.c` keep the
estimate above TinySoundFont's structures) with free memory. Without a user
choice the bundled bank follows the former Win32 rule (`wa_bank_full`): the
full FluidR3 GM with at least 384 MiB installed and 224 MiB free, else the
reduced FluidR3_Ciuki; a resident default is kept so its own memory use
cannot flip the choice. The worker blocks in the kernel (`POLL` with
`wait_ms` up to 1 s) between events, so an idle synthesizer costs one
settings read a second, not a polling loop.

**SoundFont trust boundary** (`apps/desktop/soundfont.c`). Nothing reaches
TinySoundFont before the 2.01 rules above pass: RIFF/sfbk and the RIFF size,
the fixed list and pdta order, chunk bounds and padding, ifil, a single smpl,
record widths and counts (at most 65,536 per table), monotonic bag indices
whose terminal values match, instrument/sample references, sample ranges,
sample types (ROM types rejected: there is no sound ROM), a non-zero rate,
192 MB total and 131,072 expanded regions. The same checks run on the file
(probe: only headers, INFO and pdta are read) and on the loaded copy.
Decisions where the specification allows a choice:

| Case | Specification | CiukiOS |
| --- | --- | --- |
| INAM missing or unterminated | ignore the field | accepted; the file name is shown |
| unknown INFO sub-chunk | ignore | ignored |
| unknown sdta/pdta sub-chunk, extra LIST | structural error | rejected |
| unknown generator | ignore the generator | ignored (TinySoundFont skips it) |
| zero sample rate | illegal; use a practical value | rejected: the bank is used read-only in place |
| originalPitch 128-255 | use 60 | TinySoundFont patched to use 60 |
| loop points outside the sample | must lie in the sample data | must lie inside smpl; TinySoundFont disables a loop that is not inside the sample (patched) |
| ROM sample types | need irom | rejected (no ROM) |

**Storage and settings.** System banks: `/system/SoundFonts` (the image's
FluidR3 banks moved there from `/WINDOWS/SYSTEM`, now only a compatibility
read location: listed, never written, never removed, a same-named copy is
not listed twice). Per-user banks and the user's choice (`midi.cfg`: bank
path, master gain, reverb, chorus) live in the profile's
`Application Data/SoundFonts`. Installing for all users needs an
administrator; per-user installs do not. Installation streams the file in
64 KiB blocks to `<name>.part`, validates the copy, then renames it (never
replacing an installed bank); removing the chosen bank clears the choice.

**Control Panel > Multimedia > MIDI** (`apps/control/midisf.inc`): "Single
instrument (MIDI output)" (the preferred MIDI output, the same preference as
the Audio tab, as in the Resource Kit procedure), the SoundFont list (name
from INAM, size, presets from phdr, installed for, default), Add
SoundFont... (common file dialog, `*.sf2`; in place of Windows 98's Add New
Instrument..., which installs external instrument definitions), Remove, Set
as default, Play test (a short built-in GM phrase through the native MIDI
endpoint), the all-users checkbox (administrators), Reverb, Chorus and
Master gain. Every operation is a worker job; the synth picks changes up
within a second without a restart. Windows 98's "Custom configuration"
(MIDI Mapper channel schemes across several devices) is not reproduced:
CiukiOS has one synthesizer plus optional external UARTs, and the directive's
required list does not include channel schemes.

**Files and media**: `.rmi` is a MIDI Sequence (Music hands `.mid`/`.rmi` to
Media Player, whose MCI sequencer reads the RIFF RMID wrapper); `.sf2` is a
"SoundFont Bank" whose default action and context command "Install
SoundFont" open the MIDI tab, which asks before installing into the user's
folder.

## Changes to upstream code

TinySoundFont (`sdk/win32/audio/tsf/tsf.h`, MIT): (1) `GEN_UINT_ADD15` uses a
multiplication instead of shifting a negative value (undefined behaviour);
(2) region end, offset and loop points are clamped inside the sample data;
(3) originalPitch above 127 means key 60 (spec 7.10). All three are marked
`CiukiOS` in the file.

## Tests (host)

- `tests/host/audio/test_midisf.py` (in `tests/host/audio/run.sh`, group
  `midi-soundfont`; sanitized and plain): a 27-bank corpus (5 accepted, 22
  structurally unsound/oversized) where the file probe and the in-memory
  validation agree; truncation at every length; 3,000 random mutations
  through the validator and TinySoundFont under ASan; user/admin/compatibility
  catalogue, install/remove, default persistence and corrupt settings; the
  bundled default by memory; renderer sources, volume events, GM/GS resets,
  GM Master Volume, reload; 32-voice cap, stealing, CPU guard, effects tail.
  Route cases: a native MIDI stream (volume then copied bytes, no local FM
  while claimed, FM while paused, generation resend, bounded queue and
  sources, exclusive renderer), a DOS VM (MPU bytes, VM volume, reset,
  close) and Win32 `midiOut` reach the same service.
- `tests/host/dosvm_audio_test.inc` `test_sb_midi`: SB DSP 38h and UART mode
  reach the MIDI output (fails on the old code: no voice, no events).
- `tests/host/audio/audio_test.c` `test_security_mixer`: only the designated
  desktop claims; another handle's close keeps the renderer; the renderer's
  close returns clients to FM. `tests/host/security/policy_census.py` maps
  `MIXER_SYNTH_CONTROL`.
- `tests/host/desktop/files_ui_test.c`: `.rmi`/`.sf2` types, Install
  SoundFont on open and in the context menu, not on folders.
- `tests/host/l10n/control_l10n.c` + `tests/host/desktop/test_control_ui.py`
  (fx-cpui gate, both schemes and languages): the MIDI tab frames, zero model
  findings, Tab order list → Add SoundFont...
- `tests/host/abi_layout_test.c`: `MIXER_SYNTH_CONTROL`, `ciuki_synth_*`.

## QEMU and hardware evidence still needed

The lead runs these on an integrated image:

1. Boot smoke: the desktop log has `[desktop] worker role=midi`, and no
   `desktop: MIDI SoundFont ... unavailable` line on a machine with 256 MiB or
   more and the bundled banks in `/system/SoundFonts`.
2. Media Player plays a `.mid` and a `.rmi`: sound through the MIDI line
   (muting MIDI in Volume Control silences it); the worker's PCM stream shows
   up as one 22,050 Hz stream with source MIDI in the audio diagnostics.
3. A DOS game set to General MIDI on port 330h (and one using SB MIDI) plays
   wavetable music; the `[vm-audio] ... mpu ...` record still appears; muting
   the VM window silences its music.
4. Control Panel > Multimedia > MIDI: add a third-party `.sf2`, Set as
   default, Play test; the music of a running player switches bank within a
   second; Remove; the system FM fallback when the worker is killed.
5. On the 256 MiB qualified laptop: FluidR3_Ciuki is chosen, a 32-voice MIDI
   stays under the CPU guard (no audible dropouts; overrun counter in a
   diagnostic build only), and the bank is freed 30 s after the last client
   closes (free memory returns in Task Manager).
