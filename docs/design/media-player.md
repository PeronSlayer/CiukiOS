# Native Media Player (fx-mplayer)

Research checked 2026-10-29 before implementation:

- Windows 98 Resource Kit, local read-only `build/rskt/wrkc12_2.htm`
  (Recording, Editing, and Playing Audio), `wrkc12_3.htm` (video), and
  `wrkc12_5.htm` (MIDI Sequencer and CD Audio in the Device menu). The
  original text describes MCI, MIDI streams, FM/wavetable synthesis and OLE
  copying/linking. It refers detailed Media Player operation to Windows Help;
  it does not specify every selection-bar interaction. The directive supplies
  the required Mark In/Out, Scale and auto rewind/repeat controls.
- [Microsoft MCI device types](https://learn.microsoft.com/en-us/windows/win32/multimedia/device-types):
  sequencer, waveaudio and cdaudio have device-specific command sets;
  [MCIAVI](https://learn.microsoft.com/en-us/windows/win32/multimedia/mciavi)
  handles AVI and prioritises uninterrupted audio over video frames, with a
  stated synchronisation tolerance of 1/30 second.
- [MCI PLAY](https://learn.microsoft.com/en-us/windows/win32/multimedia/mci-play):
  FROM/TO delimit playback in the selected time format. AVI uses integral
  frame positions; changing the displayed scale must not round the selection.
- [Shell clipboard formats](https://learn.microsoft.com/en-us/windows/win32/shell/clipboard):
  CF_HDROP is a DROPFILES header followed by a double-NUL-terminated file list.
  A reference is not an embedded media object.

Repository comparison and implementation decision: Music Player's native
PCM decoder is separate from WinMM. MCI already owns the sequencer tempo
map, SoundFont renderer, AVI codec/ACM chain, audio clock and optical device
capabilities. Add `/Programs/mplayer` and a private, per-instance PE broker
on that path instead of duplicating those engines. Native spawn already
accepts PE images and inherited native channel descriptors. The broker runs
USER dispatch on its owner thread so AVI windows retain thread ownership;
a blocking receiver posts one bounded command at a time. No kernel ABI is
needed. Channels carry explicit versioned private records, never pointers.

Selections are in milliseconds for MIDI/WAV, frames for AVI and milliseconds
for CD (track scale maps to actual track starts). Mark Out is inclusive for
AVI, matching MCIAVI. Time display is presentation only. The native front
end observes progress only during playback. The broker's dedicated WinMM
workers are gated while paused/stopped; ordinary WinMM applications keep
existing behaviour. Missing SoundFonts select the existing kernel FM MIDI
port, not another synthesizer implementation. Partial native MIDI writes
retain their unsent bytes and the sequencer cursor; EAGAIN retries on the
next active mixer turn without duplicating or dropping a note.

WordPad's `ole.c` is an OLE compound-file *reader*, not an OLE object insertion
host. Copy Object therefore publishes a Unicode CF_HDROP reference and a
private versioned reference carrying the original path and exact selection,
plus readable text for WordPad's existing paste path. Clipboard bytes are
owned by the desktop store and survive closing Media Player. No OLE package
support or embedded-clip fidelity is claimed by this fallback.

The pre-change MCIAVI implementation serviced audio first but chose video
from wall time. It now uses waveOut consumed samples while audio is present,
holds on an underrun, continues from the audible endpoint for a short
soundtrack, and skips late video frames. Host fixtures and
clock checks establish functional behaviour; the 320x240 Cinepak/15 fps
Pentium III throughput requirement still requires lead runtime qualification.


Additional implementation research:
[Microsoft BITMAPINFOHEADER](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-bitmapinfoheader)
defines BI_RGB, signed height/orientation, DWORD-aligned stride, optional zero
biSizeImage and indexed colour tables. The existing AVI getter always asked
ICLocate for a decoder and rejected uncompressed streams. It now reads BI_RGB
8/16/24/32 frames directly after validating planes, geometry, palette extent,
stride and frame extent. No codec is added or vendored; the existing 16 MiB
frame allocation bound remains. Delta-coded compressed streams still replay
required preceding frames for an exact seek.

Private records carry at most 223 UTF-8 path bytes; the UI rejects larger
paths explicitly. Frame endpoints are inclusive for AVI; millisecond OUT
endpoints for MIDI/WAV/CD are exclusive. Track scale uses MCI's absolute
track starts, including the CD lead-in offset. WordPad receives the readable
Unicode reference through its existing text paste path; Files receives
CF_HDROP. The private reference preserves the exact original selection.

Verification uses `nice -n 19 python3 -B -m unittest tests.host.test_mplayer`.
The suite generates SMF/RMID, a small SoundFont, MSRLE, BI_RGB, Cinepak and
PCM/CD fixtures locally. It exercises production MCI/session code, real
SoundFont rendering, native FM dispatch, clipboard store ownership after
producer disconnect, and the sleeping broker queue. ASan/UBSan and leak
detection remain enabled. The sandbox currently prevents LeakSanitizer's
ptrace-based final scan; this is a failing qualification result, not a waived
check. The lead must rerun the suite in an environment supporting that scan.

The existing MCIAVI pinned trace changes only six owner/notification clock
stamps by +20 ms: the following MCIWnd playback starts after the previous
clip's audible tail. Commands, status values, frame hashes and PCM oracles
are unchanged. MCI sequencer and CD traces remain byte-identical.

## fx-shotfix1 item 3: keyboard menus

`tests/host/desktop/mplayer_test.c` drives the real `apps/mplayer/main.c` UI with stubbed window and broker calls: F10,
Alt+letter for each menu, a lone Alt tap, arrows and Enter, Escape and Ctrl+O, with and without a focused control. The
toolkit path passes; the QEMU observation is therefore not a menu-table defect of the player (see the fx-shotfix1 report).
