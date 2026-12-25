# fx-hlfps validation: USER32 and system-call cost per frame, symbolized hot list

Directives: `docs/directives/fx-hlfps.md` (round 1, base 6ee6fa421) and
`docs/directives/fx-hlfpsmerge.md` (integration into ac32f4cf0, 2026-12-20). Host tests
only; no QEMU or image build in either lane. Reports: `build/codex/hlfps-report.md`,
`build/codex/hlfpsmerge-report.md`; review: `build/codex/evidence/hlfps-review-r1.md`.

## Evidence (T23 boot 190)

Only counts from the private trial log are quoted. Half-Life, 303 of 316 s CPU-bound at
26 fps with the GPU busy 29 %. USER32 was 22.9 % of the process's samples (`u32_root`
5,657, `primary_inputs_changed`/`primary_qualifies` 3,354, `u32_window` 1,093,
`w32_copy` 888, `u32_display_cache` 358); the two system-call return points were 34 %
(ntdll `w32_ciuki_call` 11,620, the gate page `7ffe0100` 12.2 %).

## 1. Window lookup: one design

Sources:
- Wine 10.0 `dlls/win32u/window.c`: `USER_HANDLE_TO_INDEX` (line 38) and
  `get_user_handle_ptr` (lines 83-102) index the handle table with the handle's low word,
  compare the full handle, and answer a handle with no entry at once
  (`OBJ_OTHER_PROCESS`).
- ReactOS `win32ss/user/user32/misc/misc.c` `GetUser32Handle`, `ValidateHwnd`
  (https://raw.githubusercontent.com/reactos/reactos/master/win32ss/user/user32/misc/misc.c):
  the shared handle table is indexed by the handle, the generation checked.
- Windows 98 Resource Kit, ch. 26 "System Resource Capacity in Windows 98"
  (`wrkc26_2.htm`): USER and GDI structures moved from the 16-bit heaps to 32-bit heaps;
  Table 26.1 raises Windows and menu handles from about 299 to 32 K.

CiukiOS window handles are issued by the desktop's directory (`apps/w32srv/directory.c`
`wr_new_id`), not derived from the slot, so USER32 hashes them:

- `runtime.c`: `window_index[1024]` holds slot + 1, Fibonacci hashing, linear probing,
  backward-shift deletion (Knuth, TAOCP vol. 3, 6.4, Algorithm R). At most 512 windows,
  so the load stays at or below one half. Every probe compares the full handle.
- `windows.c`: `CreateWindowEx` enters the slot once its handle is set
  (`u32_window_index_add`, which also raises `u32_window_end`); `u32_destroy` removes it
  before the slot is cleared (`u32_window_index_drop`).
- Live-slot bits and `u32_window_serial` drive `U32_EACH_WINDOW`; 36 loops of the paint,
  display, input, message and desktop passes visit only the windows in use.
- Host builds compare every lookup with a scan of all 512 slots and trap on a mismatch
  (`u32_window_index_verify`), so every USER32 host test also checks the index.

fx-hlperf3 (merged first, 1a272193f) had made lookups O(1) on hits with a direct-mapped
hint table (`window_hint`), a miss scanning the slots up to `u32_window_end`.
fx-hlfpsmerge keeps one design, the exact index: it answers a hit and a miss (a destroyed
window, another process's handle, a slot reused by a newer window) alike at the first
empty probe. fx-hlperf3's host knobs stay with one type each (`UINT u32_window_probes`,
`BOOL u32_window_hint_off`, the scan of every slot from the first) so its tests and the
`LATER_ENTRIES` stubs of `test_user32.py` work unchanged.

### `u32_window_end` is not lowered

fx-hlfps lowered `u32_window_end` after a destroy (`u32_window_end_trim`). fx-hlperf3's
`u32_display_cache` and `placement_check` (display.c) loop only up to the end, because
fx-scperf round 2 defined it as one past the highest slot ever used. They clear the
`cached[]` tuple and the `placed[]` record of an emptied slot, and expose the area its
window covered, only below the end. With both changes, a window destroyed in the highest
slot kept its published tuple (`w32_user_display_poll` and `w32_user_display_clip` still
answered for the destroyed handle, lease words included), and its area was never exposed
under a lease. The merge drops the trimming: the loops over windows skip emptied slots
through the live bits whatever the end, and the record passes keep their bound.

Host case (`user32_test.c`, "fx-hlfpsmerge USER highest slot destroyed"): fill every free
slot below the end, create a window in slot `end`, publish it, destroy it; the end stays,
the clip answers `DD_NOCLIP` and the poll is empty.

## 2. Per-frame paths (`display.c`, `paint.c`, `input.c`, `messages.c`, `desktop.c`)

- `display_lease`: a window that already holds the borrowed carrier's CDS lease (same
  carrier, same lease words) is answered at once; `registry_capture()` (a gate call that
  copies the display-mode list) runs only ahead of a grant. Its readers
  (`ChangeDisplaySettings(NULL)`, `EnumDisplaySettings(ENUM_REGISTRY_SETTINGS)`, the mode
  change) capture it themselves.
- `primary_inputs_changed`: the whole slot pass only when `u32_window_serial` changed,
  otherwise the windows in use, compared word by word.
- Paint readiness: one scan per pass with memoised obscured answers, a no-wait flag,
  no stores to idle records, a guard-free visibility walk (`record_visible`).
- `lease_cursor_root` checks the slot it found last first.

## 3. Symbolized hot list (`[prof-hot]`)

`.csym` v1 (`scripts/win32/symtab.py`, read by `src/kernel/proc/win32/csym.h`): a last PE
section (`0x40000040`, initialized read-only data) appended after the link from lld-link's
map. Little endian: header `CSYM`, version 1, count (1-32,768), names offset; `count`
entries `{rva, name offset}` in ascending RVA; NUL-terminated names of at most 47 bytes in
`[A-Za-z0-9_$@?.]`. Since the review (finding 2) C++ names are cut and filtered too.

Sizes on the integrated tree (`test_hlfps` `test_symbol_tables`, 2026-12-20; opengl32 from a
current build's DLL and link map, computed in memory, since its build needs Mesa):

| Module | Functions | Table bytes |
| --- | --- | --- |
| ntdll | 662 | 16,280 |
| kernel32 | 1,390 | 34,321 |
| gdi32 | 1,083 | 25,342 |
| user32 | 2,011 | 47,538 |
| opengl32 | 11,759 (618 C++ names) | 338,365 (DLL 6,307,328 → 6,645,760 bytes) |

Records, at most 9 per 10 s window of a lease (`src/kernel/core/lease_perf.inc`):

```
[prof-hot] pid=P tid=T window_ms=10000 samples=N user_samples=U thread=S replaced=R shown=K
[prof-hot] pid=P tid=T rank=1 samples=N module=ntdll.dll rva=0000xxxx function=w32_ciuki_call+0x0
[prof-hot] pid=P tid=T rank=3 samples=N module=hl.exe rva=000xxxxx function=-
```

`user_samples` (not `user`): the log collection's schema treats any `user=` value as
personal and replaces it (`scripts/gen_log_schema.py` `PERSONAL_KEYS`).

The names are resolved by the process's next Win32 system call, in its own context
(`w32_profile_symbol`, diagnostics.c), after the call's dispatch with no lock held; after
2 s without a call, or at the lease's end, the records carry module and RVA only. The
resolution ends the call's body a second time (`cpu_call_end`), so its cost is in neither
the call nor its tail of fx-hlperf2's `[3d] ops-cpu`. Any module of the loader list whose
image has a valid `.csym` section is read (review finding 3); CiukiOS's own DLLs have one,
a program's module would be named from its own table, bounded and sanitized, in its own
records.

## 4. Host measurements

`tests/host/win32/test_hlfps.py`: production USER, GDI and DirectDraw, a GoldSrc-like
frame (empty `PeekMessage`, 2 × `GetCursorPos`/`SetCursorPos`, `GetForegroundWindow`,
`GetActiveWindow`, the Mesa provider's present). Both trees `-O2`, no sanitizers; the
minimum of two alternated runs. Instructions are host user-mode instructions, the gate's
measure (deterministic); ns are host time, printed.

Integrated tree against `6ee6fa421` (the tree of boot 190; the difference holds fx-hlfps and
fx-hlperf3), 2026-12-20 (instructions identical in the runs at 10:16 and 11:51; ns from 11:51):

| Scenario | Warm instructions | Cold host ns | Gate calls | Lookups (probes) per frame |
| --- | --- | --- | --- | --- |
| Game windows only (3), ram, 16 bpp | 146,247 → 41,565 (28 %) | 28,438 → 9,461 (33 %) | 6 → 5 | 44 (44) |
| + 26 hidden helpers (30), ram, 16 bpp | 285,976 → 131,739 (46 %) | 39,285 → 18,388 (47 %) | 6 → 5 | 304 (304) |
| + 100 windows churned first (end 129), ram, 16 bpp | 586,615 → 139,423 (24 %) | 59,010 → 19,193 (33 %) | 6 → 5 | 304 (304) |
| same, heap, 32 bpp | 586,611 → 139,419 (24 %) | 59,039 → 19,148 (32 %) | 6 → 5 | 304 (304) |

One probe per lookup: no index collision at these loads. `w32_user_display_lease` on the
borrowed lease: 117,824 → 406 instructions, 1 → 0 gate calls. `U32_EACH_WINDOW` ends at
`U32_WINDOWS` (`u32_window_next` returns it when no window is left), which bounds a fixture's
end above the table (review nit) and saves a load of `u32_window_end` per iteration: the
26-helper frame went from 141,280 instructions (the bound tested against the global) to
131,739 (fx-hlfps round 1 alone: 136,527).

fx-hlperf3's lookup test (`user32_test.c`, 29 windows, highest slot 30): per lookup of the
child in the highest slot 1 entry (before fx-hlperf3 31), of a handle not in the process 1
(fx-hlperf3's hint table 32, before 512), per `u32_root` 1 lookup; per
`u32_display_cache` 344 probes (before 1536). A destroyed window's handle misses in 1 probe
(hint table: 33), a reused slot's new window is found in 1.

Against the integration tree it merged into (ac32f4cf0, which already held fx-hlperf3's hint
table; `CIUKI_HLFPS_BASE=ac32f4cf0 python3 -B -m unittest -v tests.host.win32.test_hlfps -k
test_frame_cost`, informational, 2026-12-20), per frame:

| Scenario | Warm instructions | Cold ns | Gate calls |
| --- | --- | --- | --- |
| 3 windows, ram 16 | 49,227 → 41,565 (84 %) | 11,003 → 9,410 (86 %) | 6 → 5 |
| 26 helpers, ram 16 | 213,640 → 131,739 (62 %) | 23,354 → 18,345 (79 %) | 6 → 5 |
| churn 100 (end 129), ram 16 | 567,999 → 139,423 (25 %) | 46,898 → 19,160 (41 %) | 6 → 5 |
| churn 100, heap 32 | 567,995 → 139,419 (25 %) | 47,029 → 19,145 (41 %) | 6 → 5 |

The borrowed-lease query alone: 5,225 → 406 instructions with 3 windows, 17,730 → 406 with
26 helpers, one gate call fewer. This difference is fx-hlfps's own part: the exact index, the
live-slot iterator (empty slots below the end are skipped, hence the churn rows) and the
per-frame paths of section 2.

## 5. Records to check on the next trial

- `[prof-hot]` every 10 s of a lease: the busiest thread of hl.exe and its 8 hottest 64-byte
  buckets. `u32_root`, `u32_window`, `primary_inputs_changed` and `w32_copy` should be gone
  from the top; what remains names the next cost.
- `[prof]` for hl.exe: the gate page `7ffe0100` and ntdll `w32_ciuki_call+0` share (12.2 %
  and 11,620 samples in boot 190), with one gate call less per frame.
- `[3d] ops-cpu`: `tail_max_us` is not raised by the hot list's naming call.

## 6. Open decisions (fx-hlfps report section 7)

- D2: `GetCursorPos` from shared memory during a lease (Wine 10.0 `win32u/input.c`
  `get_cursor_pos` reads `desktop_shm`): an ABI change (a queue-page field), 2 of the 4
  per-frame gate calls.
- D3: `QueryPerformanceCounter` from the TSC: XP's and Wine's are system calls too; only if a
  hot list shows it.
- D4: the `.csym` tables ship in the DLLs (about 123 KB for the four core DLLs, 338 KB for
  opengl32), read only when a profile window names its hot list.
- D5, D6: the historical-unit stand-ins of the base-comparison harnesses and the 4 MiB bound
  of `kernel_core_test --pe` (host tests only).
