# fx-vbefull: the firmware's own VBE answers in a DOS window (follow-up of fx-accfail)

Directive: `docs/directives/fx-vbefull.md`. Work of 2026-11-26 in
`wt/vbefull` (base 2378376ca). Host tests only; no QEMU, image build or
hardware run was made for this record. The QEMU runs still owed are listed at
the end.

## Sources

- VESA, *VBE Core Functions Standard 3.0*
  (https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf, read
  2026-11-26):
  - VbeInfoBlock, pp. 25-29: `OemStringPtr` "may point into either ROM or
    RAM"; `TotalMemory` is "the maximum amount of memory physically installed
    and available to the frame buffer in 64KB units"; `OemSoftwareRev` and the
    vendor, product and revision pointers are "only filled in when 'VBE2' is
    preset in the VbeSignature field"; the three strings may be copied into
    `OemData`.
  - ModeInfoBlock, pp. 30-31: field order and offsets, from `ModeAttributes`
    (0) to `MaxPixelClock` (62) and the 189 reserved bytes.
  - ModeAttributes, p. 32: D5 "VGA compatible mode" (1 = no), D6 "VGA
    compatible windowed memory mode is available" (1 = no), D7 linear frame
    buffer, D8 double scan, D9 interlaced, D10 hardware triple buffering, D11
    stereoscopic, D12 dual display start address.
  - p. 37: `NumberOfImagePages` "for VBE 3.0 implementations ... will be the
    maximum number of image pages available for both banked and linear modes.
    To find the actual number of image pages available for either banked or
    linear modes, please refer to the BnkNumberOfImagePages and
    LinNumberOfImagepages"; p. 38: `BnkNumberOfImagePages` counts the
    "banked framebuffer version of the video mode", `LinNumberOfImagePages`
    the linear one; `MaxPixelClock` is "the maximum possible pixel clock that
    can be selected in this graphics mode when a refresh controlled mode is
    selected".
- Windows 98 Resource Kit, chapter 25 (owner's copy, `wrkc25_3.htm`): "If you
  run a game that uses graphics modes, and Windows 98 fails to run it in a
  full screen, press ALT+ENTER." Full screen goes with the use of a graphics
  mode, as fx-accfail recorded; asking the BIOS what it offers does not take
  the screen.
- DPMI 0.9, function 0300h Simulate Real Mode Interrupt
  (https://www.delorie.com/djgpp/doc/dpmi/api/310300.html): the client's
  register image, segment registers included, is loaded for the real-mode
  interrupt and written back afterwards. DOS/4GW and PMODE/W programs reach
  INT 10h 4F00h/4F01h/4F02h this way; the proof fixtures do
  (`src/probes/vm/dpmi_dosproof.c`, `video_call`: a zeroed image with EAX,
  EBX, ECX and ES, DI 0, through `0300h` with BX 10h).
- Acceptance evidence: run `afc7abca` of `acc-dos-extenders`, image
  e7c7f2c2 (build 2378376ca), in the lead's integration worktree.

## What run afc7abca shows

GWPROOF did everything the case waits for: from the window, 4F00h and 4F01h
were answered without a display change (fx-accfail), its 4F02h(101h) entered
full screen (`[dosvm] fullscreen=1 ... mode=3`, then `fullscreen_mode ...
mode=257 result=0`), mode 3 returned the text screen to the window
(`fullscreen=0 ... cause=request`) and the proof passed (`[dosproof] vm=1
gen=9526 fixture=GWPROOF result=pass`).

PMWPROOF never ran. The log has no `PMWPROOF` line at all (no open, no
`[dosproof]`, no INT 10h): right after GWPROOF's DPMI exit the DOS Box logged
`dosbox: program returned vm=1 generation=9526 early=0`, then `[dosvm] close
... action=request-quit method=ctrl-c` and the window closed. The DOS Box
does this when the armed command's EXEC has returned
(`CIUKI_DOSVM_PROGRAM_RETURNED`) while the shell is blocked for input with
empty key queues (`CIUKI_DOSVM_SHELL_READY`) and the title closes on exit
(`apps/dosbox/dosbox.c`). In a batch every line's EXEC returns to the same
FreeCOM site (`dosvm.c`, f3-61), so the gate between `GWPROOF.EXE --hold` and
`PMWPROOF.EXE --hold` is SHELL_READY alone. There is no
`[dosvm] fullscreen_refused` record in the run, so the VGA-only rule after a
refusal (below) did not act here either. One more record between the two
events is unexplained: `[desktop] keys pid=11 window=2 internal=0 key=other
app=dosbox` right after the return to the window, with no host key sent at
that time (`qmp.log`).

So the pmw-vesa timeout of this run is not explained by the VBE answers. The
changes below are what the directive asks for and remove the refusal rule
that would fail the same step in another way, but they cannot be shown to fix
this run: that needs the QEMU runs listed at the end.

## The answers

Both states now take the same fields from the firmware's ModeInfoBlock
through one function (`dosvm_vga_vbe.c` `vbe_firmware_fields`): in full screen
from the firmware call of that moment, in a window from the block the loader
captured at boot (`docs/design/boot-memory.md`, fx-vbefull amendment;
`core/vbe_firmware.c`). A program reads the same 256 bytes before and after
the entry.

4F01h, mode of the physical inventory:

| Offset | Field | Answer |
| --- | --- | --- |
| 0 | ModeAttributes | D0, D1, D3, D4 set; D5 and D7 the firmware's; D8 and D9 the firmware's; D10 the firmware's when the VM retains three pages, D11 and D12 when it retains two; D2 and D6 clear (the VM's own BIOS output and window) |
| 2-15 | windows, WinFuncPtr | the VM's: window A at A000h, 64 KiB, F000:0104 |
| 16, 50 | BytesPerScanLine, LinBytesPerScanLine | the table entry's pitch, equal to the firmware's (checked at capture) |
| 18-21, 24, 25, 27 | resolution, planes, depth, memory model | the firmware's (checked at capture) |
| 22-23, 26, 28, 30 | character cell, banks, bank size, reserved | the VM's (8×16, 1, 0, 1) |
| 29, 52, 53 | image pages | the smaller of the VM's video memory and the firmware's count for the mode's access: Lin (53) for a linear mode, Bnk (52) for a banked-only one, NumberOfImagePages (29) under VBE 2.0 |
| 31-39, 54-61 | colour masks, DirectColorModeInfo | the VM's model (1:5:5:5, 5:6:5, 8:8:8, 8:8:8:8); the green mask size is the firmware's (checked at capture) |
| 40 | PhysBasePtr | the VM's token when the firmware sets D7, 0 otherwise |
| 62 | MaxPixelClock | the firmware's |

4F00h, physical inventory, in every state (unfocused window, answer ahead,
full screen): VbeVersion 0300h for a VBE 3.0 firmware and 0200h otherwise;
the firmware's Capabilities (defined bits); the firmware's OemString,
OemVendorName, OemProductName and OemProductRev (copied by the loader, at
most 63 printable characters each) from the VM's ROM at F000:3E00, 3E40,
3E80 and 3EC0; the firmware's OemSoftwareRev; the VM's mode list (the
firmware's IDs it can show full screen) and the VM's video memory as
TotalMemory. Nothing is written beyond 256 bytes for a VBE 1.x caller.

4F0Ah is the VM's own protected-mode table (F000:3D00), answered from the
window as in full screen.

## The refusal rule

fx-accfail answered from the window only while `dosvm_fullscreen_admissible`
held, which required that the VM had never been refused a full screen: one
refusal of any kind made every later discovery in that VM VGA only. A
windowed VESA mode set enters full screen in the BIOS mode the VM is in at
that moment (text mode 3 for the proofs), so a refusal of a BIOS-mode entry
(QEMU's standard VGA readback, f3-29) and a refused VESA set go through the
same entry. Now:

- `dosvm_fullscreen_admissible` keeps only the refusals that
  `dosvm_fullscreen_enter` makes before its transaction (power, a session in
  progress, owner, focus, window input, live identity);
- a refused windowed 4F02h (`DISPLAY_FULLSCREEN_WINDOWED`) fails with 014Fh
  as before and sets `vbe_set_refused`: the same program's next discovery is
  VGA only, as when fx-dosvideo's entry at discovery was refused;
- `vbe_set_refused` is cleared by a successful entry and by INT 21h 4B00h (a
  new program asks the adapter afresh).

## Host evidence

`tests/host/dosvm_vbefull_test.inc` (in the `CIUKI_VM_DOSVIDEO` sequence):

- *model*: a VBE 3.0 firmware whose modes differ in D5, D8-D12, image pages
  and MaxPixelClock, with a banked-only mode whose LinNumberOfImagePages is 0;
  the identity in every state; six modes answered from the window with the
  expected bytes, no display transfer and no firmware call; the same bytes in
  full screen in text mode and in a VESA mode; a refused BIOS-mode entry keeps
  the inventory, a refused VESA set withdraws it until an entry succeeds; the
  table entry alone without a capture.
- *extenders*: the proof's `video()` twice in one VM through INT 31h 0300h on
  the production DPMI dispatch, GWPROOF then PMWPROOF with a refused
  BIOS-mode entry between them; both reach `fullscreen_mode ... mode=257
  result=0` and read the same ModeInfoBlock as in full screen; INT 21h 4B00h
  clears `vbe_set_refused`.

Against base 2378376ca's `dosvm_vga_vbe.c` and `dosvm_fullscreen.c` the
model fails at the firmware identity, the model without identity checks
(`CIUKI_VM_VBEFULL=modes`) at the window answer's attributes and pages, and
the extenders part at PMWPROOF's discovery (VGA only after the refusal);
with the old page rule alone (offset 53 for every VBE 3.0 mode) the banked
mode fails. All pass with the changes, as do the rest of the dosvideo
sequence (fx-accfail's Shadow Warrior and Quake cases included), the dosvesa,
edid, duke3dsvga and war2b groups and the default DOS VM sequence.
`tests/host/edid_loader_test.c` runs the assembled loader: every table entry's
block and the revision string are captured, 128 entries at capacity, and the
kernel's reader accepts them and refuses a block of other geometry, pitch,
linear flag or green mask, a short extent, unwritten scratch and a boot
without a VBE controller block. Commands and exit codes:
`build/codex/vbefull-report.md`.

## Owed QEMU runs

1. `acc-dos-extenders` on an image with this change: the boot record
   `[display] vbe_firmware_capture blocks=N modes=N vbe=...` with N equal;
   then whether PMWPROOF starts. If pmw-vesa still times out, look for
   `dosbox: program returned` between `fixture=GWPROOF result=pass` and any
   PMWPROOF line: that is the DOS Box closing the batch, not VBE.
2. `acc-dos-extenders` on the image of df38db82b (the parent of fx-accfail's
   commit) to confirm that the case passed there and whether PMWPROOF ran.
3. `acc-dos-shadowwarrior` and `acc-dos-quake` on the new image (the titles
   whose discovery path fx-accfail changed).
4. The boot smoke on `qemu-t23`, `qemu-desktop-1998` and `qemu-desktop-2002`
   for the capture record on each video BIOS.
