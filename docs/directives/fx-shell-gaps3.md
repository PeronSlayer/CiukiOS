# fx-shell-gaps3: low-disk and low-memory warnings (ER-6), wallpaper Browse (DT-9), font install and remove (FT-3)

- **Written:** 2026-10-29 13:30 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Inventory:** rows ER-6, DT-9 and FT-3 in `docs/design/os-feature-inventory.md`. Check them against current `main` first.

Three parts, each in its own worktree from `main`:

| Part | Worktree id | Report |
|---|---|---|
| A | `fx-lowres` | `build/codex/fx-lowres-report.md` |
| B | `fx-wallbrowse` | `build/codex/fx-wallbrowse-report.md` |
| C | `fx-fontinstall` | `build/codex/fx-fontinstall-report.md` |

Before coding, research the Windows 98 behaviour of each part: the Resource Kit text under `build/rskt/` and Microsoft documentation. Record the sources in the design note of each part.

## A. Low-disk and low-memory warnings (ER-6)

- **Low disk.** When a fixed drive's free space crosses the Windows 98 thresholds, a tray balloon and notice warn the user once per crossing. Thresholds come from the research: Windows 98 checked the drive with the swap file and warned at a few megabytes, with a Disk Cleanup button. "Disk Cleanup" opens the existing cleanup tool (ST-11). The check is periodic and cheap.
- **Low memory.** When the kernel's commit or physical-memory pressure (the existing memory ledger and reclaim records) reaches its critical level, show the Windows-style "Out of memory" warning, which suggests closing programs and lists the largest ones, at most once per episode.
- Both warnings are per session, appear only in the interactive desktop session, and never block a full-screen game; they are queued until it ends.
- **Tests:** host tests for threshold crossings with hysteresis, at most once per episode, deferral during full screen, and the Cleanup action.

## B. Wallpaper Browse and Set as Wallpaper (DT-9)

- Display Properties ▸ Background gets "Browse…", which opens the shared Open dialog filtered to BMP, PNG, JPEG and GIF; the chosen picture joins the list.
- "Set as Wallpaper" in Paint (File menu, Tiled/Centered), the Image Viewer (verify it exists) and NetSurf (picture context menu) goes through the existing wallpaper path.
- The wallpaper path is kept per user.
- **Tests:** host tests for Browse adding a file, persistence, and each Set as Wallpaper route.

## C. Font install and remove (FT-3)

- The Fonts folder (`apps/control/fonts.c`) gets:
  - File ▸ Install New Font: a dialog that lists the fonts in a chosen folder, with "Copy fonts to Fonts folder";
  - Delete on a selected font, after confirmation.
- Install and remove are machine-wide, so they run only for administrators, through the existing system-services path. Add their census rows. They register the font in the registry the way Windows does (`HKLM\Software\Microsoft\Windows\CurrentVersion\Fonts`) and notify running programs (`WM_FONTCHANGE`).
- Fonts in use by the system cannot be deleted.
- **Tests:** host tests for install from a folder, removal, refusal for a standard user, the registry entries and the notification.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the affected host tests sequentially with `nice -n 19`.
- Update the inventory rows.
