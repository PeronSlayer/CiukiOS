# fx-isofollow: role-aware raw-disk checks and copy subtree preflight

Research checked on 2026-12-20 before implementation.

## Primary sources and decision

- Microsoft [SHFileOperation](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shfileoperationa)
  documents `DE_DESTSUBTREE` (0x76) for a destination below the source and
  identifies IFileOperation as its Vista replacement.
- Microsoft [IFileOperation::SetOperationFlags](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ifileoperation-setoperationflags)
  documents recursion controls. Its `FOFX_NOSKIPJUNCTIONS` refers to **Shell
  namespace** junctions; it does not establish NTFS junction copy behavior.
- Microsoft [symbolic link effects on filesystem functions](https://learn.microsoft.com/en-us/windows/win32/fileio/symbolic-link-effects-on-file-systems-functions)
  describes target-following CopyFile behavior and the CopyFileEx option to
  preserve a link instead. These are filesystem APIs, not evidence that every
  Explorer version treats directory links identically.
- Microsoft [hard links and junctions](https://learn.microsoft.com/en-us/windows/win32/fileio/hard-links-and-junctions)
  describes directory junctions, including targets on another local volume.
- Microsoft [CreateFile: physical disks and volumes](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea#physical-disks-and-volumes)
  requires administrative privilege for direct disk access. CiukiOS further
  restricts administrator reads to system disk table sectors (fx-diskmgmt).
- Windows 98 Resource Kit, chapter 28, "Installable File Systems"
  (`wrkc28_5.htm`, read from the lead checkout's `build/rskt`), distinguishes
  redirected filesystems from local filesystem drivers and physical block I/O.
  Keep the raw-disk probe on the physical-disk API and route Files network
  metadata through the existing SMB provider.

The public shell documentation gives a subtree error but does not specify the
exact XP/Vista Explorer result for a junction whose resolved target contains
the destination. No Windows execution was performed. The binding decision is
the directive's explicit preflight rule and the owner's existing decision to
follow links: apply the shell subtree refusal to resolved paths, without
claiming a measured Explorer result.

## Repository comparison and implementation decision

`sectest_model.c` receives the role in `run_check` but its raw-disk callback
does not. An LBA 0 disclosure can therefore be hidden by the later data-sector
refusal. Pass the role into the callback and probe. Standard and Guest stop
after the first read: any returned bytes are a failed denial check, even a
short read or an invalid partition table. Keep administrator table/data checks.

Files `job_start` rejects textual descendants; `count_step` completes for all
sources before the copy pass begins. Add a private VFS link-target query and
resolve source/destination path components with it. The native adapter uses
the existing `ciuki_file_link` query: `px_file_link_as_locked` already follows
the target through the subject's resolver and returns its native path. No new
public ABI or kernel authority is needed. Compare the resolved destination
against each root directory and each followed directory link in the count
pass. A refusal retains the existing subfolder message via transfer reporting.
Resolution errors abort the count pass before copy output. Providers without
links may omit the query. The check is a preflight, not a namespace reservation
against concurrent external rename/link changes.

The native adapter dispatches redirected drive and UNC queries to SMB metadata
before attempting the local link query. Ordinary remote entries return the
ordinary-entry result; a remote reparse point whose target the provider cannot
describe is refused. This avoids treating a network folder as an absent local
path. Copy undo locking also waits until the count pass finishes, so rejecting
a resolved subtree does not create even an undo lock directory.
The merged desktop VFS forwards link queries to the physical item and preserves
the backing provider's context. Its host fixture checks both shared and
personal items. The transfer-report localization test executes the real report
with the compiled Italian catalog, English, and a missing-catalog fallback.

The required layout inventory initially found two unclassified, unchanged
comments at `sdk/tests/check_sdk.py:50-51`. They name `desktop.c` and
`compositor.c` compilation units and optional weak-call owners, not installed
locations. Record their exact fingerprints as references in the classification
manifest; no SDK behavior or folder binding changes.
