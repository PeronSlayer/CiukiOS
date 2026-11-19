# fx-browser2-replaced — replaced elements and images

- **Written:** 2026-11-18 by the fx-browser2 implementer from the Phase A plan (`build/codex/fx-browser2-plan.md`); parent directive `fx-browser2`.

## Scope
- `aspect-ratio` (https://www.w3.org/TR/css-sizing-4/#aspect-ratio), `object-fit` and `object-position` (https://www.w3.org/TR/css-images-3/#the-object-fit).
- `<picture>`/`<source type media srcset sizes>` and `img srcset/sizes` selection per HTML (https://html.spec.whatwg.org/multipage/images.html#selecting-an-image-source): skip unsupported types (AVIF), choose the candidate for the viewport width and device pixel ratio 1.
- Inline `<svg>` in HTML: serialise the SVG subtree and render it with libsvgtiny as a replaced element sized by its attributes/CSS; extend libsvgtiny only where the logo needs (clip-path on groups) following SVG 1.1.
- Tests: fixtures for each fit mode, aspect-ratio with width-only/height-only, picture fallback order, an inline SVG with transforms.

## Common rules
- Base: branch `wt/browser`. Implementer: Claude/Codex per lead (`gpt-6.1-sol`, effort xhigh for engine work; never `gpt-6-astra`).
- Research first and cite: the W3C/WHATWG specification sections named below and the upstream source used. Record versions and every change to upstream code in `docs/validation/fx-browser2-<step>.md` and in the patch header under `sdk/netsurf/patches/`.
- Port upstream code where it exists; new code only where no upstream implementation exists.
- Keep the document, JS and image admission ledgers; every new store has an explicit bound and returns allocation failure through existing paths.
- Host tests only (no QEMU, no image builds, no commits). Site copies stay untracked in `legacy/local/browser-research/`; tracked fixtures are small derived pages.
- Acceptance includes the site replay of `fx-browser2-plan.md` section 5 (diagnostic perceptual diff against the host Firefox reference at 800x600 and 1024x768) and all existing `tests/host/netsurf` suites green.
