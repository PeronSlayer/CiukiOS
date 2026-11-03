# fx-netsurftest: the NetSurf network host test no longer links

- **Written:** 2026-11-03 22:40 by the lead. Implementer: Codex `gpt-6-luna`, effort `medium`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-netsurftest`, branch `wt/fx-netsurftest` from `wt/beta-img16` (`1a66f0be7`).

## Evidence

On beta-img16, `nice -n 19 python3 -B -m unittest discover -s tests/host/netsurf -p test_network.py` fails in `setUpClass`. The network test program's link fails with undefined references, among them:
- from `src/kernel/net/lwip/sockets.c`: `net_ipx_call`, `net_ipx_events`, `security_credential`, `security_process_live`;
- from `src/kernel/proc/channel.c`: `security_subject_live`, `security_service_server`.

The kernel sources linked by the test (`cls.stack` in `tests/host/netsurf/test_network.py`) gained dependencies, from the IPX and security work, that the test's source list and stubs never followed. `tests/host/lwip/run.py` links the same stack: compare with how it supplies these symbols.

## Scope

Make the test link and pass again:
- add the needed kernel sources, or the same host stubs `tests/host/lwip` uses;
- do not change production code;
- do not weaken any check.

Run `nice -n 19 python3 -B -m unittest discover -s tests/host/netsurf -p test_network.py`. If LeakSanitizer is blocked in the sandbox, say so; the lead reruns it.

## Rules

Those of `launch-codex.sh`. The report goes to `build/codex/fx-netsurftest-report.md`.
