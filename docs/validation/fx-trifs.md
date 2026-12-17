# fx-trifs host regression decisions

The directive is `docs/directives/fx-trifs.md` (base `4f74cd845`). Research
checked on 2026-12-17. Exact commands, exit codes and logs are in the
implementer report `build/codex/trifs-report.md`.

## Sources and implementation checks

- Microsoft's [FAT specification 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf),
  FAT Directory Structure and FAT Long Directory Entries: a zero first byte
  ends the directory and deleted entries do not. LFN slots come before their
  short owner and carry its checksum. `fat_next` and the shared corruption
  generator already implement this. The libdisk wrapper must apply the
  generator's existing deleted-padding preparation before its half-sector
  tear, as `scripts/test/run.py` already does. Otherwise the damaged entry
  lies after the end marker once short-name creation uses fewer slots.
- Windows 98 Resource Kit, chapter 10, "File System Management"
  (`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc10_7.htm`, read-only):
  long file names are "any names that exceed 8.3 characters in length or
  contain any lowercase character", and "VFAT also supports lazy-write
  throughput". [Linux v6.12 `vfat_create_shortname`](https://github.com/torvalds/linux/blob/v6.12/fs/fat/namei_vfat.c)
  (`VFAT_SFN_CREATE_WIN95`) and `src/kernel/fs/fat.c:name_lfn_count` match
  it: an exact uppercase ASCII 8.3 name gets no LFN, and a lowercase one
  keeps it. The IS5 invalidation test therefore creates `file1.dat`, then
  changes both the short spelling and the LFN character and checksum.
  Case-insensitive Win32 lookups still reach it as `FILE1.DAT`.
- Windows 98 Resource Kit, chapter 10, "Troubleshooting Disks and File
  Systems" (`wrkc10_9.htm`, "Disable write-behind caching for all drives"):
  with write-behind disabled, "the data is on the disk and not in a cache
  waiting to be written". Chapter 28, "Installable File Systems"
  (`wrkc28_5.htm`), describes the protected-mode VCACHE with its dynamic
  pool. Microsoft's [file caching](https://learn.microsoft.com/en-us/windows/win32/fileio/file-caching)
  and [flushing system-buffered I/O](https://learn.microsoft.com/en-us/windows/win32/fileio/flushing-system-buffered-i-o-data-to-disk)
  pages also separate lazy acceptance from durable completion. These sources
  support the existing cache policies. The phase protocol below is CiukiOS's
  own crash-safety mechanism (`docs/design/vfs-storage-contract.md`,
  fx-fatalias). It is not presented as a Windows 98 internal.
- [MS-CIFS 3.2.4.1.6, Accessing a Share in the DFS Namespace](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/65fadd52-c97e-4435-bf1e-09c8b27b25e8):
  with `SMB_FLAGS2_DFS` the pathname "MUST have the full file name,
  including the server name and share name". [MS-CIFS 2.2.1.1.2 Pathnames](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cifs/b37555af-17ce-47bf-920d-e891e2f7042d)
  defers DFS paths to MS-DFSC. `smb_client.c:norm_path` builds that full
  name: `\server\share` plus the share-relative path, and the prefix alone
  for the share root.
- [RFC 2392](https://www.rfc-editor.org/rfc/rfc2392) (`cid:`/`mid:`) and
  [RFC 2557](https://www.rfc-editor.org/rfc/rfc2557) (MHTML base and
  Content-Location) are the source contracts for the mail-view tests, which
  stay unchanged.
- NetSurf 3.11 source (prepared tree
  `build/external/netsurf-all-3.11/netsurf`, [upstream downloads](https://www.netsurf-browser.org/downloads/source/)):
  `content/llcache.c:llcache_fetch_redirect`,
  `content/handlers/html/css.c:html_convert_css_callback` and
  `utils/filepath.c:filepath_vsfindfile`, which uses `realpath`
  ([Linux realpath manual](https://man7.org/linux/man-pages/man3/realpath.3.html)).
- Python's [literal-only AST evaluator](https://docs.python.org/3/library/ast.html#ast.literal_eval)
  for the restricted kernel flag reader.

## Product defect: DFS root name (rows 31 and 47)

`norm_path` maps the share root `\` to the DFS prefix alone (`rest=0`). It
then copied `rest+1` bytes of the share-relative name: one byte, the
backslash itself, and no terminator. The root's name was therefore
`\Fs1\Root\` followed by whatever the caller's stack held. The map
validates the root through this name (`np_map` -> `smb_stat`), so a random
tail either failed the map or reached a different object. On a real server
this would make a DFS root mapping fail by chance.

The fix closes the name at `prefix+rest`. The test now asserts `mapped`,
`opened` and `tree_connects` separately and prints all three. It also checks
that the root is queried exactly as `\Fs1\Root` (map, `Z:\` stat) and listed
as `\Fs1\Root\*`. Evidence with the unchanged fixture: the old code
with a pattern-filled stack fails the map (`mapped=-84`, the row 31/47
assertion), and with a zero-filled stack queries `\Fs1\Root\`. MemorySanitizer
reports a use of uninitialized memory in the old `norm_path`. The fixed code
passes with zero and pattern stack initialization and under MemorySanitizer.

## NetSurf mail view (rows 35-40)

Run alone, the rows still timed out on the release-candidate worktree. The
view received `mid:fixture`, then reported NetSurf's own `default.css` as
blocked. The prepared host tree there is reached through a `build/external`
symbolic link. NetSurf finds `resource:default.css` with `realpath` and
redirects to a `file:` URL with the link resolved. The mail view's `file:`
gate (`help_fetch.c:ciuki_file_acceptable`, patch 0069) compares that URL
with the root spelled through the link and refuses it.

Where it waits: `llcache_fetch_redirect` treats an unfetchable redirect
target as "no way of handling this URL" and returns without an error event.
`html_convert_css_callback` ignores the redirect message. The base
stylesheet therefore never reports DONE or ERROR, the document's active
fetch count never reaches zero, conversion never starts and the capture
never comes.

This cannot happen on CiukiOS. The resource paths derive from
`ciuki_resource_path` itself (patch 0001 `fb_init_resource_path`). The
target build maps `realpath` to `ciuki_realpath`, which keeps the absolute
spelling because F2 has no symbolic links. The test now passes the
canonical (`Path.resolve`) spelling of the host resource root, so the
`file:` gate stays exactly as strict. A timeout now reports the requested
URLs, notices, server errors and the last 4 KB of the child's output. The
60-second deadline is unchanged.

A host-only `realpath` of `--ciuki-resources` in `sdk/netsurf/port/chrome.c`
would also work, but only after a host NetSurf rebuild. It was not applied:
the shared prepared host build is not built from this tree.

## Ordering decisions

`cache.h` orders the stages RETIRE, DATA, CHAIN, LINK, NAMES, DIRECTORY,
RECLAIM, HINT. `cache.c:barrier_run` flushes once per used stage and skips
empty ones. Directory entries flush together with the advisory FSInfo hints
when no reclaim is pending (`hints_only`). Take the first small write to
each of two fresh, empty, uppercase 8.3 files. It needs DATA, then the
detached CHAIN allocation, then DIRECTORY with the final hints: **three**
flushes. There is no existing tail to LINK and no LFN. Mixed-case names add
the NAMES stage, so their LFN slots are durable before the short entry
that owns them: **four** flushes. Before fx-fatalias, uppercase names also
got LFNs, which is why the old expectation was four in both cases. The
timer test now covers both spellings, with and without an online writer,
and checks that the next idle tick adds no flush.

Multi-sector renames use the `CIUKIDF.LOG` redo journal. The redo payload
is made durable before the checksummed commit header, the header before
the namespace images, and the complete namespace before the header is
cleared (`vfs-storage-contract.md`, fx-fatalias rounds 2-6). The contract
states that this adds foreground fences to rename workloads, and that
reducing them would need a separately designed batched redo log. Ordinary
create, write, truncate, delete and close stay lazy.

The VCACHE test now asserts that each cross-directory rename is fenced and
stays within a bound: 128 fences while the fixed-size log is being created,
32 after that. Ordinary buffered operations must still add zero fences.
The directory move runs before the deletion and reallocation segment,
because its barrier would otherwise retire the held free that the segment
checks. The physical-cut and independent ScanDisk checks still qualify the
final buffered frontier.

The Wise rename bound in `w32alias_paths.c` gets its one-time allowance
only when `CIUKIDF.LOG` was actually absent before the move. Counting the
first fenced move was wrong in write-through mode, where in-place moves
also fence: one such move came first, and the later move that created the
log measured 37 fences against the 32 limit. Every move above 32 fences
must now prove that the log was missing and now exists at 11 sectors
(5,632 bytes).

Orderly Stop of an ATA card prepares the volume while the device is still
present. In the race fixture, `fat_prepare_unmount` replays the armed
one-sector redo overlay (`defrag_redo_apply`). That is one write, then the
barrier into which the fixture injects the loss. `set_clean(false)` writes
nothing because this session's FAT flags are already dirty. The fixture
records the I/O count when the injected flush is entered and requires
exactly that one preparation write and no earlier flush. From then on, through
loss, Stop's EIO return and detach, it requires zero writes and zero
flushes, and it fails if the transport flush is entered a second time.
The surprise-removal case still allows no preparation I/O at all.

## Restricted kernel flag reader (rows 20 and 51, kernel-compile)

`scripts/build_kernel.py` now begins `CFLAGS` with
`f"-ffile-prefix-map={ROOT}=."`. The three compile gates read the flags
without running the builder, and none of them could resolve `ROOT`. The
shared `tests/host/kernel_flags.py` binds `ROOT` to the resolved tree root,
which is the same value as the builder's `Path(__file__).resolve().parent.parent`.
It evaluates other top-level constants with `ast.literal_eval` and accepts
only plain `{NAME}` interpolation of a known constant. Calls, attributes,
conversions, format specifications and unknown names are refused.
`tests/host/test_kernel_flags.py` covers acceptance and refusal; the builder
text in that test raises if executed. The other kernel-flag readers in
`tests/host` already bind `ROOT` and were not changed.

## NTFS fixture import (ntfs-rw, ntfs-write-paths)

The full filesystem suite on this tree had two failures that are not in the
previous candidate's log. `tests.host.test_ntfs_rw` and
`tests.host.test_ntfs_write_paths` load `scripts/test/ntfs_fixtures.py` by
path, without `scripts/test` on `sys.path`. fx-runnerkill round 2 added
`import runner_lifetime` to that file, so the module fails to load. Round 3
fixed the same ordering in `dos_fixtures.py`. `ntfs_fixtures.py` now inserts
its own directory first in the same way. Loaded by path from a clean
interpreter, `iso_fixtures`, `win32_fixtures`, `disk_resize`, `resources`,
`setup_install` and the LAN/DOS runner helpers still fail. Their filesystem-suite
callers put `scripts/test` on the path first, so they do not affect this
suite.
