# fx-ownerlivelock: OWNER tree digest livelock on a busy system volume

Date: 2026-11-16. Scope: `src/kernel/fs/owner_vfs.c` (kernel OWNER backend),
host fixture `tests/host/security/owner_vfs_fixture.inc`.

## Symptom

QEMU boot smoke of the package build (two profiles): the accounts service's
first-boot provisioning was refused again and again with
`[accounts] OWNER refused op=7 phase=reply result=-11 elapsed_ms=700..3500`
(op 7 = RESERVE, -11 = EAGAIN) and `first-boot step=reserve error=-11`; the
logon screen went `unavailable` and the desktop never appeared. One profile
recovered by chance after many retries, the other never did.

## Cause

`owner_vfs_tree_digest` hashes a staging (or retained profile) tree: it walks
every directory, opens and SHA-256-hashes every file, and at the end refused
the whole result with `-EAGAIN` when the volume's `mutation_sequence` or the
drive generation had changed since its start. `mutation_sequence` is
volume-wide: any metadata publication anywhere on C: bumps it (directory
entry, size, FAT change: boot/startup log, settings, registry, other
services). The hash takes seconds on a slow CPU or under TCG, and a busy
boot publishes on C: every few seconds, so the optimistic check could fail on
every attempt. Every OWNER step re-hashes each binding's tree
(`owner_manifest_validate` -> `io.tree`): RESERVE twice (before and after the
namespace seal), PREPARE and COMMIT once each, plus the retained-root check in
`backend_reserve`. `reserve_batch` returns the EAGAIN to ACCOUNT, which
retries the whole RPC, which hashes again under the same load: a livelock.
Manual account creation after boot (manage op=create) uses the same RESERVE
and had the same exposure.

## Research

The defect is the classic reader starvation of an optimistic (sequence-count)
reader under a steady writer stream. Linux documents that seqcount readers
retry while writers are active and can be starved
(<https://www.kernel.org/doc/html/latest/locking/seqlock.html>), and solves
it for long readers with `read_seqbegin_or_lock()`: the first pass is
lockless, and when it is invalidated the retry takes the writer-side lock so
it is guaranteed to complete (`include/linux/seqlock.h`,
<https://elixir.bootlin.com/linux/v6.6/source/include/linux/seqlock.h>; used by
`fs/d_path.c` and `fs/dcache.c` for `rename_lock`,
<https://elixir.bootlin.com/linux/v6.6/source/fs/d_path.c>). The pattern was
introduced for d_path precisely to stop such livelocks.

CiukiOS already has the writer-side exclusion: the per-letter writer turn
(f1-89, `src/kernel/fs/vfs.h` struct vfs and `vfs_turn_take_locked`). Every
FAT-mutating operation takes it before admission; readers, lookups, stat and
open-file reads never take or wait for it; the lock order is turn ->
namespace -> volumes -> cache, and a waiter holds no reservation or cache pin.

## Decision

Keep the optimistic pass (no stall in the common case). After one optimistic
refusal, run the pass again while holding C:'s writer turn, exactly the
`read_seqbegin_or_lock` shape. The end-of-pass check of `mutation_sequence`,
drive generation and volume identity is kept unchanged under the turn, so the
digest still describes exactly one state of the tree (the integrity property
is not weakened; subtree-scoped detection was rejected because data-only
publications do not bump the sequence and per-node generations would need a
new FAT-wide mechanism). The exclusive retry is bounded to three passes: a
mutator that publishes without the turn (none is known) yields `-EAGAIN` to
the caller, never a hang. Holding the turn while reading is the documented
order (turn first, then namespace/volume admission); a read that meets a busy
file uses `vfs_file_wait_locked`, which suspends the turn, so no deadlock
with a suspended data transaction. Stall bound: other C: writers queue for
the duration of one hash pass of the staging tree (a new profile seed).

All callers are covered because the fix is inside the one function they use:
`owner_manifest_validate` (RESERVE x2, PREPARE, COMMIT, `owner_recover`) via
`backend_tree`, and the retained-root check in `backend_reserve`. The
accounts service (`apps/accounts/owner_kernel.c`) needs no change: its own
digest is subtree-local and its RPC retry logic is unchanged.

Related instance, not changed: the native rename in
`src/kernel/proc/posixpath.c` (around line 2374) returns `-EAGAIN` when the
volume sequence moves during the destination lookup; that window is one
cold metadata lookup, not a seconds-long hash, and it is not retried in a
loop by a system service.

## Tests

`tests/host/security/owner_vfs_fixture.inc` (H02, `test_owner_policy.py
test_owner_vfs_backend`), third real-FAT case with a busy volume. A host
probe (`owner_vfs_digest_probe`, FS_HOST only) runs inside the digest after
each hashed file, with nothing held, as another task would:

- a well-behaved writer that rewrites `C:/System/bootlog.txt` whenever C:'s
  writer turn is free (otherwise it is counted as queued): RESERVE, PREPARE
  and COMMIT complete; writes and queued attempts are both observed;
- a mutator that ignores the turn: RESERVE returns `-EAGAIN` after exactly
  four passes (one optimistic, three under the turn), the turn is released,
  the store stays ready with no active batch and no seal.

With the exclusive retry disabled (old behaviour) the RESERVE under the
well-behaved writer is refused (`FAIL owner_vfs_fixture.inc:75`), which is
the smoke's livelock.
