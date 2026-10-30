# fx-chainwalk: every Win32 read of the Quake III Demo installer walks its whole FAT chain

- **Written:** 2026-10-30 19:44 by the lead. Implementer: Antigravity `claude-opus-5-5-high`, because Codex is out of usage until 4 November. **Blocks the next real-hardware image.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-chainwalk`, branch `wt/fx-chainwalk` from `wt/integ-beta`. That branch contains fx-chaincache: eight verified constant-stride runs per open file.

## Evidence

The owner tried the Beta image `bfb587cd` (hardware image `74f361b1`) on real hardware. fx-chaincache was in that image.

The serial capture is `legacy/local/physical/74f361b1/serial.log`. It is private: read it in place and never copy it into tracked files.

**What the owner reported.** The Quake III Arena Demo setup (`C:\Programs\Installers\Quake_III_Arena_Demo\Q3ADemo.exe`, about 46 MB) is very slow. It reaches the copy of `requirements.txt` and then cycles through "Not responding". The owner can never tell whether the game installed. Task Manager shows the CPU at 80–100 %.

**What the capture shows.**
- **Every slow read walks the chain from its start.** All 126 `[storage] vfs_hold ... task=Q3ADemo.exe#81 op=read site=win32` records:
  - each read 4 to 65,534 bytes;
  - each walked 11,452 to 11,940 FAT entries (`chain_steps`, equal to `cache_hits`), which is the whole chain of a 46 MB file at 4 KiB clusters;
  - each took 160–340 ms.
- **Slow ReadFile calls.** `[win32] syscall-slow ... name=ReadFile ... ms=250–340 wait=cache`.
- **CPU spent in the kernel.** Over the final part of the setup, thread 16/33 used 6.3 s of user time and 62 s of kernel time; over the whole session, 26 s of user time and 140 s of kernel time. The CPU windows read `normal_pm` 690–807 ‰ during the copy.
- **Not responding.** The setup windows stop answering desktop pings for about 30 s at a time (`[desktop] not-responding ... cause=ping`, then `cause=pong` 30 s later).
- **The DOS path shows the same class.** For example, `chain_steps=4816` for a 28-byte read in Warcraft II.

**Other systems.** Windows 98 VFAT and Linux (`fs/fat/cache.c`, a per-inode cache of (file cluster, disk cluster, contiguous count) entries that survives reopen while the inode lives) resolve a random-access offset without rewalking the chain from its first cluster every time. FreeDOS keeps the last cluster position for each open file.

## Scope

1. **Find why fx-chaincache does not apply here.** Reproduce on the host. Use a 46 MB file on FAT32 with 4 KiB clusters, both contiguous (as `build_image.py` writes it) and fragmented. Drive it through the production Win32 file path (`src/kernel/proc/win32/files.c`, `w32_file_call`) with an InstallShield-like pattern:
   - small reads near the end of the archive, then backward and forward seeks;
   - open and close per access as well as one long-lived handle;
   - the setup reading its own executable while that file is also the mapped process image.

   Determine exactly which of these defeats the run cache:
   - a read path without the open file's cursor;
   - a per-description cache lost on reopen;
   - the backing-file or image path;
   - coverage gaps.

   Record the result.
2. **Fix it for every reader:** Win32, DOS (the DOS VM file API and the IFS), native and backing-file/image reads.
   - A position is resolved through a bounded cache that survives reopening the same file while its chain generation is unchanged: per node, or per volume keyed by first cluster and chain generation.
   - Random access on a fragmented file walks at most a bounded distance from the nearest cached checkpoint.
   - Keep fx-chaincache's generation retirement, so a cursor never follows a stale chain. Add no on-disk state.
3. **Measure.** Report `chain_steps` per read for the reproduced pattern before and after, and the modelled time per read. The Q3 setup's copy must no longer hold a thread for hundreds of milliseconds per small read.
4. **Tests.** The reproduction fails before the fix and passes after, with bounded `chain_steps` per read. Then run with `nice -n 19` and leak detection:
   - `bash scripts/test/host_fs_tests.sh` (read its SUMMARY);
   - `bash tests/host/dos/run_persistent_saves.sh`;
   - `bash tests/host/dos/run_file_api.sh`;
   - `bash tests/host/dos/run_unified_file.sh --deice`;
   - the Win32 file tests under `tests/host` that cover `files.c`;
   - `test_kernel_latency.py`.

## Rules

- Research the sources above and record them in `docs/validation/fx-chainwalk.md`.
- No QEMU, `systemd-run` or image builds; never commit or stage.
- Never copy game or installer bytes into tracked files.
- Write the report to `build/codex/fx-chainwalk-report.md`.

## Lead note, 2026-10-30 19:58 (round 1 implemented by the lead)

Antigravity's session ended at once on its credit limit, so the lead implemented round 1 (AGENTS.md: the lead implements when Codex and Antigravity are unavailable).

**Cause, from the code.** The cause is the reopen pattern:
- A `file_description` carries the fx-chaincache runs and starts empty at every open.
- The `px_node` of a named identity survives close until unmount, with a stable chain generation. Nothing ever resets the description cursor except its allocation.
- So a reader that opens, seeks, reads and closes per access walks from the first cluster on every access. That is the 11,452–11,940 steps per read in the capture.
- The same signature reproduces under QEMU: acceptance run `041a3c98`, case `acc-quake3` failed with 301 such reads.

**Round 1.**
- `px_node` gets a pointer to shared runs. It is allocated only once a reader has verified 64 clusters, so the node stays in its 1,024-byte kheap class: 1,012 bytes on i686. It is freed with the node.
- Every native, Win32 and section read imports the shared runs into its description before the read and merges its own runs back afterwards. Both steps run under the namespace lock and never while another thread reads the same description unlocked.
- The chain generation retires stale runs on both sides.

**Round 2 (open).**
- The legacy DOS/IFS tables match a `vfs_node` only while it is open, so a DOS reopen still learns again (4,461 steps in the fixture).
- A file with more irregular extents than eight runs still walks up to 4,449 steps after a reopen (the `irregular` fixture). It needs bounded checkpoints, so that random access on a fragmented file walks at most a fixed distance.
