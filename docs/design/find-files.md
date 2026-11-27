# Find Files or Folders (G7)

## Reference behaviour and implementation decision

Microsoft's Windows 98 Resource Kit, Appendix G, `wrkappg_1.htm` and
`wrkappg_4.htm` (owner's extracted copy, read only), assigns F3 to Find and
Win+F to Find Files or Folders; Win+Ctrl+F is the separate Find Computer action.
Microsoft's [Q133717](https://jeffpar.github.io/kbarchive/kb/133/Q133717/)
(original Microsoft KB text preserved by PCjs) describes Start > Find > Files
or Folders, Named, Look In, Include Subfolders, Find Now, multiple name
specifications, and Date Modified/Advanced criteria. Microsoft's
[Searching for One or More Files](https://learn.microsoft.com/en-us/windows/win32/fileio/searching-for-one-or-more-files)
describes wildcard enumeration and returned size, attributes and times.

Use the existing Files worker and file-action controller. F3 opens a dedicated
Find window with the current folder preselected; desktop F3, Win+F and Start > Find > Files
or Folders open Files with `find:` (`find:<path>` preserves a concrete initial location). This is an ordinary launch argument,
requiring no syscall or protocol allocation. Keep Win+Ctrl+F separate.

The Find window has three directly selectable tabs (Name & Location, Date,
Advanced), Find Now and Stop Search. Criteria remain available above results;
editing or switching a tab preserves the other tabs. Closing the window cancels
its worker through the ordinary Files lifetime. Named accepts case-insensitive `*` and
`?`, `*.*` also matches extensionless names, bare terms match name substrings,
and space/semicolon-separated alternatives accept quoted names. Containing
Text is a literal UTF-8 search using the case pairs of the installed Latin
layouts, including code points split across read boundaries. A wildcard `?`
consumes one Unicode character.
All criteria combine with AND. Look In accepts a folder, a drive or Computer;
Include Subfolders defaults on. Date bounds are inclusive local calendar dates
(ISO YYYY-MM-DD, also DD/MM/YYYY in the Italian UI). Size is at least/at most KiB (1024 bytes), with inclusive bounds.
Type selects all items, folders, files or a filename extension pattern.

Searches run on the existing cancellable browser worker. F3 while searching
stops the scan; a new navigation invalidates old results. Content I/O checks
cancellation between reads, closes each descriptor and keeps only bounded
buffers. Recursion is bounded by FM_DEPTH and results by FM_ENTRIES, with at most 65,536 visited items; limits,
unreadable subtrees and content errors are reported as incomplete results,
not as a successful exhaustive search. Virtual device/tmp/mount directories
and the Recycle Bin are excluded as in the normal browser. Computer scans
mounted volumes individually. Result entries keep stable full paths, so equal
names in different folders remain distinct under sorting, selection and file
actions. Details adds an In Folder column. Open, Cut, Copy, Delete, Rename,
Properties and Paste into a result folder reuse existing Files operations.
Creation and background Paste require a concrete destination and are disabled
in results. Open Containing Folder is an additional result action.

The text matcher uses the shared Latin UTF-8 case pairs; it does not infer
a file encoding or perform Unicode normalization. Binary contents remain
searchable. The criteria form builder is shared by the retained controls and
component fixtures. Its old Next Page dialog is no longer the native F3 route.
The dedicated window reuses hidden Links/Web widget slots; the global widget
limit and ordinary Files window allocation do not increase.

## G4/G6 merge integration

The merge rechecked the Microsoft references above: Q133717 keeps file search
separate from other Find actions, and Searching for One or More Files returns
size, attributes and times alongside each name. Keep G4's Windows-key state,
chord suppression and separate Win+Ctrl+F action, with one `desk_shell_find`
entry point; its file-search route now launches the G7 Files criteria.
Start Find and its Files or Folders item use G4's underlined F access key.

Search enumeration consumes G6's `fm_meta` size, modified time and attributes.
G6's persisted Show Hidden/Hide System choices apply to results and recursive
traversal, and result Properties uses the same G6 metadata sheet and full path.
The optional Attributes column and In Folder coexist. Preserve main's sort
keys 0–5 (including Attributes=4 and bin Date Deleted=5); G7 In Folder uses
model key 6, mapped from its visible header position. Preserve main's shell
menu/action enum values by appending G7 Find after the G4 taskbar entries.
No syscall or desktop protocol allocation is needed.

[File Times](https://learn.microsoft.com/en-us/windows/win32/sysinfo/file-times)
confirms that not all filesystems record creation/access timestamps and FAT
access has day resolution. fx-bc fm2 adds Modified, Created and Last accessed
radio choices on the Date page. Creation/access searches query actual metadata
on the worker; missing timestamps produce an incomplete-search warning. The
portable adapter never substitutes inode change time for creation. Tests
distinguish all three fields, retain inclusive local-date/DST handling, and
exercise the real radio controls with a reviewed pinned frame.
Find Computer opens the private Files `computer:` view. A cancellable worker
checks LMHOSTS, the nw2 expiring browser cache and live NBNS queries on all
enabled local adapters. Names, transactions, record lengths, suffix and reply
subnet are checked; malformed, stale and spoofed replies do not become results.
Wildcard searches consume the bounded browse cache; Open passes the selected
computer's UNC name to the nw1 Files provider. These provider endpoints are
verified against their lane sources; merged guest qualification is separate.
Internet and People are implemented by fx-findnet, described in
`find-people-internet.md`. No guest or hardware qualification is claimed by host tests.
