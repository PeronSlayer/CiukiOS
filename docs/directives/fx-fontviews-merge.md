# fx-fontviews-merge: Fonts folder views with font install and remove

- **Written:** 2026-10-29 16:04 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-fontviews`, branch `wt/fx-fontviews` (`b6e97a015`: Hide Variations and List Fonts By Similarity).
- **Merge in progress:** the lead started `git merge wt/integ12`, which contains fx-fontinstall (Install New Font, Delete, the system-service path, registry entries, `WM_FONTCHANGE`) and fx-fonts-fallback.

## Scope

1. Resolve `apps/control/control.h`, `apps/control/fonts.c`, `docs/design/fonts-contract.md` and `docs/design/os-feature-inventory.md`. Keep both features completely:
   - The Fonts folder lists installed and fallback fonts.
   - Install New Font and Delete work.
   - A refresh after install or delete keeps the chosen view: Hide Variations or By Similarity.
   - The FT-3 row reflects both.
2. Run the font tests and the Control Panel tests that both sides ran, sequentially with `nice -n 19`. The lead runs `lost-lines.py` afterwards.

## Rules

- Resolve conflict markers and edit files only. Never run `git add`, `git commit` or `git merge`.
- Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-fontviews-merge-report.md`.
