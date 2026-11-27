# fx-browser2-grid — CSS Grid layout

- **Written:** 2026-11-18 by the fx-browser2 implementer from the Phase A plan (`build/codex/fx-browser2-plan.md`); parent directive `fx-browser2`.

## Scope
Implement CSS Grid Layout Level 1 in NetSurf (no upstream implementation exists in NetSurf; grid currently maps to block in `box_construct.c`).

- Spec: https://www.w3.org/TR/css-grid-1/ sections 7 (explicit grid: grid-template-columns/rows/areas, repeat(), auto-fill/auto-fit), 8 (placement: line numbers, negative lines, spans, named areas, grid-area), 8.5 (auto-placement, grid-auto-flow row/column/dense), 10 (alignment: justify/align-items/self, place-items, justify/align-content), 11 (grid sizing algorithm: track sizing with fixed, fr, minmax, auto, min-content/max-content contributions), gaps (css-align-3).
- libcss: parse and compute grid-template-columns/rows (track lists with math functions), grid-template-areas, grid-auto-columns/rows, grid-auto-flow, grid-row/column-start/end and shorthands, grid-area, justify-items, justify-self, place-* shorthands.
- NetSurf: grid container box type, layout_grid.c beside layout_flex.c, min/max width contributions, redraw/hit testing unchanged (children are ordinary boxes), bounded work per container.
- Tests: WPT-style fixtures for fr distribution, minmax(0,1fr), repeat(auto-fit,minmax(min(100%,320px),1fr)), areas, 1/-1 spans, column auto-flow with grid-auto-columns, gaps, alignment.

## Common rules
- Base: branch `wt/browser`. Implementer: Claude/Codex per lead (`gpt-6.1-sol`, effort xhigh for engine work; never `gpt-6-astra`).
- Research first and cite: the W3C/WHATWG specification sections named below and the upstream source used. Record versions and every change to upstream code in `docs/validation/fx-browser2-<step>.md` and in the patch header under `sdk/netsurf/patches/`.
- Port upstream code where it exists; new code only where no upstream implementation exists.
- Keep the document, JS and image admission ledgers; every new store has an explicit bound and returns allocation failure through existing paths.
- Host tests only (no QEMU, no image builds, no commits). Site copies stay untracked in `legacy/local/browser-research/`; tracked fixtures are small derived pages.
- Acceptance includes the site replay of `fx-browser2-plan.md` section 5 (diagnostic perceptual diff against the host Firefox reference at 800x600 and 1024x768) and all existing `tests/host/netsurf` suites green.
