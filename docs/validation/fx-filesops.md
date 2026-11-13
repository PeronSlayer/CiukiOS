# Files operation audit

The implementation is checked against Microsoft's Windows 98 Resource Kit,
chapter 25, “Customizing the New Shortcut Menu” (`wrkc25_3.htm`), chapter 31,
“HKEY_CLASSES_ROOT” (`wrkc31_5.htm`), chapter 10, “Long File Name Support in
Windows 98” (`wrkc10_7.htm`) and “Managing the Recycle Bin to Free Disk Space”
(`wrkc10_5.htm`). The owner's extracted text is read in place; it is not copied
into the repository.

Public primary references:

- [Microsoft: Extending Shortcut Menus](https://learn.microsoft.com/en-us/windows/win32/shell/context#extending-the-new-submenu)
  defines the ShellNew registry entries for New items.
- [Microsoft: SHFILEOPSTRUCTA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shfileopstructa)
  documents copy/move/rename/delete, undo and collision handling. Its explicit
  pre-Vista undo discussion applies to the older shell; later session-wide
  undo and IFileOperation are not used as Windows 98 requirements.
- [Microsoft: Naming Files, Paths, and Namespaces](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
  documents reserved characters, case-insensitive comparison and reserved names.
- [Microsoft: System Error Codes (0–499)](https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-)
  identifies access denied (5), write protection (19), sharing/lock violations
  (32/33), collisions (80/183), disk full (39/112) and a busy resource (170).

Decisions: preserve CiukiOS's retained-subject OWNER/SEALED/SHARED rules.
Explorer needs registry reads for associations, type labels, icons and ShellNew;
that need grants no registry server role or bypass of broker authorization.
Keep the current in-place rename, exclusive creation, transactional transfer,
Recycle Bin and persistent undo implementations, and exercise their real failure
boundaries. Preserve known errno values through transport and display them with
the existing translated operation dialogs.

## Findings and implementation

- Native Files had no W32 service delegation. Its first service-2 request was
  refused before opening a channel; the undo guard converted Win32 error 5
  into `-EIO`. Rename therefore never called `rename()`. The host guard
  regression now observes `-EACCES`, with exactly one failure record.
- `/Programs/files` receives only native client permission to its live
  session's W32 service. Launches through the console are supported. A child
  does not inherit this permission; arbitrary images and server actions remain
  refused. The credential and live desktop are rechecked on connection.
- HKCR operations now use libreg's existing call-101 REGISTRY broker, as the
  desktop already does. The undo/profile lease stays on the session service;
  its error mapping preserves the actual cause.
- Names now count UCS-2 characters rather than UTF-8 bytes. Invalid UTF-8,
  unsupported scalars, control characters and DOS device names are rejected.
  Invalid names reach the error dialog before an extension-change warning.
  The complete editor text is validated before copying it into the filename
  buffer, so 256 three-byte characters cannot become a valid truncated prefix.
  Existing targets are compared by filesystem device/inode identity, so
  Unicode case-only renames work and a distinct object is never approved for
  replacement merely because its name matches under ASCII folding.
  The production test uses the CP437-supported pair `é`/`É`. F1 explicitly
  rejects unmappable write names (`vfs-storage-contract.md`, Names); `È` is
  rejected with EILSEQ and no mutation. This charset restriction is preserved.
  The [Microsoft CP437 mapping](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/CP437.TXT)
  and [Microsoft FAT specification, name generation](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf)
  were checked: the latter permits lossy OEM aliases while retaining Unicode
  long names, but adopting that broader repertoire would amend F1's explicit
  restriction, outside this implementation's existing storage contract.
- A same-volume OWNER relabel can refuse `rename()` although reading, creating
  and removing are independently authorized. Files now uses its existing
  copy/publish/remove path for EACCES/EPERM as well as cross-volume moves. Every
  operation still checks the original subject; source removal follows durable
  destination publication, and refused removal keeps both copies.
- Selection-path failures retain their errno instead of becoming ENOMEM.
  Properties, delete and drag preflight failures now reach the error dialog
  and operation log rather than silently returning.
- The controller and model log failures as
  `[files] op=<operation> path=<path> errno=<positive errno>`; names containing
  control characters cannot inject additional log lines.

## Evidence limits

The production Files model over native syscalls, FAT and OWNER policy creates
and renames folders successfully in `/Windows/Profiles/u000003e8/Documents`
for an administrator and in a standard user's own profile. The profile UI
test follows Go > Documents through `profile_home()`. The literal root
`/Documents` remains the existing SHARED directory; it is not a kernel alias.
No policy is weakened or alias introduced to force a reproduction.

The reported New Folder I/O error is not reproduced by that layout alone.
The failing image's filesystem/OWNER state is not available in this worktree.
Its exact failing call requires the new operation records and the lead's
image-specific investigation. A successful host create is not evidence that
the hardware failure has been fixed. Final commands, results and pending
items are recorded in `build/codex/fx-filesops-report.md`.

The H04 group can be repeated with
`nice -n 19 bash scripts/test/host_fs_tests.sh --file-enforcement`. This focused
entry uses the same program, filesystem lock and existing sanitizer policy as
the full filesystem runner; the standalone Python command retains its own
default leak-detection setting.

## Open security/design conflict: Recycle Bin

The current `recycle-bin.md` contract places a single INFO2 and lock at
`<drive>:/RECYCLED`. The OWNER policy has no shared/private-bin rule. A bin
created by an administrator is PUBLIC (readable but not writable by a standard
user); moving a private profile object into a different ownership class is also
refused. The H04 regression records these refusals without weakening them.
PUBLIC permits other users to read the bin. From that policy and the existing
rename-based administrator recycle path, private profile content can become
readable after recycling. This confidentiality consequence is inferred from
those two production paths; the host probe measures the standard-user write
and rename refusals. Making the directory SHARED would also permit writes and
would not remove the cross-owner rename restriction.

The lead must reconcile the volume-global bin contract with profile privacy
before this path can be called complete. Private per-user bin storage or a
subject-aware recycling service needs an explicit contract amendment. No
silent permanent deletion is substituted for a refused recycle operation.
