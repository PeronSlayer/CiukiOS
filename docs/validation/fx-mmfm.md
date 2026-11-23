# Volume Control, Sound Recorder and Find Computer

## Research and implementation contract

The Windows 98 Resource Kit was read in place at the lead's read-only
`build/rskt`: `wrkc12_2.htm` (Recorder, compression, mixer input/output lines),
`wrkc15_3.htm` (NetBIOS broadcasts and LMHOSTS), and `wrkc18_3.htm` (browsing).
No book content is copied into the repository.

Primary references checked online:

- [Microsoft SysTray and SndVol32](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/systray-and-sndvol32): enumerate actual volume, mute and advanced controls; do not invent controls for an absent device.
- [Microsoft mixer controls](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/ns-mmeapi-mixercontrol) and [faders](https://learn.microsoft.com/en-us/windows/win32/multimedia/faders): hardware supplies bounds and capability; Bass and Treble are distinct faders.
- [Intel AC97 2.2 specification, section 5.7.3](https://www.alsa-project.org/files/pub/datasheets/intel/ac97r22.pdf): Bass occupies bits 11..8 and Treble bits 3..0; code 7 is neutral, 15 bypasses, and 0..14 span the tone range. Percentage 50 maps to neutral.
- [Linux v6.12 AC97 registers](https://raw.githubusercontent.com/torvalds/linux/v6.12/include/sound/ac97/regs.h): optional tone register 0x08 and reset capability bit 0x0004. Only codecs advertising tone support receive tone writes. Preserve unrelated bits and the original register for restoration.
- [ReactOS sndvol32 dialog source](https://github.com/reactos/reactos/blob/master/base/applications/sndvol32/dialog.c): retain line visibility preferences separately from audio levels; advanced controls depend on the driver's controls.
- [ReactOS sndrec32](https://github.com/reactos/reactos/blob/master/base/applications/sndrec32/sndrec32.cpp): its Audio Properties command launches the system multimedia property sheet; CiukiOS uses the existing Multimedia applet. Reviewed as an implementation comparison, not a Windows 98 specification. Wine 10.0 sndrec32 source URLs did not resolve; no behavior is attributed to unavailable source.
- [Microsoft standard clipboard formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats): CF_RIFF carries RIFF data; Recorder validates copied RIFF/WAVE before paste and also accepts its existing self-contained OLE sound. It avoids a second full WAV clipboard copy, preserving the existing 16 MiB aggregate budget.
- [Microsoft MS-CFB overview](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cfb/bc33425a-fbb9-4f73-911f-2662c7a14060): reuse the existing bounded WordPad reader to extract the audio stream of Copy Object, never its original source file. The full 60-second buffer is covered by a clipboard round trip.
- [RFC 1002](https://www.rfc-editor.org/rfc/rfc1002) and [Microsoft NetServerEnum](https://learn.microsoft.com/en-us/windows/win32/api/lmserver/nf-lmserver-netserverenum): existing Find Computer uses the provider browse list plus name lookup; Open targets the UNC provider.

Implementation choices: keep CiukiOS theme tokens and real toolkit dialogs;
EN/IT catalogs and distinct access keys; clipboard Insert shifts the suffix,
Mix saturates overlapping samples and extends the end when needed. Decode and
validate before editing; errors retain the document. Audio Properties opens
the existing Multimedia applet rather than a second store of device defaults.
Find Computer already exists in the integration base and must be verified,
not replaced by another discovery implementation.

Host evidence and remaining provider/guest qualification are recorded in
`build/codex/mmfm-report.md`.

## Implemented boundary

Properties changes visibility only after OK; Cancel retains the previous view.
Playback, Recording and Other keep separate masks while the window is open.
The device field names the primary mixer. The current line ABI has no mixer
identity selector, so the one-item device list is disabled; it never changes
playback defaults under the guise of selecting a mixer. Other opens the selected
advanced controls. Non-AC97 hardware does not gain invented tone controls.

Two appended line constants (Bass 7, Treble 8) retain the existing copied record.
The 64-byte desktop job packs both uniform levels without enlarging the worker
slot or losing master/recording/boost state. The worker saves actual quantized
levels in the existing profile/machine Source7/Source8 preferences. The AC97
implementation preserves the other nibble, saves the original register before a
posted write, replays the requested nibbles on master reapplication and restores
the original register on release. The test crosses the copied devctl authority,
worker and profile boundary. No panic path or vendored source is added.

The new Mixer dialogs have runtime bounds/text-width and full-dialog mnemonic
checks in both languages, in addition to the catalog check and Tab walk. The
new Recorder menus and fallback Help dialog are rendered in both languages.
Golden hashes are in `tests/host/desktop/test_accessories.py`; the existing Find
Computer fixture/hashes remain unchanged. Native-layout scanning finds no new
runtime path hit in this lane; its one unclassified hit is an existing
`scripts/test/disk_resize.py:1037` finding outside this change.
