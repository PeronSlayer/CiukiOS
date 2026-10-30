# fx-fsrunner: the filesystem suite runs to the end and fairness does not depend on host load

- **Written:** 2026-10-30 14:21 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `medium`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-fsrunner`, branch `wt/fx-fsrunner` from `wt/integ11b`.

## Finding

Twice today, `scripts/test/host_fs_tests.sh` stopped at `build/host/fs/test_fairness` under a loaded host:

```
C3 variant=old/cold-hot … copy_Bps=1036425 …
C3 variant=cold-hot … copy_Bps=1032946 …
FAIL 248: throughput*1000>=old_throughput*999
```

Run alone, the test passed twice in a row.
- **Why it matters.** The script uses `set -e`, so every group after the fairness test never ran. Two real failures were hidden this way (a cache barrier evidence test and a file-enforcement census) and were found only later.
- **The cause.** The fairness check compares two wall-clock throughputs within 0.1 %.

## Scope

1. **Make fairness deterministic.** Compare the variants in the model time the test already simulates (`command_us`, `flush_us`, source and destination rates), or count the decisions that matter: reader calls, missed arrivals, durable match. A loaded host must not change the verdict. Keep the property the test protects: the new scheduling is never slower than the old one in the model.
2. **Run every group.** `host_fs_tests.sh` runs every group even after a failure, prints a final summary of all failed groups with their first failing line, and exits non-zero if any failed. Keep each group's build and run as they are.
3. **Audit the other runners the lead uses** for the same masking: `tests/host/dos/run_file_api.sh`, `tests/host/dos/run_unified_file.sh`, `tests/host/audio/run.sh`, `tests/host/joystick/run.sh` and the dosvm section of `scripts/test/host_kernel_tests.sh`. Apply the same rule where a later check would be skipped. Do not change what each check asserts.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Run the changed scripts once each with `nice -n 19` and leak detection, and show the new summary lines.
- Write the report to `build/codex/fx-fsrunner-report.md`.
