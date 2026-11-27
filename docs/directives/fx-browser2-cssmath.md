# fx-browser2-cssmath — CSS math functions

- **Written:** 2026-11-18 by the fx-browser2 implementer from the Phase A plan (`build/codex/fx-browser2-plan.md`); parent directive `fx-browser2`.

## Scope
Implement CSS Values and Units 4 math functions in libcss and NetSurf: `calc()`, `min()`, `max()`, `clamp()`, nested, with `+ - * /`, numbers, percentages and every length unit libcss knows (px, em, rem, ex, ch, vw, vh, vmin, vmax, in, cm, mm, pt, pc, q), inside custom-property substitution.

- Spec: https://www.w3.org/TR/css-values-4/#math (10.1-10.9: syntax, type checking, simplification, range clamping of the result to the property's range).
- Upstream: libcss master `src/select/calc.c`, `src/parse/properties/utils.c` (`css__parse_calc`) and the `CALC:` property grammar (2024-05 to 2026-11). Extend that design with min/max/clamp rather than inventing another.
- Resolution: expressions without percentages resolve to px during computed-style composition (font-size and viewport from the unit context). Expressions with percentages stay as a calc value and are resolved by NetSurf layout against the property's percentage basis (width, height, min/max sizes, margins, paddings, offsets, flex-basis, gaps, grid tracks, text-indent).
- Tests: parser tests (valid/invalid grammar, unit type checking, division by zero, nesting depth bound), computed-value tests, layout fixtures for `width:min(100% - 2*20px, 960px)`, `font-size:clamp(…)`, `padding:clamp(…vw…)`.

## Common rules
- Base: branch `wt/browser`. Implementer: Claude/Codex per lead (`gpt-6.1-sol`, effort xhigh for engine work; never `gpt-6-astra`).
- Research first and cite: the W3C/WHATWG specification sections named below and the upstream source used. Record versions and every change to upstream code in `docs/validation/fx-browser2-<step>.md` and in the patch header under `sdk/netsurf/patches/`.
- Port upstream code where it exists; new code only where no upstream implementation exists.
- Keep the document, JS and image admission ledgers; every new store has an explicit bound and returns allocation failure through existing paths.
- Host tests only (no QEMU, no image builds, no commits). Site copies stay untracked in `legacy/local/browser-research/`; tracked fixtures are small derived pages.
- Acceptance includes the site replay of `fx-browser2-plan.md` section 5 (diagnostic perceptual diff against the host Firefox reference at 800x600 and 1024x768) and all existing `tests/host/netsurf` suites green.
