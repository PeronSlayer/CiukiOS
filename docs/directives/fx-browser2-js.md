# fx-browser2-js — QuickJS-ng JavaScript engine

- **Written:** 2026-11-18 by the fx-browser2 implementer from the Phase A plan (`build/codex/fx-browser2-plan.md`); parent directive `fx-browser2`.

## Scope
Replace Duktape (ES5.1) with QuickJS-ng (pinned release, MIT, https://github.com/quickjs-ng/quickjs) as NetSurf's JavaScript engine.

- New `content/handlers/javascript/quickjs/` backend implementing `js.h`; nsgenbind gains a QuickJS output backend so the existing WebIDL/.bnd binding set is regenerated, not hand-written; .bnd bodies are translated from the Duktape API to the QuickJS API one to one.
- Module scripts (`type=module`) and `nomodule` per HTML; Promise job queue drained per task; timers; interrupt handler for the existing script time budget; memory limit through `JS_SetMemoryLimit` within the JS admission ledger (measure first; ask the lead before raising it).
- Web APIs measured on the site: matchMedia + change events, querySelector(All)/closest/matches, toggleAttribute, replaceChildren, dataset, classList, hidden, focus options, CustomEvent/dispatchEvent, IntersectionObserver, ResizeObserver, getBoundingClientRect/getClientRects, getComputedStyle, scrollBy/scrollTo, wheel/keydown/scroll events, requestAnimationFrame, document.cookie, localStorage, crypto.randomUUID/getRandomValues, fetch, navigator.clipboard.writeText.
- x87: run test262 slices on the i686 host build (`-m32 -march=pentiumpro -mno-sse`) and record number-conversion deviations.
- Tests: test262 slices (optional-chaining, coalesce, logical-assignment, async-functions, class, destructuring, spread, template, Array.prototype.at, module), DOM binding fixtures, the site bundle executing without exceptions in the host harness.

## Common rules
- Base: branch `wt/browser`. Implementer: Claude/Codex per lead (`gpt-6.1-sol`, effort xhigh for engine work; never `gpt-6-astra`).
- Research first and cite: the W3C/WHATWG specification sections named below and the upstream source used. Record versions and every change to upstream code in `docs/validation/fx-browser2-<step>.md` and in the patch header under `sdk/netsurf/patches/`.
- Port upstream code where it exists; new code only where no upstream implementation exists.
- Keep the document, JS and image admission ledgers; every new store has an explicit bound and returns allocation failure through existing paths.
- Host tests only (no QEMU, no image builds, no commits). Site copies stay untracked in `legacy/local/browser-research/`; tracked fixtures are small derived pages.
- Acceptance includes the site replay of `fx-browser2-plan.md` section 5 (diagnostic perceptual diff against the host Firefox reference at 800x600 and 1024x768) and all existing `tests/host/netsurf` suites green.
