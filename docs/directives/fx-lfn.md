# fx-lfn: DOS programs in the DOS Box get the Windows 98 long-file-name API

- **Written:** 2026-10-30 09:33 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-lfn`, branch `wt/fx-lfn` from `wt/integ11b` (`98c90ca7b`).

## Finding

fx-dosdrive (`docs/validation/fx-dosdrive.md`, its audit table) records that CiukiDOS answers INT 21h 71xxh with CF=1 and AX=7100h: no long-file-name API. A Windows 98 DOS box provides it. Late DOS programs, installers, archivers (PKZIP 2.50, ARJ 2.7, RAR, InfoZip), file managers and DJGPP programs use it to create and see long names on the FAT volume, where the desktop and Files already store VFAT long names.

## Scope

1. **Implement the Windows 98 LFN API** for the unified IFS drives (C:, D: read-only, and the floppy where FAT): 7139h–713Bh, 7141h–7143h, 714Eh–714Fh, 71A1h, 7156h, 7160h, 716Ch, 71A0h, 71A6h, 71A7h, 71A8h, 71AAh where applicable.
   - Each call follows the documented semantics; see RBIL and Microsoft's "Long Filename Specification" / Windows 95 LFN API documentation.
   - Short-name generation and alias collisions are consistent with what the native FAT already writes.
   - Use the native VFAT long names through the IFS; never a second name store.
   - The read-only D: refuses mutations with the documented errors.
   - Record the sources.
2. **Keep the fork kernel's existing short-name API unchanged.** Wire 71xxh through the fork (CiukiDOS kernel) and the redirector or direct channel as fx-dosdrive did, and requalify H57.
3. **Host tests:**
   - an archive-independent H57 regression: create, find, rename, truename and delete long names, with mixed-case names and an alias collision;
   - the file API regressions;
   - an optional replay of a real LFN-aware DOS tool, if one is available in the pinned shareware set (none required).

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - H57 (`--deice`);
  - the file API;
  - the unified fork;
  - the persistent saves test;
  - the DOS identity test;
  - the dosvm section.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-lfn-report.md`.

## Amendment 1 (2026-10-30 12:05, lead): review findings and the H57 main boot

The Codex review of round 1 (`build/lead-scratch/fx-lfn-review-1052.md`) and the lead's rerun reject the diff. Fix every item below in the same worktree, keeping the round 1 work that the review found correct (one name store, the search ABI and its lifetimes, DOS handles, SUBST, 7139h/713Ah/713Bh, 7156h, 7143h, 71A0h, the 71A6h layout, 71A7h).

1. **The H57 main boot fails (lead rerun, leak detection on).** After `boot lfn` passes, `unified_file.py` line 317 boots `H57.COM F` on the `ifs` kernel with `--d=` and stops at `AssertionError: missing H56 CPU` (`unified_binding.py` line 116): the guest never prints its CPU record, so the main ifs boot no longer reaches H57's first output. Find which change stops it (dispatcher, fork qualification, D: binding or the 71xxh hook) and fix that change, not the assertion. `tests/host/dos/run_unified_file.sh --deice` must finish green end to end.
2. **P1: relative `..` selects the wrong file.** `dos_unified_lfn.inc:117` passes the backslash-separated CDS current directory to `path_normalize()`, which trims parents only at `/`. Normalize separators before parent trimming, or resolve components explicitly. Add a regression from `C:\PARENT\CHILD` that opens `..\FILE.TXT` and a sibling with the same name in another directory.
3. **P2: a failed FindFirst leaks its retained directory** (`:360`, `search_drop()` while `c->used` is false). Release on every failure path. Add a leak-checked regression.
4. **P2: literal deletion ignores SI=1 attribute filters** (`:410`). With SI=1, apply the CL allowable and CH required masks to a literal name as to a wildcard one.
5. **P2: CL=0 truename requires an existing file** (`:551`). 7160h CL=0 canonicalizes a nonexistent final component, as for `C:\NEWFILE.TXT` before creation. Only CL=1 and CL=2 need the alias or long form of an existing entry.
6. **P2: 716Ch ignores the alias hint in DI when `BX&0400h`.** Pass the hint to the native FAT allocator, which must try it first and fall back to the ordinary collision rules. If the native allocator cannot take a hint without a second name store, return the documented behaviour (ignore the flag the way Windows 98 does when the hint is unusable) and record the source.
7. **P2: read-only D: rejects a nonmutating open-or-create** (`dos_unified_ifs.c:674`, action 11h). Classify open-or-create as a mutation only when the file does not exist. Opening an existing file on D: with action 11h and read access succeeds.
8. **P2: replacement ignores CX attributes.** Actions 02h/12h truncate and must also set the CX attributes, as Windows 98 does.
9. **P2: empty new files lack the archive bit.** A file created through 716Ch gets the archive attribute even when CX=0 and nothing is written.
10. **P2: ordinary opens never update the last-access date.** Keep access mode 4 (no access-date update) distinct from mode 0, and update the FAT last-access date on open or close for the others, as VFAT does.
11. **P2: "unbuffered" (BX bit 8 / commit flags) only checks alignment.** Implement what Windows 98 documents: either bypass the VM read cache and write through for that handle, or state in the report, with a cited source, that the documented contract is alignment plus commit-on-write. Do not claim a cache bypass the code does not do.
12. **P2: LFN searches inherit DOS volume-only filtering** (`vfs.c:2844`). In 714Eh, CL is the allowable mask and CH the required mask. Only CH selects volume-only results, so `CL=08h, CH=00h` still returns ordinary files.
13. **P2: 71A6h returns zero serial and identity for read-only providers.** For CDFS/NTFS-backed D:, return the volume serial and a stable file identity from the native node, as FAT does.
14. **P2: 71A8h ANSI output is not CP1252.** Convert through a real Unicode→CP1252 table, and convert OEM output through the pinned CP437 table. Example: `ƒ` (U+0192) is CP1252 0x83.

**Tests.** Add one H57 or unit regression per finding, then rerun the Rules list with leak detection: H57 `--deice` end to end, file API, unified fork, saves, DOS identity and the dosvm section. Never call a failure a sanitizer limitation unless every functional assertion completed. Write the report to `build/codex/fx-lfn-report.md` (overwrite round 1's), with one row per numbered item.

## Amendment 2 (2026-10-30 12:31, lead): one H57 check left

The lead reran round 2 with leak detection (`build/codex/lead-verify-r2-h57.log`). The main ifs boot is fixed. Everything is green except one H57 check:
- file API 84;
- fork 11;
- saves 33;
- NTFS 10;
- desktop C 13;
- identity 49;
- dosvm 408.

The failing check is

```
H56 CHECK FAILED: h61 UNIFIED: failed requests listed by function and name []
H61 production VM: unified base IFS active=1 owned=4 reads=68; ... failed requests []
```

H61 runs `TYPE C:\NOFILE.TXT` on the production VM and expects the IFS failed-request list (`H61 IFS end failed n=… fn=11xx error=… name=…`, `tests/host/dos/unified_file.py:198`) to name `NOFILE.TXT` with error 2 or 18. Now that 71A0h reports LFN support, COMMAND likely opens through 716Ch. That failure then never reaches the failed-request list.

1. **Find the path.** Confirm which call TYPE makes now, and why its failure is missing from the list.
2. **Record LFN failures as the redirector ones are recorded.** A failed LFN request (716Ch, 7143h, 714Eh and the others) must appear in the same bounded failed-request list and in the `[dosvm] ifs-fail` record, with its own function code and the name. Failure attribution must not depend on which API the program used.
3. **Update the check.** The H61 regex must accept the LFN function codes, and the check must still require `NOFILE.TXT` with error 2 or 18.
4. **Rerun H57 `--deice` end to end**, then the file API, with leak detection.

Write the result into the same report under "Round 3".

## Amendment 3 (2026-10-30 13:03, lead): the shell never goes idle with LFN on

The lead reran round 3 with leak detection: file API 86 and NTFS 10 are green. H57 still fails the same check (`build/codex/lead-r3-h57.log`). The H61 production-VM logs show the real cause, and it is not failure attribution. Compare `build/codex/lead-r3-h61-unified-lfn.log` (this branch) with `build/codex/lead-r3-h61-unified-integ11b.log` (base):

| | this branch | integration 11b |
| --- | --- | --- |
| `H61 IFS boot requests` | 122 | 132 |
| `H61 SHELL … shell_idle` | **0** | 1 |
| `H61 IFS end requests` | 122 (unchanged) | 141 |
| `TYPE C:\FDAUTO.BAT` output | none | printed |
| failed list | empty | `fn=1116 error=2 name=NOFILE.TXT` |

With the LFN API answering, FreeCOM at boot or at its first prompt takes a different path: 10 fewer IFS requests before the prompt. It then never reaches the shell idle point, so the injected `TYPE` commands are never executed and no request reaches the IFS.

1. **Find the call.** Trace every INT 21h 71xxh call FreeCOM makes from AUTOEXEC to the first prompt and at the prompt, through the production VM replay (H61), with the function, inputs and results. Candidates are 71A0h (volume information: buffer size, flags, max lengths), 7147h (current directory), 7160h (truename) and 714Eh/71A1h (FindFirst/close for prompt or path completion). Compare each result with RBIL, Microsoft's LFN specification and Windows 98. Look for a wrong field, a buffer overrun, a search handle never closed, or a call that blocks. Use the FreeCOM sources at `third_party/freedos/unified/freecom-0.85a-sources.zip`.
2. **Fix the result,** not the harness. With LFN on, H61 must reach `shell_idle=1`, print `FDAUTO.BAT`, and list `NOFILE.TXT` with error 2 or 18, through 7160h or 716Ch as your round 3 attribution allows.
3. **Run H57 end to end yourself.** If Open Watcom `wmake` cannot run in your sandbox, run H57 against the lead's fork build (`--fork-artifacts=/home/peronslayer/Desktop/CiukiOS-wt-integ11b/build/host/dos/h57/fork-a`, as fx-dosperf9 did). The H61 step runs from the same script; report its `shell_idle` value and the full `H61 IFS end` lines.

Write the result into the same report under "Round 4".

## Amendment 4 (2026-10-30 13:53, lead): review of the merged API, round 5 as fx-lfn2

Rounds 1–4 are merged into integration 11b (`b90b831c5`). The lead's rerun is green: H57 11, file API, fork 12, saves, NTFS, identity and dosvm 479. The design-conformance review of the merged API (`build/codex/fx-lfn-review-1342.md`) found seven P2 defects and confirmed the rest; its table lists what is correct.

- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-lfn2`, branch `wt/fx-lfn2` from `wt/integ11b`.
- **Implementer:** Codex `gpt-6.1-sol`, effort `xhigh`.

Fix all seven, each with a regression through the real paths (driver, adapter, fork):

1. **Non-ASCII aliases do not round-trip through FreeCOM's short-name fallback.** Convert incoming SFN paths from CP437 to UTF-8 at `dos_unified_ifs.c:123`, and native aliases to CP437 before building guest SFT/DTA names (`fcb_name()` at `dos_unified_lfn.inc:332`). Test `7160h CL=1 → ordinary open` and `713Bh → relative ordinary open` with accented names.
2. **Action 12h can create a file and then report failure** (`vfs.c:1819`; `fat_recreate()` rejects read-only). Truncate or recreate only an existing file. A newly created file returns CX=2.
3. **BX bit 13 of 716Ch never reaches INT 24h** (`dos_unified.c:463` delivers critical errors only for LOCAL). Implement critical-error delivery and Retry for DIRECT calls through the fork, preserving the caller frame. Test through the driver and adapter.
4. **LFN failures leave the extended-error state stale.** Publish error, class, action and locus into the SDA for handled LFN failures, so that a following AH=59h reports them.
5. **713Ah/713Bh return AX=2 for a missing directory.** Normalize to AX=3 and update the tests that required 2.
6. **A full LFN search bank makes an ordinary FindFirst leak its directory hold** (`dos_unified_ifs.c:601`). Release the hold, or reserve the slot before retaining it. Test on a gated D:.
7. **CDFS/NTFS D: reports zero last-write times** (`vfs.c:914`). Carry provider timestamps through the read-only node and entry interfaces, for 71A6h, 714Eh and 7143h BL=4.

**Rules.**
- Run sequentially with `nice -n 19` and leak detection: H57 (`--deice`), the file API, the unified fork, saves, NTFS, identity and the dosvm section.
- If `wmake` cannot run in your sandbox, run H57 with `--fork-artifacts=/home/peronslayer/Desktop/CiukiOS-wt-integ11b/build/host/dos/h57/fork-a` and say so.
- A fork source change needs requalification; say so in the report.
- Write the report to `build/codex/fx-lfn2-report.md`.

## Amendment 5 (2026-10-30 14:32, lead): fx-lfn2 corrupts the 60 MiB COPY

The lead reran fx-lfn2 merged with integration 11b (`wt/fx-lfn2` head), with leak detection:
- green: file API 95, fork 12, saves 35, NTFS 10, desktop C 13, identity 54, dosvm 638, file-enforcement census;
- **H57 fails two checks** (`build/codex/lead-r2-h57.log`, `build/codex/lead-r2-space-copy.log`):

```
H57 boot space-copy: exit=-6 …
H57 SPACE copy=60MiB amplification=bounded real_space=available
unified_ifs_cpu: tests/host/dos/unified_perf_test.inc:442: void perf_cleanup(void): Assertion `data[i]==0x5a' failed.
H56 CHECK FAILED: space: 60 MiB preallocated COPY, 20+ hard-cap drains, amplification and replay
```

The same H57 on integration 11b with rounds 1–4 passes (`9cbf4660e`, H57 11 PASS). So a round 5 change makes the copied file's bytes wrong after the preallocated COPY and its capacity drains. Suspects: the action 12h truncate/recreate change in `vfs.c` (the COPY preallocates, then writes), and the CP437↔UTF-8 path conversion at `dos_unified_ifs.c:123`, if the copy opens the destination under two different name forms.

1. **Find the change that breaks it.** Bisect your round 5 hunks against this one test (`tests/host/dos/run_unified_file.sh --dosperf-only --space-only` is the focused form, with `--fork-artifacts=/home/peronslayer/Desktop/CiukiOS-wt-integ11b/build/host/dos/h57/fork-a` if `wmake` cannot run). Report the exact byte offsets that differ and their content.
2. **Fix it without losing the review fixes.** Every amendment 4 item stays fixed. Add a regression for the specific interaction that broke: for example, a DOS COPY over an existing destination through the fork with a preallocated size, then an ordinary close.
3. **Run H57 `--deice` end to end and the file API.** Both must be green with every functional assertion completed.

Write "Round 2" into `build/codex/fx-lfn2-report.md`.
