# fx-acceptwake: a native service's poll must wake on a pending connection

- **Written:** 2026-11-02 18:25 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acceptwake`, branch `wt/fx-acceptwake` from `wt/fx-q3ping` (`e77bb9946`).

## Evidence

fx-q3ping (`docs/validation/fx-q3ping.md`, `build/codex/fx-q3ping-report.md`) found that ACCOUNTS picks up a new link only after its 250 ms idle wait, because nothing wakes a native service's `poll` when a connection arrives.
- **The registry is fixed.** It now keeps one ACCOUNTS link.
- **Other callers still pay up to 250 ms per call.** They open a link per call: `GetUserName`, `LookupAccountSid`, libc `getpwuid`, Control Panel and LOGON.
- **CD Player** shows a 7 s stall between creating two controls.
- **The registry's 20 ms accept loop** costs about 8 % of the CPU at idle under TCG.

## Decision (lead)

Follow the POSIX rule: a listening endpoint reports readable (`POLLIN`) to `poll`/`select` while a connection is pending, and `poll` wakes when one arrives. This is what every POSIX system does for a listening socket, and what the f2 native API (POSIX subset) promises.
- **A service that polls a listening endpoint and does not accept is a service defect.** Audit every native service for that case.
- **No service may keep an idle wait or a polling accept loop as the way it learns of new connections.**

## Scope

1. **Kernel.** Make the channel or service endpoint wake `poll`/`select` waiters and set `POLLIN` on a pending connection, with the same lock-order and real-time rules as the existing message wakeups. Cite the POSIX `poll()` and `accept()` text in `docs/validation/fx-acceptwake.md`.
2. **Services.** Audit every native service that accepts links: ACCOUNTS, registry, w32srv, logon, printspool, audio, net, and the others the audit finds.
   - Each must accept in the same pass that `poll` reports the pending connection.
   - Remove the idle-wait and polling accept loops, including the registry's 20 ms loop.
   - Keep each service's idle timeouts for its own timers.
3. **Measure on the host:**
   - the time per call for `GetUserName`, `getpwuid` and a Control Panel accounts read, before and after;
   - the idle wakeups per second of the registry and ACCOUNTS.
4. **Tests** (`nice -n 19`):
   - a kernel host test for the poll wake and `POLLIN` on a pending connection, and for no spurious wake;
   - the security / runtime protocol suites;
   - win32;
   - desktop;
   - `scripts/test/host_kernel_tests.sh`;
   - H57 `--deice`.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-acceptwake-report.md`.
