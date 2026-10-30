# integ-beta-merge: resolve the integration 11b merge into the Beta line

- **Written:** 2026-10-30 12:05 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-integ-beta`, branch `wt/integ-beta`. A merge is in progress.
  - HEAD is main + integration 10 (F7 3D) + integration 12 (desktop and shell).
  - MERGE_HEAD is `wt/integ11b` (DOS, durability and the acceptance fixes).
  - The lead has already resolved the directives and `config/wine-upper.json`; the canonical build regenerates the Wine hashes.

## Scope

1. **Resolve every conflict marker** in these files:
  - `apps/desktop/build_desktop.py`
  - `apps/desktop/client.c`
  - `apps/desktop/desktop.c`
  - `apps/desktop/protocol.h`
  - `config/cd-components.json`
  - `docs/design/os-feature-inventory.md`
  - `docs/developer-api.md`
  - `scripts/build_image.py`
  - `scripts/win32/cd_media.py`
  - `sdk/win32/audio/runtime.c`
  - `sdk/win32/user32/desktop.c`
  - `sdk/win32/user32/messages.c`
  - `sdk/win32/user32/runtime.c`
  - `sdk/win32/user32/system.c`
  - `sdk/win32/user32/windows.c`
  - `src/kernel/audio/audio_dev.c`
  - `tests/host/abi_layout_test.c`
  - `tests/host/desktop/control_jobs_test.c`
  - `tests/host/desktop/desktop_test.c`
  - `tests/host/desktop/dosbox_loading_test.c`
  - `tests/host/desktop/shell_launch_test.c`
  - `tests/host/desktop/test_about.py`
  - `tests/host/desktop/test_icons.py`
  - `tests/host/desktop/test_transients.py`
  - `tests/host/desktop/v3_test.c`
  - `tests/host/desktop/window_model_test.c`
  - `tests/host/security/system_services_test.c`
  - `tests/host/security/test_control_panel_accounts.py`
  - `tests/host/win32/audio/runtime_test.c`
  - `tests/host/win32/audio/test_audio.py`
  - `tests/host/win32/server_loop_test.c`
  - `tests/host/win32/user32/user32_test.c`
2. **Keep both sides' features.** Read each side's commits (`git log --oneline HEAD...MERGE_HEAD -- <file>`) before resolving a hunk. Never resolve a hunk by taking one side whole unless the other side's change is provably contained in it; say so in the report.
3. **Values that collide.** Desktop protocol opcodes, V3 message kinds, ABI records, syscall numbers, registry value names and test fixture ids added independently on both sides must stay distinct.
   - Keep the integration 12 values. Renumber the integration 11b additions.
   - Update every user: client, server, SDK, the ABI oracle rows (`tests/host/abi_layout_test.c`, one field per line) and the tests.
   - List each renumbering in the report.
4. **Build lists and manifests** (`apps/desktop/build_desktop.py`, `scripts/build_image.py`, `config/cd-components.json`, `scripts/win32/cd_media.py`): take the union of sources, paths and payloads.
   - Where one side deliberately removed something (for example `SFC_EXCLUDE_SUFFIX`), find the commit that removed it and follow that commit's intent, with its reason in the report.
5. **Generated documents.** Resolve `docs/developer-api.md` by running `python3 scripts/gen_api_reference.py` after the sources are resolved. Resolve `docs/design/os-feature-inventory.md` as a union of both sides' rows and notes, with no duplicate rows.
6. **Lost-line check.** Every line that either side added relative to the merge base must survive unless the report explains why. Check with `git diff $(git merge-base HEAD MERGE_HEAD) MERGE_HEAD` and the same for HEAD.

## Rules

- No `git add`, commit or merge-abort: the lead stages and commits. No QEMU, `systemd-run` or image builds.
- When done, `rg -n '^(<<<<<<<|=======|>>>>>>>)' $(git diff --name-only --diff-filter=U)` must return nothing.
- Then run sequentially with `nice -n 19`:
  - the ABI section of `scripts/test/host_kernel_tests.sh` and `python3 scripts/gen_api_reference.py --check` (if `--check` exists, otherwise regenerate and diff);
  - the desktop host tests that the conflicted tests belong to (`tests/host/desktop/`: desktop_test, v3_test, window_model_test, shell_launch_test, dosbox_loading_test, control_jobs_test, test_about, test_icons, test_transients);
  - the user32, Win32 audio and server loop tests;
  - the security tests (`system_services_test`, `test_control_panel_accounts`);
  - the kernel audio test that covers `src/kernel/audio/audio_dev.c`;
  - the CD media tests.
- Report every non-zero exit with its first failing assertion. Never call a failure a sanitizer limitation unless every functional assertion completed.
- Write the report to `build/codex/integ-beta-merge-report.md`, with one row per conflicted file: the resolution, the features kept from each side, any renumbering, and the tests that cover it.
