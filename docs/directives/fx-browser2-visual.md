# fx-browser2-visual — visual CSS

- **Written:** 2026-11-18 by the fx-browser2 implementer from the Phase A plan (`build/codex/fx-browser2-plan.md`); parent directive `fx-browser2`.

## Scope
`border-radius` (backgrounds, borders, clipping of overflow:hidden), `box-shadow` (outer, blur by box filter), 2D `transform`/`translate`/`scale`/`rotate` for painting and hit testing, `opacity` as a group, `filter: grayscale()/saturate()/contrast()` on raster, `position: sticky`, `display: contents`, `text-wrap: balance`. Specs: css-backgrounds-3, css-transforms-1, css-position-3 section 3.4, css-display-3, css-text-4. NetSurf plotters gain the needed primitives in the framebuffer plotter (libnsfb) with bounded work. Tests: reftest fixtures per feature.

## Common rules
- Base: branch `wt/browser`. Implementer: Claude/Codex per lead (`gpt-6.1-sol`, effort xhigh for engine work; never `gpt-6-astra`).
- Research first and cite: the W3C/WHATWG specification sections named below and the upstream source used. Record versions and every change to upstream code in `docs/validation/fx-browser2-<step>.md` and in the patch header under `sdk/netsurf/patches/`.
- Port upstream code where it exists; new code only where no upstream implementation exists.
- Keep the document, JS and image admission ledgers; every new store has an explicit bound and returns allocation failure through existing paths.
- Host tests only (no QEMU, no image builds, no commits). Site copies stay untracked in `legacy/local/browser-research/`; tracked fixtures are small derived pages.
- Acceptance includes the site replay of `fx-browser2-plan.md` section 5 (diagnostic perceptual diff against the host Firefox reference at 800x600 and 1024x768) and all existing `tests/host/netsurf` suites green.
