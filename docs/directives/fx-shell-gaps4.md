# fx-shell-gaps4: Open/Save dialog gaps (CD-2) and High Contrast schemes (AC-4)

- **Written:** 2026-10-29 14:39 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Inventory:** rows CD-2 and AC-4 in `docs/design/os-feature-inventory.md`. Check them against current `main` first.

Two parts, each in its own worktree from `main`:

| Part | Worktree id | Report |
|---|---|---|
| A | `fx-cd2` | `build/codex/fx-cd2-report.md` |
| B | `fx-hicontrast` | `build/codex/fx-hicontrast-report.md` |

Research the Windows 98 behaviour first, using the Resource Kit under `build/rskt/` and Microsoft documentation, and record the sources in the design notes (`docs/design/common-dialogs.md` and the accessibility note).

## A. Native Open/Save dialogs (CD-2)

The shared toolkit file dialog (`apps/libdeskui/commdlg.c`, used by every native program) is missing three things:

1. **The Explorer-style "Look in" drop-down.** It shows the path hierarchy from Desktop: My Computer, the drives, then the current folder's ancestors, indented, with icons, as in Windows 98.
2. **The Network button.** It is shown only when a network file service exists. Today none does (NW-12 is absent), so the button stays hidden; record that decision.
3. **The create prompt.** When the "create" flag is set (`OFN_CREATEPROMPT` semantics), Open on a missing file asks "This file does not exist. Create the file?" before returning it. The overwrite and read-only checks keep their current behaviour.

Tests: host tests for the Look in hierarchy and navigation, the hidden Network button, and the create prompt (Yes, No, Cancel). Pin the frames.

## B. High Contrast (AC-4)

1. The remaining Windows 98 High Contrast selections (the 12 of the Accessibility Options list) and the custom colour schemes of Display ▸ Appearance that Windows 98 shipped (the 27 custom schemes). Take the values from documented sources and record each source. Large-font variants take the G23 large-font metrics, or are recorded as a remaining gap if G23 lacks them.
2. **Win32 programs.**
   - `SystemParametersInfo(SPI_GETHIGHCONTRAST)` returns `HCF_HIGHCONTRASTON` and the scheme name when it is on.
   - `GetSysColor` follows the scheme.
   - Programs receive `WM_SYSCOLORCHANGE`/`WM_SETTINGCHANGE` when it is toggled, including by the hot key (Left Alt+Left Shift+Print Screen).

Tests: host tests for every scheme's colour table, contrast ratios for the High Contrast ones, the Win32 queries and the notifications.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the affected host tests sequentially with `nice -n 19`.
- Update the inventory rows.
