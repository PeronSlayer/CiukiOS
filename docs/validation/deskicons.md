# deskicons: shell icons never disappear; Start menu item context menu

Owner reports, 2026-11-19 (trial machine, update upd12f): desktop shortcuts sometimes lose their icon and take
time to come back; right click on a Start menu item opened the desktop menu instead of the item's own menu.

## Sources

- Windows 98 keeps extracted icons in the hidden `ShellIconCache` file of the Windows folder "for performance
  reasons" and rebuilds it only when damaged: Microsoft KB 133733 and KB 243779
  (https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/133/733.HTM,
  https://ftp.zx.net.nz/pub/Patches/ftp.microsoft.com/MISC/KB/en-us/243/779.HTM).
  The shell image list as the system's icon cache: https://www.catch22.net/tuts/win32/system-image-list/.
- Windows 98 Start menu items: Open, Send To, Cut, Copy, Create Shortcut, Delete, Rename, Properties; a folder
  Open, Explore, Sort by Name; the context menu is shown over the open Start menu; an item dragged from the
  Start menu to the desktop makes its shortcut there (Windows 98 Resource Kit, Start menu customisation).
- Windows 98 V86 sessions are not involved; nothing here touches the DOS side.

## Causes (code before the fix)

1. `du_file_icons_invalidate` (apps/libdeskui/fileicon.c, called by Refresh/F5 in apps/desktop/shell.c
   `desktop_refresh`) marked every entry `dead`: the next lookup built an empty entry and returned NULL until
   the worker extracted it again, so every desktop item drew its type's placeholder.
2. A changed subject time (`mtime`) did the same in `du_file_icon_flags`: the entry was dropped and rebuilt
   empty instead of being refreshed in place. Any rescan that saw a file touched (an installer writing
   shortcuts) blanked those items.
3. New items (three `.lnk` written by an installer) were looked up for the first time at draw time: the first
   frame always drew the placeholder, the icon arrived a worker round trip later (`late` fill-in).
4. The cache lived in RAM only: every session started cold, the first desktop and Start menu frames drew every
   icon from placeholders.
5. `du_file_icon_flags` takes the cache lock with a try-lock and answered NULL when the worker was publishing:
   that frame drew the placeholder (a repaint after a full-screen lease or Stand by is a full redraw of every
   icon, so it met this most often).
6. The shortcut worker (apps/desktop/desktop.c `links_scan_once`, `desk_shortcut_icon_load`) extracted every
   shortcut's icon again in every scan (EXE reads from a cold disk after a game), wrote "no icon" for a
   shortcut whose program was being written, and `links_profile_update` emptied the published links on any
   profile update even for the same profile.
7. The Start menu drew `file_icon` rows with a bare lookup: a cold row drew the Tango default and filled in
   later.

## Fixes

- fileicon.c: stale-while-revalidate. Invalidate and a changed mtime mark the entry stale; it is extracted again
  in the background and the new pixels replace the old atomically (the old buffer is retired and freed after
  the 5 s grace time, so a paint in flight stays valid; identical pixels change nothing and cause no repaint);
  a failed re-extraction keeps the cached icon.
- Persistent cache `/Windows/ShellIconCache` (the Windows 98 name): `du_file_icons_cache_load` at session start,
  entries by path, mtime, icon location (file and index), resolved default and the 16/22/32/48 pixels; the
  worker rewrites it atomically (temporary file and rename) two seconds after the last change and at stop; a
  damaged file leaves the cache cold. The write copies entry by entry so a lookup never waits for it.
- `du_file_icon_warm`: extraction on a non-UI thread. The folder poll and the DF_REFRESH command
  (apps/desktop/folder.c, folder_async.inc) warm the new and changed items before the listing is adopted
  (an atomic swap: rows arrive with their icons); the Start menu worker warms the snapshot before publishing
  it (`desk_shell_warm_icons`, customize_runtime.inc); the shortcut worker goes through the same cache.
- `du_file_icon_keep` (UI thread): a lookup that cannot answer (lock busy after a few short tries) leaves the
  item with the icon it drew for two seconds; used by the desktop items, Start menu rows and window icons.
- Rescans keep icons; `links_profile_update` of the same profile keeps the links.
- Log: `[desktop] icon-cache start entries=N state=warm|cold ms=M` at session start and
  `[desktop] icon-late items=N max_wait_ms=M` whenever icons that were asked for arrived late; silent when the
  cache works. `du_file_icon_stats` gained late, late_max_ms, loaded, warm_hits, confirmed.
- Start menu context menu (apps/desktop/shell.c): right click (and the Menu key / Shift+F10) on any Start item
  pushes the item's menu as one more level over the open Start menu (`desk_menu_push`, level flag `ctx`);
  Open, Send To, Cut, Copy, Create Shortcut, Delete, Rename, Find Target, Properties for a shortcut file, Open,
  Explore, Sort by Name plus the same for a folder; built-in program rows get the same menu with Cut, Copy,
  Delete and Rename unavailable. A click outside, Esc or Left closes only the context menu; the Start menu
  stays open and its rows are not tracked while it is up (apps/desktop/shell.c motion). Cut and Copy go to the
  shared file clipboard through a folder action (`desk_folder_clip_path`); Create Shortcut / Send To >
  Desktop write `Name.lnk` (`Name (2).lnk` when it exists) into the desktop folder through the Start menu
  worker and rescan the desktop; a Start item dragged out of the menu and dropped on the desktop does the
  same; Properties opens the Files properties of the `.lnk`; Sort by Name saves the folder's `.order`.
  Italian strings in apps/desktop/po/it.po.

## Tests

- tests/host/desktop/test_iconcache.py (iconcache_test.h, iconcache_fileicon.c): cold and warm session, Refresh
  plus a rescan with three new shortcuts behind a 300 icon backlog, a repaint with the cache lock held (lease /
  Stand by), the Start menu with cold and warm cache and right after an installer added three items, Start
  Cut/Copy. Real-size fixtures (16/32/48 px .ico, .lnk naming them); every frame is checked pixel by pixel.
  `ICONCACHE_TREE=<tree before the fix>` builds the same test against the old code: all seven cases fail there.
  `CIUKI_FRAMES=DIR` keeps the frames as PNG.
- tests/host/desktop/start_context_test.h (in taskbar_test.c): the context menu over the open Start menu.
- Existing tests updated where the item menu is no longer level 0.
