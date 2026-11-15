# img53L: native programs not found by the desktop on layout 1

## Symptom

First layout-1 image (build 78e13b26b): logon, StartUp and Win32 programs
work, but every native program the desktop starts by name fails. AutoPlay
records `[desktop] autoplay launch action=0 pid=-2` (`-ENOENT`) and Control
Panel never launches (`[desktop] launch name=control ...` missing). Boot
services spawned by explicit path (`/System/printspool`, `netshare`) start.

## Cause

The desktop launches a program by name from its inventory
(`apps/desktop/client.c` `desk_task_launch`: `-ENOENT` when the name is not in
`d->programs`). The inventory comes from `opendir("/Programs")` + `readdir`
(`apps/desktop/desktop.c` `scan_inventory`).

On layout 1 the builder places every bundled program under
`/CiukiOS/System/Applications/<entry>` and seals one machine view per entry,
`/Programs/<entry> -> /CiukiOS/System/Applications/<entry>`
(`scripts/native_layout_image.py` `plan()`), while `/Programs` itself stays a
physical directory for installed programs (`PROGRAM_FILES`, folder id 85 in
`config/native-layout-folders.json`). Open, stat and spawn of
`/Programs/<entry>` resolve through the view (longest-prefix substitution in
`nl_namespace_map`, `posixpath.c` `layout_view`), so explicit spawns work. The
kernel listing of `/Programs`, however, enumerated only the physical FAT
entries: nested views were never listed (only the two visible root views were,
and only for DOS/Win32 FindFirst at the volume root, R3-7). The desktop
inventory was therefore empty of bundled programs; every by-name launch was
`ENOENT`.

The same defect affected every reader that discovers programs or folders by
listing a logical folder: Files (`/Programs`), Control Panel Programs
(`apps/control/programs.c`), the SSH shell `--list`, the task scheduler,
sigverif, and the built-in nested folders (`/System/hwids`,
`/Documents/Desktop`, `/Windows/Desktop`, `/Windows/Start Menu`,
`/Windows/Profiles`, `/Windows/SPOOL`, the media folders
`/Documents/Pictures|Music|Videos`, native commands moved out of
`/Windows/COMMAND`).

## Decision

A folder lists what can be opened in it. This is the Windows shell-namespace
and the Linux bind-mount behaviour: a mounted or junctioned child appears in
its parent's listing under its own name (Windows 98 shows the profile
redirections of `C:\WINDOWS\Desktop`, `Start Menu` under `C:\WINDOWS`; a Linux
bind mount at `/a/b` is listed by `readdir("/a")` because the mountpoint
directory exists). References:
- Microsoft, *Shell Namespace* / *Junction points* (Windows shell),
  https://learn.microsoft.com/en-us/windows/win32/shell/namespace-intro
- Linux `mount --bind` and `readdir(3)`:
  https://man7.org/linux/man-pages/man8/mount.8.html,
  https://man7.org/linux/man-pages/man3/readdir.3.html

Implementation (kernel, so every reader is covered at one layer):

- `nl_namespace_child_view` / `nl_namespace_child_hidden`
  (`src/kernel/fs/native_namespace.c`): a machine, non-tombstone, nested view
  is a child of the physical directory its logical parent maps to. A view onto
  its own physical spelling is not repeated; two spellings of one folder
  (`/System/Update` and `/CiukiOS/System/Update`) are listed once; a physical
  entry with the same name as a view is hidden behind it (the name opens the
  view's target).
- `px_getdents_locked` (`src/kernel/proc/posixpath.c`): on a layout-1 volume
  a directory lists its physical entries, then its nested views (cursor range
  `PX_VIEW_CURSOR`), each as the view's target node under the view's name. A
  view without its target is not listed. Session and per-user views are not
  listed (they depend on the caller and the listing is per description).

Open, stat, spawn and the trusted-path checks already resolved logical
`/Programs/<entry>` through the views (host-tested in `test_native`), so no
change was needed there.

## Not changed (audit)

- DOS/Win32 FindFirst (`vfs.c` `find_next`) still lists only the volume
  root's visible views (R3-7). `C:\Program Files\*` from a DOS or Win32
  program therefore does not show the bundled native ELFs, which those
  programs cannot run; `C:\WINDOWS\*` lists the physical
  `Compat/Windows` entries. Extending FindFirst needs the logical parent in
  `struct vfs_find`; recorded as a follow-up, not a launch blocker.

- Listed view children behave like Windows junctions: a recursive walker
  over a logical folder (for example `/Documents`) also enters its nested
  views (`/Documents/Desktop`); a walker building physical paths gets
  `ENOENT` on them. The built-in table has no cycle.

## Tests

`tests/host/security/native_namespace_test.c` `test_view_listing` (run by
`tests/host/security/test_native_namespace.py`): `/Programs` lists the
physical folder, a bundled directory view and a bundled file view once each,
a shadowed physical name once, no view without target and no unrelated
`Applications` content; `/Program Files` lists the same; `/System` lists
`Update` once. Fails on the old code at the `terminal` listing check.
