# fx-cpwrap: icon labels break in the middle of a word ("Add/Remov e Programs")

- **Written:** 2026-11-01 05:14 by the lead. Implementer: a Claude agent (Sonnet), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-cpwrap`, branch `wt/fx-cpwrap` from `wt/integ-beta` (`aab0ed025`).

## Evidence

The production render `build/host/f2-75/control-category-6.png` (Control Panel, System category, from `tests/host/test_devices.py`) labels the first icon:

```
Add/Remov
e Programs
```

The label wrapper breaks at the pixel width, not at a word boundary. `Add/Remove Programs` should read `Add/Remove` and `Programs` on two lines.

## Scope

1. **Research the Windows 98 large-icon label rules, and cite them in `docs/validation/fx-cpwrap.md`.** Sources: the list-view documentation (`LVS_ICON`, icon spacing) and `DrawText` with `DT_WORDBREAK`. The rules to check:
   - wrap at spaces;
   - a single word wider than the cell is the only case broken inside the word;
   - an unselected label is limited to two lines with an ellipsis;
   - a focused label shows in full.
2. **Find every place that wraps icon or short labels with the same routine, and fix them all.** This is an audit of the class, not a single fix. Places to check:
   - Control Panel categories;
   - desktop icons;
   - Files and Explorer icon views;
   - the Start menu, if it wraps;
   - dialogs that use the same helper.
3. **Naming (lead decision, same rule as "CiukiDOS mode").** The Add/Remove Programs tab now named `Windows Setup` becomes `CiukiOS Setup`, and every user-visible string for our own components follows the same rule. Program-type names and Win32 API names stay unchanged.
4. **Golden frames.**
   - Re-pin the affected control and desktop goldens after viewing each new PNG.
   - List each re-pinned frame in the report with the reason.
   - No re-pin without a cause.
5. **Tests.** Run with `nice -n 19`:
   - `python3 -B -m unittest discover -s tests/host/desktop -t .`;
   - from `tests/host`: `python3 -B -m unittest test_devices`;
   - `make CAP= apps`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-cpwrap-report.md`.
