# fx-w32write: Win32 WriteFile costs about 540 ms per call while the Quake III Demo setup extracts its archive

- **Written:** 2026-10-31 08:44 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-w32write`, branch `wt/fx-w32write` from `wt/integ-beta`. It contains fx-chainwalk rounds 1–3, so reads are fast now.

## Evidence

The evidence is acc-t23 run `4dada0fc` on Beta image `f3fbac42`, `/home/peronslayer/Desktop/CiukiOS-wt-beta-img3/build/test-runs/acc-t23/4dada0fc/serial.log`. The case `acc-quake3` fails its `installer-never-not-responding` assertion: the setup's window stops answering pings for 5–14 s at a time.

What the log shows:
- **The cost is in WriteFile.** There are 530 `[win32] syscall-slow pid=10 ... name=WriteFile ... wait=transport` records: a median of 541 ms each, at most 1,170 ms, 302 s in total. Each has only about 70 ms `blocked_ms`, so most of the time is kernel CPU work, not waiting for the disk.
- **Reads are no longer the problem.** After fx-chainwalk only one slow read remains, the cold first one.
- **Extraction also uses the CPU.** In some 1 s windows the setup thread runs 700–800 ms of user time (decompression). Other windows are about 1.3 s blocked.
- **Metadata barriers.** The log has 652 `[storage] barrier task=w32srv` records, up to 8 per second.
- **QEMU TCG is slow.** Even so, the ratio of write cost to user work identifies the kernel write path as the cost. Windows 98's VFAT with lazy writes (Resource Kit, VCACHE) does not commit metadata, or walk anything proportional to file size, on each WriteFile.

## Scope

1. **Profile the path** a Win32 WriteFile takes on the host:
   - `w32_file_call` → `file_io_locked` / `description_io_locked` → `native_write_transaction`;
   - the FAT transaction, `fat_write_cursor` and the journal or transaction guard;
   - barriers, the directory-entry size update and FSInfo.

   Use the same pattern as the setup:
   - sequential writes of about 64–88 KiB into a new file growing to 46 MB, with one long-lived handle;
   - the same pattern with one open, write and close per chunk;
   - interleaved with reads from a second large file.

   Report the cost per call and its breakdown: chain steps on the write side, allocation scans for free clusters, metadata commits and barriers.
2. **Fix** what is proportional to file size or performed per call without need. Candidates:
   - a write cursor not shared across descriptions (the read side got this in fx-chainwalk);
   - free-cluster allocation scanning from the start;
   - a directory-entry and FSInfo commit with a barrier on every WriteFile instead of at close, flush or a bounded lazy interval;
   - a COW or transaction setup per call.

   Keep the durability guarantees the filesystem contracts promise (`docs/design/`, the fx-dosperf and fx-chaincache validation docs): FlushFileBuffers and close stay durable, and nothing weakens crash recovery.
3. **Tests.**
   - A host benchmark of the pattern, with cost per call and bounded chain or scan steps, that fails before and passes after.
   - Then, with `nice -n 19` and leak detection:
     - `bash scripts/test/host_fs_tests.sh`;
     - `run_persistent_saves.sh`;
     - `run_file_api.sh`;
     - H57 `--deice`;
     - `tests.host.win32.test_kernel32`;
     - the Win32 installer flow tests under `tests/host/win32/installers/`;
     - `test_kernel_latency.py`.

## Rules

- Research the Windows 98 VFAT and VCACHE write-behind behaviour (Resource Kit in `build/rskt/`) and record the sources in `docs/validation/fx-w32write.md`.
- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-w32write-report.md`.
