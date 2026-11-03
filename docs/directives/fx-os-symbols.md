# fx-os-symbols: fill semantic symbol coverage used by documents and dialogs

- **Written:** 2026-11-04 01:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-symbols`, branch `wt/fx-os-symbols` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 14, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 14: fill semantic symbol coverage used by documents and dialogs

**Inventory rows:** FT-6. **Verified state:** substantive partial; fallback/font installation already exist.

**Evidence:** `assets/fonts/fallback/wingding.sfd:55` declares only 50 glyphs. `docs/design/fonts-contract.md:583` records the same bound. `tests/host/font/fallback.c:175` checks byte/PUA equivalence, but `:183` accepts merely more than 20 supported characters. Later `fx-fonts-fallback-report.md:127` explicitly says unsupported Wingdings codes remain missing. This entry concerns absent document symbols with semantic meaning—checkboxes, arrows and pictograms—not the visual styling of the desktop.

**Implement:** add a licensed, documented mapping/replacement for the missing Win98-era Wingdings character repertoire needed by documents and application controls. Preserve SYMBOL_CHARSET byte/PUA identity and font-local GetGlyphIndices behavior. Keep explicit missing-glyph results where no semantic mapping exists; do not substitute arbitrary symbols or copy Microsoft's proprietary font. Existing Ciuki/Tango assets are unrelated and remain unchanged.

**Windows behavior/source:** Microsoft's [Wingdings font family](https://learn.microsoft.com/en-us/typography/font-list/wingdings) describes the semantic pictogram repertoire; [OpenType symbol mapping recommendations](https://learn.microsoft.com/en-us/typography/opentype/otspec170/recom) describe the symbol cmap convention. Resource Kit Ch. 11 (`wrkc11_3.htm`) supplies font matching context. A replacement repertoire is the target; exact proprietary outlines are not.

**Host tests:** an independently reviewed expected code-to-symbol coverage table, byte/PUA pairs, representative real rendered symbols in a document/control, explicit unsupported results and metric/fallback stability. Extend `tests/host/font/fallback.c` and `test_fallback.py`; replace the weak minimum-count-only acceptance with a declared repertoire oracle. Retain provenance/hash checks.

**Size:** M. **Files/ownership:** `assets/fonts/fallback/`, notices/payload manifest, symbol mapping in `sdk/libfont` / `sdk/win32/gdi32/font.c` only as needed, font coverage fixtures and `docs/design/fonts-contract.md`. Coordinate font payload/catalog changes with other packaging owners.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-symbols-report.md`.
