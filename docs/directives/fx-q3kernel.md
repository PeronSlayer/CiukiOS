# fx-q3kernel: the Quake III installer spends 700–870 ms of kernel CPU per second on file work; klog lacks %.Ns

- **Written:** 2026-11-03 04:50 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-q3kernel`, branch `wt/fx-q3kernel` from `wt/beta-img14` (`791a16feb`).

## Evidence

acc-t23 on beta-img14 (std `967da7d1`), run `5820ad31`. The run directory, read-only, is `/home/peronslayer/Desktop/CiukiOS-wt-beta-img14/build/test-runs/acc-t23/5820ad31/`.

**fx-q3ping and fx-acceptwake worked.**
- The registry waits fell from about 517 ms to 22–95 ms.
- The not-responding lines fell from 86 to 8, and the installer gaps from 42 to 3.

**The three remaining installer gaps** (pid 10, from 308,261 to 313,502 ms and from 350,419 to 356,006 ms) are kernel CPU, not waiting:
```
[win32] activity pid=10 tid=23 … user_ms=27 kernel_ms=760 blocked_ms=176 … longest=WriteFile:265:3:23
[win32] activity pid=10 tid=23 … user_ms=20 kernel_ms=739 blocked_ms=198 … longest=File:265:12:33
[win32] activity pid=10 tid=23 … user_ms=20 kernel_ms=868 blocked_ms=46  … longest=CreateFile:265:1:14
```
- The VISE installer extracts files.
- Each second it spends about 20–40 ms in user code and 700–870 ms in the kernel, across many short `CreateFile`, `WriteFile` and `File` calls. None of these calls is long on its own.
- On the T23 (P-III) the same path decides how long installs take, and whether Windows' 5 s not-responding rule fires.

**The game gap** (pid 15, 389,852–395,554 ms) is CPU too: 306 ms blocked, with `VirtualAlloc` and `ReadFile` as the longest calls.

**klog cannot print `%.15s`.** fx-q3ping's new `peer=%u:%.15s` field prints the literal `%.15s`: `peer=6:%.15s`. acceptance.py then shows `IPCReceive@%.15s`.

## Scope

1. **Profile the kernel side of the installer's file calls on the host.** Replay the sequence of `CreateFile`, `WriteFile` (small and medium writes), `SetFilePointer` and `CloseHandle` on a FAT32 volume, through the Win32 syscall layer, the VFS, the cache and FAT. The existing `[win32] file-cost*` records and the f5-08 cost tooling (`build/codex/f5-08-costs.txt`) are the starting point. Name where the kernel time goes per call:
   - path lookup;
   - handle setup;
   - pin and copy;
   - FAT allocation;
   - directory entry update;
   - cache publish;
   - barriers.
2. **Fix what is out of proportion** to the bytes moved. Follow the Win98/ME disk and cache model of the f0-42 contract: lazy writes, no per-call barrier for an ordinary write, and directory updates batched at close or flush. Keep the durability rules of the existing contracts.
3. **Profile the game gap's `VirtualAlloc` cost** in the same way. Fix it if it is a CiukiOS defect.
4. **klog `%.Ns` and `%.*s` precision.** Implement them in the kernel formatter, or change the call sites. Audit every klog call site that uses a precision for a string. Fix acceptance.py's attribution if it depends on the literal.
5. **Measure** the kernel µs per call before and after, for the replayed sequence.
6. **Tests** (`nice -n 19`):
   - a host replay test with per-call bounds;
   - a klog format test;
   - the win32, storage and FAT suites;
   - `scripts/test/host_kernel_tests.sh`;
   - H57 `--deice`.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-q3kernel-report.md`.
