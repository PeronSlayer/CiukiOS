# fx-comdlg2: comdlg32 recent files and old-style multiple selection (CD-8)

- **Written:** 2026-10-29 14:42 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-comdlg2`, branch `wt/fx-comdlg2`, from `wt/integ12`. That branch has fx-filedlg (the file-dialog fixes and the host test program) and fx-winpos (the window-position messages; 1 upstream filedlg failure left, the MRU one at `filedlg.c:1007`).
- **Inventory:** CD-8, partial.

## Lead decisions

1. **Old-style multiple selection** (`OFN_ALLOWMULTISELECT` without `OFN_EXPLORER`) is not implemented in Wine 10.0 itself. Implement it as a Wine patch in `third_party/wine/patches/` (numbered after the last one), built by the existing recipe. Its record goes into `config/wine-upper.json` as the build requires. All licences are allowed; the patch carries Wine's LGPL header.
2. **Recent files (MRU).** Implement the Explorer-style dialog's MRU of last-used folders and file names per extension, kept in the user's registry hive under the key Windows uses, as Wine and Windows do, so that `filedlg.c:1007` passes.

## Scope and tests

- Extend `tests/win32/fixtures/comdlg32/filedlg.c` and `tests/host/win32/wine/test_filedlg.py`:
  - an old-style multiple selection returning the directory plus the space-separated short names, as Windows 3.1/95 did;
  - an MRU round trip across two dialog invocations.
- Rerun the upstream filedlg unit as `docs/design/common-dialogs.md` describes, with the expected result of 0 failures beyond Wine's own todos.
- The Codex sandbox cannot run `test_filedlg` (SIGSYS). Write the code and the tests, run what the sandbox allows (`test_kernel_loader`, `test_user32`), and leave `test_filedlg` to the lead.
- Update CD-8 and `common-dialogs.md`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-comdlg2-report.md`.
