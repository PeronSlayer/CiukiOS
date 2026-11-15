# Native layout L2 storage validation

Implementation follows the revision-1 [contract](../design/native-layout-contract.md)
and [L2 lane](../design/native-layout-lanes.md). Layout 0 stays selected. This
record describes host evidence, not a bootable migration or hardware qualification.

Primary sources checked on 2026-11-14:

* [Microsoft FAT specification, sections 5–7, mirrored by MIT](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  preserve the owning short entry, LFN ordinal/checksum sets and directory
  parent cluster (zero for a root parent). FAT provides no atomic directory
  reparenting. Keep all mirrored allocation fields coherent through replay;
  FSInfo is an advisory hint and cannot establish ownership or free space.
* [Microsoft filename and namespace rules](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file):
  compare actual short aliases as well as folded long names. Preserve existing
  spellings and metadata. Do not manufacture a presumed `~1` alias.
* The supplied read-only Windows 98 Resource Kit, `wrkc10_7.htm:57–96`, was
  checked in place: case preservation, insensitive lookup, Unicode long names
  and automatically allocated unique short aliases. No book content is copied.

The repository's `fat_rename` removes its source before publishing a new
parent entry, with no retained layout intent. Its ordinary recovery can
reclaim the detached chain. The new private path therefore prepares sectors
without calling `fat_rename`, grows destination capacity as separate typed
work, and replays an armed record before either ownership census or reclaim.

`native_layout.c` supplies explicit CINT/CJCP/CLAY/CBND validation and durable
publication. Both immutable CINT copies and both append-only log copies are
written, flushed and read back before publishing an inactive checkpoint.
Receipts update CJCP, leaving CINT unchanged. Selectors reference verified
bundles, all six exact-size snapshots/tables, qualified executable digests,
the plan and a checkpoint sequence. Unknown intact formats, foreign volumes,
equal-sequence conflicts and damaged dependencies require protected recovery.
An older complete selector is recovery input, never immediate client admission
past a newer checkpoint.

FAT preparation reserves complete source/destination SFN/LFN slots, the exact
parent slot and separate FAT/FSInfo fields. Replay checks every sector's
unreserved bytes before any mutation and again at each stage. It changes
reserved bytes only. Source SFN removal is durable before destination SFN
publication; LFN/parent metadata is durable between those stages. Capacity
work zeros the new directory allocation before linking every FAT mirror.
Its inverse detaches/releases only still-empty retained capacity; occupied
capacity is refused. Full logs are refused before any intent write.

The physical I/O adapter checks exact preallocated file lengths, current
owning entries, complete mirrored chains and distinct chain suffixes. It
rejects media-generation changes and journal sectors as patch destinations.
Wire patch addresses include the physical partition offset. A geometry-only
hook identifies storage's opaque volume wrapper without changing its gated
read/write calldowns; direct blkpart and nested offset views share the same
bounded parent resolution. Cache-disabled synchronous media need no nonexistent
flush command; cache-enabled media still require the qualified device flush.
It clears clean cache/read windows after raw maintenance barriers. The caller
owns an exclusive drained maintenance reservation; mandatory private hooks
bind typed folder/path choices, current retained object proof and OWNER lease.
These are kernel integration hooks, with no public registration or SDK setter.
An independent metadata hook supplies L1 ACCOUNT/OWNER generation/allocation
agreement after all referenced bytes and hashes have been checked.

All FAT mount modes call the guard before defrag redo, scanning, reclamation
or write admission. Lazy/header discovery is resumable, with at most three
transport calls per turn and FAT continuations charged to the sector budget.
The existing storage worker also services discovery without a free-space
census. A foreground VFS lookup can finish discovery under the volume turn
before accessing an ordinary entry; retained identities remain fenced while
it is pending. Deferred header publication retains its original read budget.
Any physical NLAY evidence requires a qualified bridge
coordinator. Without one the mount fails with retained evidence. The VFS
also refuses maintenance volumes, cached paths and retained identities.
Generation-zero inference is not implemented for a present or damaged anchor.
On a never-armed image without NLAY, the existing legacy integrity and OWNER
admission remain in force; this lane does not synthesize ACCOUNT/OWNER data.

The current real-mode loader cannot authenticate/select a capable bridge.
It checks the pinned NLAY anchor immediately after locating physical System,
before BOOT.CFG, DOS selection, Safe Mode, startup writes or primary/fallback
ELF loading. Evidence stops it with `L:LAYOUT_RECOVERY`. L4 must replace that
conservative guard with its qualified selector reader before staging/arming.
No floor-1 executable digest or future build number is invented here. Setup
repair mounts pass through the same FAT guard; external boot tools remain
outside that enforcement boundary.

Host coverage is in `tests/host/fs/test_native_layout.c`, included in the
existing OWNER policy runner. Production C bytes also decode with the
independent L0 Python oracle. Real FAT fake media exercise write/persist/flush
cuts, repeated cuts during replay, inverse placement after current-data edits
and creation, long LFN sets across sectors, destination growth, both mirrors,
selector/checkpoint publication and protected recovery after unrelated tears.
The independent raw ownership scanner checks surviving chains and parents.
The assembled loader guard executes in the existing bounded host instruction
machine; it is not a BIOS, QEMU or hardware run.

Arbitrary torn-sector damage outside a reserved mask is not recoverable from
these checksums. Such bytes are preserved and ordinary admission is withheld.
Managed metadata rewrite operation 3 has a wire/engine boundary but the FAT
adapter refuses it until L4 supplies a qualified managed-object validator.
Finalization and production bridge/OWNER bootstrap binding belong to L4/L6.
Exact verification commands, results and remaining integration decisions are
in `build/codex/fx-nativelayout-l2-report.md` in the implementer's worktree.

Host results recorded on 2026-11-14: `nice -n 19 bash
scripts/test/host_fs_tests.sh --owner-policy` passes all five tests, including
the production storage-barrier harness. The final matrix covers 1051 forward
events under three persistence subsets, 1051 inverse events, repeated cuts at
20 armed/18 detached forward and 20 inverse-resume events, 1049 growth and
1045 empty-capacity inverse cuts, and each of the 128 CINT sectors. All retain
single ownership, current data, directory parents and replay-before-reclaim.
The nine focused filesystem/security groups pass. All 97 target translation
units compile with the unchanged 4096-byte frame guard; target FAT-volume
bookkeeping grows from 1560 to 1576 bytes. Loader model/menu/progress tests
pass 20/16/4 cases. No canonical build, QEMU or hardware run is evidence here.

The full host gate is not green: the threaded fairness stall also reproduces
using base FAT/VFS/mount/header sources; the long full defrag matrix reached
the bounded run's limit; default L0 policy-budget LeakSanitizer checks cannot
finish without ptrace; four explicit source-classification additions await
lead review (no stale entries). No leak-disable override or artifact-limit
increase was used. Final L1/bridge bindings and managed-rewrite qualification
remain the integration boundaries described above.
