# fx-emfunits: Win32 EMF English mapping-mode divisors may be ten times off

- **Written:** 2026-11-04 01:50 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-emfunits`, branch `wt/fx-emfunits` from `wt/fx-os-metaview` (`ba619ec1f`).

## Evidence

fx-os-metaview (`build/codex/fx-os-metaview-report.md` in the main tree, "Decisions needed") found that the existing Win32 EMF mapper uses English-mode divisors of 3,937,008 and 39,370,079 units per 100 metres. The SetMapMode units are 393,701 (MM_LOENGLISH, 0.01 inch) and 3,937,008 (MM_HIENGLISH, 0.001 inch) per 100 metres. The native player already uses the latter and has physical-unit tests.

## Scope

1. **Verify** the gdi32 EMF/metafile mapping code against the Microsoft SetMapMode documentation: MM_LOENGLISH = 0.01 inch, MM_HIENGLISH = 0.001 inch, MM_LOMETRIC = 0.1 mm, MM_HIMETRIC = 0.01 mm, MM_TWIPS = 1/1440 inch. Cite it in `docs/validation/fx-emfunits.md`.
2. **Fix** any wrong divisor.
3. **Tests** (`nice -n 19`): physical-size tests per mapping mode in the gdi32 host tests, matching the native player; the gdi32 suite.

## Rules

Those of `launch-codex.sh`. The report goes to `build/codex/fx-emfunits-report.md`.
