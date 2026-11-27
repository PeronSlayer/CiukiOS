# ScanDisk cancellation and read-only logon

## Sources and decision

The locally supplied **Windows 98 Resource Kit**, chapter 5, `wrkc05_4.htm`
(MSDOS.SYS options), and chapter 10, `wrkc10_1.htm`, `wrkc10_6.htm`
(How Win.com Determines Improper Shutdown) and `wrkc10_9.htm`, describe
startup checking after an improper shutdown. AutoScan=0 suppresses checking,
1 prompts (and starts after a minute), and 2 starts without the prompt.
The source text is in the lead checkout's `build/rskt/`; it is not copied here.

[Microsoft KB Q118579](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/118/579.HTM)
confirms those options. [Microsoft KB Q152404](https://helparchive.huntertur.net/document/106461)
(archived Microsoft text) explicitly permits continuing Windows startup after
cancelling ScanDisk. If cancellation precedes flag clearing, the check recurs
on the next boot. Its prose about bit positions is ambiguous; use the FAT
specification's masks below. The sources establish cancellation/continuation;
the exact Esc key mapping is CiukiOS's loader interface, not a claim that
every Windows ScanDisk screen used the same key. They do not describe a
read-only boot-volume policy after cancellation.

[Microsoft FAT specification, section 4.2, page 19](https://www.scs.stanford.edu/~zyedidia/docs/_other/fat.pdf)
defines FAT[1] ClnShutBitMask=0x08000000 and HrdErrBitMask=0x04000000 for
FAT32 (0x8000 and 0x4000 for FAT16). Zero means unclean shutdown or a prior
I/O error, respectively. Metadata checking is advised for the former and
surface analysis for the latter. Neither flag alone proves current structural
corruption.

[Linux v6.12 fs/fat/inode.c, fat_set_state/fat_fill_super](https://github.com/torvalds/linux/blob/v6.12/fs/fat/inode.c#L624-L667)
warns about pre-existing dirty state without forcing a read-only mount and
preserves that state on unmount. Linux uses the BPB state byte here, rather
than CiukiOS's FAT[1] masks; this is a policy comparison, not identical encoding.

Decision: explicit Skip or autoscan=0 permits the normal fixed-volume write
session after the existing read-only integrity proof. Skip suppresses recovery
(log-tail repair, orphan reclamation and clean-flag publication), not durability
or corruption checks. Preserve dirty/error state through orderly shutdown, so
the next boot offers the check until ScanDisk completes when automatic
checking is enabled. AutoScan=0 keeps suppressing the offer until re-enabled.
Allocated orphan
clusters remain allocated; the allocator cannot reuse them as free space.
The compaction redo protocol still replays committed transactions before writes.
No memory limit or publication/journal ordering changes are required.

The fx-review46 correction retains the write gate if that proof stopped at
an ordinary file's published EOF with allocation tails still unproved.
Without recovery, delete or extension could otherwise follow those links
into another file. Both immediate and deferred scans retain this condition;
see [the cross-review correction record](fx-review46.md).

The deferred system-volume settle must finish the resumable proof rather than
stop at a FAT-size-derived turn estimate: directory/ownership work is not
bounded by that estimate. Each underlying step retains its existing work and
graph traversal bounds. This can still take time on a large damaged volume.

## Gates retained

| Reason/state | Skip policy and rationale |
| --- | --- |
| FAT_RO_DIRTY, FAT_RO_IO_FLAG | Historical warning only after the integrity proof; retain on disk and on shutdown. |
| FAT_RO_LOST | Keep allocated orphans, without reclaiming them or marking the volume checked. |
| Unproved ordinary file tails | Read-only until normal recovery detaches them; a prefix ownership proof cannot authorize delete or extension through the remaining chain. |
| FAT_RO_CORRUPT | Read-only: invalid BPB/reserved entries, cross-links, malformed or short chains, or other proved corruption. |
| FAT_RO_COPIES | Read-only: unreconciled FAT disagreement; Skip does not select an authoritative copy. |
| FAT_RO_WRITE_ERROR | Read-only: current write/flush failure or quarantined device. |
| FAT_RO_DURABILITY | Read-only until the existing device durability qualification succeeds. |
| FAT_RO_ACTIVE_ONLY | Read-only: existing writer requires mirrored FAT support. |
| FAT_RO_DMF, FAT_RO_WRITE_PROTECTED | Read-only: format or device forbids writes. |
| FAT_RO_REQUEST | Only the explicit storage write activation may remove this initial read-only request; Setup/probe policy still applies. |
| Unreadable metadata, incomplete/failed integrity proof | No write session; mount error or pending gate is retained. |

## Verification

Implementation uses `storage_scandisk_policy` before activating fixed volumes
and retains that choice across the deferred census. `fat_enable_write` opens
the ordinary write session after the proof, omitting skipped recovery; the
existing `dirty_preserved` unmount gate suppresses clean-flag publication.
The normal non-skipped ScanDisk/remount/FAT activation path still clears the
flags after its ordered recovery and clean shutdown.

LOGON queries the existing live read-only volume inventory row for C: (call
76), including mount failures and intentional read-only requests. There is no
new public ABI. It polls while idle and rechecks authentication completion and
session failures. A read-only volume suppresses autologon and rejects new
logon/enrollment before creating a session. A failed service is collected once;
its serial record names C: and the retained cause, and the trusted screen
retains the English/Italian cause and restart/ScanDisk guidance. Unlocking an
existing session and the screen's power controls remain available. A failure
to query disk status has its own message and withholds a new session.

Host commands, results, limitations and integration follow-up are recorded in
`build/codex/fx-scandiskskip-report.md`. QEMU, image and hardware validation
belong to the lead; they are not run in this worktree.

Observed host results:

- The new immediate/deferred Skip regressions pass, including both FAT copies
  after orderly shutdown and the production loader's next-boot ScanDisk offer.
  The sparse system-volume proof completes in 5,165 bounded steps, beyond the
  former 4,608-step cap. Cross-link, unreadable-metadata, durability, hard-reason
  and Setup refusals pass.
- English/Italian rendering, catalogue completeness, localization lint and
  four LOGON translation units' production-target syntax checks pass.
- The filesystem runner's capacity/mount, storage, legacy FAT fault/crash,
  ScanDisk, defrag, startup and startup-image groups pass. The target compile
  covers 93 kernel translation units. Focused maintenance-mount checks pass.
- The logon assertions reach their PASS markers, including the new persistent
  read-only gate and service-failure case, but LSan aborts at process exit under
  the sandbox's ptrace restriction (34 failures). The final whole-kernel
  invocation stops in its first observer block for the same reason (9 failures).
  Neither is a green leak-detecting run.
- Broader filesystem runs were interrupted during slow fairness and
  boot-conversion checks; they are not claimed as complete suite passes.
