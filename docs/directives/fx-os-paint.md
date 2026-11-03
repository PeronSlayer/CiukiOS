# fx-os-paint: preserve image colors while editing screenshots

- **Written:** 2026-11-03 23:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-paint`, branch `wt/fx-os-paint` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 11, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 11: preserve image colors while editing screenshots

**Inventory rows:** AX-3. **Verified state:** substantive partial; the listed tool/export/color-dialog features already exist.

**Evidence:** `apps/paint/io.c:67` allocates one byte per imported pixel and `:81` maps colors to the fixed palette; `apps/paint/paint.c:165` identifies the indexed model. `docs/design/ciukpaint-native.md:103` explicitly retains the six-bit indexed picture model. The existing `tests/host/desktop/paint_clipboard_test.c:44` proves palette-converted clipboard round trips. Later `fx-paint2-report.md:127` confirms 144 colors/six-bit channels remain and exhausted palettes select the nearest color; its 37-frame tests do not prove preservation of full-color input.

**Implement:** retain full RGB pixel data for imported/pasted true-color images and drawing colors; keep the 28 editable swatches as tools rather than the picture's storage format. Update selection, transforms, undo and saves consistently. Quantize only for an explicitly indexed export; lossless BMP24/PNG must not destroy imported colors. Preserve existing canvas bounds and stage allocation so failed operations retain the image.

**Windows behavior/source:** Microsoft [Bitmap Storage](https://learn.microsoft.com/en-us/windows/win32/gdi/bitmap-storage) describes true-color pixels versus indexed tables; [Color Dialog Box](https://learn.microsoft.com/en-us/windows/win32/dlgbox/color-dialog-box) defines RGB color choice. Resource Kit component entries (`wrkappd_3.htm:117`) establish Paint as an accessory, not an exact Paint algorithm specification. Required behavior here is lossless editing of supported true-color inputs, not a pixel-identical historical quantizer.

**Host tests:** a generated image with more than 256 colors and values not divisible by four must survive open → no-op save to BMP24/PNG and clipboard paste exactly. Verify transformations, free-form selection/mask, Cut/Undo and failed allocation preserve pixels. Re-run existing tools and redraw tests; measure peak memory against current bounds before any limit change.

**Size:** L. **Files/ownership:** `apps/paint/paint.c`, `paint.h`, `io.c`, `io.h`, `xform.c`, `main.c`, Paint tests. Do not change shared DIB interpretation owned by item 4 in parallel.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-paint-report.md`.
