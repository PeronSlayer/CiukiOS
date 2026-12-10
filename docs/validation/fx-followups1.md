# fx-followups1: five follow-up items left open by the 2026-11-19/20 lanes

Written 2026-11-20 on branch `wt/followups1` (base `23691ab76`). Directive: `docs/directives/fx-gap61.md` (in git history) (rows
W32-2/W32-3 for items 1, 4 and 5, the desktop area rows for items 2 and 3). Host evidence only; no QEMU, no image.

## 1. LoadImage `LR_LOADTRANSPARENT` and `LR_LOADMAP3DCOLORS`

Sources: Wine 10.0 `dlls/user32/cursoricon.c` `DIB_FixColorsToLoadflags` (1914-1980) and `BITMAP_Load` (2000 ff.) read
in `build/external/wine-10.0`; Microsoft Learn, LoadImageA, `fuLoad` (LR_LOADTRANSPARENT, LR_LOADMAP3DCOLORS: quoted in
`sdk/win32/user32/dialog.c`).

Before: `LoadImageA` ignored both flags (and routed a flag-only request to `LoadBitmapA`, which takes none). After
(`dib_fix_colors` / `dib_to_bitmap` in `dialog.c`, resource and file paths, plain, sized and DIB-section results):
as Wine, on 1/4/8 bpp tables with 3- and 4-byte entries only; the "first pixel" is the byte at the end of the colour
table shifted to the top bits for 1 and 4 bpp; an index at or above the colour count leaves the whole table untouched
(3-D mapping included, as Wine returns early); `LR_LOADTRANSPARENT` writes COLOR_WINDOW (COLOR_3DFACE when both flags);
`LR_LOADMAP3DCOLORS` maps RGB(128,128,128), (192,192,192), (223,223,223) to COLOR_3DSHADOW, 3DFACE, 3DLIGHT; above
8 bpp nothing changes. Decision: the fix runs on a private copy of the DIB (every later path - RLE patching, DIB
section, resampling - then sees the fixed table), which costs one allocation of the resource's size only when a flag
is set.

Test: `user32_test.c test_loadimage_colors` (called first in `run`: `SetSysColors` broadcasts to every top-level
window, which blocks on the fixture's other UI threads). It reads the DIB-section colour table back
(`GetDIBColorTable`, now exported by the gdi host fixture) for 8, 4, 1 bpp and a BITMAPCOREHEADER file with distinct
system colours.

## 2. Tooltip fade in and out (toolkit and Win32)

Design, sources, measurements and limits: `docs/design/window-animations.md` section 8. Summary: `DESK_V3_TIP`
(protocol.h, 262144) marks a POPUP window as a tooltip; libdeskui marks its tooltip pop-up, user32 marks
`tooltips_class32` unless `TTS_NOFADE` (0x20); the desktop fades marked windows in over 150 ms (9 steps) and out over
100 ms (6 steps, from the pixels the RAM frame showed), one step a refresh, under the menus' Effects switch, never in
Safe Mode; the shell's own tooltip gets the fade-out too. Frames looked at (PNG/PPM review copies, crops of the
tooltip box): toolkit `tooltip-fade-in-1/5/9`, `tooltip-fade-out-1/3/5`; Win32 `tip-in-1/5/9`, `tip-out-1/3/5`.
Tests: `owned_dialogs_test.c test_tooltip_fade`, `v3_test.c win32_tooltip_fade`, `user32_test.c
test_tooltip_fade_style`, `abi_layout_test.c` (bit and mask pins).

Protocol numbers: style bit 262144 (`DESK_V3_TIP`) is the next free v3 style bit after NOICON (131072); no new
message or syscall.

## 3. Control Panel Display > Effects test

`apps/control/app.c` already set both bits from the one "Animate windows, menus and lists" box
(`AP_MENU_ANIMATION` and the inverted `AP_NO_WINDOW_ANIMATION`, the SPI_SETANIMATION/SPI_SETMENUANIMATION pair of
KB187222). The test asserted one bit per click for all four boxes. It now asserts, for the fourth box, that a click
flips exactly those two bits, that each follows the check mark, that the box is a check box in the new state, and that
a mixed state set by a program through SPI (menu animation on, window animation off) shows the box checked and one
click clears both. The pinned frame `control-effects` was stale for the same reason (the box label had changed); it
was viewed (default Effects page, four boxes, "Animate windows, menus and lists" checked) and re-recorded; no other
golden changed.

## 4. Win16 thunks Common32ThkLS and OT_32ThkLSF

Sources: Wine 10.0 `dlls/krnl386.exe16/thunk.c` `__regs_Common32ThkLS` (702-730), `__regs_OT_32ThkLSF` (759-782) and
`__regs_QT_Thunk` (421-455).

The Win16 flat-thunk provider (`w32/win16_thunk.h`, `sdk/win16/host/host.h`) returned EAX/ECX/EDX and the popped bytes.
It now returns EBX and ESP too (`ebx`, `esp`: the callee's SP when it returned; `popped = esp - SP of the block`) and
takes `CIUKI_WIN16_CALL_LONG_RETURN` (`flags`): the host pushes the 8-byte frame of a `0x66 lret` instead of the
16-bit far pair. The record grew from 48 to 56 bytes (layout pinned in `kernel32_thunk_test.c`); the host's block
limit `W16_CALL16_BYTES` grew from 128 to 512 (Common32ThkLS copies 32 scratch bytes plus its arguments; the 4 KiB
frame rule holds). KERNEL32 `Common32ThkLS` (kind 2) and `OT_32ThkLSF` (kind 3) share the QT_Thunk register frame and
dispatcher (`thunk.c`):

- Common32ThkLS: 16:16 entry in EAX, DI = LOWORD(ECX), EDX.HI argument DWORDs (6 when EDX equals the return address:
  Wine's CallbackGlueLS hack), a block of 32 scratch bytes and the arguments; EAX returns, the caller loses
  LOBYTE(EBX) bytes.
- OT_32ThkLSF: target in EDX, 2 * words + 2 argument bytes out and back (a relay writes into them), EAX/EDX return,
  the caller loses what the relay popped (more than it was given is refused).
- Failure (no Win16 runtime, a block over the limit, a refused call): EAX = EDX = 0, no bytes removed, as QT_Thunk.

`scripts/win32/win98_exports.py` moves both from the nonreturning list to implemented (UNTYPED 92 -> 90; the
`win16-regs` reason is gone); `test_w32r4_stubs.py` pins 90.

Tests: `kernel32_w9xint_test.c` runs both entry points as i386 code against a provider model (registers, pop counts,
the CallbackGlueLS hack, the limits, refusals, no provider); `app16_host_test.c` + `thkdll16.asm` (`Ls16Common`
with a `66 CB` return, `Ls16Ot` with `RETF 6`) run them through the production host on real 16-bit code (LS01 mask
`7ff`, was `ff`). Decision (lead, see report): the scratch bytes of Common32ThkLS are zeros, not the caller's stack
below ESP.

## 5. test_kernel32 exitproc fixture link error

`ldr_exports.c w32_ldr_bind` installs `w32_delay_import` (fx-hlplay-gl). The fixture `process_exit_test.c` links
`ldr_exports.c` but not `delay_import.c`, which needs the loader's module table; the fixture now defines
`w32_delay_import` (it never delay-loads). `test_kernel32` (29 tests) passes.

## Pre-existing failures met on the way (not changed by this work)

- `apps/desktop/shell.c` does not compile with `ciuki-cc` (`custom_sort` frame 11,644 bytes over the 4,096 limit);
  the same on `HEAD`.
- `tests/host/desktop/shell_launch_test.c test_hwreport_menu` (via `test_desktop ... test_shell_launcher`) expected the
  Hardware Report menu icon `preferences-desktop-peripherals`; the iconaudit lane made it `tango-hardware-report`
  (`apps/libdeskui/icon_map.c`, `assets/icons/inventory.json`). The assertion aborted the launcher test before its
  later parts ran; the expectation is updated and the whole test passes.
- `tests/host/abi_layout_test.c` pinned `W16_VERSION_GETVERSION` at `0x070a5f03u` while `sdk/win16/rt/abi16.h` says
  `0x070a6203u` (Windows 98, instwin16b recovery); the pin is updated here so the ABI section runs.
