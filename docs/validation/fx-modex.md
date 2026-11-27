# fx-modex: Jazz Jackrabbit's picture in full screen

Research and host evidence from 2026-10-31 (worktree `wt/fx-modex`). Host
evidence does not qualify the title on an image; the lead owns the QEMU
calibration rerun and the hardware check.

## Evidence

Calibration `5626a244` (Jazz Jackrabbit gameplay, Beta image `847d5a3b`,
profile `qemu-t23`) ran in full screen in BIOS mode 13h
(`provider=firmware-video`). Its run directory is no longer in
`CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`. What remains is
`CiukiOS-wt-dos-cal/build/calibration/gameplay/jazz/`: `run.json`, the
checkpoint log and the checkpoint picture, taken about 34 s after the
full-screen entry (kernel tick 163617).

- The checkpoint is QEMU's 640x400 raster with exactly two colours: 144112
  pixels of (15, 7, 31), the six-bit DAC value (3, 1, 7), and a black
  rectangle at x 100-543, y 138-389.
- 400 scanlines means a vertical display end of 18Fh, the standard mode 13h
  raster. The title's own unchained raster (below) has 398 lines, so the
  checkpoint shows a mode 13h screen, not the level.
- In full screen no VGA port traps (the `perf_port` rows list only 20h,
  22Ch/22Eh and the DMA ports) and the aperture does not fault (`pf=0`):
  the guest's port and memory cycles reach the adapter directly. The only
  transfers are the guest's INT 10h calls.

The directive's description of the other captures (a dark purple field with
a black rectangle for about 60 s, near-black screens with fragments of the
Jazz sprite, the level as scrambled data with colour fringes) is the only
record of them.

## What the title does

A scratch copy of the shareware archive (`build/downloads/dos-titles/jazz.zip`)
was read statically and deleted afterwards. `JAZZ.EXE` is a 16-bit NE
executable run by Borland's RTM (`RTM.000`) on our DPMI host. Offsets are
segment:offset in the NE image; no title byte is in a tracked file.

| Where | What |
| --- | --- |
| 4:3E97 | Black DAC by ports, INT 10h AX=0013h, black DAC, CR09=41h |
| 4:3ED1 | The 60 Hz unchained raster: SR04=06h, synchronous reset, CR06=0Dh, CR07=3Eh, CR09=41h, CR10=CAh, CR11=ACh, CR12=8Dh, CR14=00h, CR15=C7h, CR16=06h, CR17=E3h, SR02=0Fh (VT 20Dh, VDE 18Dh: 398 lines, 199 rows) |
| 4:3F29 | The other unchain: SR04 chain-4 off, GR05 bit 4 and GR06 bit 1 off, CR14 bit 6 off, CR17 bit 6 on |
| 4:3F6F | Level init: 3E97, then 3ED1 or 3F29 by a flag, SR02=0Fh, 64 KiB cleared |
| 1:011F | Level setup: start address 0AD4h, AR13=0, CR13=2Ah (336 pixels), CR07 bit 4 on, CR09 bits 6-7 off, CR18=4Dh (line compare 14Dh: the panel from row 167), AR10=61h (pan reset at the split) |
| 5:91EA | Each frame: wait for no retrace, CR0Ch/0Dh, wait for retrace, AR13=(x AND 3)*2 |
| 6:25C7, 6:25CF | GR05=59h / 40h around write-mode-1 latch copies |
| 6:2B0F | `LES DX,[BP+6]`, INT 10h AX=1012h BX=0 CX=256: the palette from a far pointer |
| 2:16A3 | The menu: 4:3E97 (mode 13h), MENU.000 into RAM, then 6:2B0F with DS:3722h |
| 4:0B4B | The level: 6:2B0F with SS:BP-316h |
| 1:3D95 | INT 10h AX=1017h BX=0 CX=256 into SS:BP-48Eh |

So the menus are chained mode 13h screens and the levels are Mode X with
a virtual width, a line-compare split, start-address and pel-panning
scrolling. Every palette the title sets through the BIOS comes from a
protected-mode pointer.

RTM's direct vector installations (DPMI 0205h) are for INT 21h, 2Fh and
31h; no `mov bl,10h` occurs in it. Borland's own host (`DPMI.000`, DPMI16BI) installs handlers for INT 10h, 15h
and 33h (DPMI 0205h at file offset B389h): the title expects its host to
translate them.

## Cause

Our host advertises the MS-DOS extensions (fx-dpmi16/fx-dpmi21) but
translated only INT 21h. A protected-mode INT 10h was reflected with the
segment registers zero (DPMI 0.9 section 3.2), so:

- AX=1012h loaded 768 bytes at 0000:DX of the VM's conventional memory as
  the palette: the menu's at linear 3722h, the level's at the stack offset;
- AX=1017h stored the DAC over 768 bytes of conventional memory at 0000:DX.

[MS-DOS API Extensions for DPMI Hosts](https://docs.pcjs.org/specs/dpmi/1991_03_11-MSDOS_DPMI_EXTENSIONS.pdf),
pre-release 0.04, section 9.1.2: "Function 10h -- Set Palette Registers.
All subfunctions of this API are supported." Section 9.1.3 supports AH=13h
(write string) up to 2 KiB; section 9.1.4 lists AH=11h, 12h, 14h, 15h, 1Bh
and 1Ch as not supported with pointers. HX's HDPMI translates the same
AH=10h subfunctions through its transfer buffer
([`Src/HDPMI/INTXXAPI.ASM`](https://github.com/Baron-von-Riedesel/HX/blob/master/Src/HDPMI/INTXXAPI.ASM),
`intr1010`: AL=02h, 09h, 12h, 17h).

A garbage palette leaves every shape in place and changes only colours.
Two dark colours on a mode 13h menu, near-black screens with fragments and
a level in noise colours are what it produces. That the captures were
exactly this is an inference: they no longer exist, and the calibration
rerun must confirm it.

## The Mode X path

The directive's hypothesis was a presentation defect in unchained mode.
The host probe below runs the title's register sequence and finds none:

- **Window.** For eight scroll positions, the production window presenter
  and the retained presenter both show the oracle's frame. The positions
  cover all four pan values and start addresses across the virtual width.
  The frames include the split with its pan reset and the rows written by
  the GR05=59h latch copies.
- **Full screen.** On a model of QEMU's adapter, the guest's own cycles,
  BIOS palette transfers between frames and the return capture leave
  QEMU's raster exact for the same eight frames. The window then shows the
  captured frame.

The model and both presenters follow the IBM VGA/XGA Technical Reference
(May 1992,
[bitsavers](https://bitsavers.trailing-edge.com/pdf/ibm/pc/cards/IBM_VGA_XGA_Technical_Reference_Manual_May92.pdf)):

| Page | Register | Behaviour used |
| --- | --- | --- |
| 2-71 | Offset (CR13) | The next row starts 2 (byte mode) or 4 address units later |
| 2-72, 2-74 | Underline Location (CR14 bit 6), CRT Mode Control (CR17 bit 6) | Byte, word or doubleword scan addresses |
| 2-77 | Line Compare (CR18, CR07 bit 4, CR09 bit 6) | At the target line the internal start address is cleared |
| 2-95 | Horizontal PEL Panning (AR13) | Mode 13h: values 0, 2, 4, 6 shift 0-3 pixels |
| 2-98 | Attribute Mode Control (AR10 bit 5) | A line compare forces the pan to 0 until vertical sync |

Michael Abrash's *Graphics Programming Black Book*
([text](https://github.com/jagregory/abrash-black-book)) gives the same
practice:

- chapter 47, "Mode X: 256-Color VGA Magic": doubleword mode off, byte
  mode on;
- chapter 48, "Mode X Marks the Latch": latch copies;
- chapter 23, "Bones and Sinew": smooth panning with AR13 and the start
  address;
- chapter 30, "Video Est Omnis Divisa", and chapter 44: the split screen
  and AR10 bit 5.

[DOSBox Staging v0.82.2](https://github.com/dosbox-staging/dosbox-staging/tree/v0.82.2/src/hardware)
implements the same:

- `vga_attr.cpp`: `pel_panning = (val & 7) / 2` for M_VGA;
- `vga_draw.cpp`: start address times 4 plus the pan, and
  `split_line = (line_compare + 1) / lines_scaled` with `VGA_ProcessSplit`
  clearing the pan.

## QEMU deviations found on the way

QEMU v11.1.2 ([`hw/display/vga.c`](https://github.com/qemu/qemu/blob/v11.1.2/hw/display/vga.c),
[`vga-helpers.h`](https://github.com/qemu/qemu/blob/v11.1.2/hw/display/vga-helpers.h)):

1. **CPU plane addressing follows the CRTC.** QEMU stores the planes
   compacted by display address. `vga_mem_writeb` and `vga_mem_readb`
   shift a CPU offset right by two while CR14 bit 6 is set, and by one in
   odd/even word mode; the source comment calls this a deliberate
   simplification. Our transfers write the model's physical plane bytes
   with chain-4 off (`cpu_planes`, `planar`). In chained mode 13h
   (CR14=40h), plane bytes 4n..4n+3 then fall on one QEMU cell, and the
   last store is the hole byte 4n+3, not the displayed byte 4n:
   - the full-screen load at entry loses a mode 13h picture drawn in the
     window;
   - a BIOS service that stores pixels in full screen (AH=0Ch, a mode
     set) loses them.

   Word mode does not apply: `cpu_planes` sets SR04 bit 2 and clears GR05
   bit 4. Jazz's levels (CR14=00h) are not affected; its menus would be
   whenever an entry or a pixel service met a drawn picture.
2. **256-colour pel panning steps 4 pixels in QEMU's fast path.**
   `vga_draw_line8d2` takes `hpel = (AR13 >> 1) & 3`. When the line does not
   wrap, it advances the source by `hpel * 4` bytes, which is four pixels
   per step. Its panning-buffer path returns `panning_buf + 8 * hpel` bytes,
   which is one pixel per step, as on IBM VGA (figure 2-88) and in DOSBox.
   The fast path came with commit 4d6c3105 ("vga: optimize horizontal pel
   panning in 256-color modes") and is unchanged on QEMU master. On QEMU,
   Jazz's horizontal smooth scrolling therefore jumps by up to 12 pixels
   inside each 4-pixel step. Hardware is not affected, and a guest or
   transport cannot change this. Record it beside the known TCG deviations
   (`docs/validation/2026-10-09-f0/README.md`); that file is the lead's to
   change.

## Changes

- `src/kernel/vm/dpmi_dos.c`, `dpmi_dispatch.c`, `dpmi_internal.h`.
  `dpmi_dos_int10` translates a protected-mode INT 10h through the TLB, as
  fx-dpmi21 does for INT 21h:
  - AX=1002h (17 bytes in) and AX=1012h (CX*3 in);
  - AX=1009h and AX=1017h (out, copied back);
  - AH=13h (CX or 2*CX bytes from ES:BP).

  The record carries vector 10h, and `dpmi_dos_return` copies the buffers
  and restores DX/BP without the INT 21h result handling. Register-only
  subfunctions keep the plain reflection. INT 10h has no error convention,
  so a buffer the client cannot address, or one over 2 KiB, is refused
  without calling the BIOS (`[dpmi] dos_refused ... why=video_pointer|video_length`)
  and the registers come back unchanged.
- `src/kernel/vm/vga_hardware.c`. The load and the BIOS-service update
  write each 4-byte group with its first byte last when the adapter's
  CR14 bit 6 is set. The latch load restores byte FFFCh after FFFFh. On
  IBM-addressed adapters the four bytes are distinct, so only the order
  changes. Safe points stay one per 256 bytes.

The model's doubleword scan address is `(n << 2) & FFFCh`. IBM's table on
page 2-74 also routes counter bits 12-13 to address bits 0-1. That matters
only for chained data reinterpreted after an unchain without a clear. It
predates this directive and is left as it is.

## Tests

`tests/host/dosvm_modex_test.inc` runs in the default `--dosvm` group, or
alone with `CIUKI_VM_MODEX=window|qemu|dw|dpmi` (`1` for all). It contains
no title code or asset: the pictures are arithmetic and the register
writes are the ones in the table above.

- **window.** INT 10h AX=0013h, the 60 Hz raster, the level and eight
  frames through the production ports and window. Each pixel of the
  production presenter (and the retained one) is checked against the
  oracle.
- **qemu.** A QEMU std VGA model: the cvga register file with QEMU's
  3C0h/3C3h reads, a port of `vga_mem_readb`/`vga_mem_writeb` over
  compacted VRAM, and the 256-colour `vga_draw_graphic` raster with the
  panning-buffer pan. The steps:
  1. a mode 13h picture drawn in the window, then the full-screen entry
     load;
  2. a BIOS pixel in full screen;
  3. the title's mode set, unchain and level as direct guest cycles,
     frames, AX=1012h/1017h/1012h transfers and eight more frames;
  4. the return to the window.
- **dpmi.** 16-bit and 32-bit clients (the 32-bit one with an offset above
  64 KiB): AX=1012h, 1017h, 1002h, 1009h and AH=13h through a selector
  above 1 MiB; AX=1010h plain; a buffer past the segment limit and a
  2100-byte one refused.

Before the fix (`HEAD` sources with this test):

```text
CIUKI_VM_MODEX=window: PASS, every frame wrong=0
CIUKI_VM_MODEX=qemu:
fx-modex qemu entry mode 13h: cr14=40 wrong=127498/128000 first=00 expected=05
FAIL 350: !bad
CIUKI_VM_MODEX=dpmi:
fx-modex dpmi 16-bit AX=1012h: dac matching the client's buffer=12/768 dac[1]=3f 3f 3f
FAIL 433: same == 768 && ...
```

With `-DFX_MODEX_BASELINE` (`HEAD` sources; the two mode 13h checks only
report):

```text
fx-modex qemu pixel mode 13h: got=00 expected=07 neighbour=00 expected=0a
fx-modex qemu frame sx=... wrong=0 (all eleven), return to window: wrong=0
```

The Mode X part passes on the old transfer: Jazz's levels never depended
on it.

After the fix:

```text
fx-modex qemu entry mode 13h: cr14=40 wrong=0/128000 first=05 expected=05
fx-modex qemu pixel mode 13h: got=07 expected=07 neighbour=0a expected=0a
fx-modex dpmi 16-bit AX=1012h: dac matching the client's buffer=768/768
fx-modex dpmi 16-bit AX=1017h: buffer exact, low memory 2000h-2FFFh untouched
fx-modex checks=552857 PASS
```

The exact commands and the suite results are in
`build/codex/fx-modex-report.md`.

## Limits and follow-ups

- The calibration rerun must show the menus and levels in their colours.
  The 4-pixel QEMU pan step will remain visible while Jazz scrolls on
  QEMU.
- Pointer INT 10h functions the extensions list as unsupported (AH=11h,
  12h, 1Bh, 1Ch, VBE 4Fxxh) keep the plain reflection with ES=0, as
  before.
- In the window, GR05=59h latch copies (read mode 1 with the odd/even bit)
  are emulated byte by byte: `cvga_planar_run` declines GR05 bits 3-4.
  This is a speed question for Jazz in a window, not a picture defect.
