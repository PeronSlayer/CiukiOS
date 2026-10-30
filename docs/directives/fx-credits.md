# fx-credits: the credits page lists every third-party component in the tree

- **Written:** 2026-10-30 04:21 by the lead. Implementer: Codex `gpt-6-luna`, effort `medium` (mechanical).
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-credits`, branch `wt/fx-credits` from `wt/integ11b`.

`python3 -B tests/host/test_credits.py` fails with two assertions:
- `third_party/firmware` is not listed in the credits document;
- `config/wine-upper.json` `fit.reused_dlls` holds 21 DLLs, while the test and the credits text expect 16.

Update the credits document that the test reads. For the firmware (Radeon CP microcode, its WHENCE and LICENSE) and for every reused Wine DLL, take the names, licences and upstream sources from the tree:
- `third_party/firmware/*/sources.json`, WHENCE and LICENSE;
- `config/wine-upper.json`.

Then update the test's expected DLL count and identity to the pinned list. Keep the existing style and the dedication. Check that the new DOS CP437 font (FreeDOS CPIDOS, Henrique Peron, GPL-2.0-or-later, `assets/fonts/upstream/freedos/`) appears too, if `wt/fx-cp437` has not added it yet; read that branch.

**Rules:**
- Do not commit or stage.
- Run `python3 -B tests/host/test_credits.py`.
- Write the report to `build/codex/fx-credits-report.md`.
