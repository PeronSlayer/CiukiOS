# fx-egablank: full-screen BIOS services keep the guest's display

Research and host evidence from 2026-10-31 (worktree `wt/fx-egablank`).
Host evidence does not qualify the title on an image; the lead owns the QEMU
calibration rerun and the hardware check.

## Evidence

The QEMU calibration runs of Cosmo's Cosmic Adventure on Beta image
`f3fbac42` are under
`CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`. Runs `2d73fb28` and
`887f7268` are no longer in that directory, so the analysis uses `bd901fb4`
and `a74a54df`. Both ran QEMU 11.1.2 (`-vga std`, `-display none`).

- `bd901fb4`: the DOS Box enters full screen in BIOS mode 0Dh (`fullscreen=1
  ... mode=13`). `screen-11-gameplay.ppm` is QEMU's 640x480 placeholder
  "Guest has not initialized the display (yet)." It is the run's first
  `screendump` (`qmp.log`).
- `a74a54df`: every capture is 640x400, QEMU's raster for mode 0Dh. Eight of
  the 24 captures are entirely black (`screen-09-e02`, `-e03`, `-e04`,
  `screen-12-e01-up`, `screen-13-e01-q`, `-e03`, `-e04`, `-e09`). Title
  transitions can be the game's own fades. `screen-12-e01-up` (gameplay) and
  `screen-13-e01-q` (the quit prompt over gameplay) cannot.
- The `perf_cost` rows of `a74a54df` count every call through the BIOS trap
  (vector FEh) in one period and name only the latest AX:
  - full-screen rows whose latest AX was 0500h, 0501h or 1000h show
    174–663 ms of trap time on 31–391 calls;
  - `cause=timer` rows whose latest AX was 0100h (an INT 16h key check)
    show 0.15–0.2 ms on 28–36 calls.

Cosmo's video calls are known from Cosmore, the reconstructed 1.20 source
([`src/lowlevel.asm`](https://github.com/smitelli/cosmore/blob/dd44736d629218c303dc732c78e42def93329c78/src/lowlevel.asm);
96.3 % byte-identical load image per its README):

- `SetVideoMode` uses INT 10h AH=00h with mode 0Dh.
- `SelectActivePage` (every page flip) uses AH=05h.
- `SetPaletteRegister` (the fades) uses AX=1000h.
- `SetBorderColorRegister` uses AX=1001h.

That file's direct port output goes only to the sequencer and graphics
controller (map mask, bit mask, read map, mode, colour don't care). It
never writes the attribute controller. No game bytes or executable were
needed or copied: the serial records name the AX values and the
reconstruction explains them.

## How QEMU decides "no valid display"

QEMU [v11.1.2 `hw/display/vga.c`](https://github.com/qemu/qemu/blob/v11.1.2/hw/display/vga.c):

- `vga_update_display`: `if (!(s->ar_index & 0x20)) graphic_mode = GMODE_BLANK`.
  The Attribute Address register's bit 5 (Palette Address Source) alone
  decides it. SR01 bit 5 (Screen Off) is never consulted.
- `vga_draw_blank`: on a mode change to blank it clears a surface of the
  last raster (`last_scr_width` x `last_scr_height`) to black. If no
  raster was ever drawn (`last_scr_width <= 0`, the value
  `vga_common_reset` leaves), it returns without touching the console. The
  console then keeps the surface created with it,
  `qemu_create_placeholder_surface(640, 480, "Guest has not initialized the display (yet).")`
  ([`ui/console.c`](https://github.com/qemu/qemu/blob/v11.1.2/ui/console.c)
  `qemu_graphic_console_create`).
- With `-display none` no display listener refreshes the console. The
  display is updated only when `screendump` waits for it
  ([`ui/ui-qmp-cmds.c`](https://github.com/qemu/qemu/blob/v11.1.2/ui/ui-qmp-cmds.c)
  `qmp_screendump` → `qemu_console_co_wait_update` → `graphic_hw_update`).
- `get_bpp` (`vga_get_bpp`) is 0 outside VBE modes. `vga_draw_graphic`
  then follows GR05's shift-register mode. A changed GR05/GR06 changes
  what is drawn, but no register other than the Attribute Address register
  makes QEMU report "no display".
- `vga_ioport_read`, `VGA_ATT_W` (3C0h): returns `ar_index` only while
  `ar_flip_flop == 0`, and 00h in the data state. A read of 3BAh/3DAh resets
  the flip-flop.

Both observations therefore show a Palette Address Source of 0 at the
moment of the `screendump`:

- `bd901fb4`: the first update ever, so the creation placeholder stays.
- `a74a54df`: later updates, so the black 640x400 frames of
  `vga_draw_blank`.

## What the adapter went through

Before this change, every INT 10h call in a VGA full screen ran this
sequence (`dosvm_vga_bios` → `dosvm_fullscreen_model_begin`/`end`):

1. **Capture** (`vga_hardware_capture_pages`). It read all registers. The
   attribute registers were read with the source clear, and the address
   was restored only after the 768-byte DAC read and its safe points. It
   then switched to `planar()` (SR01 = 21h, screen off; GR05 = 0 and
   GR06 = 5, a different shift-register mode for mode 13h and graphics
   addressing for text), read the guest's dirty pages, and rewrote every
   register with `registers()`. That rewrite included a synchronous
   sequencer reset (SR00 = 01h) and all 21 attribute registers with the
   source clear.
2. **The service** ran on the model.
3. **Load** (`vga_hardware_load`). It rewrote every register with the screen
   off and the attribute source clear, then wrote all 4 x 64 KiB of planes
   and the latches. Only then did it restore the registers and the guest's
   attribute address.

In the host replay of a mode-0Dh page flip, 331302 of the 331476 adapter
cycles of one AH=05h call had no valid display, and so did all 1344 of
its safe points. The replay wrote 262152 plane bytes (see Tests).

A real VGA BIOS does far less:

- SeaBIOS (QEMU's own VGA BIOS),
  [`vgasrc/stdvga.c`](https://github.com/coreboot/seabios/blob/rel-1.16.3/vgasrc/stdvga.c)
  `stdvga_set_displaystart`: AH=05h writes CRTC 0Ch and 0Dh and nothing
  else.
- [`vgasrc/stdvgaio.c`](https://github.com/coreboot/seabios/blob/rel-1.16.3/vgasrc/stdvgaio.c)
  `stdvga_attr_write`, for AX=1000h and the border:
  1. read 3DAh to reset the flip-flop;
  2. read 3C0h, the original address;
  3. write the index, which clears the source;
  4. write the data;
  5. write the original address back.

  Only the index and data writes run with the source clear.
  `stdvga_attr_read` (AX=1007h) also reads 3C0h only after the reset.

The IBM VGA/XGA Technical Reference (May 1992,
[bitsavers](https://bitsavers.trailing-edge.com/pdf/ibm/pc/cards/IBM_VGA_XGA_Technical_Reference_Manual_May92.pdf))
supports the same reading:

| Page | Topic | What it says |
| --- | --- | --- |
| 2-45 | Input Status 1 | Screen updates "may be made at any time without screen degradation". |
| 2-48, 2-100 | Synchronous reset | Needed only to change Clocking Mode bits 3 and 0 and Miscellaneous Output bits 3 and 2. |
| 2-49 | Screen Off (SR01 bit 5) | Blanks the display. |
| 2-54 | Memory Mode | Selects CPU addressing only. |
| 2-70 | CRTC protect (CR11 bit 7) | Write-protects CR00–CR07. CR07's line-compare bit is not protected. |
| 2-84 | GR05 | Bits 5–6 select the shift-register (scanout) format. |
| 2-86 | GR06 bit 0 | Selects graphics or alphanumeric scanout and the character-generator latches. |
| 2-89, 2-90 | Attribute Address register (3C0h) | Readable. Its flip-flop is reset by an Input Status 1 read and does not toggle on reads. Palette Address Source must be 0 to access the internal palette and 1 for normal display. Accessing the palette while it is 1 is unreliable. |
| 2-98 | Attribute access | Reset the flip-flop, write the index, then access the data. |

The four points the directive named:

- **Palette Address Source.** The old transfer kept it clear for the whole
  reload, and in the capture across the DAC read and its safe points.
- **3C0h flip-flop across a guest 3DAh read.** The guest's own resets are
  preserved, because the guest owns the ports. The old capture read 3C0h
  without a reset. If the guest's last attribute cycle had been an index
  write, such as the closing 20h of an IBM-style load, QEMU returned 00h.
  The transfer then wrote 00h back as the guest's address and left the
  display disabled until the guest wrote an index itself. The SoundSentry
  text border flash (`vga_sentry.h`) had the same read, and it also left
  the flip-flop in its data state after restoring.
- **Sequencer resets.** One on every capture and two on every load, for
  every INT 10h call, although no clock changed.
- **CRTC protection.** It was handled correctly; it was simply exercised on
  every call.

## Change

- `vga_hardware_update` (`src/kernel/vm/vga_hardware.c`) writes what the
  service changed, compared with the registers saved when the transfer
  began (`vga_hardware_regs_save`):
  - sequencer, CRTC and graphics registers, each only if changed. CR11's
    protect bit is cleared only when CR00–CR07 or CR11 change, and
    restored afterwards;
  - the DAC mask, and DAC entries that changed;
  - internal palette registers 00h–0Fh, each as `index, data`, with the
    guest's address written back right after the last one;
  - attribute registers 10h–14h with the guest's source bit kept;
  - plane memory only for the granules the service stored, with the
    latches as `load()` sets them.

  Memory goes through `cpu_planes()`, which programs only CPU addressing
  (SR04, GR01, GR03, GR04, GR05 bits 0–4, GR06 bits 1–3, GR08). Scanout
  bits, SR01 and the clocks are left alone. Afterwards `cpu_planes_end()`
  restores what it changed. The update returns false, writing nothing, if
  Miscellaneous Output, SR00 or an SR01 bit other than Screen Off changed:
  a mode set, which keeps the blanked full load.
- `dosvm_fullscreen_model_begin`/`end` (`src/kernel/vm/dosvm_fullscreen.c`)
  keep the model's presenter damage apart while the service runs. The
  model's dirty granules then name exactly the service's stores. The
  damage is merged back at the end, at a return to the window, or at the
  next begin.
- The capture before a service (`vga_hardware_capture_service`) reads the
  internal palette only for the services that return it, AX=1007h and
  1009h. Reading it requires the source clear (IBM 2-90). For the other
  services:
  - the sixteen palette registers hold an impossible value
    (`PALETTE_UNKNOWN`, FFh) in the model and in the saved registers. Any
    store by the service, even of the value the register held, is then
    written;
  - registers the service did not store keep the adapter's value, and the
    model gets its previous values back;
  - should a clock change force the full load, the unknown registers are
    first read from the adapter.

  The return to the window still captures every register.
- `vga_attr_address` (`vga_hardware.h`) reads 3C0h, resets the flip-flop
  through Input Status 1, and reads 3C0h again, as SeaBIOS does. A
  difference between the two reads shows a data state on adapters that
  hide the address there, such as QEMU. The capture records that state,
  and the restore (`indexes`) gives it back. On IBM VGA both reads are
  equal, so the state is assumed to be the index state, as before.
  `vga_sentry.h` uses the same helper and puts the flip-flop back as found.
- The capture after reading pages restores only what `cpu_planes()`
  changed, instead of rewriting every register.

Unchanged:

- the full load at entry and for clock changes;
- the Savage native path (`vga_hardware_load_blanked`, `capture_planes`);
- the windowed presenter;
- VBE full screen.

## Tests

The new vectors are in `tests/host/dosvm_egablank_test.inc`. They run in
the default `--dosvm` group, or alone with
`CIUKI_VM_EGABLANK=1|transport|sequence`.

The production transfer runs on the cvga card through an observer bus. After
every adapter cycle and at every safe point, the bus checks whether a
display is shown, both:

- as QEMU decides it: Attribute Address bit 5;
- as a real VGA does: SR01 Screen Off clear, SR00 out of reset, and the
  guest's GR05 shift mode and GR06 graphics bit.

The bus models QEMU's 3C0h data-state read and its 00h at 3C3h.

The sequence:

1. Mode 0Dh full screen, four page flips. Each draws the hidden page,
   resets the flip-flop with 3DAh, and calls AH=05h.
2. A 16-register fade out and in (AX=1000h), and the border (AX=1001h).
3. A guest-loaded palette register that leaves the flip-flop in its data
   state, followed by a flip.
4. A same-value AX=1000h store.
5. AX=1009h read-back.
6. A pixel (AH=0Ch).
7. Mode 13h with AX=1010h, AH=0Ch and AH=0Dh.
8. Text mode 3 with AH=02h and AH=0Eh.

After every call the adapter must equal the model: registers, DAC, planes,
latches and indexes. The transport test's QEMU bus
(`dosvm_fullscreen_test.inc`) now also models 3C0h, and checks that the
captured address and flip-flop state are restored.

Before the fix (the four production files at `HEAD`, test as here):

```text
CIUKI_VM_EGABLANK=transport
FAIL 97: fs_captured.seq_index==fs_saved.seq_index && ... && fs_captured.attr_index==fs_saved.attr_index
CIUKI_VM_EGABLANK=sequence
fx-egablank flip: ax=0501 cycles=331476 blank=331302 max_run=264031 blank_other=331049 points=1344 blank_points=1344 vram_reads=65538 vram_writes=262152 shown=1
FAIL 101: egb_shown() && !egb_blank && !egb_blank_points
CIUKI_VM_EGABLANK=sequence, built with -DFX_EGABLANK_BASELINE (end states only)
fx-egablank flip-after-guest-palette: ax=0501 cycles=265908 blank=265821 max_run=265821 blank_other=265561 points=1088 blank_points=1088 vram_reads=2 vram_writes=262152 shown=0
FAIL 109: egb_shown()
```

After the fix:

```text
fx-egablank flip: ax=0501 cycles=66501 blank=0 max_run=0 blank_other=0 points=272 blank_points=0 vram_reads=65537 vram_writes=0 shown=1
fx-egablank fade-out: ax=1000 cycles=933 blank=2 max_run=2 blank_other=0 points=16 blank_points=0 vram_reads=1 vram_writes=0 shown=1
fx-egablank flip-after-guest-palette: ax=0501 cycles=930 blank=0 max_run=0 blank_other=0 points=16 blank_points=0 vram_reads=1 vram_writes=0 shown=1
fx-egablank read-palette: ax=1009 cycles=974 blank=48 max_run=48 blank_other=0 points=16 blank_points=0 vram_reads=1 vram_writes=0 shown=1
fx-egablank pixel: ax=0c0e cycles=970 blank=0 max_run=0 blank_other=0 points=16 blank_points=0 vram_reads=1 vram_writes=8 shown=1
fx-egablank checks=20638 PASS
```

How to read these figures:

- **Page flips.** No cycle and no safe point without a display, and no
  plane write. The 65536 page reads are the four plane pages the fx-22
  dirty record names for the two guest pages drawn: their A0000h and
  B8000h aliases.
- **AX=1000h.** Its two cycles without a display are the index and the
  data write, as in SeaBIOS.
- **AX=1009h.** The 48 cycles are the palette read-back, which any BIOS
  does with the source clear.
- **Mode sets** (mode-13h, mode-3 rows). They still use the blanked full
  load and end with the new mode shown.

The exact commands and the full suite results are in
`build/codex/fx-egablank-report.md`.

## Limits

- An internal palette register the guest loads itself through the ports
  reaches the model only by AX=1007h/1009h or by the return to the window.
  Both capture it. The adapter always keeps it.
- Behaviour on real VGA hardware (the T23's Savage) and the QEMU
  calibration rerun of Cosmo's gameplay checkpoint are not part of this
  host evidence.
