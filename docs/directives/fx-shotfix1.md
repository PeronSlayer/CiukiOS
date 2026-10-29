# fx-shotfix1: defects found in the QEMU screenshot session of integration 12

- **Written:** 2026-10-29 18:45 by the lead. Implementer: a Claude Sonnet agent (Codex is out of usage until 2026-11-04).
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-shotfix1`, branch `wt/fx-shotfix1` from `wt/integ12` (`16f8ea203`).
- **Evidence:** the lead's interactive QEMU session on image `d7f8127b…`, with screenshots in the lead's scratchpad. Each item below states what was seen.

Research the Windows 98 behaviour of each item first (Resource Kit under `build/rskt/`, Microsoft documentation) and record the source in the design note you touch.

## Items

1. **High Contrast clips the bottom of text.**
   - What was seen: with "High Contrast #2" applied, the Display Properties sheet showed "Eggplant" as "Fqqplant", "Bold" as "Rold", "Effects" as "Fffects", "000000" as "CCCCCC", and the desktop icon labels the same way. The lowest glyph rows are cut.
   - Find where the native toolkit (`apps/libdeskui`), the shell and Control Panel size text boxes, rows and labels from fixed heights instead of the current scheme's font metrics. Fix the class: every text line uses the scheme's line height (ascent + descent).
   - Add a host frame test rendering a Control Panel page and the desktop icon labels under a High Contrast large scheme, asserting that no glyph's bottom row is clipped.
2. **Modal dialogs show the "unavailable" pointer over themselves.**
   - What was seen: over Paint ▸ Edit Colors, and over Display Properties' Apply button just after Apply, the pointer shows the slashed circle while it is inside the active dialog.
   - Windows 98 shows the slashed circle nowhere for a disabled owner; clicking the owner only beeps and flashes the dialog. Make the pointer the dialog's own cursor inside the dialog. Check what the desktop does over a disabled owner window.
3. **Media Player's menu bar ignores the keyboard.** What was seen: neither Alt+letter nor F10 opened a menu. Paint's and Files' menus work. Give Media Player the same keyboard menu access as the other native programs, and audit the other accessories for the same gap (class rule).
4. **Quick View.**
   - `quickview C:\WINDOWS\CDPLAYER.EXE` (a DOS-style path from Run) fails; `/WINDOWS/CDPLAYER.EXE` works. Accept drive-letter paths the way the other accessories do. Look for an existing converter in `apps/accessories/acc.c` or the libc.
   - When an executable cannot be read, the message says "not a supported picture (BMP, PNG, JPEG, GIF)". Make the failure message specific to each kind.
5. **Display Properties ▸ Settings truncates a line.** "Retry re-arms the boot test; restart is req…" is clipped. Wrap the text or reword it within the page.
6. **The NetSurf error page shows the raw key "BoxConvert"** after a failed fetch (the network was down). Find where the message key escapes untranslated: the NetSurf messages file or the frontend's error path. Show the Windows-like human text, with the underlying error.
7. **A list box does not take the keyboard focus when clicked.**
   - What was seen: in Display Properties ▸ Appearance, clicking the Scheme list left the focus on the Control Panel button; Up/Down and type-ahead did nothing.
   - In Windows 98 a click gives the list the focus, arrows move the selection, and typing a letter jumps to the first matching item.
   - Fix it in the toolkit list control for every user, then check the other Control Panel lists.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the affected host tests sequentially with `nice -n 19`:
  - the desktop, deskui, control, accessories and theme modules;
  - `tests.host.netsurf` when item 6 touches NetSurf.
- Re-pin a golden frame only after viewing it, and list every re-pinned frame in the report.
- Write the report to `build/codex/fx-shotfix1-report.md`.
