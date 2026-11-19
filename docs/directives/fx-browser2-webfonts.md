# fx-browser2-webfonts — downloadable web fonts

- **Written:** 2026-11-18 by the fx-browser2 implementer from the Phase A plan (`build/codex/fx-browser2-plan.md`); parent directive `fx-browser2`.

## Scope
- `@font-face` (https://www.w3.org/TR/css-fonts-4/#font-face-rule): fetch `src` URLs per document with `format()` hints, `unicode-range` matching per character, `font-display` (block period bounded, then fallback), weight/style matching per section 5.
- WOFF and WOFF2 decoding through FreeType's own support (FreeType 2.13.3 `sfnt/sfwoff2.c` needs Brotli: port Google Brotli's decoder, MIT, https://github.com/google/brotli, pinned release) — no new font decoder.
- Fallback chain to the system faces for missing glyphs (arrows, symbols).
- Budgets: per-document decoded-face bytes and glyph cache caps in the existing font work ledger.
- Tests: WOFF2 decode of a derived subset font, unicode-range selection, fallback for U+2197.

## Common rules
- Base: branch `wt/browser`. Implementer: Claude/Codex per lead (`gpt-6.1-sol`, effort xhigh for engine work; never `gpt-6-astra`).
- Research first and cite: the W3C/WHATWG specification sections named below and the upstream source used. Record versions and every change to upstream code in `docs/validation/fx-browser2-<step>.md` and in the patch header under `sdk/netsurf/patches/`.
- Port upstream code where it exists; new code only where no upstream implementation exists.
- Keep the document, JS and image admission ledgers; every new store has an explicit bound and returns allocation failure through existing paths.
- Host tests only (no QEMU, no image builds, no commits). Site copies stay untracked in `legacy/local/browser-research/`; tracked fixtures are small derived pages.
- Acceptance includes the site replay of `fx-browser2-plan.md` section 5 (diagnostic perceptual diff against the host Firefox reference at 800x600 and 1024x768) and all existing `tests/host/netsurf` suites green.
