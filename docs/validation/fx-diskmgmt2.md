# Disk Management: FAT32 geometry and live volumes

## Sources and implementation decision

Microsoft's [FAT specification 1.03, pp. 20–22](https://www.isdaman.com/alsos/protocols/fats/fatgen103.pdf)
defines the default table in **512-byte volume sectors**, with inclusive upper
bounds: 532480 sectors uses one sector/cluster, 16777216 uses eight,
33554432 uses sixteen, 67108864 uses thirty-two, and larger volumes use
sixty-four. The smallest entry rejects volumes up to 66600 sectors; the
computed cluster count must also qualify as FAT32 and avoid reserved cluster
numbers. CiukiOS retains its existing sixteen-cluster safety margin.
The Microsoft [KB 140365 text](https://mskb.pkisolutions.com/kb/140365)
describes the corresponding defaults and explicit allocation-unit override.
The original [Microsoft URL](https://support.microsoft.com/en-us/topic/default-cluster-size-for-ntfs-fat-and-exfat-9772e6f1-e31a-00d7-e18f-73169155af95)
was unavailable; the linked archive preserves Microsoft's article, rather
than providing an independent specification. The explicit sector table
resolves the KB's ambiguous shared interval endpoints. No current CiukiOS
Format UI offers allocation-unit selection. The large-volume FAT32 format
requirement follows the FAT specification; it does not copy XP's separate
32 GB format-tool restriction.

Repository comparison: `pt_format()` in libdisk forwards formatting to
`storage_format_partition()` and `format_write()` in `mount.c`. The latter's
geometry search started at one sector/cluster for every FAT32 volume. This
is the shared path to correct for Disk Management, Terminal and Files.
`sdk/libdisk/format.c` instead builds the pinned whole-disk Setup layout,
whose loader contract specifies eight sectors/cluster; that contract is
independent of formatting a data volume.

The FAT specification defines FSInfo as advisory, range-checked free-count
and allocation-search hints. Mount must retain valid hints and publish large
fixed volumes read-only after bounded header checks. The existing storage
worker performs the mirror/free-space census in bounded turns before the
existing fixed-volume integrity gate permits writes. Dirty-volume ownership
proof and recovery remain required; FSInfo never substitutes for that proof.
Invalid hints are counted asynchronously. Automatic discovery defers volumes
larger than 512 MiB as well as FATs exceeding 512 KiB of entries, so large
allocation units cannot hide a large directory tree behind a small FAT.
Smaller-volume work retains fixed volume-byte and FAT-byte limits.
Cold census and ownership-census windows use `cache_read_run`: one
contiguous run per FAT copy, at most 64 sectors per copy, with dirty cache
hits authoritative. Command/seek latency is part of the regression budget.
The incremental total and pending-sector counter avoid a whole-FAT sum or
bitmap search on the final turn. Dirty/divergent ownership walks, bitmap
allocation/clearing, ordered tail/log recovery, reclamation, hints, clean
flags and memory retirement all resume across worker turns. The volume
stays read-only throughout those turns; no synchronous full rescan or repair
runs on completion. Reclamation streams the same contiguous mirror windows and retires at most
one modified sector pair plus its barrier per turn. Published recovery updates
existing legacy, native and Win32 file metadata under the namespace lock and
invalidates cached chains/data before reuse of a detached cluster. This
includes named native nodes retained after close: a later open must not use
their old first cluster after another file has allocated it.
Ownership and tail traversals consume up to 8,192 cached links from one
contiguous mirrored FAT window per turn (128 links at a one-sector budget).
The fixed worker delay therefore applies per window, rather than per link;
the production scheduler regression includes its due checks, delays and a
conservative device command/seek model for a populated 1 GiB file.
Write activation after an established proof reads only
its flag sectors, without allocating full FAT windows or read-ahead.
Explicit consistency checks and Setup retain their synchronous proof path.
Review 1405 follow-up: the Microsoft FAT specification, pp. 26–29, pairs
contiguous LFN slots with their short entry by ordinal and checksum. Recovery
must retain that complete namespace record when publishing changed allocation
metadata; alias-only publication loses the slots needed by a later unlink.
The background walker decodes that pairing across sector/turn boundaries.
Directory slots and cached chain links share a bounded CPU turn, with
one cold read window per turn. Directory read-ahead crosses only FAT-proven
consecutive clusters, at most 128 sectors at budget 64 (the same total as
two mirrored FAT windows). A recovery-private 64 KiB buffer retains that run;
the turn consumes at most `budget * 128` slot/link steps, with service points.
This removes the
worker's 20 ms delay per slot without weakening ownership validation or the
device duty cycle. A 65,536-slot directory is covered through the production
scheduler, with deleted slots and with valid LFN/empty-file pairs; all proof,
repair and ownership-reconstruction phases finish within the regression's
90-second conservative device model (including the 25% duty cycle), with
less than 10 seconds of scheduled delay. Host execution has a separate
5-second wall limit; these are host/model bounds, not hardware measurements.
A busy reserved bitmap workspace is temporary contention:
the waiting volume keeps its census and retries on its next scheduled turn.
The background worker performs no disk I/O in Setup, even after destination
publication starts that worker. Deferred fixed-volume recovery requires an
explicit write-activation request tied to the same medium, the live VFS mount,
and an unleased physical disk. Each turn checks that authority under its drive
reservation before any recovery write; editor lease acquisition waits for an
in-flight turn before taking ownership. The worker also refuses replacement
media, alias-slot leases, formatting and writer failure. Setup's destination
publication keeps its existing synchronous exception.
Normal boot records pending boot-log/pagefile activation while C: is read-only.
After its integrity/recovery completes, the worker prepares SYSTEM/LOGS
and activates those services once in a separate writer turn, outside its
census request and namespace locks; the current paging-disabled setting
still applies. Service initialization never enlarges the final census turn.

A newly formatted drive is writable when Format completes. Libdisk keeps
one editor lease through formatting, type publication and selected attachment.
The kernel remembers only that lease's exact, durably initialized empty
extent and media generation; its own complete FAT/root construction proves
that volume's integrity. The record is consumed on attachment and discarded
on lease release, the next format attempt or a table-sector write attempted
inside the formatted extent. It cannot authorize a later
rescan, a different extent, different media or writes after a failed format.
This avoids rereading a newly initialized FAT while retaining the existing
integrity gate for pre-existing volumes.

Microsoft [KB 323442](https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/disk-management-snap-in-basic-dynamic-disks)
documents the XP/Server 2003 basic-disk wizard, immediate changes without
restart, administrator access, and protection of system/boot/pagefile volumes.
The owner's Windows 98 Resource Kit, `wrkc10_5.htm`, “Using Fdisk to Partition
Hard Disks” and “Formatting a Hard Disk”, instead describes FDISK followed
by restart and FORMAT. CiukiOS follows the live Disk Management workflow.
The kernel rescans only the selected exact extent under the editor lease,
including on the system disk; it preserves C: and every unrelated extent.
Idle data-volume deletion gathers and reserves the complete affected letter
set before any detach, then validates every dependency. This also covers a
single MBR publication removing several primaries while another target has
an active operation or queued waiter. Open nodes, CWDs, transaction users,
pagefiles, pending census and dirty cache each independently prevent deletion.
Editor preflight additionally checks native/Win32 directory references for
both FAT and NTFS, including drive roots. Ordinary detach/shutdown keeps its
existing expired-current-directory semantics. This is a CiukiOS preservation
rule, not an additional guarantee attributed to the Microsoft article.
The existing VFS detach path runs before the one-sector table commit; active
and system targets remain protected. The fx-diskmgmt old/new reachable-table and boot-last format
publication guarantees continue to apply.

Microsoft's [WM_DEVICECHANGE documentation](https://learn.microsoft.com/en-us/windows/win32/devio/wm-devicechange)
describes notifying applications when devices or media become available or
are removed. CiukiOS already wakes the native `/dev/media` observer on VFS
publication, but its snapshot represented only removable/optical media.
Files refreshes an already-open Computer view only when that snapshot changes.
The existing per-letter generation now includes mounted fixed FAT/NTFS epochs;
their type stays NONE and their removable bit stays clear. Attachment and
deletion therefore change the snapshot without advertising a fixed disk as
safe to unplug. Files returns a deleted fixed-volume view to Computer, including when Refresh
consumes the deletion before the next media poll. The
shared snapshot producer and real Files controller have regression coverage.

Labels travel from the Format text field through libdisk to the
kernel's boot and root-directory builders. The file-backed regressions verify both on-disk forms, including
the backup boot sector, mixed-case normalization and an empty-label case;
there is no evidence that the trial UI dropped a nonempty submitted label.

## Evidence

Exact host commands, outcomes, frame review and lead-only QEMU instructions
are recorded in `build/codex/fx-diskmgmt2-report.md`.
