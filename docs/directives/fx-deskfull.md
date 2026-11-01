# fx-deskfull: a selected desktop icon shows its full label

- **Written:** 2026-11-01 12:17 by the lead, on the owner's request. Implementer: a Claude agent, because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-deskfull`, branch `wt/fx-deskfull` from `wt/integ-beta` (`5a658e0b4`).

## Evidence

fx-cpwrap (`docs/validation/fx-cpwrap.md`) implemented the Windows 98 large-icon label rule in `apps/libdeskui/list.c`:
- an unselected label is limited to two lines with an ellipsis;
- the selected or focused item shows its full label.

The desktop has its own wrapper, `label_lines` in `apps/desktop/shell.c` (about line 2864), with fixed `lines[2][32]`. It breaks at spaces and is limited to two lines with an ellipsis, but it never shows the full label, so a selected desktop icon with a long name stays truncated.

## Scope

1. **Apply the same rule to desktop icons**, citing the sources already listed in `docs/validation/fx-cpwrap.md`:
   - unselected: two lines with an ellipsis, unchanged;
   - selected or focused: the full label, up to the same line limit `list.c` uses.
2. **Keep every user of the label geometry consistent:**
   - the selection halo and label background;
   - hit testing;
   - dirty and invalidation rectangles, so the full label is repainted when selection changes and cleared when it ends;
   - keyboard focus;
   - rename editing, if it uses the label box.

   The expanded label draws over icons below it, as in Windows 98.
3. **Check every caller of `label_lines`** (about lines 2980 and 3739) and every other copy of the label routine in `apps/desktop/`.
4. **Golden frames.** Re-pin only the frames that change, after viewing each PNG, and list them in the report with the reason.
5. **Tests.** Run with `nice -n 19`:
   - `python3 -B -m unittest discover -s tests/host/desktop -t .`;
   - from `tests/host`: `python3 -B -m unittest test_devices`;
   - `make CAP= apps`.

   Add a host test with a selected and an unselected long-named icon.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-deskfull-report.md`, then update `docs/validation/fx-cpwrap.md` with a short fx-deskfull section.
