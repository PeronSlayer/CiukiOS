# fx-regrpc: every Win32 registry call costs four broker round trips

- **Written:** 2026-11-03 20:55 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-regrpc`, branch `wt/fx-regrpc` from `wt/beta-img16` (`dbc67398e`).

## Evidence

fx-hlautorun (`build/codex/fx-hlautorun-report.md` in the main tree, "Residuals") found the cost. `sdk/win32/ntdll/registry_broker.h` sends each Win32 registry request as:
1. `RB_WIN32_BEGIN`;
2. one or more `RB_WIN32_PART`;
3. `RB_WIN32_COMMIT`;
4. the reply read.

So each call costs at least four broker RPCs, even for a 40-byte `RegQueryValueEx`.

Installers and games call the registry thousands of times. This cost appears in the installer timing work (fx-q3kernel, fx-hlautorun) and in program start-up.

A single-shot `RB_WIN32` path exists, but it is not used, because a reply larger than `RB_BODY_MAX` has no fallback.

## Scope

1. **One round trip for requests and replies that fit.**
   - Use a single-shot request that carries the whole body and returns the whole reply when both fit within `RB_BODY_MAX`.
   - Fall back to the chunked protocol only when the request or the reply does not fit. A reply too large for the single shot must be retrievable without repeating the operation: no double side effects for writes, creates or deletes.
   - Keep the broker's access checks (users and roles), its durability and ordering rules (f0-42 C2), and its error codes.
2. **Measure.**
   - Add a counter or klog record for the RPCs per call.
   - Report before and after figures from a host run of a registry-heavy fixture: an installer-like sequence of open, query, set and enum.
3. **Audit the other broker clients** (services, accounts, shell) for the same multi-RPC pattern on small requests. Fix them where the same fallback applies.
4. **Tests** (`nice -n 19`):
   - host tests for small requests (one RPC);
   - large replies (fallback, exact bytes);
   - large requests;
   - a write whose reply needs the fallback (exactly one side effect);
   - the broker, registry, advapi32 and kernel32 suites;
   - the ABI section of `scripts/test/host_kernel_tests.sh`, if `abi.h` changes.

## Rules

Those of `launch-codex.sh`. The report goes to `build/codex/fx-regrpc-report.md`.
