# fx-logonfs: the logon, log-off and shutdown screens fill the display

- **Written:** 2026-10-31 17:53 by the lead. Implementer: the lead, because the change is small.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-logonfs`, branch `wt/fx-logonfs` from `wt/integ-beta`.

## Evidence

Owner, 2026-10-31, with photos from real hardware at 1024x768: "le schermate di logon e logout, shutdown ecc devono essere a schermo intero".

The trusted logon UI (`apps/logon/ui_main.c`) painted its 640x480 design in the middle of the screen, inside a flat background. So:
- the two bands stopped short of the screen edges;
- the pointer could not leave the 640x480 area.

The photos also show "Shutdown could not complete (error 16).?A device..." The logon UI's word wrap (`apps/logon/ui.c`) drew `\n` as a glyph instead of breaking the line.

## Change

1. **Full-screen layout.** This follows the Windows XP Welcome screen: full-width bands at the top and bottom, content centred.
   - The design rows `[0,57)` and `[423,480)` (`LUI_TOP`, `LUI_BOTTOM`) are pinned to the screen's top and bottom edges at full width.
   - The left half of a band row goes to the left edge and the right half to the right edge, so "Type a user name", "Turn Off Computer" and "Safe Mode" sit in the corners.
   - The content rows are centred in between.
2. **Pointer.** It moves over the whole screen and is drawn by the native host (`lui.host_pointer`). The design receives the mapped position, or none over the gaps.
3. **Line breaks.** `lui_paragraph` treats `\n` as a line break.

## The error 16 on the trial

Error 16 (EBUSY) at shutdown is a separate defect. The photo comes from a trial without a serial capture, so it needs the disk logs or a serial capture of the next trial.

## Tests

- `tests/host/security/test_logon.py`: 18 OK, 303 checks, including the new line-break check.
- `make CAP= apps` for i686.
