# fx-browser2-wpe — WebKit WPE feasibility gate

- **Written:** 2026-11-18 by the fx-browser2 implementer from the Phase A plan (`build/codex/fx-browser2-plan.md`); parent directive `fx-browser2`.

## Scope
Feasibility study only, no port: list what CiukiOS needs to run WPE WebKit 2.48 (Debian i386 non-SSE2 configuration, C_LOOP, Skia CPU or Cairo): C++20 toolchain and runtime in the SDK, AF_UNIX with SCM_RIGHTS, POSIX shared memory, the dependency census (glib, libsoup3, ICU, HarfBuzz, fontconfig, libxml2, sqlite, libepoxy or a headless backend), and a measured RAM estimate for the target site on an i686 Linux host with 512 MB. Output: a go/no-go record with effort estimate.

## Common rules
- Base: branch `wt/browser`. Implementer: Claude/Codex per lead (`gpt-6.1-sol`, effort xhigh for engine work; never `gpt-6-astra`).
- Research first and cite: the W3C/WHATWG specification sections named below and the upstream source used. Record versions and every change to upstream code in `docs/validation/fx-browser2-<step>.md` and in the patch header under `sdk/netsurf/patches/`.
- Port upstream code where it exists; new code only where no upstream implementation exists.
- Keep the document, JS and image admission ledgers; every new store has an explicit bound and returns allocation failure through existing paths.
- Host tests only (no QEMU, no image builds, no commits). Site copies stay untracked in `legacy/local/browser-research/`; tracked fixtures are small derived pages.
- Acceptance includes the site replay of `fx-browser2-plan.md` section 5 (diagnostic perceptual diff against the host Firefox reference at 800x600 and 1024x768) and all existing `tests/host/netsurf` suites green.
