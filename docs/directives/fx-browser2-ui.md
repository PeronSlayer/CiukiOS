# fx-browser2-ui — browser chrome in the CiukiOS design language

- **Written:** 2026-11-18 by the fx-browser2 implementer from the Phase A plan (`build/codex/fx-browser2-plan.md`); parent directive `fx-browser2`.

## Scope
Redesign the NetSurf frontend chrome (`sdk/netsurf/port/chrome.c`) per `docs/design/ciukios-design-language.md`: tab strip (multiple documents per window, keyboard Ctrl+T/W/Tab), address bar with history/bookmark suggestions, downloads panel (existing download store), bookmarks and history panels, smooth (frame-paced) scrolling with the wheel and keys, EN/IT strings in `messages_ciuki*.txt`. Tests: UI frame goldens in EN and IT at 800x600 and 1024x768, interaction tests for tabs and suggestions.

## Common rules
- Base: branch `wt/browser`. Implementer: Claude/Codex per lead (`gpt-6.1-sol`, effort xhigh for engine work; never `gpt-6-astra`).
- Research first and cite: the W3C/WHATWG specification sections named below and the upstream source used. Record versions and every change to upstream code in `docs/validation/fx-browser2-<step>.md` and in the patch header under `sdk/netsurf/patches/`.
- Port upstream code where it exists; new code only where no upstream implementation exists.
- Keep the document, JS and image admission ledgers; every new store has an explicit bound and returns allocation failure through existing paths.
- Host tests only (no QEMU, no image builds, no commits). Site copies stay untracked in `legacy/local/browser-research/`; tracked fixtures are small derived pages.
- Acceptance includes the site replay of `fx-browser2-plan.md` section 5 (diagnostic perceptual diff against the host Firefox reference at 800x600 and 1024x768) and all existing `tests/host/netsurf` suites green.
