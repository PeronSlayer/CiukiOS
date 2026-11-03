# fx-os-recorder: open and convert ordinary game WAV files

- **Written:** 2026-11-03 23:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-recorder`, branch `wt/fx-os-recorder` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 12, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 12: open and convert ordinary game WAV files

**Inventory rows:** MM-7; AX-9 for Sound Recorder only. **Verified state:** substantive partial.

**Evidence:** `apps/accessories/recorder.c:81` writes only 48 kHz stereo 16-bit PCM; `:98` requires a rigid 44-byte layout with the expected fmt/data order, and `:168` advertises only that input format. Thus ordinary 11.025/22.05/44.1 kHz, mono or 8-bit game WAV assets cannot be opened here even though the OS can play broader formats. `tests/host/desktop/recorder_test.c:71` tests the native recorder's own round trip, not a varied WAV corpus. `docs/design/g22-multimedia.md:96` defines the bounded recorder, and the current inventory explicitly retains broader file-format limits. The later fx-w32audio/fx-mplayer reports concern Windows audio/player paths; neither establishes broader native Recorder input/save conversion.

**Implement:** accept valid RIFF/WAVE PCM files across common mono/stereo, 8/16-bit rates, including legal extra chunks and padding. Convert into the existing bounded editing/capture representation with explicit duration admission. Add format/rate/channel selection for Save As and make displayed properties reflect the actual file. Reuse available codec/resampler services; this first scope requires PCM conversion, not a new compression-codec family, capture driver or DirectSound COM fix. Preserve atomic save and the unsaved-edit handshake.

**Windows behavior/source:** Resource Kit Ch. 12, “Recording, Editing, and Playing Audio” (`wrkc12_2.htm:58`) describes Sound Recorder format conversion, including a compression example. Microsoft's [WAVEFORMATEX](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/ns-mmeapi-waveformatex) defines common PCM rates, channel count and block alignment; the documented format-conversion workflow is broader than this directive's initial PCM subset.

**Host tests:** independently generated WAVs at 8/11.025/22.05/44.1/48 kHz, mono/stereo and 8/16-bit; reordered/extra chunks, odd padding, truncated data and incorrect block alignment. Compare decoded samples, conversion duration and resampling expectations; verify format-preserving Save As where possible, cancellation, oversized input, failed writes and dirty-state preservation. Extend the actual Recorder UI/model fixture and retain capture-backpressure tests.

**Size:** M. **Files/ownership:** `apps/accessories/recorder.c`, `recorder.h`, `recorder_main.c`, an accessory WAV import/conversion helper, `tests/host/desktop/recorder_test.c` and its runner. Reuse existing audio services without editing the device-selection owner’s Control Panel files.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-recorder-report.md`.
