# Layout-1 legacy searches and imported account roots

Enumeration policy is amended by [fx-viewpolicy](fx-viewpolicy.md): DOS and
Win32 wildcard searches list machine compatibility views and omit data aliases;
exact data-view names remain accessible. The search-state and alias rules below
still apply.

## Sources and implementation decision

Research checked on 2026-11-15, before implementation:

- [Microsoft FindFirstFileA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstfilea): searches include both long and short names, and return files and directories through a retained search handle.
- [Microsoft MS-DOS Encyclopedia, INT 21h 4Eh/4Fh](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/section5/#interrupt-21h-33-function-4eh-78): FindNext continues the original directory/pattern search using the preserved DTA; attributes control inclusion of directories, hidden/system entries and volume labels.
- [Microsoft Shell namespace](https://learn.microsoft.com/en-us/windows/win32/shell/namespace-intro): logical folder contents belong to the namespace hierarchy. CiukiOS's installed views implement the project-specific projection; this does not assert that Win9x has CiukiOS layout views.
- [Microsoft FAT specification, sections 6–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf) and the supplied Windows 98 Resource Kit, `build/rskt/wrkc10_7.htm`, lines 57–96 (read-only main clone): legacy enumeration needs an 8.3 alias alongside a long name. Reuse the target's real FAT alias when its leaf is unchanged; use the existing FAT basis conversion for a renamed view. No disk alias is rewritten.
- [Microsoft MS-SAMR name constraints](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-samr/e270cd0a-5295-41be-9e89-2c3dc3a39536): account names are Unicode, with restricted characters. The migration reader must accept ACCOUNT's existing stored-name rule; the ASCII profile-folder fallback is a CiukiOS decision, not a Win9x authentication requirement.

The repository's `px_getdents_locked` already uses
`nl_namespace_child_view`/`nl_namespace_child_hidden` to list nested machine
views once, hide physical names behind them, and omit absent targets.
`vfs_find_next` only applied the root-view helpers. Retain the search parent's
normalized path after view mapping in `vfs_find`, independently of later cwd
changes, expand its physical short aliases, and use the same child helpers below the root. Keep root compatibility
views and their hidden bootstrap anchor behavior. Preserve target type, size,
timestamps and attributes rather than treating every nested view as a directory.

`apps/accounts/codec.c` already selects login, login plus an eight-hex uid
suffix, then `u<eight-hex-uid>` only when the suffix cannot satisfy the shared
ASCII native-folder syntax. Align `owner_layout_roots.c` with that order,
including occupied-fallback refusal and existing retired-root reservation.
Login bytes and committed ACCOUNT data remain intact during rebind.
The detached migration reader also still enforced the superseded ASCII-only
login validator. Use ACCOUNT's shared stored-name validation and case folding
there so a valid UTF-8 account reaches the mapping step at all.

The retained path is bounded by the existing `NL_NS_PATH` child-view limit;
longer physical parents still enumerate normally. The added state requires
keeping IFS search and FCB rename buffers in separate compiler frames, and
sizing the installer observer's walk allocation from its actual frame sizes.
The 4 KiB kernel frame limit and the observer's depth limit are unchanged.

Host verification and exact commands are recorded in
`build/codex/fx-layoutfind-report.md`. Boot, image and hardware validation are
owned by the lead and are outside this worktree task.
