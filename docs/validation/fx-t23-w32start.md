# Win32 startup: protection runs and trial timing

Scope: fx-t23-img18 item 5. The img18 boot log shows desktop first-frame
durations of 7271 ms (Half-Life autorun, pid 11), 25607 ms (installer, pid
13), 6004 ms (Q3 installer, pid 17), and 3520 ms (Q3 console, pid 25).
For remote Win32 clients these start at desktop channel acceptance
(`apps/desktop/win32_native.c`), not process creation. The log does not
separate DLL mapping, import binding and actual DLL initialization.

Research before implementation:

- Microsoft Windows 98 Resource Kit chapter 28, local read-only
  `build/rskt/wrkc28_8.htm` (“Kernel”) and `wrkc28_4.htm` (“Memory Paging”):
  EXE/DLL loading, import resolution, isolated demand-paged address spaces.
  Preserve immutable image sections, lazy COW and isolation.
- [Microsoft PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format):
  preserve section characteristics, including the union on shared pages.
- [Microsoft VirtualProtect](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualprotect):
  one committed region within a reservation can be protected together.
  This is an API contract, not evidence of Windows 98 loader internals.
- [Microsoft DllMain](https://learn.microsoft.com/en-us/windows/win32/dlls/dllmain):
  preserve serialized attach, TLS ordering, failure and rollback.

The SDK finalized protections once per image page; the kernel independently
changed each mapped view page. Both now combine consecutive equal-protection
pages. Page calculations and permissions remain identical. Kernel run
discovery yields every 16 pages; `ua_w32_change` retains its transaction pin
and yielding PTE update path. No eager copying, new locks or panic paths.

Reproduce (host tests sequentially):

```sh
nice -n 19 python3 -B -m unittest tests.host.win32.test_startup_cost
nice -n 19 python3 -B -m unittest tests.host.win32.test_kernel_core
nice -n 19 python3 -B -m unittest tests.host.win32.test_kernel_loader
nice -n 19 python3 -B -m unittest tests.host.win32.test_loader
nice -n 19 python3 -B -m unittest tests.host.test_desktop_gate.DesktopGateTests.test_native_desktop_gate_loop
```

The new cost fixture measures the production loader over H0 host services;
its optimized timing is separate from UBSan/bounds regressions. Nine-sample
median for the sparse 4 MiB virtual image: 1026 -> 3 protection calls,
578513 -> 232288 ns total, 402135 -> 10120 ns in protection calls. A tiny
consumer/provider graph has ten differently protected pages and retains
ten calls and one observed DLL attach. Callback observers execute no PE
instructions. These measurements do not predict Pentium III wall time.
The kernel mapping regression demonstrates 32 -> 1 extent changes for a
128 KiB shared view, with final permissions checked and teardown exercised.
The independent SDK oracle checks shared header/section pages, NOACCESS gaps,
an unaligned tail, unsorted/empty sections and failure of every run.

Next hardware trial: `[win32] start` includes `tick_ms`; four bounded
`[win32] startup` records identify `begin`, `mapped`, `bound`, `ready` with
kernel PID/TID and monotonic milliseconds. `begin` to `mapped` covers the
main image open/parse/map/relocate/validate work; `mapped` to `bound` covers
dependency mapping/imports/TLS preparation/final protections; `bound` to
`ready` covers serialized TLS/DllMain dispatch, including nested loads.
The desktop first-frame record includes `window_tick_ms` and `frame_tick_ms`.
Compare these absolute milestones per PID with launch-stage spawn/ELF times;
do not add the old remote-client duration to a process-start timestamp.
Look for reduced mapping/binding time with the same windows and successful
DLL attachment. The report in `build/codex/fx-t23-w32start-report.md` records
commands, final results and environment limitations; no hardware gain is
claimed here.

Review follow-up (P2): the protection run can contain thousands of raw-backed
pages. `ua_w32_change` slices its PTE updates, but the following shared-COW
rebind walk in `view_protect_inner` had no safe point. The Resource Kit's
`wrkc28_4.htm`, “Process Scheduling and Multitasking”, requires preemptive
Win32 scheduling so background threads can run. Together with the existing
16-page PTE slices in `uaddr.c`, this supports slicing the rebind and adjacent
COW-credit walks every 16 pages while retaining the view's active reference.
This is a CiukiOS implementation bound, not a Windows internal batch size.
The Microsoft PE, VirtualProtect and DllMain references above were rechecked:
batching must retain page permissions, COW isolation and attach ordering.
The new regression loads a fully raw-backed PE (one 8 MiB RX section and
one header page, 2049 pages total) through the production SDK/kernel backend.
It counts actual PTE updates through `ledger_mapping` and production bind
attempts between safe points, including the tail before syscall return.
The pre-fix implementation reached 2065 PTE updates / 2048 binds in one
stretch. The fixed loops slice at 16 pages; the complete syscall bound is
17 PTE updates, including one output-record update, and 16 binds. Protection
finalization retains two wire calls for this image. Further whole-section
RW, R and RX transitions check COW-credit allocation, private-page retention,
unchanged shared backing, final permissions and complete teardown. This
deterministic work bound does not measure scheduler latency on hardware.
