# fx-fstext: full-screen text mode on QEMU shows every character in every other cell

Research and host evidence from 2026-11-01 (worktree `wt/fx-fstext`, from
`wt/integ-beta` `6590eea64`). Host evidence does not qualify an image; the
lead owns the QEMU rerun (`acc-dos-games`, war2) and the hardware check.

## 1. Evidence

fx-war2ret (`docs/validation/fx-war2ret.md` section 5) found it while
tracing Warcraft II: the screendump `screen-36-war2-fullscreen-auto.ppm` of
runs `07899f25` and `f99b6aab` (`acc-t23`, QEMU `-vga std`) shows the
game's fatal-error text in a VGA full screen as `E.R.R.O.R.:.`, one
character in every other cell. The T23 (Savage) shows the same screen
correctly.

The host test of this directive reproduces it through the production
paths (section 6): before the fix, QEMU's text cells 0-11 after
Warcraft II's sequence are `E.R.R.O.R.:.` (1003 of 2000 cells wrong), and a
text screen entering full screen from the window shows `C.I.U#K1I?.M`
instead of `CIUKI DOS` (1010 of 2000 cells wrong).

## 2. Research

### 2.1 IBM VGA memory organisation

FreeVGA, the register reference of the IBM VGA
([sequencer](https://web.stanford.edu/class/cs140/projects/pintos/specs/freevga/vga/seqreg.htm),
[graphics](https://web.stanford.edu/class/cs140/projects/pintos/specs/freevga/vga/graphreg.htm),
[CRTC](https://web.stanford.edu/class/cs140/projects/pintos/specs/freevga/vga/crtcreg.htm),
[external](https://web.stanford.edu/class/cs140/projects/pintos/specs/freevga/vga/extreg.htm)):

- Sequencer Memory Mode (SR04) bit 2, O/E Dis.: "When this bit is set to 0,
  even system addresses access maps 0 and 2, while odd system addresses
  access maps 1 and 3. When this bit is set to 1, system addresses
  sequentially access data within a bit map". Bit 1, Ext. Mem, enables
  memory above 64 KiB and the character map selection; bit 3 Chain 4.
- Graphics Mode (GR05) bit 4, Host Odd/Even: the read-side odd/even
  addressing, which "normally follows" SR04 bit 2.
- Miscellaneous Graphics (GR06) bit 1, Chain O/E: "When set to 1, this bit
  directs the system address bit, A0, to be replaced by a higher-order bit.
  The odd map is then selected when A0 is 1, and the even map when A0 is
  0." Bits 2-3 select the CPU window (A0000h 128 KiB, A0000h 64 KiB,
  B0000h 32 KiB, B8000h 32 KiB); bit 0 selects graphics or alphanumeric
  addressing.
- Misc Output bit 5, O/E Page: "Selects the upper/lower 64K page of memory
  when the system is in an eve/odd mode (modes 0,1,2,3,7)."
- CRTC Mode Control (CR17) bit 6: 0 word mode, 1 byte mode; bit 5, Address
  Wrap: "selects the memory-address bit, bit MA 13 or MA 15, that appears
  on the output pin MA 0, in the word address mode." Underline Location
  (CR14) bit 6: "memory addresses are doubleword addresses." Offset (CR13):
  the address difference between two character rows.
- Character Map Select (SR03): font maps in plane 2 at 0000h, 4000h, 8000h,
  C000h, 2000h, 6000h, A000h, E000h, read from consecutive offsets.

Mode 03h (`virtual_vga.c` mode table, SeaVGABIOS values): SR04 02h, GR05
10h, GR06 0Eh, CR17 A3h, CR14 1Fh, Misc 67h. A character written at CPU
B8000h+2n goes to plane 0 and its attribute at B8000h+2n+1 to plane 1, both
at plane offset 2n; the word-mode CRTC scans display address d at plane
offset d<<1 with MA15 in MA0, i.e. 2d for every d below 8000h. This is the
model's layout (`virtual_vga.c` `memory_address`, `scan_address`).

Which higher-order bit replaces A0 is not named by the IBM reference. The
OS/2 Museum's survey
([VGA Memory Access Is Complicated](https://www.os2museum.com/wp/learn-something-old-every-day-part-xxi-vga-memory-access-is-complicated/))
quotes the Matrox MGA-1064 specification: A16 when GR06 selects the
128 KiB map, otherwise the Misc Output page bit, whose polarity differs
between vendors (Matrox: 1 = high page; ATI 264VT, Cirrus Alpine: 1 = low
page). Every VGA shows the BIOS's own text, written through the CPU at
B8000h+2n, at word-mode scan address 2n, so in the mode 03h state each card
maps those CPU offsets where its CRTC scans them.

### 2.2 QEMU's std VGA (hw/display/vga.c, v11.1.2, identical on master)

[hw/display/vga.c](https://gitlab.com/qemu-project/qemu/-/blob/v11.1.2/hw/display/vga.c)
(the local `qemu-system-i386` is 11.1.2):

- `vga_mem_writeb` (lines 872-): with SR04 bit 2 clear the plane mask is
  `(addr & 1) ? 0x0a : 0x05` (913); GR06 bit 1 clears A0 (915); then
  "Doubleword/word mode" (920-941): CR14 bit 6 shifts the offset right by
  two, otherwise SR04 bit 2 clear with CR17 bit 6 clear shifts it right by
  one. The comment says these modes "should be honored when displaying, not
  when reading/writing to memory", and that QEMU shifts on memory access
  instead "because it allows more optimizations ... and simplifies the
  draw_line handlers"; font data in plane 2 is written with SR04 bit 2 set
  and is therefore not shifted.
- `vga_mem_readb` (791-866): the same with GR05 bit 4 in place of SR04 bit
  2 (odd/even plane select at 825, shift at 836-841).
- `vga_draw_text` (1196-): the cell of display address d is the 32-bit VRAM
  word at `(start + d) * 4` (1305, 1315: character byte 0 = plane 0,
  attribute byte 1 = plane 1), `src += 4` per character (1384); line advance
  `CR13 << 3` bytes, i.e. 2*CR13 cells (1105); glyphs from plane 2 at
  `font_base + 32 * 4 * ch` (1216, 1330), consecutive plane 2 offsets.

So QEMU keeps text cell n at plane offset n of planes 0/1, where its own
word-mode CPU accesses put it and its scanout reads it; IBM VGA keeps it at
plane offset 2n. A sequential store (SR04 bit 2 set, word mode) is not
shifted: plane offset 2n of the model lands in QEMU cell 2n.

### 2.3 DOSBox

- DOSBox-X
  [src/hardware/vga_memory.cpp](https://github.com/joncampbell123/dosbox-x/blob/dosbox-x-v2025.05.03/src/hardware/vga_memory.cpp)
  `VGA_Generic_Read_Handler`/`VGA_Generic_Write_Handler` (266-365):
  physical planes; SR04 bit 2 clear selects the plane with A0 ("Real
  hardware experience says that despite the name, the Odd/Even bit affects
  reading as well"); GR06 bit 1 replaces A0 by A16 (A14 without SR04 bit 1),
  "probably ... depending on Extended Memory bit". The model follows this
  (A16), with physical plane offsets as on IBM VGA.
- DOSBox Staging
  [src/hardware/video/vga_memory.cpp](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/video/vga_memory.cpp)
  keeps text as a linear store of character/attribute pairs: with GR06 bit
  1 set the CPU window maps it directly; `VGA_TEXT_PageHandler` (556-) gives
  the sequential view (read map 0 = byte 2n, 1 = byte 2n+1, 2 = the font);
  [vga_draw.cpp](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/video/vga_draw.cpp)
  `VGA_TEXT_Draw_Line` (862-) reads `vidmem[cx * 2]` and `+ 1`.

Three implementations, three storage layouts for the same text: IBM's
physical planes (DOSBox-X, the model), QEMU's compacted cells, DOSBox
Staging's interleaved pairs. What they share is the CPU's odd/even view:
character n at window offset 2n, attribute at 2n+1, and the scanout that
shows it.

## 3. Cause

`vga_hardware.c` moves the model to the adapter and back with sequential
plane addressing (SR04 06h, GR05 bit 4 clear, GR06 05h): entry `load`, the
transfer bracket `capture_service`/`update` around each full-screen INT 10h
(and the Print Screen copy), the return `capture_pages`. That is exact on
IBM VGA. On QEMU in a text mode (CR17 word mode) it stores model plane
offset 2n, character n, at QEMU cell 2n, and reads QEMU cell n into model
offset n:

- entry from a text window: the screen shows `C.I.U.K.I`;
- Warcraft II's fatal error (fx-war2ret): INT 10h 0003h after a mode 13h
  full screen loads the cleared text screen, each teletype stores its
  character at cell 2n: `E.R.R.O.R.:.`;
- a program's own text stores in full screen (correct on QEMU) are read
  back at the wrong model offsets by the next transfer or the return, so
  the window, the Print Screen copy and later transfers are wrong too.

fx-modex had solved the doubleword (CR14) case by store order, since QEMU
shifts sequential accesses too there; in word mode QEMU shifts only
odd/even accesses, so no order of sequential stores can reach its layout.

## 4. Decision and fix

The model stays the IBM VGA layout. The full-screen transport additionally
stores and reads the cells of planes 0/1 through the guest's own odd/even
CPU window, as the guest and the VGA BIOS address them, whenever the CRTC
is in word mode (CR17 bit 6 and CR14 bit 6 clear) with a text scanout
(GR06 bit 0 clear, whatever CPU addressing a font load in progress has set)
or with the guest's odd/even stores (SR04 bit 2 clear: the CGA-compatible
modes), and the memory decode is on (Misc Output bit 1, 3C3h). A word-mode
tweak of unchained 256-colour memory (SR04 06h, GR06 bit 0 set) stores
sequentially, which QEMU does not shift either, so it keeps the sequential
layout (`cells_odd_even`). This is not an adapter detection: every adapter
gets the same cycles.

- Odd/even addressing (`odd_even`): SR02 03h, SR04 02h, GR01/GR03 0, GR04
  0, GR05 = shift bits | 10h, GR06 = the guest's map and alphanumeric bit |
  02h, GR08 FFh; the guest's Misc Output (its page bit) stays loaded. The
  CPU offset of plane p byte k is `(k & FFFEh) | p | (k & 1) << 16` in the
  guest's map (`cell_address`, the inverse of the model's
  `memory_address`).
- `load` (entry; the transfer's full reload): after the sequential stores
  of all four planes, every cell of the guest's window through odd/even
  writes, then the latch load and registers as before. Mode 03h: 32 KiB
  more writes (the B8000h window).
- `update` (transfer end): after the sequential stores of the damaged
  granules, the damaged cells of planes 0/1 through odd/even writes, and
  also the cells at the plane offsets just stored sequentially (a
  compacting adapter shows a sequential store at plane offset c as cell c:
  `cell_of`). A transfer that changes CR14 bit 6 or CR17 bit 6 (a mode set
  with the same clocks, e.g. 13h to 0Eh) now returns false: the caller
  loads everything under the new CRTC, as a VGA BIOS mode set reprograms
  with the sequencer in reset; stores under the old CRTC would leave a
  compacting adapter in the old layout (fx-modex's doubleword case too).
- `capture` (transfer begin, Print Screen copy, return): per captured 4 KiB
  page, after the sequential reads of the four planes, the page's cells of
  planes 0/1 through odd/even reads.
- Font (plane 2) and plane 3 stay sequential: both adapters read glyphs from
  consecutive plane 2 offsets.
- `vga_hardware_load_blanked` and `vga_hardware_capture_planes`, the native
  providers' save and restore of one adapter (Savage), stay physical: the
  same adapter both ways is exact.

On IBM VGA the odd/even pass writes (or reads) the bytes the sequential one
did: the T23 keeps the exact physical copy, including the plane 0/1 bytes no
odd/even access reaches (checked by the host test). On QEMU the adapter
then holds each cell where its scanout and the guest's next access look; on
any adapter the result is what the guest's own text stores would have left.
The cost on hardware is about 32 KiB more aperture writes per text-mode
entry and 4 KiB more reads per captured text page (the T23's measured
0.86 us per read, fx-22: about 3.5 ms per page).

Files: `src/kernel/vm/vga_hardware.c` (`cells_odd_even`, `cell_address`,
`odd_even`, `cells_store`, `cell_of`, `cells_load`; `load`, `update`,
`capture`), `src/kernel/vm/vga_hardware.h` (contract comments).

## 5. Audit of the class

Every place that stores or reads VGA planes for a full screen:

| Path | Function | Before | After |
| --- | --- | --- | --- |
| Entry (Alt+Enter, automatic, retry) | `dosvm_fullscreen_enter` → `vga_hardware_load` | sequential only | + odd/even cells |
| INT 10h in full screen, transfer begin | `dosvm_fullscreen_model_begin` → `vga_hardware_capture_service` | sequential only | + odd/even cells per page |
| Print Screen text copy in full screen | `dosvm_clipboard_checkpoint` → `model_begin`/`model_end` | as above | as above |
| INT 10h transfer end, incremental | `dosvm_fullscreen_model_end` → `vga_hardware_update` | sequential granules | + changed cells and overwritten cells; CRTC addressing change → full load |
| INT 10h transfer end, full | `model_end` → `vga_hardware_load` | sequential only | + odd/even cells |
| Return (hotkey, background, watchdog, stop) | `dosvm_fullscreen_leave` → `vga_hardware_capture_pages` | sequential only | + odd/even cells per page |
| VBE mode in full screen | linear framebuffer transport | not VGA planes | unchanged |
| SoundSentry | `vga_sentry.h` | registers only | unchanged |
| Savage native save/restore | `supersavage_mode.c` → `capture_planes`, `load_blanked` | physical, same adapter | unchanged |

The other text modes (00h-02h: same addressing; 07h is refused by the
full-screen entry) take the same path; mode 13h (doubleword) and the planar
modes (byte mode) do not.

## 6. Host tests

`tests/host/dosvm_fstext_test.inc` (`dosvm_test`, in the default sequence;
`CIUKI_VM_FSTEXT=1|text|war2|addressing|unchained|qemu|ibm`), each sequence on QEMU's
memory model (`qv_*` of fx-modex, hw/display/vga.c 11.1.2, scanout as
`vga_draw_text`) and on an IBM VGA (the cvga model as the card). The entry
runs the production `dosvm_fullscreen_enter` with its load routed to that
bus at the `vga-load` checkpoint.

- `text`: mode 03h in the window with text, attributes, page 1 text and
  plane 0/1 bytes no odd/even access reaches; entry: all 2000 cells, the
  font in plane 2, the guest's odd/even reads of the whole B8000h window;
  IBM: every plane byte equal to the model; AH=05h page 1 and back; the
  program's own stores in full screen, then AH=02h/0Eh teletype through
  transfers; the Print Screen copy's transfer bracket; the return capture
  (window cells, plane 0 odd bytes kept on IBM, the window draws the text);
  re-entry.
- `war2`: mode 13h full screen, INT 10h 0003h and `ERROR:` by teletype,
  Alt+Enter: `ERROR:` in consecutive cells, then in the window.
- `addressing`: mode 13h picture, full screen, INT 10h AX=008Eh (0Eh,
  memory kept): the adapter's planes in the byte-mode layout.
- `unchained`: mode 13h full screen, the guest's own SR04 06h and CR14 00h
  under CR17 A3h (word mode, unchained), sequential stores at plane offsets
  200h/201h, return: the model holds them at those offsets (a guard of the
  gate; it passes with the original transport too).

| Test | Before the fix (QEMU) | After |
| --- | --- | --- |
| text, entry | FAIL: cells 0-11 `C.I.U#K1I?.M`, 1010/2000 wrong | PASS on QEMU and IBM |
| war2 | FAIL: `E.R.R.O.R.:.`, 1003/2000 wrong | PASS: `ERROR:` |
| addressing | FAIL: 63750/64000 plane bytes wrong | PASS |
| unchained | PASS | PASS (FAIL, 00h at 200h, without the GR06/SR04 gate) |
| every sequence on IBM VGA | PASS | PASS |

Ablations of the fix, QEMU sequence `text`: without the capture pass the
transfer after the program's own stores reads them at the wrong model
offsets (22/2000 wrong, `DIR` missing from the model); without the update
pass the teletype cells are wrong (4/2000); without the repair of the cells
overwritten by sequential granule stores, `OK` also appears two rows below
(2/2000).

Suites run with `nice -n 19`: see the report
`build/codex/fx-fstext-report.md`.

## 7. For the lead

- QEMU rerun (`acc-dos-games`, war2, or any DOS text screen in full screen
  on `-vga std`): text in consecutive cells, the same screen in the window
  after the return.
- The T23 path is unchanged in result (exact physical copy); the odd/even
  pass adds the cycles listed in section 4.
