# fx-egavideo: EGA 16-colour DOS games in the window and in full screen

Research and host evidence from 2026-11-29 (worktree `wt/egavideo`, base
`4d0596048`, the installed line of update upd12x). Directive:
[fx-egavideo](../directives/fx-egavideo.md). Host evidence does not qualify
a title on an image; the QEMU cases and the trial-machine checks are listed
at the end.

## Trigger

Owner report 2026-11-29 14:01: Duke Nukem 1 and Duke Nukem II (EGA
320x200x16, BIOS mode 0Dh) look very bad on the trial machine (S3
SuperSavage IX/C, PCI 5333:8C2E, 1024x768 panel). Evidence:
`build/codex/boot90-duke-ega.log` (boot 90). The title in that log is
Duke Nukem 1 (its data files are `*.DN1`). The game starts in the window
(`[dosvm-window] video ... width=320 height=200 text=0`), is put in full
screen automatically (`fullscreen_request ... mode=13`, 13 = 0Dh), runs
there about 35 s and returns with the hotkey. Per 5 s window the log
shows:

- in the window, page flips cost 73 us each
  (`vm_perf_vector ... vector=10 ax=0500 calls=135 us=9911`);
- in full screen, page flips cost 9.3 ms each
  (`vector=10 ax=0501 calls=135 us=1260797`; another window
  `ax=0501 calls=15 vector_us=631469`, 42 ms each) and palette registers
  3.3-7.2 ms each (`ax=1000 calls=166 us=611571`, `calls=53
  vector_us=381422`, `calls=116 vector_us=383105`): the game stalls for
  most of every frame;
- `fullscreen_return ... capture_pages=2/2`: the return read back only the
  pages drawn since the last BIOS service.

No screenshot of the defect was available to this lane.

## Primary sources

- IBM VGA/XGA Technical Reference Manual, May 1992,
  <https://bitsavers.trailing-edge.com/pdf/ibm/pc/cards/IBM_VGA_XGA_Technical_Reference_Manual_May92.pdf>:
  Clocking Mode (2-49) and synchronous reset (2-48, 2-100), Map Mask (2-53),
  Memory Mode (2-54), CRTC Start Address, Offset, Preset Row Scan, Maximum
  Scan Line, Line Compare (2-66..2-77), Set/Reset, Enable Set/Reset, Color
  Compare, Data Rotate/Function Select, Read Map Select, Graphics Mode,
  Miscellaneous (memory map), Color Don't Care, Bit Mask (2-79..2-88),
  Attribute Controller palette, Mode Control, Color Plane Enable, PEL
  Panning, Color Select (2-89..2-95).
- DOSBox Staging v0.82.2 (cross-check):
  <https://raw.githubusercontent.com/dosbox-staging/dosbox-staging/v0.82.2/src/hardware/vga_draw.cpp>
  (`VGA_VerticalTimer` schedules `VGA_DisplayStartLatch` at `delay.vrstart`
  and `VGA_PanningLatch` at `delay.vrend` on VGA machines: the start
  address and `bytes_skip` latch at the start of vertical retrace, the pel
  pan at its end; `VGA_ProcessSplit`: address 0 and panning 0 with pixel
  panning mode, else `byte_panning_shift * bytes_skip`),
  <https://raw.githubusercontent.com/dosbox-staging/dosbox-staging/v0.82.2/src/hardware/vga_crtc.cpp>
  (CR08: `hlines_skip = val & 31`, `bytes_skip = (val >> 5) & 3`),
  <https://raw.githubusercontent.com/dosbox-staging/dosbox-staging/v0.82.2/src/hardware/vga_attr.cpp>
  (palette registers written only with the palette address source clear),
  <https://raw.githubusercontent.com/dosbox-staging/dosbox-staging/v0.82.2/src/hardware/vga_memory.cpp>
  (`ModeOperation`, `RasterOp`, `VGA_UnchainedRead_Handler`: every planar
  read loads the four latches).
- Duke Nukem II reconstructed source (Nikolai Wuttke),
  <https://github.com/lethal-guitar/Duke2Reconstructed>, `SRC/GFX.ASM`,
  `GFX.H`, `GAME2.C`, `SCRFADE.C`: mode 0Dh; pages A000:0000 and
  A000:2000; `SetDisplayPage` (INT 10h AH=05h) once per frame at the end
  of `UpdateAndDrawGame`; solid tiles and backdrops uploaded to video
  memory at 4000h (`UploadTileset(data, 8000, 0x4000)`) and copied with
  write-mode-1 latch copies after `EGA_SETUP_LATCH_COPY` (map mask 0Fh,
  GR05 01h); masked sprites read-modify-written per plane (map mask
  `1 << plane`, read map `plane`, `and al,mask` / `or al,data`); the white
  flash in read mode 1 with the OR function; `AwaitVblank` (3DAh bit 3)
  only in the fades; no CRTC, attribute or pel-pan writes.
- Cosmo's Cosmic Adventure reconstructed source "Cosmore" (same Apogee
  engine family as Duke Nukem 1),
  <https://github.com/smitelli/cosmore/blob/dd44736d629218c303dc732c78e42def93329c78/src/lowlevel.asm>:
  INT 10h AH=00h, AH=05h (`SelectActivePage`), AX=1000h
  (`SetPaletteRegister`), AX=1001h; direct writes to the sequencer and the
  graphics controller only; latch copies of solid tiles from video memory;
  per-plane masked sprites.
- Keen Dreams source, <https://github.com/keendreams/keen>, `id_vw_ae.asm`
  `VW_SetScreen`: CRTC start (0Ch, 0Dh), wait for vertical retrace (3DAh
  bit 3), then the pel pan (`ATR_PELPAN or 20h`); `VW_SetLineWidth` sets
  CRTC 13h to width/2; tile refresh with write-mode-1 latch copies (map
  mask 15). Commander Keen 4 uses the same engine.
- X.Org xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/src`):
  `SavageSave`/`SavageWriteMode` only save and restore SR54h-SR5Bh ("flat
  panel expansion registers"); `savage_vbe.c` sets modes through the video
  BIOS (`SavageSetVESAMode`, VBE 4F14h S3 extensions). Neither programs
  the expansion of a VGA mode itself: the video BIOS does, at its mode
  set.

## Audit result

### Window (the DOS VM's VGA model and the presenter)

An independent reference of the 16-colour planar pipeline written from the
IBM manual (`tests/host/ega_reference.h`, no code shared with
`virtual_vga.c`) was compared with the model and with the production window
path:

- write modes 0-3 with set/reset, enable set/reset, rotate, function select,
  bit mask and map mask, read modes 0 and 1 with colour compare and colour
  don't care, 4000 random register rounds: **no difference**;
- the direct-plane and direct-read fast paths (`cvga_direct_plane`,
  `cvga_direct_read_plane`) are exact whenever they are taken: **no
  difference**;
- scanout with CRTC start, offset, pel pan, line compare with and without
  pixel panning mode, colour plane enable, palette, P5/P4 select, colour
  select and DAC mask (200 random states): **no difference**;
- a Duke Nukem II / Cosmo frame through the production path (tiles uploaded
  per plane to 4000h, 1000 write-mode-1 tile copies, masked sprites, the
  read-mode-1 flash, write modes 2 and 3, set/reset, rotated AND/XOR,
  palette by INT 10h and by ports, DAC by ports, AH=05h flip): planes and
  the 640x480 window frame equal the reference, **no difference** before
  and after this change.

Defects found:

1. **CRTC byte panning (CR08 bits 5-6) blanked the window.**
   `cvga_get_geometry` declared any nonzero byte pan unsupported, so the
   presenter drew a black frame. Byte panning adds whole character clocks
   to the start address (DOSBox `bytes_skip`).
2. **Smooth scrolling jittered in the window.** The presenter sampled the
   live start address and pel pan. Keen's `VW_SetScreen` writes the start,
   waits for the vertical retrace and writes the pel pan inside it; a
   sample taken during the wait showed the new start with the previous pel
   pan (host replay: 11 of 11 such samples wrong by one or more dots).
   The fix draws with the values a VGA latches at the retrace the guest
   polls. A VGA latches at every retrace, polled or not, so a start or pan
   written after the guest's last poll is shown once that latch is more
   than two refreshes old: the presenter is woken then (it would otherwise
   wait for a further guest write and keep the previous page on screen).
3. **Non-square rasters lost their aspect in the window.** One uniform
   scale for both axes drew mode 0Eh (640x200, double scanned) as
   640x200 and 40-column text or a 320x400 raster as 320x400 in the
   640x480 window.

Not changed, recorded as a residual: a read through an open direct-plane
window returns the mapped plane and does not load the latches. Paging
cannot make a page writable but not readable, so the window keeps the
existing rule (`dosvm_vga.c` f3-06): exact while read map select equals
the mapped plane and while no latch-consuming store follows without a
trapped read. The Duke II, Cosmo and Keen sequences above stay inside that
rule (their masked sprites set map mask and read map to the same plane;
latch copies set write mode 1, which closes the window, before reading).

### Full screen (firmware provider, direct port profile)

Defects found:

4. **Every guest INT 10h read back the drawn pages and destroyed the
   guest's latches.** `dosvm_fullscreen_model_begin` read every plane page
   written since the last service, then the latch-loading byte at FFFFh,
   for every service, a page flip or a palette register included. Duke II
   flips with AH=05h every frame and Duke 1/Cosmo change palette registers
   with AX=1000h, so each call stalled the game for the read-back of the
   drawn pages (boot 90: 3.3-7.2 ms per call; host replay: 65537 video
   memory reads per mode 0Dh flip) and left the adapter's latches holding
   the bytes at FFFFh instead of the guest's.
5. **Dirty pages were read twice.** `dirty_planes` added the B8000h alias
   page for every guest page; only B8000h-BFFFFh is decoded by two maps
   (GR06 memory map, IBM 2-86). A page of mode 0Dh was captured twice.
6. **A DAC store by the BIOS after the guest's own DAC loads was lost.** A
   direct owner loads the DAC through its own ports; the model's copy lags.
   AX=1010h/1012h compared the new value with the model's stale entry and
   skipped the write when they were equal: the adapter kept the guest's
   value (for example a palette restored by the BIOS after the guest's own
   fade to white stayed white).
7. **The plane transfer changed the dot clock with the sequencer running.**
   `planar()` wrote SR01 = 21h during every load and plane capture. For
   mode 0Dh and the 40-column text modes (SR01 09h) that clears bit 3 (dot
   clock divided by two) without a synchronous reset, which the IBM manual
   requires for SR01 bits 0 and 3 (2-48, 2-100). It is the one transfer
   step that differs between mode 0Dh and mode 13h (SR01 01h).

The Savage panel expansion of a VGA mode is programmed by the S3 video
BIOS at its mode set, which the full-screen entry already calls (AX=000Dh
in boot 90); the X.Org driver only saves and restores SR54h-SR5Bh, which
the existing S3 guard keeps (`fs_sr_guard`). No expansion register is
programmed by this change (driver rule 2: no invented programming). What
the BIOS left is now recorded (below), so the next trial shows whether the
entry's load of the model replaced any firmware value of mode 0Dh.

## Changes

- `src/kernel/vm/virtual_vga.c/.h`: CR08 byte panning in `setup_row`
  (start + byte pan; after a split, 0 with pixel panning mode, else the
  byte pan, as DOSBox `VGA_ProcessSplit`); `cvga_latch` with
  `cvga_scan_latch` and the `*_at` forms of row rendering, row damage and
  the Mode X/chain-4 row addressing, which take a latched start, byte pan
  and pel pan (NULL: the live registers, the old functions).
- `src/kernel/vm/dosvm_vga.c`, `dosvm_internal.h`, `dosvm_client.c`: the
  window's latch. The virtual Input Status 1 sequence latches the start and
  byte pan when it enters vertical retrace and the pel pan when it leaves
  it; a pel pan written while it reports retrace joins that latch. The
  presenter draws with the latch while it is at most two refreshes old,
  otherwise (a guest that does not poll) with the live registers; the
  guest's own start/pel-pan writes do not force a redraw while a polled
  latch is in use; a latch change wakes the presenter (`video_latch_seq`),
  and so does a polled latch that expired with a start or pan not yet
  shown (`dosvm_vga_latch_expired`, evaluated by `present_events`, which
  the presenter's 33 ms wait re-evaluates).
  Per-axis scale factors (`video_scale`) from the physical raster: dot
  doubling for SR01 bit 3 and 256-colour shift, the scan repeat for
  double-scanned rows. Mode sets and the return from full screen reset the
  latch.
- `src/kernel/vm/dosvm_fullscreen.c`, `vga_hardware.c/.h`: INT 10h services
  that touch no video memory (AH=01h-05h, 0Bh, 0Fh, 10h, 12h, 1Ah) read the
  registers only (`vga_hardware_capture_registers`) and keep the dirty
  record; a service that needs the planes, the return, or (defensively) a
  full reload reads the recorded pages (`vga_hardware_read_pages`).
  `dirty_planes` adds the alias page only for B8000h-BFFFFh. AX=1010h/1012h
  read back the entries they set (`vga_hardware_read_dac`, 3 port reads
  per entry, never the 768 of a full capture). `planar()` keeps the model's
  SR01 clock bits and sets only Screen Off.
- Diagnostics (one record per full-screen entry or guest mode set):
  `[dosvm] fullscreen_firmware vm= generation= mode= misc=<firmware>/<model>
  sr=<SR00-SR04> d_sr= d_gr= d_cr= d_ar= regs=<CR00-CR18 or same>`, the
  standard registers the firmware's mode set left against the model the
  entry loads over them (a set bit is a register the load replaces), and
  `[dosvm] fullscreen_s3_mode vm= generation= phase= sr15= sr30= sr54=
  sr55= sr56= sr57= sr5b= sr61= sr66= sr69= sr6e=`, the S3 clock and flat
  panel state the BIOS left (values the S3 guard already read).
  `apps/hwreport/log_schema.inc` regenerated (`regs` is a register value
  class in the tester-log filter).

## Host evidence

New tests (all fail on the sources before this change, pass after):

| Test | Before | After |
| --- | --- | --- |
| `tests/host/test_ega_reference.c` (group `ega-reference`) | FAIL: scanout with byte pan unsupported (`scanout round (model 0, reference 1)`) | PASS, 231339 checks |
| `CIUKI_VM_EGAVIDEO=window` (Duke II/Cosmo frame) | PASS (no defect in the drawing path) | PASS |
| `CIUKI_VM_EGAVIDEO=aspect` (mode 0Eh) | FAIL, 239000 differing pixels | PASS, 0 |
| `CIUKI_VM_EGAVIDEO=bytepan` | FAIL, 240260 differing pixels | PASS, 0 |
| `CIUKI_VM_EGAVIDEO=text40` | FAIL, 128000 wrong pixels | PASS, 0 |
| `CIUKI_VM_EGAVIDEO=latch` (Keen VW_SetScreen) | FAIL, 11 of 23 sampled frames wrong | PASS, 0 of 23; the last flip before the guest goes idle wakes the presenter when the latch expires (mutant with no wake: FAIL `expired_wake=0`) |
| `CIUKI_VM_EGAVIDEO=service` (4 flips, 4 palette registers) | FAIL, 262148 video memory reads, guest latches lost 8 of 8 | PASS, 0 reads, latches kept; one pixel service reads 65537 bytes (4 pages, no alias) |
| `CIUKI_VM_EGAVIDEO=dac` | FAIL, entry 9 stayed 3F3F3F (wanted 00002A) | PASS |
| `CIUKI_VM_EGAVIDEO=clock` (SR01 clock bits outside reset) | FAIL, 1 violation in each of load, load_blanked, capture_planes | PASS, 0 |

Changed expectations of earlier tests (decisions this change makes, see
the report): `dosvm_egablank_test.inc` compares the planes only after a
memory service or the return; `dosvm_t30dosvga_test.inc` counts 3 DAC reads
for AX=1010h (the entry it sets) instead of 0; `dosvm_fx22_test.inc`
resynchronises with a memory service (AH=09h) and checks that AH=02h keeps
the record; `dosvm_fullscreen_test.inc` reads one page, not two, for guest
page 0.

## QEMU cases and trial-machine checks (lead)

QEMU (`qemu-t23`, one at a time under the documented caps): the EGA
titles of the acceptance, `acc-dos-duke2`, `acc-dos-cosmo` (Duke Nukem 1's
engine family), `acc-dos-keen4` and `acc-dos-biomenace` (the Keen engine,
same `VW_SetScreen`) in tests/suites/acc-t23.json (Duke Nukem 1 itself is
not in the acceptance), and the f3 video probe (`tests/suites/f3-vm.json`)
with the f4-media window frames: their golden frames are modes 03h
(640x400), 12h, 13h and 320x240 Mode X, whose window scale this change
keeps (1, 1, 2, 2), and their stages never move the start address or pan,
so the digests must not change.

Trial machine (on the image that carries this change), Duke Nukem 1 and
Duke Nukem II, window and full screen, Commander Keen 4 in the window:

- screenshots of the window before the automatic full screen, of the full
  screen during play (the lead's `build/codex/ega-*.png` set), and of the
  window after Alt+Enter;
- `[dosvm] fullscreen_firmware ... mode=13 ...`: `d_sr`, `d_gr`, `d_cr`,
  `d_ar` and `misc` name every firmware value of mode 0Dh that the entry's
  load replaced; any bit outside the guest's own registers (map mask SR02,
  GR00-GR08 write state, CR0C/CR0D start) is a firmware/IBM-table
  difference to analyse with the screenshots;
- `[dosvm] fullscreen_s3_mode ... phase=grant`: the panel expansion state
  (SR54h-SR57h, SR5Bh) the S3 BIOS set for mode 0Dh;
- `vm_perf_cost ... vector=10 ax=1000` and `ax=05xx`: `vector_us/calls`
  should fall from 3-7 ms to well under 1 ms per call;
- `fullscreen_return ... capture_pages=`: now the pages drawn since the
  last memory service (up to 16/16), read within the return.

## Observation outside the video path

Boot 90 also records `[dosvm] ifs-fail fn=1116 err=-2` (open: file not
found) for Duke Nukem 1's own data files: `FONT2.DN1`, `NUMBERS.DN1`,
`MAN0.DN1`, `MAN1.DN1`, `MAN2.DN1`, later `ANIM1.DN1`, `WORLDAL1.DN1`
and `DROP3.DN1` (the log keeps the first eight failures, then one per
second; `HIGHS.DN1`, `USERDEMO.DN1` and `MY_DEMO.DN1` are normally created
by the game). `man*.dn?`, `font*.dn?` and `numbers.dn?` are the game's
sprite and font files (ModdingWiki, <https://moddingwiki.shikadi.net/wiki/Duke_Nukem>;
TCRF, <https://tcrf.net/Duke_Nukem_(DOS)>, on `MAN0.DN1`). A game that
reads its sprites or fonts from a failed open draws garbage whatever the
display path does. Whether these files are missing from the installed
copy or the open fails in the DOS file path is not decidable from this
log; it belongs to the DOS file lane, not to this change.

## Round 2 (2026-11-29, lead decisions)

### Decision 1: full-screen entry keeps the card BIOS's mode set

Lead decision (driver rule 1, trust the hardware). The full-screen entry of
the firmware provider calls the card's own BIOS mode set (the S3 Savage/IX
BIOS on the trial machine), then loaded the whole VM model over it: the
IBM parameter table of the synthetic BIOS plus the guest's writes. Where a
panel BIOS programs a VGA mode's timing, clock select or other standard
registers differently from the IBM table, the entry replaced them. Windows 98
runs such a game full screen on the adapter its BIOS programmed (Windows 98
Resource Kit, chapter 25, "Configuring Applications", "Running Games" (`wrkc25_3.htm`): Alt+Enter and the
Full-screen usage; Microsoft Q75008 on the VDD's save and restore).

Sources:

- IBM VGA/XGA Technical Reference Manual (above): the CRT Controller
  Vertical Retrace End register (index 11h) bit 7, Protect R0-R7, blocks
  writes to CR00h-07h except Line Compare bit 8 in the Overflow register
  (CR07h bit 4); the Palette Address Source (Attribute Address bit 5)
  must be clear for the internal palette registers to be written; Clocking
  Mode bit 5 (Screen Off) and the Reset register.
- SeaVGABIOS (SeaBIOS `vgasrc/vgabios.c` `vga_set_mode`, `stdvga.c`
  `stdvga_set_mode`), <https://github.com/coreboot/seabios/tree/master/vgasrc>:
  an IBM-compatible BIOS mode set loads the parameter table's registers,
  clears video memory unless bit 7 is set and loads the mode's default DAC.
- X.Org xf86-video-savage 2.3.9 (above): the driver programs no expansion
  register for a VGA mode; the video BIOS's mode set does.

Change (`src/kernel/vm/vga_hardware.{c,h}`, `dosvm_vga.c`,
`dosvm_fullscreen.c`, `dosvm_internal.h`):

- `struct vga_written` in each VM: one mask byte per standard register
  (the bits the guest programmed) and one bit per DAC entry, cleared by a
  BIOS mode set (INT 10h AH=00h; VBE 4F02h to a VBE mode).
  - `vga_written_port`, before every guest data write to the model (window
    port paths, the full-screen shadow paths, the linear DAC path), marks
    the bits that write stores: a CRTC write under the protect bit marks
    CR07h bit 4 only; an internal palette write with the Palette Address
    Source set marks nothing; a DAC entry is marked when its third
    component commits.
  - `vga_written_changes` marks the bits a synthetic BIOS service other
    than a mode set changed (AX=1000h, AH=05h, AH=01h...; it writes the
    model directly) and the bits a capture of the adapter brings back
    (registers the direct owner programmed on the adapter itself, at an
    INT 10h transfer or at the return), so they count again at the next
    entry after Alt+Enter.
- `vga_written_adopt` after the firmware's mode set: every register bit the
  guest did not program takes the firmware's value in the model; the
  internal palette registers and the DAC entries the guest did not program
  are read from the adapter. The load then writes the firmware's values back
  unchanged and only the guest's over them. Exceptions, kept from the model:
  - SR00h and SR01h bit 5 (Screen Off): the entry shows the guest's screen,
    and `vga_hardware_verify_decide` must still refuse an adapter that keeps
    the display off (the `fs_stuck_blank` case caught this);
  - SR01h bit 0 (8/9-dot clock) after a text mode set: the VM BIOS selects
    eight-dot text for its window (`dosvm_vga_bios`); a nine-dot capture
    after Alt+Enter would bring back 720-pixel rows, which the 640-pixel
    window has no whole factor for. This bit counts as the VM BIOS's own
    programming, so text modes behave as before this change.
- Native providers (provider=native) program the mode themselves: no
  adoption there.
- Records: `[dosvm] fullscreen_firmware` (unchanged: the firmware's
  registers against the model before adoption) is followed by
  `[dosvm] fullscreen_firmware_guest ... g_misc g_sr g_gr g_cr g_ar g_dac
  loaded_cr adopt provider`: the registers the guest programmed, the CRTC
  registers where the guest's value replaces a differing firmware value
  (`loaded_cr = d_cr & g_cr`; every other differing register is now kept)
  and what the model took (bit 0 registers, 1 internal palette, 2 DAC).

Limits: per-bit tracking is exact for read-modify-write guests and
protected writes. A guest that writes a whole register with some bits equal
to the IBM value has those bits marked too (it wrote them). A BIOS service's
changes are marked per changed bit, so bits it rewrote unchanged keep the
firmware's value.

Host evidence (`CIUKI_VM_EGAVIDEO=firmware`, also in the default run): the
firmware-provider stub now models the card BIOS's mode set (IBM table,
cleared planes, default DAC) with `fs_firmware_panel` for a card whose
mode 0Dh differs in eleven CRTC timing registers and the clock select
(Miscellaneous Output 6Fh). The guest programs CR13h, the start address,
the line compare with CR07h bit 4 through a read-modify-write under the
protect bit, the pel pan, AX=1000h palette register 3, DAC entry 5, GR05h,
GR08h and SR02h. After the entry the adapter holds the panel's eleven
timing registers and clock, CR07h with only bit 4 from the guest, and the
guest's registers: 0 wrong registers, the model agrees with the adapter
(`vga_hardware_verify` 0), and the record reads `g_cr=1083080
loaded_cr=1083080 adopt=1 provider=firmware`. The same holds after
Alt+Enter and re-entry; a mode set in full screen gives the BIOS's mode 0Dh
alone. On the round-1 sources the entry leaves the IBM timing on the card
(see the report's verification table).

Fixtures that wrote the model's registers directly in place of guest port
writes (`tweak_mode` Mode X variants, copied CRTC tables, a directly written
DAC) now state it with `guest_programmed_all` (`dosvm_fullscreen_seams.inc`).

### Decision 2: Duke Nukem 1 data files

The owner's archive (`RetroRobaCiuki.zip`, folder `RetroRoba
Ciuki/Games/DUKE1`, 103 entries, 92 `*.DN?` files, all upper-case 8.3
except `log.txt`, `readme.txt`, `hrp.ini` and `hq_*.png`) does not contain
any of the files boot 90 failed to open: `FONT2.DN1`, `NUMBERS.DN1`,
`MAN0.DN1`, `MAN1.DN1`, `MAN2.DN1`, `ANIM1.DN1`, `WORLDAL1.DN1`,
`DROP3.DN1` (nor `HIGHS.DN1`, `USERDEMO.DN1`, `MY_DEMO.DN1`, which the game
creates or treats as optional). It holds other episodes' copies of some
(`FONT2.DN3`, `MAN1.DN2`, `ANIM1.DN2`, `WORLDAL1.DN2`, `DROP3.DN2`). The
`log.txt` is a ReDuke (source port) log of 2020; the `hq_*.png`/`hrp.ini`
pack belongs to ReDuke. The installed episode 1 is therefore incomplete in
the owner's own copy: the `ifs-fail ... err=-2 dos=2` opens are correct
results of the DOS file path, not an open failure.

Host evidence (`tests/host/dos_file_lfn_test.inc` `duke1_name_tests`, in
`run_file_api.sh` group `file-api`): the archive's name shapes written
through the native VFS (8.3 `.DN1`-`.DN3` with 2- to 8-character bases,
lower-case 8.3, long `hq_*.png`, and mixed-case spellings such as
`Font2.Dn1`, `anim1.dn1`) open through the redirector (INT 2Fh AX=1116h,
Ralf Brown's Interrupt List) by their upper-case 8.3 names and read back
their own bytes; FindFirst/FindNext `*.DN1` lists each `.DN1` file once;
absent names fail with error 2. No defect found, so no code change.

### Decision 3

640x400 for mode 0Eh, 40-column text and 320x400: accepted, unchanged.

## Round 3 (2026-11-29, lead decisions)

### Text-mode clock in full screen and the window after Alt+Enter

Lead decision: in full screen, the text-mode character clock follows the card
BIOS (nine dots), as the hardware and Windows 98 do. The window presenter
draws 720-dot text rows, so Alt+Enter back to the window is not blank. This
supersedes the round-2 exception that kept SR01h bit 0 (8/9-dot clock) from
the model after a text mode set.

Sources:

- IBM VGA/XGA Technical Reference Manual (above):
  - Clocking Mode (2-49), bit 0: 8 or 9 dots per character clock; bit 3:
    dot clock divided by two.
  - Attribute Mode Control, bit 2 (Enable Line Graphics Character Codes):
    the ninth dot of codes C0h-DFh repeats the eighth; every other code
    has a background ninth dot.
  - Horizontal PEL Panning, nine-dot text: value 8 shifts 0 dots, values
    0-7 shift 1-8.
  - The BIOS parameter table for modes 01h and 03h has SR01h 08h and 00h:
    nine dots, 360 and 720 dots per row. The model's copy of that table
    (`virtual_vga.c` `modes[]`) is checked byte for byte against QEMU's
    SeaVGABIOS ROM by `scripts/test_virtual_vga.py`.
  - The manual was read for round 1. This round the FreeVGA mirror of
    these register descriptions was unreachable (expired certificate), so
    the line-graphics and panning rules were rechecked against DOSBox
    (next item) and the existing model (`virtual_vga.c` `text_cell`,
    `setup_row`), not against the manual's text again.
- DOSBox Staging v0.82.2 `vga_draw.cpp`
  (<https://raw.githubusercontent.com/dosbox-staging/dosbox-staging/v0.82.2/src/hardware/vga_draw.cpp>),
  `draw_text_line_from_dac_palette`. For nine-dot text it shifts the font
  byte left and sets the ninth dot from the eighth only for codes
  C0h-DFh with line graphics enabled (`font <<= 1; // 9 pixels`,
  `if ((font & 0x2) && vga.attr.mode_control.is_line_graphics_enabled &&
  (chr >= 0xc0) && (chr <= 0xdf)) { font |= 1; }`). Panning shifts the
  characters (`draw_idx_start = 8 + vga.draw.panning`). This is a
  cross-check of the IBM rule above.
- Windows 98 Resource Kit, chapter 25, "Running Games" (`wrkc25_3.htm`):
  MS-DOS games run full screen (Screen tab, Usage, Full-screen; ALT+ENTER).
  The VM's text then shows on the adapter as the card's BIOS mode set
  programs it, which is the nine-dot IBM mode.

Defects:

1. **Full-screen text loaded the VM BIOS's eight-dot clock over the card
   BIOS's nine-dot one.**
   - `dosvm_vga_bios` selects eight dots after a text mode set (its ROM
     font has 8-dot glyphs and the window is 640 wide).
   - Round 2 marked that bit as the guest's programming
     (`video_written.seq[1] |= 1`), so `vga_written_adopt` loaded it over
     the firmware's mode set.
   - The mark is removed. The eight-dot choice remains a window choice of
     the VM BIOS, so a full-screen entry or a text mode set in full screen
     keeps the card BIOS's nine dots.
   - A program's own eight-dot write (a guest port write) is still the
     guest's programming, and is loaded.
2. **The window drew nine-dot text as a black frame.**
   - Nine-dot 80-column text is 720 dots wide. `dosvm_vga_present` refused
     any raster wider than the window's 640 dots (`supported`), so the
     frame was black.
   - Nine-dot 40-column text (360 dots, dot clock divided by two) was drawn
     360x400 at the uniform fallback factor, not 640x400.
   - Nine-dot text that does not fit the window is now drawn with eight
     dots per cell:
     - `cvga_render_row8_at` takes the new flag `CVGA_TEXT_8DOT`
       (`virtual_vga.h`). With it, the same nine-dot scanout, pel pan
       included, leaves out the dot at cell position 8. 720 dots become
       640 and 360 become 320.
     - `dosvm_vga.c` `video_drawn_width` gives the width drawn, and
       `video_scale` and the presenter use it for scale, centring, row
       buffers and conversion.
   - The dot left out is the background or, for line graphics, a copy of
     the eighth, so the window shows exactly the eight-dot picture of the
     same cells.
   - The `[dosvm-window] video` record and `dosvm_frame_capture`'s width
     still state the raster (720). Frame digests of such a window equal
     the eight-dot ones.

Host evidence:

- **`CIUKI_VM_EGAVIDEO=text9`** (also in the default run), the window.
  - Mode 03h, every character code, with C0h-DFh line graphics on one row.
  - The guest programs nine dots with a synchronous reset. The frame
    equals the eight-dot frame: 0 differing pixels, 232721 lit.
  - The flagged nine-dot rows equal the unflagged nine-dot rows with the
    ninth dot of each cell removed, for pel pan values 0-8.
  - Mode 01h with nine dots gives 640x400, equal to its eight-dot frame.
  - On round-2 sources the nine-dot frame is black: `lit=0
    differing_pixels=232721`, FAIL.
- **`CIUKI_VM_FSTEXT=nine`**: full screen on the IBM VGA model and on
  QEMU's std VGA memory model, through `fst_route`'s firmware mode set.
  - The entry leaves SR01h 00h on the adapter and in the model, with
    `g_sr` bit 1 clear in `fullscreen_firmware_guest`.
  - Every text cell on the adapter equals the model.
  - Alt+Enter brings back a 720x400 raster. The window draws it equal to
    the eight-dot frame before the entry (0 differing pixels).
  - Re-entry and an INT 10h AX=0003h in full screen keep nine dots.
  - A program's own eight-dot write is loaded: SR01h 01h, `g_sr` 03.
  - On round-2 sources the entry leaves `adapter_sr01=01 model_sr01=01
    g_sr=02`, FAIL.
- **Changed expectations**, each a decision of this round:
  - `dosvm_war2ret_test.inc` `test_war2ret_text`: a text mode set in full
    screen is a 720x400 raster (it was 640x400), and its window record
    says `width=720`.
  - `dosvm_video_test.inc` `compare_with_reference`: the reference
    presenter maps 640 window dots onto the 720-dot row (`x * 720 / 640`,
    which leaves out the ninth dot of each cell of an unpanned row).
