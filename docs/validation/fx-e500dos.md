# fx-e500dos: VBE full screen kept on the Armada E500 after a refused firmware service

Directive: `docs/directives/fx-e500dos.md` (2026-12-07). Host evidence only;
the E500 confirmation is pending.

## Trial facts (upd13r, Armada E500, Rage Mobility 1002:4C4Dh, 8 MiB, boot 152)

- Text mode 3 full screen granted through the `firmware-video` provider.
- Duke Nukem 3D sets INT 10h 4F02h BX=4103h (800x600x8, LFB). The BIOS
  completes 4F02h (1575 ms), 4F03h and 4F01h; the display logs
  `fullscreen_mode mode=259 provider=firmware-video result=0`.
- At once: `fullscreen_watchdog ... reason=return-or-fault cause=present-error`.
- The next entry at mode 259 runs the same firmware calls, logs
  `[display] fullscreen=1 mode=259`, then `fullscreen_refused ... error=-95`.
- Neither attempt logs `[dosvm] vbe_scanout`, the last record of
  `dosvm_vbe_fullscreen_restore` (`src/kernel/vm/dosvm_vga_vbe.c`). So the
  refusal came from one of its firmware status checks. `-EOPNOTSUPP` there means
  a VBE status other than 004Fh from 4F01h, 4F08h (DAC width) or 4F07h
  (display start), or a 4F08h answer different from the requested width.
- `mtrr wc ... result=unsafe-range` only reports that no write-combining range
  was set; the mapping stays UC (the desktop logs the same and runs).

## Sources

- VESA BIOS Extension Core Functions Standard 3.0 (1998):
  - p. 26, Capabilities: D0=0 means a DAC fixed at 6 bits per primary.
  - p. 26, BIOS Implementation Note: every mode set restores the DAC to 6 bits.
  - p. 53, Function 08h: "If the display controller hardware is not capable of
    selecting the requested palette width, then the next lower value that the
    hardware is capable of will be selected. The resulting palette width is
    returned."
  - p. 50, Function 07h; ModeAttributes D5 (non-VGA-compatible DAC/registers).
  - Copy: https://pdos.csail.mit.edu/6.1810/2004/readings/hardware/vbe3.pdf
- Ralf Brown's Interrupt List, INT 10h AX=4F08h (VBE 1.2+): AL=4Fh only if
  the function is supported; AH=01h on failure.
  https://mirror.cs.msu.ru/oldlinux.org/Linux.old/docs/interrupts/int-html/rb-0285.htm
- X.Org xf86-video-vesa 2.3.0 `vesa.c` VESASetMode (lines 1199-1201,
  `third_party/xf86-video-vesa-2.3.0/upstream/src/vesa.c`): asks 4F08h for 8
  bits only when Capabilities D0 is set, and ignores the answer.
- X.Org xf86-video-mach64 6.9.7 `atiprobe.c:242`: the Mach64 register block 0
  sits at the tail of the 8 MiB linear aperture (BAR0 + 7FFC00h). This is why
  the BIOS reports 127 x 64 KiB (8323072 bytes) and not the whole aperture.
- SeaBIOS lacked VBE Function 09h until 2024 ("vbe: implement function 09h"),
  so real firmware without 09h exists:
  https://mail.coreboot.org/archives/list/seabios@seabios.org/thread/7FLVZVGLIL7T47B3YY5DQNFWFJRUG5FM/

## Decision

Windows 98 runs a VBE game full screen on the real BIOS; the game sees the
firmware's own answers. The CiukiOS restore after a firmware mode set now
follows VBE 3.0 and turns only transport faults into a return:

1. DAC width (4F08h). The DAC is fixed when D0=0; then nothing is asked. When
   D0=1, the guest's width is asked as before. If the firmware refuses, or
   answers with the next lower width, the adapter keeps its width (6 or 8).
   Every palette load is then converted to that width (`dac_native`), and the
   guest's model keeps its own values.
2. Display start (4F07h). A refusal is accepted only for start 0 without
   stereo, which the firmware's mode set has already programmed. A non-zero
   start that the firmware refuses still returns the session.
3. Palette (4F09h). If the firmware refuses it in a VGA-compatible mode
   (ModeAttributes D5 clear), the palette is loaded through 3C8h/3C9h, where
   the guest's own port writes already go. A non-VGA mode still returns.
4. Every tolerated refusal and every fault leaves one record:
   `[dosvm] vbe_restore vm= generation= mode= fn= ax= bx= error= decision=`,
   with `ax=0000` when the firmware was not asked. The palette fallback logs
   `[dosvm] fullscreen_palette ... fn=4f09 ... decision=dac-ports`.

## Class audit

Every family in the directive runs a DOS VBE packed mode on the firmware
provider. `display_fullscreen_begin` drops a provider without `bios_modes`;
only nv2d sets it. No family has a `vbe` hook. So all of them use
`dosvm_vbe_fullscreen_restore` and get this fix. `fullscreen_map` maps the
BIOS TotalMemory figure, not the aperture: `vbe_hw_bytes = min(that, the VM's
4 MiB) & ~64 KiB`. A BIOS figure smaller than the aperture, as on the E500,
is never a present check.

## Host evidence

`tests/host/dosvm_e500dos_test.inc` (`CIUKI_VM_E500DOS=1`, also in the
`CIUKI_VM_DOSVESA` and default dosvm sequences):

- On the source before the fix, the E500 model fails exactly as the trial did:
  `ax=14f error=-95` at the in-full-screen 4F02h 4103h with 4F08h refused.
- With the fix it passes: the boot-152 sequence for four firmware answers;
  the modes 101h/111h/114h/105h; D0=1 and D0=0; an 8-bit guest DAC on a 6-bit
  adapter; real faults; VGA mode 13h.

## To check on the E500

- `[dosvm] fullscreen=1 vm=1 ... mode=3`, then `[dosvm] fullscreen_mode vm=1
  ... mode=259 result=0` and `[dosvm] vbe_scanout ... width=800 height=600
  bpp=8`, with no `fullscreen_watchdog` and no `fullscreen_refused`.
- The `[dosvm] vbe_restore ... fn=... ax=... decision=...` record names the
  firmware service the Rage Mobility BIOS refuses.

## Round 2 (2026-12-07): review fixes

The review of fe0389fcd (SHIP WITH FIXES) found one regression and four
follow-ups. All are fixed and have host cases in
`tests/host/dosvm_e500dos_test.inc` and `tests/host/dosvm_dosvesa_test.inc`.

- **F1, palette reloads at a stale DAC width (every firmware-video machine,
  the T23 included).** A game's own 4F08h inside the VBE full screen changes
  the adapter's width, which display.c records. `linear_palette` used the width
  cached at entry, so the display worker reloaded an 8-bit DAC at a quarter of
  its intensity (`c>>2`). Going back from 8 to 6 bits did the reverse, writing
  expanded values into a 6-bit DAC.
  - Fix: when the firmware drives the DAC, `linear_palette` reads
    `display_fullscreen_dac_bits()`, as `dosvm_fullscreen_dac_write` does.
  - A width change also defeats the "nothing changed" shortcut.
  - With the cache current, `linear_grant` again gives the owner the DAC ports
    once the widths agree. Before, a stale cache withheld them for the rest of
    the session (the review's side effect). The host case shows the guest's
    3C6h mask reaching the card directly, and the model catching up at the
    reclaim.
- **F2, assumed width after a refused 4F08h set.** The restore now asks
  4F08h BL=01 (get), which VBE 3.0 p. 53 defines, and display.c records a
  004Fh answer.
  - A refused get falls back to the mode set's 6 bits (VBE 3.0 p. 26).
  - A transport fault, or a width other than 6 or 8, still returns the session.
  - Record:
    `[dosvm] vbe_restore ... fn=4f08 ax= bx= error= get_ax= get_bx= get_error= width= decision=queried-width|mode-set-width|fault`.
- **F3, protected-mode palette.** The VBE 2.0 PM palette entry (Function 0Ah
  table, `dosvm_vbe_pm_palette`) converts entries to the adapter's width with
  `vbe_dac_hardware()`, as the real-mode 4F09h does. The guest's model keeps
  its own values.
- **F4, port fallback.** Loading the palette through 3C8h/3C9h after a refused
  4F09h now also requires a VGA-compatible controller: a valid VbeInfoBlock
  with Capabilities D1 clear (VBE 3.0 p. 26), the same test as
  `biosvm_video_text` (`src/kernel/vm/biosvm.c:2610`). Otherwise the refusal
  stays a fault.
- **F5, test depth.** DAC checks compare red, green and blue, and the 3C6h
  mask. The guest's own 4F09h after the port fallback receives the firmware's
  refusal.

New host cases:

- the guest's 4F08h 6->8 and 8->6 inside the VBE full screen, with worker
  reloads;
- a refused set whose get answers 8 bits (adapter 8, guest 6, expanded by bit
  replication);
- the PM palette at 8->6 and 6->8;
- a non-VGA controller (D1=1) with 4F09h refused, which stays windowed.

Each of the four code fixes was reverted on its own, and each time the new
cases failed.
