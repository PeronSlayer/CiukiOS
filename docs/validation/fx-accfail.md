# fx-accfail: four blocking acc-t23 cases (Shadow Warrior, Raptor, Quake and Keen 4 installers)

Directive: `docs/directives/fx-accfail.md`. Evidence read on 2026-11-26: the
runs in `build/codex/evidence-accfail/` (images cf258810 and 5cfff0de), the
other runs of the same acceptance pass kept beside them, and the older runs
of the same titles kept by the lead (builds 04876b55 of 2026-11-05 and
7d48c55f of 2026-11-11). No QEMU was run for this record; every statement
about guest behaviour comes from those serial logs, result records and
screens. The QEMU runs still owed are listed at the end.

## Sources

- Windows 98 Resource Kit, chapter 25 (owner's copy, `wrkc25_3.htm`):
  "If you run a game that uses graphics modes, and Windows 98 fails to run it
  in a full screen, press ALT+ENTER", and the Screen tab Usage setting
  "Full-screen" to run a game full screen every time; `wrkc25_1.htm`: video
  mode applications can run "in a window rather than in a full screen". Full
  screen follows the use of a graphics mode or the user's Usage setting.
  Nothing there ties it to a program asking the video BIOS what it offers.
- 3D Realms, Shadow Warrior DOS source, `GAME.C`, `InitGame`
  (https://raw.githubusercontent.com/commercial-game-sources/shadow_warrior/master/source/GAME.C,
  read 2026-11-26): `initengine`, `inittimer`, `CON_InitConsole`,
  `CDAudio_Init`, `InitFX`, `InitPalette`, then `LoadImages`, `LoadLevel`,
  `SetupPreCache`, `DoTheCache` with `AnimateCacheCursor` printing "Loading
  sound and graphics" in text mode, and only then `getvalidvesamodes();
  Set_GameMode(); GraphicsMode = TRUE;`. `LogoLevel` (the 3D Realms logo)
  runs afterwards from `GameIntro`. The game is in text mode for its whole
  load and enumerates VESA immediately before its first mode set.
- id Software, Quake DOS video code, `vid_ext.c` `VID_InitExtra` and
  `VID_ExtraGetModeInfo`
  (https://github.com/id-Software/Quake/blob/master/WinQuake/vid_ext.c, as
  recorded in `docs/validation/fx-dosvideo.md`): 4F00h, then 4F01h for every
  listed mode and a DPMI mapping of the linear buffer, before any 4F02h.
- VESA VBE 3.0, functions 00h, 01h and 02h
  (https://www.sra.uni-hannover.de/Lehre/SS21/V_BSB/doc/vbe3.pdf, as recorded
  in `docs/validation/fx-dosvideo.md`): 00h and 01h return information and
  do not change the video mode; 02h sets it. ModeInfoBlock fields used below:
  ModeAttributes D7 (linear buffer) and D8-D12, NumberOfImagePages,
  PhysBasePtr, MaxPixelClock.

## The three timeouts of image cf258810 (runs 4250498b, 34d81fbc, e8ce84c9)

All three serial logs end at the same record, about 21 s of guest time after
boot: `[audio] transport start ... task=startup-log`. No line follows for the
remaining ten minutes and the desktop clock in the failure screen still shows
the minute of the boot. This is the device-work stall of image cf258810 that
commit f4bbc2f29 (fx-irqstall) fixed; that commit is an ancestor of the build
of image 5cfff0de (2357bc180), on which all four cases went past this point.
Nothing more is owed for these three runs.

## Shadow Warrior (run 147d7bad, image 5cfff0de): the system misbehaved

The `graphics` step matched `[dosvm] fullscreen_request vm=1 generation=9495
mode=3`: a full-screen entry in BIOS text mode, left again in the same
millisecond (`fullscreen=0 ... cause=request`). The scripted keys were then
sent while the game was still loading in its text screen, and the gameplay
frame is the 3D Realms logo, which the game reached 56 s of guest time later
through a second entry, again `mode=3`, followed by its mode 13h set.

Neither entry was made by the DOS Box, and neither carries a VESA mode set
(no `fullscreen_mode` record with a VBE number; the only mode set is the BIOS
13h that follows the second). On the same image Duke Nukem 3D and
Raptor show `dosbox: fullscreen auto ... usage=graphics graphics=1
result=entered` beside their request (`mode=19`); the Shadow Warrior log has
no such line for either request. The only other entry in the kernel is the
one fx-dosvideo added on 2026-11-16 (a7df6bae6) in `vbe_bios`: a VBE 4F00h,
or 4F01h for a VESA mode, from a focused window entered full screen before
answering. With the default usage "full screen for graphics" the DOS Box then
left at once because the guest was not in a graphics mode. The older runs of
the same title (builds 04876b55 and 7d48c55f, before that change) show one
request, `mode=19`, at the game's mode set, and the reviewed recipe of
2026-11-08 was recorded against that behaviour.

Decision: the information calls no longer take the screen. A window that
full screen would admit (`dosvm_fullscreen_admissible`: the refusals of
`dosvm_fullscreen_enter` without its transaction) is answered with the
inventory of that full screen: 4F00h lists the firmware mode numbers, 4F01h
describes each mode from the loader's copy of the firmware mode table
(linear buffer from its `linear` flag, image pages bounded by the adapter's
memory, VBE 3.0 attribute bits D8-D12 clear, pixel clock limit unbounded as
before for a mode without custom timings), and 4F0Ah returns the
protected-mode table as it did while discovery held the screen. The first
4F02h for a VESA mode enters full screen as before; a BIOS graphics mode is
taken full screen by the DOS Box as before. A window that full screen would
not admit (not focused, another VM owns the screen, a power transition, an
earlier refusal) keeps the VGA-only inventory.

This reverses one statement of fx-dosvideo ("VESA discovery is itself a
request for the real adapter"). Its reason, that Quake enumerates once before
any mode set, is kept: the answer given ahead is the inventory the game uses
after the entry. The host test compares the two answers field by field.

What the windowed answer cannot know without the firmware call: the VBE 3.0
attribute bits D8-D12 (double scan, interlace, triple buffering, stereo, dual
display start), the firmware's MaxPixelClock, and ModeAttributes D5. A mode
set with custom CRTC timings is still validated against the firmware at the
set, so the unbounded limit is not trusted there.

## Raptor (run 63b3d736, image 5cfff0de): the reviewed expectation is not reproducible

The entry barrier of the reviewed recipe matched (the HUD strip
`[608,0,32,400]`, hash bd548f01) and the DOS Box had entered full screen by
itself in mode 13h. The `gameplay` step then waits ten host seconds and
hashes the same strip, expecting 60aa3df4; it read 642e41ce. The frame is
normal flight. The strip holds the right edge of the scrolling terrain and
the shield bar, so its content ten host seconds after the level starts
depends on how much guest time those ten seconds are. The guest/host rate of
the runs of this one acceptance pass was 0.44 (Shadow Warrior), 0.66 (Raptor)
and 0.74 (Keen 4 installer). The same failure is in the lead's log of image
d23a3dd3 (2026-11-16). The candidate in `tests/dos-titles/gameplay/raptor.json`
(fx-accdos53L, `verified: false`) keeps the entry-barrier frame itself as the
gameplay checkpoint (`"checkpoint": true`), which does not depend on the
rate. It needs the lead's exploration, review and promotion.

## Quake installer (run 1541faa8, image 5cfff0de): a barrier fired during the extraction

Step `original-installer-7` (Y: De-ICE copies the parts, then the LHA
self-extractor runs) settled as `idle` after 62 s, about 3 s of guest time
after `ID1/PAK0.PAK` began; that file took 67 s of guest time in all, and
the script pressed the keys meant for the game while it was extracted. The
`idle` settle needs the last two perf records to show a guest waiting for
input and a screen unchanged for three host seconds. Both held in the middle
of the extraction: LHA polls the keyboard (`idle_16=2` and `idle_16=3` in the
two records) and its progress dots paused.

Two things are new against the image the plan was promoted on:

- The guest runs at about 0.45 of host time in this run, so three host
  seconds are 1.3 s of guest time.
- The DOS VM's reads of drive C: stall: 75 reads of at most 4 KiB held the
  volume for 150-250 ms each, blocked in the device (`vfs_hold ... task=dosvm
  op=read ... blocked_ms=`), 13.4 s in total; Shadow Warrior's load on the
  same image has 55 (10.2 s), Duke Nukem 3D 15. The logs of builds 04876b55
  and 7d48c55f carry the same record for other tasks and none for the DOS
  VM. The journal drains (`lazy-run`, about 1.8 s per 3 MiB) are the same in
  the old and the new logs.

The stalled reads are a system finding that this lane could not attribute
without a measurement under QEMU; see the open items. The barrier itself is
an expectation that the extraction no longer satisfies and needs the lead's
recalibration at that step.

## Keen 4 installer (run c0328c5b, image 5cfff0de): a host-time limit in a phase that runs at 0.09 of host time

Only step `sound-setup-4` failed (Enter at "Ready - Press a Key", then a
screen quiet for five seconds within 120 host seconds). The id intro that
follows polls the VGA status port: about 21 000 trapped reads of 3DAh per
perf record, 36 µs of guest time each. Guest time advanced 11.2 s in the
120.8 host seconds of the step, a rate of 0.09, so the limit expired during
the intro. The next step's Enter dismissed the intro and every later step
passed, including the orderly EXIT. The run of build 7d48c55f (2026-11-11)
failed at the same step with the same numbers (16 900 reads per record,
31 µs each), so this is not a regression of the last two images.

The acceptance runner measures step timeouts in guest time since fx-accsleep;
the installer settles of `dos_calibrate.py` still measure theirs in host
time. The step needs the lead's recalibration; the time base of the settles
is a decision for the lead.

## Verification on the host

`scripts/test/host_kernel_tests.sh --dosvm-dosvideo` covers the change
(`tests/host/dosvm_dosvideo_test.inc`): a focused window's 4F00h and 4F01h
leave the VM windowed with no display transaction and no firmware call, list
the firmware mode numbers, describe every mode and allow Quake's mapping
before a mode set; a second enumeration followed by BIOS mode 13h and mode 3
still transfers nothing; the first VESA 4F02h enters full screen; and the
answers given ahead equal the full-screen answers in layout, memory model,
image pages, linear buffer and pitches. The same test run against the
previous `dosvm_vga_vbe.c` fails at the first of these checks.

## QEMU runs owed (lead)

- `scripts/test/acceptance.sh --case acc-dos-shadowwarrior` on the next
  image: the first `fullscreen_request` must be `mode=19` with the DOS Box's
  `fullscreen auto` line beside it.
- `--case acc-dos-quake`: on image 5cfff0de this case's request is the
  kernel's entry at Quake's enumeration (run 34535b81: `mode=3`, no DOS Box
  line, then `fullscreen_mode ... mode=19`). It will now be the DOS Box's
  entry at the mode 13h set, as when its recipe was reviewed on 2026-11-08.
- `--case acc-dos-games --case acc-dos-duke3d`: usage "full" holds the screen
  before any VBE call (run 258b4eb1), and Duke Nukem 3D makes no VBE call
  before mode 13h; both guard the unchanged paths. `--case acc-install-quake`
  after its recalibration.
- The recalibrations named in the lane report for Raptor, the Quake
  installer and the Keen 4 installer.
