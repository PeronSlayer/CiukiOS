# FAT resizer process boundary

The vendored engine is GNU parted 3.6, identified by its upstream release
[announcement and archive checksum](https://alioth-lists.debian.net/pipermail/parted-devel/2023-April/005869.html).
Its `libparted/fs/r/fat` sources and existing C1–C11 port changes are retained.
`third_party/parted-fatresize/PORTING.md` enumerates those changes. The port
shim has a GPL-3.0-or-later notice and belongs with the native executable.

Debian ships [parted as a user program](https://packages.debian.org/bookworm/parted)
and its libraries separately from the kernel. Linux documents its
[GPL-2.0-only kernel and system-call boundary](https://www.kernel.org/doc/html/latest/process/license-rules.html).
The [GPL FAQ on aggregation](https://www.gnu.org/licenses/gpl-faq.html#MereAggregation)
distinguishes separate processes from a combined executable, and also considers
the semantics of communication: moving a private library call into RPC alone
does not establish independence. The GNU FAQ endpoint was unavailable to the
research tool; its aggregation passage was checked in a static
[mirror of the original GNU FAQ](https://www.southampton.ac.uk/~qs2g22/mirror/www.gnu.org/licenses/gpl-faq.html#MereAggregation).

Decision: `fatresz` owns all libparted state and algorithm code. The kernel
retains its independently written raw block transaction, exclusion, consistency
check, layout-record services and redo-journal recovery. Only block I/O,
geometry arguments, progress, diagnostic text and scalar query results cross
the system-call boundary. No libparted structures, pointers, cluster maps or
callbacks cross it. The kernel derives sector ownership from the on-disk FAT
using its existing FAT view; the executable supplies no allocation decisions
to the kernel journal. The helper is an ordinary ELF32 process with private
memory, not a module or an embedded executable in VMM.ELF.

Startup must load the complete helper from the system partition before the
scheduled operation changes that partition. The pre-mount reader uses the
existing raw FAT view, so it needs neither namespace publication nor writable
mounts. All executable bytes are loaded before the program becomes runnable.
It uses the boot-info system partition, with the physical helper path for
either namespace layout. Online and CD Setup operations load the helper
through the ordinary immutable executable snapshot before starting it.
The per-operation grant admits only that process and is revoked before the
kernel commits the journal. An abnormal helper exit leaves the old layout;
committed journal replay remains available without the helper.

The engine's existing C1–C11 upstream changes are unchanged. Only its port
directory moved, its private bridge include was adjusted and its formatter
header now calls the process C runtime. The journal's header, placement,
commit ordering, record relocation and loader replay format are unchanged.
The kernel snapshots old/new cluster allocation directly from the disk FAT;
these two bitmaps replace its former calls into libparted's tables.

Memory reporting sums the kernel and utility allocation high-water marks
(an upper bound on their concurrent allocation) and samples physical free
pages while the utility's large allocations remain live. A process has its
ordinary address-space overhead in addition to those allocation counts.

See `build/codex/isoresize-report.md` for host evidence and lead runtime checks.

## Round 2: executable trust and worker authority

The review found that both helper locations inherited `POLICY_PROGRAM`,
allowing administrators to replace bytes subsequently executed as SYSTEM.
The lead requires the same SEALED protection as other privileged system
binaries in both layouts. The explicit helper rules also anchor their parent
directories against replacement; ordinary resolved-name policy covers case,
short names and compatibility views.
The pre-mount reader accepts either physical filename. The legacy policy
therefore also seals `/CiukiOS/System/fatresz`, even when that alternate
tree is absent, so an administrator cannot plant a preferred raw-load
candidate there. Native layout already seals the physical `/System` tree.

The existing credential model can give a private PREPARING process a
sessionless Guest subject, without a service role, inherited descriptors or
working directory. Decision: do this before preparing the helper's thread,
and restrict its native calls to EXIT, BRK, MMAP, MUNMAP, WAIT_WORD, WAKE_WORD
and BLOCK_JOB. The memory and word-wait calls support the existing C runtime;
file, network, spawn, service, device and alternate Win32/DOS entry points are
denied before dispatch. The independent block grant remains bound to one
worker task and the initiating transaction. This follows the principle of
reducing an application's available calls described in the primary
[Linux syscall-filter documentation](https://www.kernel.org/doc/html/latest/userspace-api/seccomp_filter.html);
it is a fixed internal restriction, not a new public sandbox API or Linux
seccomp implementation. Credential restriction is inherited as a fail-safe,
although the worker cannot create another process or thread.

No upstream parted source or public ABI changes are needed for this fix.
The GPL-3 program/kernel separation, journal and supported geometry remain
as qualified in Round 1.
