# Mixed-mode CD audio acceptance

Directive: `docs/directives/fx-beta-acc-cdaudio.md`. This is a qualification
procedure, not a claim that B2 has passed on a drive or that music was heard.

## Research and implementation decision

Primary sources checked before implementation:

- [Microsoft MCI command strings](https://learn.microsoft.com/en-us/windows/win32/multimedia/mci-command-strings),
  [status](https://learn.microsoft.com/en-us/windows/win32/multimedia/status),
  [set](https://learn.microsoft.com/en-us/windows/win32/multimedia/set), and
  [multimedia reference](https://learn.microsoft.com/en-us/windows/win32/multimedia/multimedia-reference):
  query track count/type/start/length; use absolute MSF and track-relative TMSF.
- [MM_MCINOTIFY](https://learn.microsoft.com/en-us/windows/win32/multimedia/mm-mcinotify):
  pause preserves the pending notification; completion, stop, replacement and
  device failure have distinct outcomes, identified by device ID.
- [SFF-8020i, revision 2.6 proposed](https://www.jmargolin.com/project/SFF8020i.pdf),
  sections 10.8.7, 10.8.9, 10.8.15, 10.8.18 and 10.8.19: PAUSE/RESUME,
  PLAY AUDIO MSF, READ CD, subchannel position and TOC. READ CD transfers
  audio bytes; PLAY AUDIO uses drive output and does not prove a mixer stream.
  The first data track must never be submitted as CD-DA. End addresses are
  exclusive; absolute MSF adds 150 frames to LBA.
- [MMC-3 revision 10g](https://www.13thmonkey.org/documentation/SCSI/mmc3r10g.pdf)
  is the existing transport reference; retrieval timed out in this session.
  The directly readable SFF specification supports the command checks here.
- [QEMU 9.2 ATAPI source](https://github.com/qemu/qemu/blob/v9.2.0/hw/ide/atapi.c):
  the block-image backend supplies a data TOC and synthesizes raw data sectors.
  Loading a BIN as an ISO does not provide mixed-mode playback.
- [GNU CUE FILE reference](https://www.gnu.org/software/ccd2cue/manual/html_node/FILE-_0028CUE-Command_0029.html):
  BINARY specifies little-endian raw data, matching the authored S16LE samples.
  [GNU xorriso](https://www.gnu.org/software/xorriso/) does not write audio CDs;
  its data-only fixture backend cannot master this three-track medium.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc12_1.htm` (WDM CD
  digital streaming) and `wrkc12_5.htm`, “Correcting Problems with Playing or
  Hearing an Audio CD”: digital playback depends on drive support; check the
  separate CD Audio volume/mute path as well as data-disc access.

Repository comparison: `mcicd.c` already implements both paths and MCI time
conversion; `media_cd.c` dispatches versioned native requests; `optical_cd.c`
owns CDB encoding and generation checks. Existing `atapi_test.inc` exercises
actual native dispatch, packet bytes, track boundaries and stale generations.
Existing `cd_test.c` exercises production MCI and exact extracted samples.
The acceptance optical case and `media-cdaudio.exe` exercise data-only media.
Keep those predicates unchanged. Add a separate physical probe, authored media
and stronger PCM/effects evidence; do not infer audible music from API success.
Volume uses waveOut and the system CD Audio mixer, not an invented CD-specific
MCI_SETAUDIO extension (Microsoft documents that command for digitalvideo/VCR).

## Evidence boundaries

Host proof covers the production MCI/mixer with a modeled media boundary and,
separately, the production native dispatcher/ATAPI code with a packet device.
It cannot establish drive timing, analog cabling, physical removal or audibility.
The standard QEMU path remains the data-only negative/tray probe. A mixed-disc
physical run remains required. No original commercial media are prerequisites.

## Authored fixture and probe

Generate the mastering inputs from the repository root:

```sh
nice -n 19 python3 -B -m scripts.test.cdaudio_fixtures --out build/host/cdaudio-disc
```

`disc.cue` references `data.iso` (MODE1/2048) and `audio.bin` (S16LE stereo).
Track 1 has a readable README and 300 data sectors. Track 2 starts at LBA 450
after a stored 150-sector pregap. Track 3 starts at 1050; lead-out is 1650.
Both audio tracks last eight seconds, with different tones and distinct left
and right channels. `manifest.json` records file sizes/SHA-256 and each track's
PCM SHA-256. Use a CUE-aware mastering program, select these three tracks and
finalize the disc. Check the drive's resulting TOC against the manifest before
using it as evidence. Mastering and a readback on real media remain unverified.

The normal Win32 fixture packaging includes `cdaccept.exe`. The lead builds
the canonical image; launch `C:\System\Win32\Fixtures\cdaccept.exe` on it with
the authored disc inserted. Use a single optical drive, or make sure the first
enumerated optical drive contains the fixture. Close other CD players, title
CD handles and Files windows on the disc before this standalone probe; the
in-game coexistence check is a separate operator step. The worker performs track/type
queries, data-track refusal, TMSF seek/play, pause/resume, notify completion,
supersession and stop/abort; numeric MCI commands then seek/play the equivalent
absolute MSF range. A looping waveOut effects source runs concurrently, with
full/half/muted/restored waveOut volume. Finally it ejects the stopped medium,
queries absence and checks that play fails. It restores volume and closes all
sources; an API PASS explicitly still requires operator listening evidence.
The hidden notification window pumps messages independently of the device
worker. Host execution models notification delivery, not the guest window queue.

The existing emulated negative case is the exact supported QEMU command for
the lead (after a canonical build, free-memory check, no other guest running):

```sh
systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- \
  python3 scripts/test/run.py f5-core --case w32-cdaudio-qemu-t23
```

This case is a data-only refusal/tray check. There is no supported mixed-disc
QEMU command with this backend. Never count it as audible mixed-mode evidence.

## Physical and original-media operator plan

Record the image SHA-256, drive model/firmware and slot, sound device, disc
TOC/identity and provenance, selected path, volume/mute settings, exact title
edition and serial/disk log locations. Mark every row pass/fail/not_run and
record listening observations separately from API results. Private original
media identifiers and logs stay in `legacy/local/`; never publish disc content.

1. Run the authored probe with `[CiukiCDAudio] CDN=1` in `system.ini` (N is the
   optical slot). Save `[winmm] cdaudio slot=N path=digital reason=forced` and
   the probe's API result. Hear CD tone and effects together. Check the pause
   interval leaves effects sounding, track end stops only music, and neither
   stream clips or stutters. The short automatic volume changes exercise the
   calls; confirm sustained levels/mute manually in Volume Control as well.
2. Repeat with `CDN=2`. Require the analog path log and distinguish it from
   digital extraction: PLAY AUDIO/subchannel progression proves drive control,
   while the operator must hear the drive's audio through the machine's CD
   input routing. Check CD Audio and master mute/volume independently of Wave.
   A missing analog route is not an audible PASS even when commands succeed.
3. Restore `CDN=0` and run again to record automatic path selection. On a drive
   without extraction, record the reason for analog selection/fallback. A
   forced-digital failure must not silently pass via analog. Do not inject
   controller faults or conflate quarantine-message work with this exercise.
4. After the probe ejects, verify the desktop survives and the disc is absent.
   Close/reinsert the fixture and repeat; capture the new native media
   generation. With CD Player playing a long track, use the drive's normal
   eject button if the drive permits it. Require one failure notification,
   stopped CD output, continued effects/desktop and no replay of buffered
   music from the previous generation. If the drive prevents active ejection,
   record that subcase not_run and verify stop/eject/reinsert separately; never
   use an emergency mechanical eject during an active command.
5. During a shareware/demo game from `tests/dos-titles/games20.json`, play the
   authored CD in CD Player; hear game effects and CD music simultaneously.
   Check game interaction remains responsive through pause/resume/stop and
   CD Audio volume/mute. This qualifies coexistence; it does not prove that a
   particular edition issues CD commands. For a catalog game with an actual
   MSCDEX CD path, also capture its `source=cd`/generation/play/read records,
   with Wave effects records from the same VM and overlapping time interval.
   `source=wav`, OPL or an edition with no audio tracks cannot fill this row.
6. If original mixed-mode media later become available, record their TOC and
   query actual audio tracks in CD Player/the title before playing; do not
   assume tracks 2/3 or run the fixed-layout authored probe against them. Test
   per-track length/start, MSF/TMSF selection, normal end notification, stop,
   pause/resume, controls and media replacement while effects run. Keep this
   row not_run until the actual drive/disc and listening evidence exist. No
   commercial client is a prerequisite for the authored qualification.

No host digest or serial API PASS closes the physical audibility rows. The
lead must retain the B2 qualification gap until the required physical rows
pass, and record any unavailable original-media row explicitly as not_run.
