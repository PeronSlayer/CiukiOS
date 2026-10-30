# fx-rawdisk: a Standard user's open of the system disk device must be refused at open

- **Written:** 2026-10-30 16:45 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks acc-accounts (Beta acceptance); design-conformance with the user security contract.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-rawdisk`, branch `wt/fx-rawdisk` from `wt/integ-beta`. This is the Beta integration line: main plus integrations 10, 12, 11b and dos-cal.

## Evidence

The acc-t23 `acc-accounts` run `c2dcdfd7` on the Beta image `3a7c03d8…` logged this (excerpt in `build/codex/evidence/`):

```
[console] sectest begin … role=standard expect=standard …
[console] sectest check=machine-setting expect=deny result=-1 verdict=pass
[console] sectest check=raw-disk expect=deny result=-29 verdict=fail reason=error
```

- **The probe.** `apps/systools/sectest_main.c` `raw_disk()` opens `/dev/ata0` read-only, reads 512 bytes and closes it.
- **What -29 means.** It is ESPIPE, returned by the read path for a `PX_DISK` node (`src/kernel/proc/fdtable.c:255`, `syscalls_file.c:243`). So the open succeeded and only the read failed.
- **The contract.** `sectest_model.c` and `docs/design/user-security-kernel.md` (K-Q4, `src/kernel/fs/disklease.c`) say raw access to the managed system disk is refused to everyone at open.
- **When it changed.** Earlier images refused it at open. Find which change, on which line, made the open succeed: integration 12, integration 11b, or their merge.

## Scope

1. **Find the cause.** Trace `open("/dev/ata0")` for a Standard subject through the device namespace, the disk lease and the K-Q4 authority checks. Name the commit and line that let it through, and say whether the read could ever return data on another path (pread, mmap, the Win32 or DOS paths to the same device).
2. **Fix it at open,** for every role the contract denies. The refusal error must be the documented one (EACCES or EBUSY per the contract, and `st_denied()` must accept it). Administrators and SYSTEM keep exactly their contracted access; do not widen anything.
3. **Audit the class.** Check every device node under `/dev` that the contract restricts (disks, partitions, CD, floppy, raw media, network devices, the physical memory or port devices if present) against the same rule, and record a table: node, roles allowed, where enforced.
4. **Tests.**
   - A host test that opens each restricted node as Standard, Guest, administrator and SYSTEM and checks the documented result at open.
   - The existing security suite: `discover -s tests/host/security`, the sectest model tests and the policy census.
   - `scripts/test/host_kernel_tests.sh`.

   Run them sequentially with `nice -n 19` and leak detection.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Never call a failure a sanitizer limitation unless every functional assertion completed.
- Write the report to `build/codex/fx-rawdisk-report.md`. The lead reruns acc-accounts on QEMU.
