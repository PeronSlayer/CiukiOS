# fx-tmpfile: the SDK libc `tmpfile()` fails with EBADF

- **Written:** 2026-11-01 05:14 by the lead. Implementer: a Claude agent (Sonnet), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-tmpfile`, branch `wt/fx-tmpfile` from `wt/integ-beta` (`aab0ed025`).

## Evidence

Four SDK tests fail on the Beta line:
- three `test_sdk_smoke` tests;
- the `test_sdk_files` Lua test.

They also failed in the host suites of the beta-img5 chain, so the failure predates the latest merges. In the native libc smoke, `tmpfile()` returns NULL with errno 9 (EBADF) at `sdk/tests/libc_smoke.c:93`. fx-hostgreen did not diagnose it.

## Scope

1. **Find the cause on the real path.**
   - Follow `tmpfile()` through the ported libc, the CiukiOS syscall layer and the kernel's VFS semantics. The cause could be in any of these:
     - the temporary directory;
     - the open flags (`O_CREAT|O_EXCL|O_RDWR`);
     - unlink-while-open;
     - fd allocation;
     - the host shim `sdk/tests/libc_host.c` misrepresenting the kernel.
   - State whether a real native program on the image fails the same way.
2. **Fix it to the POSIX contract** (cite POSIX `tmpfile` and the libc's upstream implementation in `docs/validation/fx-tmpfile.md`):
   - the file opens as `w+b`;
   - it disappears when it is closed or the process exits;
   - it never collides with another process's temporary file.

   If the kernel lacks unlink-while-open semantics, follow the F2 native API contract. Do not add a host-only workaround.
3. **Tests.** Run with `nice -n 19`:
   - `python3 -B -m unittest discover -s tests/host -p "test_sdk_*.py"` must be fully green;
   - `make CAP= sdk` and `make CAP= apps`;
   - the Lua and NetSurf package tests that use temporary files.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-tmpfile-report.md`.
