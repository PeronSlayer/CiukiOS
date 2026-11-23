# fx-war2intro: the Warcraft II intro "at about 1 fps"

Research and host evidence of 2026-11-23 (17:16-19:00 CET), worktree
`wt/war2intro`. Host replay only; the confirmation on the trial machine
belongs to the lead.

## Result

The intro the owner watched is the Warcraft II **shareware demo v1.20**'s
intro movie, and that movie is authored as a narrated **slide show**. Its
picture changes 23 times in 110 seconds; between two images the screen is
meant to stay still. No CiukiOS change can make it move faster, and none of
the earlier Warcraft II directives could have changed it.

- The demo's own README (pinned package, `WAR2/README.TXT` line 176):
  "Watch a slide show version of the Intro movie."
- The movie (`DEMODATA/MUDDAT.CUD`) is a Smacker `SMK2` file: 320x200,
  1326 frames, frame-rate field -8333 (12.0 frames a second), 11025 Hz
  8-bit audio. Measured from its frame table (sizes less palette and audio
  chunks): 1293 frames carry a 4-12 byte video payload, every block
  unchanged; 33 frames carry an image: 19-23 (the "Six years have passed
  since the First War between man and orc..." card), 75-78, 86, 167, 279,
  327, 402, 489, 562, 632, 689, 767, 822, 868, 933, 952, 1000, 1018, 1063,
  1114, 1192, 1241, 1321-1324: 23 picture changes (two of them fades over
  five and four frames), 0.9 to 9.3 seconds apart at 12 fps, mostly 4-7 s.
- The trial's game is that demo: the window's PIT-read site record
  (`vm_perf_site ... pm=01f7:00242612 bytes=e6438b4508a36e112600eb00`, log
  line 19519) matches the pinned WAR2.EXE byte for byte at that address.
- The owner pressed Esc 11.5 s after the intro's first frame (log lines
  19818 and 19929). In that span the movie shows black, the text card
  (1.6-1.9 s), one image fading in (6.3-7.2 s) and nothing else until
  frame 167 (13.9 s).
- The animated logo before it (`MAINDAT.WAR`, Smacker 320x160, 140 frames
  at 12 fps) changes the picture on almost every frame and is unaffected.

## Sources

- The pinned demo package (`third_party/games/war2-demo`, `UPSTREAM.json`):
  `README.TXT` line 176; `DEMODATA/MUDDAT.CUD` and `DEMODATA/MAINDAT.WAR`
  read in place by the host test. No game bytes enter tracked files.
- Smacker container layout, MultimediaWiki "Smacker" (revision 7658),
  <https://wiki.multimedia.cx/index.php/Smacker>: a 0x68-byte header
  (`SMK2`/`SMK4`; a negative frame rate is 100000/-rate frames a second),
  one size dword per frame (low two bits cleared for the length), one type
  byte per frame (bit 0 palette, bits 1-7 audio tracks); inside a frame the
  palette chunk (length byte x 4), each audio chunk (dword length including
  itself), then the video data, coded as 4x4 blocks of which "Void: All 16
  pixels in the block are unchanged from the previous frame".
- Windows 9x DOS VM model, for the cost comparison below: Microsoft KB
  Q114473 "Intel Privileged and Sensitive Instructions" (CLI/STI are
  IOPL-sensitive; with IOPL < CPL they fault and the VMM emulates them,
  <https://techshelps.github.io/MSDN/KB/Source/win16sdk/q114473.htm>);
  R. Chen, "Getting MS-DOS games to run on Windows 95: The interrupt flag"
  (Windows did not give DPMI clients I/O privilege, trapped CLI and used the
  trap flag to see POPF, <https://devblogs.microsoft.com/oldnewthing/20160411-00/?p=93281>)
  and "Why did disabling interrupts cause Windows 95 to hang?"
  (<https://devblogs.microsoft.com/oldnewthing/20151204-00/?p=92281>).
  Windows 98 Resource Kit, owner's copy, `build/rskt/wrkc25_3.htm`
  (Running Games): Windows 98 manages foreground/background and exclusive
  priority, video memory and video port monitoring of a full-screen game
  automatically. This is the Win9x V86/VMM model, not NTVDM.

## How the player works (pinned WAR2.EXE, read-only analysis)

Object 1, flat CS 01F7h, DOS/4GW Professional, Miles AIL 3.03 audio. The
movie loop at 0x20B96C, per frame: 0x23C840 decodes the frame (frame count
at movie+764h; when the audio position is already 0.5 s past the frame it
is dropped instead and movie+768h counts it), straight to A000:0000 through
a blit script built by 0x23C040 (64 KiB bank markers; none in mode 13h);
then it polls GetEvent (0x1FC164: PUSHF/CLI ... STI, Watcom `clock()` =
INT 21h AH=2Ch) and its wait (0x23B650) until the Miles sample position
(0x229850: Miles timer ticks at 2602C8h interpolated with an 8254 latch
read, from the last DMA block's base) reaches the frame's audio time. The
wait loop is where the poll traffic comes from; the decode itself takes no
monitor exit in full screen.

## The trial (upd12p, boot 66, lines 18909-20109; dosbox pid 11, VM 1 gen 35167)

| Time (tick ms) | Lines | Event |
| --- | --- | --- |
| 6220492 | 19104, 19106 | full screen in mode 3 (`fullscreen_ports ... policy=direct provider=firmware-video capture=hardware crtc=shadow sr_guard=s3`) |
| 6226779 | 19411 | mode 13h, first frame: the Blizzard logo (bank n=3) |
| 6232688 | 19569 | VBE 101h (title screen) |
| 6250326 | 19818 | mode 13h, first frame: the intro slide show |
| ~6261800 | 19929 | Esc (`key ... seq=61 code=001`) |
| 6267235 | 20001 | program returned |

The five-second `vm_perf_*` banks are published for the first four windows
only (`DOSVM_PERF_LOG_FIRST` 4, then one window a minute, `dosvm_internal.h`
fx-t23logs D2), so the intro window itself has no bank. Window n=3 is the
only movie window measured (the logo, 5 s = 60 authored frames).

Per authored frame (83.3 ms), trial window n=3:

| Item | Per frame | Note |
| --- | ---: | --- |
| Guest / monitor / off CPU | 14.1 / 50.5 / 18.8 ms | `vm_perf_cpu`, `vm_perf_share` |
| Exits | 4790 | `vm_perf_exits` |
| PM CLI/STI (`pm_flags`) | 2935 exits, 18.8 ms | 6.39 us each, trap entry |
| 8254 latch + 2 reads (`pit_pic`) | 746 exits, 10.6 ms | 14.2 us each, one exit per read (`vm_perf_site run=87048` for `hits=43642`) |
| PM INT 21h AH=2Ch via DOS/4GW's hook (`pm_int`) | 722 exits, 8.1 ms | 11.2 us each |
| Host timer (`timer`) | 60 exits, 4.3 ms | 72 us each |
| SB/OPL ports (`io`) | 208 exits, 4.3 ms | 20.5 us each |
| Other, host IRQ, #DB, RM INT, switch, DPMI | 100 exits, 4.0 ms | |
| Poll iterations of the wait loop | 726 | about 6 exits each |
| 8254 periods / IRQ 0 accepted | 16.6 / 13.9 | `pit=997/5966`, `vm_perf_irqlat irq0=833/...` |

IRQ 0 requests coalesce around the firmware mode sets and transitions
(INT 10h 0013h took 410-468 ms with the VM parked, lines 19288, 19398,
19775, 19803): the cumulative `irq_delivery ... irq0_coalesced` is 496,
896, 1189, 1189 and 1687 at lines 19422, 19759, 19876, 19898 and 19968, so
nothing coalesced between the two records inside the intro (19876 and
19898); `cadence_clock irq0_lost=0` and the Sound Blaster blocks arrive
with no underrun. The shortfall of window n=3 is therefore not a playback
effect; its exact split is not in the capture.

The poll loop costs 60 % of the CPU in the monitor, but only while the
player waits for the audio clock: the frame's decode runs between polls at
native speed. The same trap count is the Windows 9x model (CLI/STI and the
DPMI INT 21h are trapped there too); Windows' handlers are cheaper per
trap. This is a cost, not the cause of the cadence: see the replay.

## Replay (tests/host/dos/dos_extenders.py, case war2-intro)

`GUEST_SIM_CLOCK=1` is new: the replay's TSC was the runner's host thread
CPU clock, and since fx-duke-t23 the 8254 follows wall time
(`dosvm_pit_sync`), so the replay's IRQ 0 ran at 175-310 edges per
simulated second while the SB16 and the presenter followed simulated
milliseconds. The TSC is now simulated time, owed monitor time is monitor
phase and off-CPU time is another task's, as on the T23. A full-screen VGA
port cycle is priced 1 us of bus time (a retrace poll otherwise spins the
simulated clock). Model: T23 fixed full-screen prices (`pm_flags` 17.8 us,
`pm_int` 26.2 us, `pit_pic` 15 us: two to three times the trial's 6.4, 11.2
and 14.2 us), 200 M guest instructions a second, the fx-16 off-CPU pattern.

Per authored frame on the model: logo 3216 exits, monitor 59.7 ms, off CPU
19.2 ms, guest 0.89 M instructions; intro 3305 exits, 61.2 ms, 19.2 ms,
0.59 M instructions. The guest still keeps the authored rate:

| Replay | 8254 | Miles ticks | Logo | Intro | Screen changes |
| --- | --- | --- | --- | --- | --- |
| Host clock (before) | 203.8/s | 189.5/s | 12.23 fps, 0 dropped | 10.49 fps, 0 dropped | late against the authored times |
| Simulated clock (after) | 200.0/s | 199.9/s | 12.04 fps, 0 dropped, 390 KiB/s VGA stores | 11.99 fps, 0 dropped | only at frames 19-23, 75-78, 86, 167, each within 300 ms of its decode |

A what-if with all prices at a quarter (`GUEST_T23_PRICE_SCALE=0.25`)
made the guest poll 3.5 times as often and left the intro's cadence
unchanged: the player waits for the audio clock, it is not short of CPU.

## Why the earlier directives did not change it

| Directive | What it fixed | Why the intro stayed the same |
| --- | --- | --- |
| fx-war2fs (2026-10-30) | Savage full-screen entry EIO (accelerator stop drain) | display entry, not movie content |
| fx-war2ret (2026-10-31) | window mode after the full-screen return | state mirroring after Alt+Enter |
| fx-war2lag (2026-11-13) | counted DAC loop without the decoder per INC; IF record overflow | palette-fade monitor cost; logging |
| fx-war2b (2026-11-13) | storage writer wake for synchronous checkpoints | 4.5-5.8 s entry stalls |
| fx-dosvideo (2026-11-19, rounds 1-2) | ATAPI bus-master DMA, refused-gate counters, one-exit 8254 read, frames/sched/irqlat/site records | lowered the poll loop's cost; the visible cadence is authored. Its `vm_perf_frames` sampler ran every ~57 ms on the trial (87 samples per 5 s), so it cannot show a 12 fps cadence either way |

None of them looked at the movie's frame content. The intro had never been
replayed past the logo: the host war2 cases press Esc at 12/14 s, and the
replay clock above made pacing figures depend on the host.

## Records for the lead on the trial machine

The demo's intro is a slide show on any PC (DOSBox, real DOS). On the next
image, watch the intro without keys: the "Six years have passed..." card
about 1.6 s after the intro's black screen, the first ships image about
6.3 s, the next about 13.9 s, the narration continuous. Records:
`[dosvm] fullscreen_first_frame ... source=aperture-write` at the intro,
`[vm-audio] cadence ... underruns=0` and `irq_delivery`, and no
`dropped`-frame symptom (the logo before it animates smoothly). The
five-second banks for the intro window need the recorder active (fx-t23logs
D2); otherwise only windows 1-4 and one a minute are published.
