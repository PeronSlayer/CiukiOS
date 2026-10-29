# fx-apps-gaps2: Paint gaps (AX-3) and shortcut icon extraction (W32-10)

- **Written:** 2026-10-29 12:47 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Inventory:** rows AX-3 and W32-10 in `docs/design/os-feature-inventory.md`. Check them against current `main` first.

Two parts, each in its own worktree from `main`:

| Part | Worktree id | Report |
|---|---|---|
| A | `fx-paint2` | `build/codex/fx-paint2-report.md` |
| B | `fx-lnkicons` | `build/codex/fx-lnkicons-report.md` |

Before coding, research the Windows 98 behaviour: the Resource Kit text under `build/rskt/` and Microsoft documentation. Record the sources in the design note of each part.

## A. CiukPaint (AX-3)

1. **Image ▸ Stretch/Skew.** Horizontal and vertical stretch percentages and skew degrees, on the selection or the whole picture, as Windows 98 Paint does. Use nearest-neighbour sampling, as Paint did.
2. **Colors ▸ Edit Colors.** The standard colour dialog: basic colours, custom colours and Define Custom Colors with the hue/saturation/luminance and RGB fields. Use the shared toolkit colour dialog if one exists; otherwise add it to `libdeskui` for every program. The palette keeps its 28 slots, and an edited slot persists in the program settings.
3. **Save as GIF and JPEG**, besides BMP and PNG, through encoders already in the tree (stb or the existing image libraries); add none unless needed, and keep its notice. GIF uses an adaptive 256-colour palette. JPEG has a quality setting with a sensible default.
4. **File ▸ Set As Wallpaper (Tiled/Centered)** through the existing wallpaper path, as in the Image Viewer.
5. **Shared clipboard (CB-6).** Edit ▸ Copy/Paste exchange bitmaps with other programs through the system clipboard (`CF_DIB`), not a private buffer.

Tests: host tests in `paint_test.c` for each item, with renders where the existing tests pin them.

## B. Shortcut and file icons (W32-10)

1. **Icon extraction** from PE executables and DLLs (`RT_GROUP_ICON`/`RT_ICON`, including PNG-compressed entries), from `.ico` and from 16-bit NE executables.
2. **Change Icon** lists them in the shortcut sheet.
3. Files and the desktop show a program's own icon, cached and bounded, read as data only and never executed. Reuse the bounded PE resource reading of `apps/files/vfs.c` and `apps/files/peversion.inc`.
4. **Find Target** selects the target in its folder, on any drive letter.

Tests: host tests with generated PE, NE and ICO fixtures, including malformed ones that must be refused without reading out of bounds.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the affected desktop and Files host tests sequentially with `nice -n 19`.
- Update the inventory rows.
