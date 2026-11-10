# fx-owned-dialogs round 2: nested dialogs, pop-up menus, lists and tooltips as owned windows

- **Written:** 2026-11-10 12:50 by the lead.
- **Base:** `wt/fx-owned-dialogs` at its round-1 commit (worktree `../CiukiOS-wt-fx-owned-dialogs-2`).
- **Round 1 report:** `build/codex/fx-owned-dialogs.md`, `docs/design/owned-windows.md`.
- **Owner requirement:** window behaviour must be completely clean and logically correct, as in Windows 98.

## Close the round-1 limits

1. **Nested dialogs.** A dialog opened from a dialog stacks on it as a window owned by that dialog
   (Display Properties > Advanced > Change…), and the parent keeps its state. The toolkit holds a stack of
   dialogs; the protocol and desktop chains already exist.
2. **Pop-ups outside the window.** Menus (menu bar, context, Start-like), combo-box drop-down lists,
   tooltips and What's This? text are owned pop-up windows that can extend beyond the owner's frame and
   the screen edges (clamped to the work area), as Windows 98 does. They close on focus loss, Esc and
   clicks outside.
3. **Run → Browse** opens a separate window owned by Run. Audit every other "dialog replaced in place"
   site and convert it.
4. **Keep:**
   - round-1 behaviour and tests;
   - the in-window fallback when the desktop refuses a window;
   - Setup's full-screen design.
5. **Host tests:**
   - stacking three levels deep;
   - a menu and a combo list extending outside the owner and the screen edge;
   - tooltip placement;
   - Browse owned by Run;
   - the desktop and toolkit suites green;
   - screenshots in `build/codex/fx-owned-dialogs-2/`.
6. No QEMU, no image builds, no commits, no helper agents. Report `build/codex/fx-owned-dialogs-2.md`.
