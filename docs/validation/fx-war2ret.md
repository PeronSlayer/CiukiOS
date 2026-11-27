# fx-war2ret: Warcraft II's window after the full-screen return

Research and host evidence from 2026-10-31 (worktree `wt/fx-war2ret`, from
`wt/integ-beta` `ac7255eee`). Host evidence does not qualify the title on an
image; the lead owns the `acc-dos-games` rerun on QEMU and the hardware
check.

## 1. Evidence

Run `07899f25` (`acc-t23`, case `acc-dos-games`, Beta image `ee36794b`, VM
generation 9905), serial lines:

| Line | Record | Reading |
| ---: | --- | --- |
| 1753 | `[vm-audio] vm=1 gen=9905 attach=0 base=220 irq=7 dma=1,5 dsp=4.05` | the SB16 is attached |
| 1808 | `[vm-audio] vm=1 play_dma=5 hz=22050 units=1` | first Miles SB16.DIG IRQ check, still in the window |
| 1813-1817 | `fullscreen_request ... mode=19`, `fullscreen=1 ... mode=19`, `fullscreen auto ... result=entered` | the first mode 13h starts full screen (fx-dosfull) |
| 1825 | `[dpmi] exception vm=1 client=1 n=03 ... cs=01f7 eip=0023789f ... code=b801000000e8` | Warcraft II's fatal-error routine (see 2.1) |
| screen-36 | QEMU screendump 8 s after the entry: `ERROR:`, `Error resetting digital sound.`, `Press any key...` | the game stopped in text mode |
| 1849-1854 | `kbd ... data=9c`, `fullscreen_watchdog ... cause=hotkey`, `fullscreen_return ... transfer=0 capture=complete capture_pages=0/0`, `fullscreen=0 ... cause=hotkey` | the case's own Alt+Enter |
| 1864 | `[dosvm-window] video vm=1 gen=9905 vbe=0 width=640 height=400 text=1` | the window states the VM's text mode |
| 1865-1866 | `cadence ... blocks=1 ... irq_latency_avg_us=1142` | one digital block for the whole session: the first IRQ check |
| after 1866 | `perf ... pm=0..20 idle_28=40..140` | the VM waits in DOS character input (the game's "Press any key") |

Run `f99b6aab` (image `847d5a3b`) is identical: the same exception record
(`eip=0023789f`), the same screendump. Run `3a18713e` (image `3a7c03d8`,
2026-10-30) returned during `transfer_ax=0e73`, an INT 10h teletype `s` of
the same message. The last run where the case's Warcraft II played its intro
is `bc14f763` (2026-10-29, image `7c01ad46`): QEMU refused full screen then
(`fullscreen_transport_fault`), the game ran in its window, and its digital
audio ran (`cadence blocks=37..54`).

The hotkey return is the case's Alt+Enter: `tests/suites/acc-t23.json`,
step `war2-fs-auto-entered`, action `alt+ret` after an 8 s settle. Nothing
spurious triggered it.

## 2. Cause

### 2.1 Warcraft II (demo v1.20, WAR2.EXE, DOS/4GW Professional)

From the pinned demo's LE objects and fixups (scratch copy outside the
repository, deleted after the analysis; no game bytes are reproduced here):

- Object 1 offset 257BCh, called with a digital-sound setting: when the
  setting changes it stops digital sound, uninstalls the DIG driver, calls
  object 1 offset 4143Dh with (1, setting) (the routine's own trace string
  is `AIL_set_preference(%d,%d)`), changes to `drivers` and calls object 1
  offset 42567h (trace string `AIL_install_DIG_INI(0x%X)`). Result 2
  (`AIL_INIT_FAILURE`) pushes `Error resetting digital sound.` and calls
  the fatal-error routine; result 1 (no INI) leaves sound off.
- Object 1 offset 4C898h, the fatal-error routine: `INT 3` (the logged
  `[dpmi] exception ... n=03`, whose code bytes `b8 01 00 00 00 e8` are the
  next instruction), the shutdown chain (video back to text mode), `ERROR:`,
  the message, `Press any key...`, a key wait, `exit(1)`.

The game therefore installs its digital driver a second time after its first
mode 13h; that install failed only in full screen.

### 2.2 Miles SB16.DIG (AIL 3.03, `DRIVERS\SB16.DIG`)

Its VERIFY_IO function (dispatch 304h, offset 844h): DSP reset and version
(at least 4.00), IRQ and DMA from mixer registers 80h/81h, its own IRQ
handler, a 4-byte buffer on the 16-bit DMA channel in single mode (48h), DSP
`41h 56h 22h` (22050 Hz) and `B0h 30h 00h 00h` (16-bit single-cycle signed
stereo, one frame: the logged `play_dma=5 hz=22050 units=1`), then up to 35
calls of its delay routine with AX=1, checking the handler's flag after each.
The delay routine (offset 303h) waits AX vertical retraces on Input Status 1
at `[0040:0063]+6`: while VR is clear, then while VR is set. The deadline of
the IRQ check is therefore 35 frames, about 500 ms on a VGA at 70 Hz.

### 2.3 The status register in a VGA full screen

In the window, 3DAh traps and `dosvm_vga_status` (`dosvm_vga.c`) gives VR
once per programmed frame (70.09 Hz for mode 13h) for a minimum number of
reads; the 35-retrace wait lasts about 500 ms of guest time with an exit per
read, the virtual SB16 completes its one-frame block on the VM audio
timeline, IRQ 7 reaches the handler, and the check passes (line 1808, IRQ
latency 1142 us).

A VGA full screen gives the VM the adapter's ports through the I/O bitmap
(`dosvm_fullscreen_switch`, `arch_vga_io`), as Windows 98 gives a
full-screen VM the display (`dosvm_internal.h`, `dosvm_vga_ports_modeled`).
3DAh then reads the adapter. QEMU's standard VGA answers it by default with
VR and DE inverted on every read (`vga_dumb_retrace`, "just toggle to fool
polling"), so the 35 retraces end after about 70 reads, microseconds without
a monitor exit: the IRQ of the one-frame transfer, delivered at a monitor
service point, cannot arrive in time. VERIFY_IO fails, `AIL_install_DIG_INI`
returns `AIL_INIT_FAILURE`, and the game stops (2.1).

On the T23 VR follows the scanout and the wait is 500 ms (trial `c42f556e`:
Alt+Enter on the Blizzard logo, full screen, `cause=mode-change` at the
game's 4F02h). The failure needs QEMU's adapter and a full screen during the
second install: fx-dosfull (2026-10-27) enters full screen at the first mode
13h without a key, and since fx-acc-round3 QEMU's standard VGA accepts the
entry. The first run with both is `3a18713e`.

### 2.4 The directive's hypotheses

- `capture_pages=0/0`: correct. The game wrote no aperture page; its text
  came through INT 10h transfers, which update the model
  (`dosvm_fullscreen_model_begin/end`). The host test `text` reproduces the
  return: the window states 640x400 `text=1` and draws the text.
- Presenter mode detection and VBE: a 4F02h in a VGA full screen, from real
  mode or a protected-mode client (INT 10h reflection, fx-modex/fx-dpmi21),
  makes the ordered return (`dosvm_vga_vbe.c`, `dosvm_fullscreen_mode_changed`,
  `cause=mode-change`); the window then states and shows the VBE mode (host
  test `vbe`). In this run the game never reached its 101h title.
- The window's text mode after the return was the VM's real mode.

## 3. Research

- QEMU, [hw/display/vga.c](https://gitlab.com/qemu-project/qemu/-/blob/master/hw/display/vga.c):
  `vga_ioport_read`, case `VGA_IS1_RM`/`VGA_IS1_RC`: "just toggle to fool
  polling", `val = s->st01 = s->retrace(s)`; `vga_dumb_retrace` returns
  `s->st01 ^ (ST01_V_RETRACE | ST01_DISP_ENABLE)`; `vga_precise_retrace`
  derives both bits from the virtual clock and the CRTC timing;
  `vga_common_init` selects one by `vga_retrace_method`.
  [system/vl.c](https://gitlab.com/qemu-project/qemu/-/blob/master/system/vl.c)
  `select_vgahw` accepts `-vga std,retrace=dumb|precise`, default dumb. The
  local `qemu-system-i386` 11.1.2 contains the `,retrace=` option. The same
  file's `vga_mem_writeb` shifts a CPU offset right by one only in odd/even
  word mode (SR04 bit 2 clear, CR17 bit 6 clear) and `vga_draw_text` reads
  one VRAM cell per character (`src += 4`); see 5.
- DOSBox Staging, [src/hardware/video/vga_misc.cpp](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/hardware/video/vga_misc.cpp)
  `vga_read_p3da`: VR while the emulated time in the frame lies between
  `vrstart` and `vrend`, DE after the vertical display end or in horizontal
  blanking; the read puts the attribute controller in address mode.
  [src/ints/int10_vesa.cpp](https://github.com/dosbox-staging/dosbox-staging/blob/main/src/ints/int10_vesa.cpp)
  `VESA_SetSVGAMode` sets a VBE mode through `INT10_SetVideoMode`: one
  adapter state, which its display shows. QEMU's VBE modes are the Bochs
  DISPI registers its VGA BIOS programs, again one adapter state. CiukiOS
  keeps the VM's model as that state and returns a VGA full screen on 4F02h.
- FreeVGA (IBM VGA register reference), [Input Status #1](https://web.stanford.edu/class/cs140/projects/pintos/specs/freevga/vga/extreg.htm):
  VRetrace "indicates that the display is in a vertical retrace interval",
  DD a horizontal or vertical retrace interval;
  [register access](https://web.stanford.edu/class/cs140/projects/pintos/specs/freevga/vga/vgareg.htm):
  the attribute flip-flop is reset "by reading the Input Status #1 Register".
- VESA, [VBE Core Functions 3.0](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
  Function 02h (set mode), unchanged from `t23-war2-fullscreen-2026-10-25.md`.
- Microsoft, *Windows 98 Resource Kit*, chapter 25 "Running Games"
  (`build/rskt/wrkc25_3.htm`): Windows 98 manages video memory usage and
  video port monitoring for games; a game that uses graphics modes runs full
  screen. On real hardware a full-screen VM's retrace polls read the adapter.
- Creative, *Sound Blaster Series Hardware Programming Guide*: DSP 41h
  (output rate), B0h (16-bit single-cycle output), mixer 80h/81h; the
  virtual SB16 already follows it (`dosvm_sb16.c`).

## 4. Decision and fix

The Windows 98 path stays for every adapter whose Input Status 1 follows its
scanout. An adapter whose VR bit inverts on every read is not a time base:
its full-screen VM keeps 3BAh/3DAh trapped and their VR and DE bits come from
the VM's own retrace clock, the one the window uses, as DOSBox derives them
from emulated time. Every other VGA port and the aperture stay the guest's.

- `src/kernel/vm/dosvm_fullscreen.c` `status_toggles`: at a VGA full-screen
  entry, after `display_fullscreen_begin` and before the register load (which
  restores the guest's attribute flip-flop), 16 back-to-back reads of the
  adapter's status port; `fullscreen_status_virtual` when all 15 transitions
  invert VR. A real VR pulse lasts two scan lines (64 us at 31.5 kHz) and a
  frame 14-17 ms, so back-to-back reads see at most one edge.
- `dosvm_fullscreen_switch`: `arch_vga_status_trap()` after
  `arch_vga_io(true)` (`src/kernel/arch/desc.c`, `arch/vga_io.h`
  `arch_vga_status_bitmap`, `ciuki/arch.h`).
- `dosvm_fullscreen_status`, called by `dosvm_vga_port` after the adapter
  read of `dosvm_fullscreen_port` (flip-flop reset, other bits kept): on the
  active status port (misc bit 0), bits 0 and 3 from `dosvm_vga_status`.
  No hardware access after revocation.
- Record after `fullscreen_watch`, once per such entry:
  `[dosvm] fullscreen_status vm=<id> generation=<gen> adapter=toggling reads=16 source=vm-clock`.

On QEMU each guest status read in a VGA full screen is a monitor exit again,
as in the window; a retrace loop waits real frames, as on the T23. The
harness alternative, `-vga std,retrace=precise` for the QEMU profiles, would
model the T23's adapter without the trap; the product fix also covers the
QEMU release and QEMU's default adapter. That choice is the lead's.

## 5. Second finding, not fixed: text mode in a full screen on QEMU

The screendump shows every character in every other cell. The model keeps
text in the IBM VGA layout (character n at plane offset 2n, shown through
CRTC word mode). Transfers and loads store the planes with sequential
addressing (SR04 bit 2 set), which QEMU does not shift, while QEMU's text
scanout reads one cell per character. The host test `text` prints QEMU's
cells as `E.R.R.O.R.:.`. The T23 shows the layout correctly; fx-modex solved
the doubleword (CR14) case by store order, which cannot cover word mode. A
fix needs the plane stores in odd/even addressing, a transport change outside
this directive. Fixed by fx-fstext (`docs/validation/fx-fstext.md`).

## 6. Open observation: the black window

In `07899f25` and `f99b6aab` the window screendump 900 s after the return is
black, while the VM's text mode should show the message. The host replay of
the same sequence (text mode and teletype in full screen, QEMU memory model,
hotkey return) states 640x400 `text=1` and draws the text (238 lit pixels).
The serial log does not say whether the leaked Alt+Enter codes ended the
game's key wait. With the fix the game no longer reaches that screen; if a
black text window recurs, a window screendump right after the return is the
evidence to take.

## 7. Host tests

`tests/host/dosvm_war2ret_test.inc` (`dosvm_test`, `CIUKI_VM_WAR2RET=status|text|vbe`,
in the default sequence):

- `status`: mode 13h, full screen on an adapter with QEMU's dumb retrace
  (seam `fs_dumb_retrace`), then SB16.DIG's 35-retrace wait through the I/O
  bitmap. Before the fix: 71 adapter reads, 0 ms (fails `ms >= 33 frames`).
  After: 3DAh/3BAh trapped, 35 retraces in 481-486 ms (frame 14268 us), the
  record, the flip-flop reset on the adapter, V86 and 32-bit PM `IN`
  instructions, every other VGA port passed; an adapter whose status follows
  its scanout keeps 3DAh passed and no record.
- `text`: Warcraft II's sequence (mode 13h, full screen, INT 10h 0003h and
  `ERROR:` by teletype on QEMU's memory model, Alt+Enter): the window states
  640x400 `text=1` and draws the text.
- `vbe`: the directive's sequence: a 32-bit DPMI client in mode 13h, full
  screen, protected-mode INT 10h 4F02h 0101h in full screen: ordered return
  `cause=mode-change`, the window states 101h 640x480 `text=0`.
