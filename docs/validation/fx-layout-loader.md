# Native layout selector in CIUKLDR

Recorded 2026-11-15. Implements the loader lane of `fx-layout-loader`, the
lead's latest decisions in `fx-layout`, and the loader interface in the
parent lane's `build/codex/fx-layout-report.md`. The referenced parent
directives/report were read in the sibling `CiukiOS-wt-fx-layout` worktree;
they are not tracked in this lane's checkpoint.

Primary sources checked before implementation:

- [Microsoft FAT specification, sections 6–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  directory entries carry an eleven-byte, space-padded short name, attributes,
  starting cluster and byte size. Retain the existing physical directory/file
  walker; `SELECT.0` and `SELECT.1` have exact names `SELECT  0  ` and
  `SELECT  1  `. A selector must be a regular file of exactly 512 bytes.
- [Microsoft path naming](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file):
  short and long names identify filesystem objects. Keep the pinned physical
  bootstrap path; the real-mode loader does not resolve kernel views or
  manufacture aliases for relocated folders.
- Windows 98 Resource Kit, read in place under the main clone's read-only
  `build/rskt`: `wrkc10_7.htm:57–96` describes actual short aliases and
  case-insensitive lookup; `wrkc10_7.htm:325–329` distinguishes real-mode
  MS-DOS access from the Windows filesystem. No book text is copied.
- [RFC 1952, section 8](https://www.rfc-editor.org/rfc/rfc1952#section-8):
  reflected CRC-32 uses polynomial `0xedb88320` and initial/final complement.
  The existing `cv_crc` already implements this algorithm. Reuse it with the
  CLAY checksum field temporarily zeroed, as the private CiukiOS contract
  specifies; compare against independent Python `zlib.crc32` fixtures.

The original `layout_floor_check` stopped whenever NLAY existed. It now
reads both physical `/System/Update/NLAY/SELECT.*` slots, checking CLAY,
version 1, 64-byte header, 512-byte record/file length and the full-record
CRC. The newest valid unsigned 64-bit sequence wins. A malformed/missing slot
cannot replace a valid one. Equal sequences require identical bytes;
conflicting copies or no valid slot use the existing `L:LAYOUT_RECOVERY`
termination. An absent NLAY preserves the existing boot behavior.

As specified by the lead's narrowed interface, this is a bootstrap floor
reader, not the kernel's semantic record validator. The loader does not
authenticate volume/generation/dependencies, hashes, paths, or marker bytes.
All states can reach the primary `/System/VMM.ELF`; the bridge performs full
validation and journal replay at mount. Only OLD (state 1), layout 0 allows
the previous kernel. No other record value grants fallback.

The same private restriction guards explicit Previous selection, automatic
failure-count fallback, direct rollback lookup, and a missing primary kernel.
The menu omits Previous and ignores its key while restricted. Boot-status
handling removes rollback requests from its state byte while preserving
failure counts and other fields. Direct real-mode DOS selection is also
deferred in restricted generations, before reading or consuming DOSBOOT.CFG,
so it cannot expose the disk before bridge recovery. OLD/layout 0 and absent
NLAY retain the existing DOS selection.

The reader reuses both halves of the existing 1024-byte VBE ranking scratch,
which is idle between FAT mount and video selection. Both halves are written
before use; later VBE code initializes its own entries. There is no added BSS
or change to the fixed 48-sector extent. `layout_floor_check` preserves its
general registers. No public ABI or SDK header changes, imported code or new
panic paths are involved.

Host evidence executes assembled production instructions in the bounded
loader harness with fixture file I/O. It covers corrupt/torn slots, format
errors with independently corrected CRCs, both slot orders, high-bit and
low-dword rollover sequence comparisons, identical/conflicting equal
sequences, every migration state, primary-only boot, legacy fallback,
startup-menu requests and persistent/counted fallback suppression. Existing
loader, startup, boot-mode, conversion and real-mode DOS suites remain the
regression gates. Exact commands/results are in
`build/codex/fx-layout-loader-report.md`; no firmware, QEMU or hardware boot
is claimed by these tests. Integration and canonical image qualification
remain with the lead.
