# DirectX extras validation (fx-dxextras)

Directive: [fx-dxextras](../directives/fx-dxextras.md). Base `c6f124bdd`,
branch `wt/dxextras`. Host evidence only: no QEMU, no image build. Recorded on
2026-12-09.

The work has three parts:

1. The Mach64 `glDrawBuffer` patch.
2. A free General MIDI collection for DirectMusic.
3. DirectX 8.1 as the declared level.

Commands and exit codes are in `build/codex/dxextras-report.md`.

## 1. Mach64: `glDrawBuffer` retargets the draw plane

### Sources

- **Mesa 7.11.2** ([archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
  already pinned; see [fx-mesamach64](fx-mesamach64.md)).
  - `src/mesa/drivers/dri/mach64/mach64_state.c` `mach64DDDrawBuffer` only
    switches the software fallback and calls `mach64CalcViewport`. It never
    changes `mmesa->drawOffset`/`drawPitch`, which
    `mach64_state.c:mach64UpdateClipping` and the `dst_off_pitch` emission
    use.
  - `savage/savagestate.c` `savageDDDrawBuffer` in the same release
    reassigns the draw offset and pitch for `BUFFER_FRONT_LEFT` and
    `BUFFER_BACK_LEFT`. It is the model.
- The driver was removed in Mesa 8.0
  ([release notes](https://docs.mesa3d.org/relnotes/8.0.html)), so no
  upstream fix exists.

### Change

The patch is numbered
`third_party/mesa-7.11.2/MACH64-0001-drawbuffer-retargets-draw-plane.patch`
(MIT, owner decision 2026-12-08 21:30).

- It assigns `drawOffset`/`drawPitch` from `mach64Screen->frontOffset`/
  `frontPitch` or `backOffset`/`backPitch` in the two cases.
- Its SHA-256 is in `MACH64-SHA256SUMS`, and it is listed in the "Changes to
  upstream code" table of [fx-mesamach64](fx-mesamach64.md).
- `tests/host/test_mesa_mach64.py` `check_upstream()` checks it:
  - it verifies the 28 archive hashes and the patch hash;
  - it reverse-applies the patch (`patch -R --fuzz=0`) on a copy and gets
    the archive's `mach64_state.c` back.

### Evidence

- `tests.host.win32.d3d9.build --driver mach64 --version 7` before the
  patch: `draw plane offset=bf000 expected=97000`, exit 1. After: PASS,
  exit 0.
- `mesa_mach64_test.c` draws with `glDrawBuffer(GL_FRONT)` and then
  `GL_BACK`. In both sessions, `dst_off_pitch` names the front plane and
  then the back plane.

## 2. Free General MIDI collection for DirectMusic

### Sources

- **Fluid (R3) SoundFont 3.1**, Frank Wen, MIT, from Debian's
  [fluid-soundfont_3.1.orig.tar.gz](https://deb.debian.org/debian/pool/main/f/fluid-soundfont/fluid-soundfont_3.1.orig.tar.gz)
  (SHA-256 `2621acaa…0343`). The archive is already pinned by
  `assets/audio/soundfonts/inventory.json`, and the provenance is recorded
  in `third_party/audio/fluidr3-dls/`.
- [SoundFont 2.01 specification](https://github.com/bradhowes/SF2Lib/blob/main/SoundFont%20Spec%202.01.pdf):
  - generators (8.1.2–8.1.3);
  - preset/instrument layering (9.4–9.5);
  - sample links (7.10).
- DLS Level 1/2 structure, as Wine 10.0 implements it:
  - `include/dls1.h`, `dls2.h`, `dmdls.h`;
  - `dlls/dmusic/collection.c`, `instrument.c`, `wave.c`.

  The rules relied on:
  - `parse_rgn_chunk` requires an exact 12-byte `rgnh`;
  - `parse_lart_list` parses `art1` only;
  - `ptbl` cues are offsets from the start of the `wvpl` data;
  - `MIDILOCALE2Patch` builds the patch number.
- Wine 10.0 `dlls/dmsynth/synth.c`
  ([upstream](https://github.com/wine-mirror/wine/blob/master/dlls/dmsynth/synth.c)) on bundled
  FluidSynth 2.3.6:
  - `find_region` plays the first matching region only;
  - `wsmp` `lAttenuation` is not applied;
  - the default connections are set first, then the instrument and region
    articulations;
  - loop types map FORWARD → LOOP_DURING_RELEASE and
    RELEASE → LOOP_UNTIL_RELEASE.

  FluidSynth `sfloader/fluid_defsfont.c` applies `EMU_ATTENUATION_FACTOR`
  0.4 to initial attenuation.
- Wine 10.0 `dlls/dmloader/loader.c` `get_default_gm_path`:
  - `GUID_DefaultGMCollection` resolves through
    `HKLM\Software\Microsoft\DirectMusic` `GMFilePath`;
  - the DirectX redistributable's INF writes that value as REG_SZ under the
    system drivers directory (key name only; Microsoft's `gm.dls` is never
    used or redistributed).
- [Windows driver docs: MIDI and DirectMusic components](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/midi-and-directmusic-components)
  (the GM collection's role).

### Why DLS, not the SF2 bank directly

Wine 10.0's dmusic accepts an SF2 file as a collection. Its SF2 path has two
problems:

- it ignores articulations and `shdr` loops (every sample loops);
- `wave_create_from_soundfont` sets the data size to the sample count as
  bytes, so only half of each 16-bit sample plays.

A DLS file avoids both problems.

### Decisions (implemented; open to the lead's review)

1. **Location.**
   - The file is `/system/SoundFonts/FluidR3_Ciuki.dls`
     (`C:\System\SoundFonts\FluidR3_Ciuki.dls`), beside the SoundFont
     banks, not `C:\WINDOWS\SYSTEM32\DRIVERS\gm.dls`.
   - `GMFilePath` names it:
     - `W32_DX_GM_COLLECTION_PATH` in `sdk/win32/include/w32/dxlevel.h`;
     - `apps/w32srv/defaults.c` `dmusic_gm_install`, a component marker
       `Software\CiukiOS\Components\DirectMusicGM` that is written once;
       an application's own value is kept.
   - `scripts/build_image.py` checks that the staged path equals the
     header's path.
2. **Container.** DLS Level 1 (12-byte `rgnh`, `art1`), because Wine
   ignores Level 2 `lar2`/`art2`. The Level 2 destinations dmsynth renders
   are carried as `art1` connections: EG delay/hold, vibrato, filter and
   sends.
3. **Mono mix.** A stereo pair becomes one mono wave, (L+R)/2 at pan 0,
   because dmsynth plays one region per note.
   - Stereo pairs are matched by SF2 sample type: 4 = left, 2 = right.
     Ranges must be equal, and `sampleLink` must match or be zero (it is
     zero throughout FluidR3).
   - 5902 zone pairs were merged into 485 mixed waves.
4. **Overlaps.** Overlapping zones become disjoint regions owned by the
   first zone in SF2 order. 1781 zones were dropped.
5. **Attenuation.** Initial attenuation is baked into the PCM with the EMU
   0.4 factor, because dmsynth ignores `lAttenuation`.
6. **Sustain.** It uses the DLS 96 dB mapping. Wine converts the DLS
   percentage back with a 100 dB range, so sustain is about 4 % off what
   FluidSynth gets from the SF2.
7. **Not carried, counted in `dls.json`:**
   - SF2 modulators (746);
   - `scaleTuning` ≠ 100 (35 zones);
   - melodic banks other than 0 still meet Wine's bank-select mapping as
     upstream implements it.
8. **Size.** 21,279,316 bytes on the image (budget 32 MiB). Wine's dmusic
   reads every wave into memory when the collection loads, so a
   DirectMusic process also holds about 21 MB.

### Measurements

`dls.json`, recipe `sf2-dls1-firstmatch-monomix-v1`:

- 189 instruments: 128 bank-0 GM programs and 31 drum kits, including the
  GM standard kit;
- 9229 regions, 1218 waves, 6479 loops;
- output SHA-256 `31e6a1cc…77c6`.

`sf2dls.py --check` reproduces the bytes.

### Evidence

**Structure.** `tests/host/test_gm_collection.py` is an independent offline
reader. It checks:

- the RIFF layout, the exact `ptbl` offsets, and 18-byte PCM
  `WAVEFORMATEX` waves;
- 12-byte `rgnh` and `art1` in every region;
- disjoint regions per instrument, `wlnk` indices, and loops inside their
  waves;
- bank 0 programs 0–127 and the drum kit at `F_INSTRUMENT_DRUMS`/0;
- the hash, the size, and the MIT/Frank Wen record.

**Runtime.** `tests/host/win32/dx81/test_dx81.py`
`test_h1_directmusic_plays_midi_with_the_gm_collection` runs
`dmusic_probe.c` as an i386 PE on the H1 runtime. It uses:

- game-exec worker threads;
- the w32srv registry seeded by this tree's defaults;
- the CiukiOS audio path model `tests/host/win32/audio/h1_audio.c`;
- the img53L core/staged/upper/Wine 9 providers.

The probe runs these steps:

1. It asks the loader for `GUID_DefaultGMCollection` and gets S_OK. The
   enumeration finds 189 instruments, 128 in bank 0, and 31 drum kits.
2. It writes a Standard MIDI File (program 1, C4 and C5 for one second),
   loads it by full path as a segment, and connects it with
   `GUID_ConnectToDLSCollection`.
3. It calls `InitAudio` with the shared stereo-plus-reverb path, then
   `Segment8::Download` (dmsynth `Download` of the instrument),
   `PlaySegmentEx`, `StopEx`, `Unload` and `CloseDown`. Each returns S_OK.
4. The audio model reports `/dev/audio` opened and nonzero PCM written.

Negative control: the same runtime without the file answers
`DMUS_E_LOADER_FAILEDOPEN` (0x88781186), and no nonzero PCM is written.

### Upstream Wine 10.0 behaviour found (recorded, not CiukiOS defects)

- **MIDI from memory fails.** A MIDI file given as `DMUS_OBJ_MEMORY` gives
  `DMUS_E_UNSUPPORTED_STREAM`.
  - `dmloader/loaderstream.c` `IDirectMusicLoaderResourceStream_IStream_Read`
    returns E_FAIL for a read past the end.
  - `dmime/midi.c` `midi_parser_parse` probes for another `MTrk` at end of
    file and treats that failure as an error.
  - The file stream returns S_FALSE there, so loading by file name works.
- **IsPlaying is a stub.** `IDirectMusicPerformance::IsPlaying` always
  answers S_FALSE.
- **MIDI bands need an explicit connection.** A MIDI segment's band
  instruments download only after `GUID_ConnectToDLSCollection`.
  - `dmime/midi.c` creates bands without a collection.
  - `dmusic/band.c` `band_Download` skips instruments without one.
  - Whether native DirectMusic connects the default collection by itself
    was not verified here.
- **CloseDown leaves ports open.** `IDirectMusicPerformance::CloseDown` is
  a semi-stub. The ports, and so the synth sink thread, are released only
  in the performance's final `Release` (`channel_block_free`).

### CiukiOS defect found: DirectSound notification positions (decision for the lead)

- **The cap.** `sdk/win32/audio/dsound.c` `notifications()` refuses more
  than `WA_NOTIFICATIONS` (64, `sdk/win32/audio/audio.h`) positions,
  counted across all buffers of the process. It returns DSERR_INVALIDPARAM.
- **What allows more.** `dsound.h` allows `DSBNOTIFICATIONS_MAX` = 100000
  (Wine `include/dsound.h:308`), and Wine's own dsound has no cap
  (`dlls/dsound/buffer.c` `IDirectSoundNotifyImpl_SetNotificationPositions`).
- **What dmsynth asks for.** Wine 10.0 dmsynth's sink
  (`dlls/dmsynth/synthsink.c`, `BUFFER_SUBDIVISIONS 100`) sets 100
  positions on its `DSBCAPS_CTRLPOSITIONNOTIFY` buffer.
- **Measured.** With the same probe: 64 positions → S_OK; 100 positions →
  0x80070057.
- **Consequence.** Every DirectMusic performance on CiukiOS:
  - renders only the first 1/100 of the sink buffer;
  - repeats it through the looping buffer;
  - never reaches the next render;
  - cannot be released: performance `Release` → port `Release` →
    `synth_sink_deactivate` → `synth_sink_wait_play_end` waits forever for
    a notification.

  Observed: nonzero PCM kept flowing after `CloseDown`, and the process
  hung in `Release` until the 90 s bound killed it.
- **Test state.** `dmusic_probe.c` leaves the performance to `ExitProcess`
  when the positions are refused.
  `test_h1_dsound_accepts_the_synth_sink_notifications` is marked
  `expectedFailure` until the audio engine accepts the sink's positions.
- **Not fixed here.** The cap is part of the f5-12a mixer engine design
  (per-source notification arrays and the shared callback queue). Changing
  it is outside this directive.

## 3. DirectX 8.1 declared

### Sources

- **Version.** The DirectX 8.1 redistributable for Windows 98/ME/2000
  ([DX81Redist.exe](http://web.archive.org/web/2005id_/http://download.microsoft.com/download/whistler/Update/8.1/W982KMeXP/EN-US/DX81Redist.exe))
  `DirectX.cab` `dxver.inf` writes `HKLM\Software\Microsoft\DirectX`
  `Version` = `4.08.01.0881`. Windows XP's in-box 8.1 is `.0810`.
- **DirectXSetupGetVersion.**
  [DirectSetup reference](https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/dsetup_5prk.htm):
  the version word is `0x00040008` and the revision is
  `(release << 16) | build`, which is `0x00010371`.
- **File versions.**
  [DirectX file version numbers](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/directx-file-version-numbers).
- The extracted INF files were deleted after reading. Only key names and
  version strings are cited.

### Change

- `sdk/win32/include/w32/dxlevel.h` declares:
  - 4.8.1.881 and `W32_DX_VERSION_STRING` `"4.08.01.0881"`;
  - `W32_DX_INSTALLED_LEVEL` 8;
  - the new `W32_DX_SETUP_REVISION`
    `(W32_DX_VERSION_BUILD << 16) | W32_DX_VERSION_REVISION`.
- Consumers derive from the header:
  - `sdk/win32/upper/dsetup.c` `DirectXSetupGetVersion`;
  - the registry Version and InstalledVersion (`apps/w32srv`);
  - the builtins' version resources (`scripts/win32/dx_level.py`);
  - the DirectSetup adapter test;
  - `test_upper_dlls.py`, which reads `dx_level.level()` instead of
    hardcoded 4.7.0.716.
- `tests/host/abi_layout_test.c` pins the header's constants.
- InstalledVersion keeps the major only (`00 00 00 08 00 00 00 00`). No
  source found gives the minor byte.

### Evidence

`tests/host/win32/installers/test_dxredist.py`
`test_directx_81_declared_and_setup_not_offered`:

- the natively compiled `dsetup.c` answers (0x00040008, 0x00010371);
- under the documented `(version, revision)` comparison, a setup carrying
  DirectX 8.1 (GTA III's DX81Redist) or 7.0a does not offer its installer;
  under the former 7.0a declaration the 8.1 installer was offered;
- the diablo-shareware fixture records `already-installed-4.08.01.0881`;
- dxredist still installs only helper DLLs (existing tests).

The builtins' recorded hashes and the dsetup PE hash change with the
version resource. The lead must re-record them on the canonical build.
