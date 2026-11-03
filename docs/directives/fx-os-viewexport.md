# fx-os-viewexport: save rotated pictures in useful sharing formats

- **Written:** 2026-11-04 01:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-viewexport`, branch `wt/fx-os-viewexport` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 13, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 13: save rotated pictures in useful sharing formats

**Inventory rows:** AX-6 (export portion). **Verified state:** substantive partial; rotation and BMP Save As already work.

**Evidence:** `apps/accessories/viewer_model.c:96` implements only `viewer_save_bmp`; `apps/accessories/viewer_view.c:296` calls that writer unconditionally. `tests/host/desktop/viewer_test.c:168` tests a rotated BMP round trip and failure preservation. `docs/design/accessories-completion.md:102` records the same BMP-only export contract. Later `fx-wallbrowse-report.md:26` and `:78` confirm existing wallpaper/menu integration, including GIF handling, but not a new image exporter. This is a file-conversion gap, not an absent viewer or rotation tool.

**Implement:** extend Save As to explicit lossless PNG and JPEG export of the currently decoded/rotated image, with selectable JPEG quality and honest extension/format handling. Use the already vendored encoder dependency, staged checked write/sync/rename and overwrite confirmation. Keep the source intact; a failed export must leave the old destination intact. This addresses sharing a rotated screenshot without an unnecessarily large BMP; no scanning hardware, multipage TIFF subsystem or annotation editor is included.

**Windows behavior/source:** Resource Kit Ch. 11 “Imaging Support” (`wrkc11_2.htm:33`, `:35`) describes acquisition/editing and electronic output with color fidelity. Microsoft's [Bitmap Storage](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-storage) supplies the existing BMP baseline. PNG export is the Ciuki equivalent using a supported input format, not a claim that stock Kodak Imaging exposed that exact Save As list; JPEG supplies the period-compatible sharing format. Keep the established Windows-style Save As/overwrite interaction.

**Host tests:** export a rotated independent test image as PNG and JPEG, decode both with an independent decoder, check exact PNG pixels and bounded JPEG error/quality effects, and check dimensions. Cover extension mismatch, existing destination confirmation, short writes, full disk, failed rename, no source modification and retained view state. Extend Viewer application/model fixtures rather than relying on Paint's separate exporter tests.

**Size:** M. **Files/ownership:** `apps/accessories/viewer_model.c`, `viewer_view.c`, Viewer state/header and encoder build glue, `tests/host/desktop/viewer_test.c` and `test_accessories.py`. No edits to Paint's model or the DIB/metafile owners are required.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-viewexport-report.md`.
