# fx-hostgreen: the Beta line's host suites must be green again

- **Written:** 2026-10-31 20:45 by the lead. Implementer: a Claude agent (Sonnet), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-hostgreen`, branch `wt/fx-hostgreen` from `wt/integ-beta`.

## Evidence

The host suites of the Beta image `ee36794b` chain ran at build `ad1c9de0d`. The logs are under `/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/chain-beta-img5/`. Every merge needs green host suites (AGENTS.md), and these are red for reasons unrelated to the changes under test.

1. **`dostests.log`.** `test_fx23_contention.ContentionTests.test_files_and_writer_during_check` fails to link: `src/kernel/vm/dosvm_image.c:484: undefined reference to 'deadline_passed'`. The test's source list does not include the unit that defines it, or a stub is missing.
2. **`kernelsuite.log`.** `cd_media_tests.py` stops the kernel suite with `KeyError: '/system/SETUP.LST'`, raised at `installed = Path(sources[CATALOG]).read_bytes()` (`setup_components.py`). The CD-media fixture expects a payload that the desktop or image payload map no longer contains, or needs a real image build.
3. **The steps after it**, reported by agents in their worktrees:
   - `run_unified_binding.sh` does not compile: `DFV2_SDA_DTA` is undeclared in `unified_cpu_test.c`, while it is defined in `src/kernel/vm/dos_unified_ifs.h`;
   - `test_kernel_loader` needs the Wine PE cache, which is missing in fresh worktrees. Decide whether the test should build or skip with a clear reason, never fail obscurely.
4. **Already fixed by the lead on `wt/integ-beta`**, for reference:
   - `9e7162622`, the desktop provenance test;
   - `4f2a9dc93`, the H1 `w32_server_exchange_modal`.
5. **Five known `test_acceptance` failures.** The self-test census and order differ because the fixtures `tests/host/fixtures/selftest/t23.txt` and `t23.serial` predate the 40-check self-test (fx-selftest2). Update them to the 40-check table, built from `src/kernel/core/selftest_checks.c` and `scripts/test/acceptance_selftest.py`'s `CHECKS`, as a faithful example. Mark them as synthetic fixtures if no real run exists.

## Scope

- **Fix each failure at its cause.** That means test glue, fixtures or a stale expectation. If a failure exposes a real product defect, fix the product and say so.
- **No weakening.** Never delete a test or loosen an assertion to make it pass.
- **Run the whole host tier** sequentially with `nice -n 19` and leak detection:
  - `bash scripts/test/host_kernel_tests.sh`, the full suite, to its end;
  - `bash scripts/test/host_fs_tests.sh`;
  - `tests/host/dos` (`python3 -B -m unittest discover -s tests/host/dos -p "test_*.py"`), `run_file_api.sh`, `run_persistent_saves.sh`, H57 `--deice`;
  - `tests/host/desktop`, `tests/host/security`, `tests/host/win32`;
  - `python3 -B -m unittest discover -s tests/host -p "test_*.py"`.

  Report each suite's result.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- The SDK is in `build/tools/ciuki-sdk`. Use `make CAP= apps` if a test needs built apps.
- Write the report to `build/codex/fx-hostgreen-report.md`.
