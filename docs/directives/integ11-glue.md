# integ11-glue: host-suite failures on integration 11

- **Written:** 2026-10-29 15:41 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-integ11-glue`, branch `wt/integ11-glue`, from `wt/integ11b`: integration 11 plus the five acceptance round-2 fixes.
- **Evidence:** the lead's chain logs `/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/chain-integ11b/desktop.log`, `security.log` and `win32.log`, run on `wt/integ11` (`3ee712df2`) outside the sandbox.

## Failures

| Suite | Test |
|---|---|
| desktop | ERROR `test_icons.IconStoreTests.test_shell_tables_match_icon_map` |
| desktop | FAIL `test_recycle.RecycleTests.test_files_ui` |
| desktop | FAIL `test_transients.TransientTests.test_transients` |
| desktop | FAIL `test_v3.DesktopV3Tests.test_add_remove_page` |
| security | ERROR `test_runner_contract.RecordFormats.test_logon_records` |
| security | ERROR `test_runner_contract.Replay.test_safe_template_logs_on_as_the_blank_ciukiuser` |
| security | FAIL `test_credentials.CredentialTests.test_production_credentials` |
| security | FAIL `test_runner_contract.Replay.test_logon_template_drives_welcome` |
| win32 | FAIL `installers.test_is5boot.LocalEngineTests.test_disc_menu_install_in_profile_session` |
| win32 | FAIL `installers.test_is5boot.LocalEngineTests.test_original_setup_to_first_dialog` |

## Scope

For each failure:
1. Read its traceback in the logs.
2. Decide whether it is a product regression introduced by a merged branch or a stale test or fixture.
   - The branches merged into integration 11: fx-acc-autoplay, fx-acc-safemode, fx-acc-accounts, fx-acc-serialcap, fx-acc-dosfs, fx-acc-selftest, fx-acc-q3hung, fx-clipview, fx-cp-setup rounds 1–4 with the lead's P2 fix, and the kernel declaration fix.
   - The integration-11b branches: fx-acc2-cpl, fx-acc2-safe, fx-acc2-selftest, fx-acc2-q3, fx-acc2-cd.
3. Fix the product for a regression. Update the test only when the new behaviour is correct by the Windows model and its directive; say which directive.
   - The acceptance logon-step change of fx-acc-safemode (display record before the running session) is a candidate for the runner-contract failures.
   - fx-cp-setup's Windows Setup tab is a candidate for `test_add_remove_page`.
   - The Clipboard Viewer and Quick View catalog/icon changes are candidates for `test_icons`.
4. The two `test_is5boot` failures were reported as pre-existing on `main` (fx-filedlg report). Confirm this by running the same tests on `main` in a temporary detached worktree (`git worktree add --detach`, then remove it). If they also fail there, find the cause anyway (the private Half-Life CD media are absent on this host; the test must skip cleanly when its local media is missing, not fail). If they pass there, fix the regression.

Run the failing modules and their suites sequentially with `nice -n 19`. LeakSanitizer exits in the sandbox are expected; report functional results.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/integ11-glue-report.md`.
