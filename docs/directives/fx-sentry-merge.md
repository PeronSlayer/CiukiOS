# fx-sentry-merge: SoundSentry with integration 12's audio changes

- **Written:** 2026-10-29 16:15 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-sentry`, branch `wt/fx-sentry` (`c32084bef`).
- **Merge in progress:** the lead started `git merge wt/integ12`. Integration 12 contains fx-dsound3d (DirectSound 3D, capture with `CiukiCaptureCreate`/`CiukiCaptureEnumerate`, the `dscapture` winmm unit), fx-mplayer (the `mediaidle` unit), fx-hicontrast and many others.
- **Conflicts:** `scripts/win32/audio.py`, `tests/host/win32/audio/test_audio.py`, `docs/design/accessibility.md` and `docs/design/os-feature-inventory.md`.

## Scope

1. **Keep both sides completely.**
   - `winmm.dll` exports both the capture entry points and `CiukiAudioNotify@8`.
   - The unit lists and every host test build in `test_audio.py` include both sides' sources. The lead's attempt left `PlaySoundA` undefined in the runtime test and broke `test_pe_exports_imports_and_i686`.
   - The accessibility note keeps both sections.
   - Inventory rows: AC-3 comes from fx-sentry and AC-4 from integration 12.
2. Run `tests.host.win32.audio.test_audio`, the SoundSentry and accessibility tests, and `tests.host.test_display_driver_model` sequentially with `nice -n 19`.

## Rules

- Resolve conflict markers and edit files only. Never run `git add`, `git commit` or `git merge`.
- Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-sentry-merge-report.md`.
