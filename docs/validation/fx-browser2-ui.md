# fx-browser2-ui: browser window controls

Directive: [fx-browser2-ui](../directives/fx-browser2-ui.md), stage B7 of
[fx-browser2](../directives/fx-browser2.md). Design reference:
`docs/design/ciukios-design-language.md` (the toolkit's own controls: nothing is
drawn by the browser itself).

* Patches (`sdk/netsurf/patches/`): `0041-fx-browser2-ui.patch` (frame-paced scrolling in
  `frontends/framebuffer/gui.c`), **`0044-fx-browser2-tabs.patch`** (one gui window per tab,
  `gui.c`), **`0045-fx-browser2-hotlist.patch`** (hotlist nodes by index, `desktop/hotlist.c/.h`),
  **`0046-fx-browser2-ui-round3.patch`** (`treeview_move_node`, `hotlist_node_move/sort`, `Window.open()` features,
  the caret of a hidden window: `treeview.c/.h`, `hotlist.c/.h`, `Window.bnd`, `gui.c/.h`).
  0042 and 0043 belong to the B6 lane (`wt/browser`); the four of this step touch other hunks of
  `gui.c` than 0040 of that lane. 0046 changes `Window.bnd`'s `Window::open()` body, which patch 0029 wrote: the B6
  lane's QuickJS binding of `window.open` has to pass the third argument the same way (merge note).
* Port files: `sdk/netsurf/port/chrome_ui.c/.h` (controls and the Library dialog),
  `tabs.c/.h` (tab list), `suggest.c/.h` (address suggestions and the shared word
  match), `library.c/.h` (the Library's rows, formatting, the download log and its file format),
  `smooth.h` (easing), `profile.c/.h` (read and forget history, the file `Downloads.lst`), `chrome.c`
  (integration), `surface.h` (`CIUKI_BROWSER_TOP` 36 to 58), `po/it.po`; round 3: the memory policy in
  `tabs.c/.h`, the window features parser in `window_names.c/.h` (`ciuki_window_popup_requested`),
  `navigation.h` (`ciuki_chrome_script_open_features`, `ciuki_navigation.tab`).
* Toolkit: `apps/libdeskui/widgets.c`, `deskui.h` (closable tabs: the new field
  `du_widget.closable_tab_width`, appended after `hotkey_capture`; new `du_tabs_close_hit`); round 3:
  `list.c`, `deskui.h` (internal drag of rows: the constants `DU_FILE_DRAG_INTERNAL` = 2 as a value of
  `du_widget.file_drag`, and `DU_DRAG_DROP` = 0x100 as the `key` of the dropping `DU_EV_DRAG`; no record, field, syscall,
  message or desktop-protocol number was added).
* Tests: `tests/host/netsurf/window_features_test.c` (round 3, `test_amendment.SanitizerTests.test_window_features`),
  `tests/host/netsurf/test_browser2.py` (`ChromeUiTests`),
  `tests/host/netsurf/chrome_ui_test.c`, `frontend_test.c` (the real core), `download_browser_test.c`,
  `profile_test.c`; `surface_test.c` and `nsfb_test.c` follow the new top height.

## Research and sources

* Conventions users already know, followed for the keys: Chrome
  ([keyboard shortcuts](https://support.google.com/chrome/answer/157179): Ctrl+T new tab, Ctrl+W close,
  Ctrl+Tab / Ctrl+Shift+Tab switch, Ctrl+H History, Ctrl+J Downloads) and Firefox
  ([keyboard shortcuts](https://support.mozilla.org/en-US/kb/keyboard-shortcuts-perform-firefox-tasks-quickly):
  Ctrl+H History, Ctrl+J Downloads, Ctrl+Shift+O Library). Ctrl+B stays the Bookmarks key of this browser (it
  already was); Ctrl+Shift+B / Ctrl+Shift+H open the full profile pages.
* The Library is a Windows 98 style modal form (Organize Favorites, `apps/files/explorer_bars.inc`) built
  with `du_form_dialog` and `du_property_control`: Windows Interface Guidelines for Software Design, chapter 14
  (as `docs/design/ciukios-design-language.md` section 2), with the CiukiOS tokens.
* Upstream NetSurf 3.11 source used: `desktop/hotlist.h/.c` (`hotlist_iterate`, `hotlist_remove_url`: walks the
  treeview and deletes the entry; the treeview takes a NULL core-window table, `treeview.c`
  `treeview__cw_*` check `cw_t != NULL`) and `include/netsurf/url_db.h` (`urldb_get_url_data` for page titles).
  The hotlist API removes a bookmark by address only and has no folder or rename calls without a treeview
  window, so patch 0045 adds five functions next to `hotlist_iterate` (below). Tabs follow NetSurf's GTK front
  end (`frontends/gtk/window.c`, `gtk/tabs.c`: one `gui_window` and one `browser_window` per tab, the notebook
  shows one page); `browser_window_create` with `BW_CREATE_TAB` and `gui_window_create` (`netsurf/window.h`)
  are the interfaces used. Upstream changes of this step: patches 0041 (scrolling), 0044 and 0045.

* Round 3 sources. **Windows a page asks for**: WHATWG HTML Living Standard, "window open steps", "tokenize the
  features argument", "check if a window feature is set", "parse a boolean feature" and "check if a popup window is
  requested" (`html.spec.whatwg.org/multipage/nav-history-apis.html`, read 2026-11-19), "rules for choosing a navigable"
  (`.../document-sequences.html`); Firefox `browser/app/profile/firefox.js` (`browser.link.open_newwindow` = 3: a link to
  a new window opens a new tab; `browser.link.open_newwindow.restriction` = 2: do not divert `window.open` with
  features; `browser.tabs.loadDivertedInBackground` = false: the tab opens in the foreground;
  `browser.tabs.selectOwnerOnClose` = true: closing returns to the opener) from the `mozilla-firefox/firefox`
  repository. **Moving and sorting bookmarks**: NetSurf 3.11 `desktop/treeview.c` (`treeview_move_selection`,
  `treeview_move_yank_selection`, `treeview_unlink_node`, `treeview_insert_node`: the move of a dragged selection inside a
  treeview window, static), Windows 98 Resource Kit, "To organize Favorites" (chapter 6, `wrkc06_3.htm`: the Organize
  Favorites dialog moves, renames and deletes favorites and subfolders; an item is dragged to its new place). **Deleting a
  downloaded file**: no upstream code (NetSurf keeps no download list); the list entry is a record and the file belongs to
  the user, so the two actions are separate buttons and the one that cannot be undone asks first.

## What changed

* **Tabs are browser windows.** Each tab owns a `browser_window` and a `gui_window` (patch 0044), so a tab
  keeps its page, form fields, history, scroll offset and script state while another tab is shown; leaving a
  tab does not reload it (the content object is the same, checked by the host test). `window_list` still starts
  with the window shown, so every reader of it sees the active tab; the other windows are unmapped, give up the
  caret and the focus, and drop status, pointer and caret requests. Showing a tab applies a scroll queued while
  it was hidden without the pixel copy (the screen holds another page) and queues a whole redraw. Links and
  scripts that ask for a window of their own still go through the chrome's window hand-off (the front end
  refuses a second window unless `ciuki_window_allow_new` is set around the chrome's own `browser_window_create`).
  The tab list (`tabs.h`) keeps the address, title, loading flag and the handles; callbacks of the core name
  their window (`ciuki_chrome_url/loading/title`), so a tab that is not shown updates its own entry only. The
  last tab is blanked, not destroyed; eight tabs at most; a failed creation (`NSERROR_NOMEM`) removes the tab
  again and shows the previous one. At exit every window is destroyed. A blank tab has no address and the label
  "New tab" / "Nuova scheda".
* **Tab strip.** `DU_TABS` row (22 px) above the toolbar, a browser strip: equal-width tabs (at most 200 px, down
  to 56 px), the label cut with an ellipsis, a close box on every tab with hover feedback. It is enabled by the
  new ABI field `du_widget.closable_tab_width` (the widest tab in pixels; zero is the ordinary tab control);
  `abi_layout_test.c` has rows for its width and offset (2640 on i686) and the new `sizeof(struct du_widget)`
  2644, with the dependent `struct du_ui` offsets and size 271692 (+400 bytes: 100 widgets). Keys: Ctrl+T,
  Ctrl+W, Ctrl+Tab / Ctrl+Shift+Tab. Mouse: click selects, the close box or a middle click closes.
* **Toolbar.** Ten icon buttons (Tango icons, tooltip = the name): Back, Forward, Reload, Stop, Home, Bookmark,
  **Library**, New tab, New window, Wallpaper; the address box follows.
* **Address box and suggestions.** Editable combo with the toolkit's suggestion mode. Candidates are the
  bookmarks, the pages visited in this session (`urldb`) and the pages remembered from earlier sessions (saved
  history), filtered by the typed words before they enter the 256-entry pool. At most 8 rows; rank: where the
  first word matches, bookmark before visited page, visit count, recency; one row per address.
* **Library panel** (Ctrl+B Bookmarks, Ctrl+H History, Ctrl+J Downloads as in Firefox, or the Library button):
  one form dialog, three pages, a search field (focused on opening) and a Details list. The buttons follow the
  selected row (Open needs an address or a saved file, Rename a bookmark, Remove names what it removes).
  * **Bookmarks** are the hotlist as a tree: folders and their contents, indented, with a folder or page icon.
    Add this page (the active tab's page, into the selected folder or beside the selected address; refused when
    already bookmarked or over the 500-address admission), New folder and Rename (a name dialog stacked on the
    panel; F2 renames), Remove (a folder asks first and takes what is inside; Enter, the default, keeps it),
    Open, Open in new tab. Every change runs under the profile lock: the hotlist is reloaded from the profile
    file, the row's node is verified (the node at that index must still have the row's address, title and kind,
    otherwise "The bookmarks changed in another window" and nothing is written), the change is made with the
    patch 0045 functions and `Bookmarks.html` is replaced atomically.
  * **History**: the saved history, newest first, with the last visit as "Today 14:05", "Yesterday 09:30" or
    `2026-11-18`; titles from the in-memory url database when known; Open, Open in new tab, Forget page
    (`ciuki_profile_history_forget`).
  * **Downloads**: downloads in progress first (Downloading n %, Ready to save, Saving), then the finished ones
    (Saved, Failed, Cancelled, with size and path). A download that is still arriving no longer opens a modal
    dialog: the status line says it started and where its progress is, the panel updates its row four times a
    second and **Cancel download** ends it (the receive is aborted, a copy in progress is cancelled by the
    worker and ends through the existing poll). The dialog stays for the copy to disk (it ends by itself and is
    modal so the file is not changed), and the Save dialog still opens when a file is ready (after the panel is
    closed, when it is open). Open, Show in folder, Remove from list, Clear list.
    **The finished list is persisted** in `Downloads.lst` of the profile (`CiukiDownloads 1`, one tab-separated
    line per entry: state, time, bytes, name, path; control characters become spaces), 64 entries, 64 KiB at most
    (`ciuki_profile_replace` refuses more and keeps the previous file). Every record, removal or clear reloads
    the file under the profile lock, edits it and replaces it atomically, so windows and sessions share one list;
    a file that does not parse is skipped line by line (bad lines, a state out of range, a time beyond 2^48, an
    over-long line ends the read) and a damaged file leaves the list in memory alone.
  * At most 512 rows are shown (the search is applied while collecting); a search lists matches flat. The
    panel's memory (about 310 KB) is allocated when it opens and freed when it closes.
* **Smooth scrolling.** The wheel, arrows and page keys ease the page: every 16 ms it covers 3/8 of the
  distance left (at least one pixel, never past the target). Each tab has its own scroll state; the host
  capture and the frame bench scroll immediately.
* **Strings.** Every new string goes through `_()`/`N_()`/`P_()` and `sdk/netsurf/po/it.po` (domain
  `netsurf`; `scripts/l10n.py check` and `lint` pass).

## Round 3 (2026-11-19)

* **A window the page asks for is a tab** (`chrome.c` `target_named`, `ciuki_chrome_script_open_features`; patch 0046
  `Window.bnd`). A link to `target="_blank"` or to a name that no tab or other browser window has, and `window.open(url,
  name, features)` whose features do not ask for a pop-up (HTML: none, or `noopener`, `popup=0`, location and toolbar and
  menubar and scrollbars and status on with the window resizable, ...), open a tab in the foreground beside the opener;
  closing it returns to the opener (`ciuki_tab.owner`). A name is looked for among this window's tabs first (an unloaded tab
  keeps its name), then among the other browser windows (the registry, unchanged), before anything opens. A request without a
  user action is held for "Allow pop-up" and opens as a tab (`ciuki_navigation.tab`, not serialized). `window.open` with
  pop-up features keeps the browser window of its own. The result of `window.open` for a tab is a WindowProxy by the tab's id
  (`ciuki_tab.id`, 16 hex digits): `closed`, `name`, `focus`, `close` (only for a tab a script opened) and `location`
  answer from the tab list; the registry answers for other processes as before. With `noopener` (or `noreferrer` true) the
  tab opens and the script gets `null` (HTML "window open steps"; return value 3 of `ciuki_chrome_script_open_features`). A POST or a form with files opens the tab on
  `about:blank` and navigates it (the core's own path). `ciuki_window_popup_requested()` is the tokenizer and the popup test
  (a bounded one-pass reader: the seven features the test reads, any other name only makes the map non-empty).
* **No modal dialog while a download arrives**: unchanged from round 2 (the status line and the Downloads page), confirmed.
* **New items at the top level unless the user selected a row.** The panel selects its first row by itself; that is not a
  choice. `library_chosen` is set by the toolkit's `DU_EV_SELECT` of the list (a click or the arrow keys) and cleared on
  opening, on another page, on a search, after Add this page, New folder, Paste, a drop, a sort and a removal.
* **Caret and focus come back with the tab.** `gui.c` keeps the caret the core placed in each window (`caret_held`,
  `caret_x/y/h`, also while hidden) and `ciuki_window_activate` places it again; a caret the core removed while the window was
  hidden stays removed. The chrome saves, when a tab is left, whether the address box had the keys (`focus_address`) and gives
  them back; otherwise the page has the keys (a click on the tab strip no longer leaves them on the strip, as in Firefox).
* **Move and sort bookmarks.** Patch 0046: `treeview_move_node` (before/after a node, first/last in a folder; the node keeps
  its client data; never beside, into or below itself) and `hotlist_node_move(index, target, BEFORE|INTO)`,
  `hotlist_node_sort(folder, NAME|ADDRESS, descending)` (the children of one folder: folders first, case-insensitive, stable).
  The panel: Cut and Paste (Ctrl+X, Ctrl+V), dragging a row (`file_drag = DU_FILE_DRAG_INTERNAL`, `drop_hot`, the drop
  reported by `DU_EV_DRAG` with `DU_DRAG_DROP`), Sort by name and Sort by address (the column headers too; the same sort again
  reverses). Every change goes through the profile lock and the node check of round 2 (a stale row or target is refused).
* **Downloads: Remove from list and Delete file.** (Round 3 text; round 4 sends the file to the Recycle Bin and keeps the
  permanent delete for Shift+Delete.) Delete file (button, Shift+Delete) asks first (default Cancel) and then
  removes the saved file and the entry; a file that is already gone only leaves the list; a path that is not a regular file is
  refused and keeps its entry. Remove from list keeps the file.
* **Per-tab memory budget** (`tabs.c`). A page's memory is estimated from what the core knows: the HTML source x 8 (the
  ledger's 352 bytes a node over about 44 source bytes a node), the other downloaded objects x 2, decoded images at 4 bytes
  a pixel (`ciuki_tab_bytes`). A tab's budget is an eighth of what the browser could hold (the memory free now, from
  `docmem_query.h`, plus what the tabs hold), between 4 and 32 MiB. Once a second (from the scheduler, never from inside a
  core callback: a tab can be opened from the one that would be unloaded), one
  background tab that has finished loading is unloaded when it is over its budget (the largest first), or, with less than
  12 MiB free, the one shown longest ago (the next one only after 5 s: the freed memory need not return to the system at
  once). Unloading destroys the tab's window (document, images, script heap) and keeps its address, title, name, scroll
  offset and place in the strip. Showing it creates a window and loads the page again; the scroll offset is restored once the
  layout is tall enough, or 3 s after loading ended. The tab shown, a tab that is loading, one without a page and one
  without a window are never unloaded. If no window can be made for a tab (no memory) it stays unloaded and the tab whose
  window is on screen stays active. The log gets `[netsurf] tab event=unload` and `event=reload`.

## Round 4 (2026-11-19)

Lead decisions on the round 3 questions: keep patch 0046 and document the `window.open` contract (below); Delete file through
the Recycle Bin like Explorer; the budget constants stay (the lead calibrates them on the T23); a new bookmark goes right after
the selected row; an unloaded tab is dimmed in the strip.

* **Delete file goes through the Recycle Bin service** (`sdk/netsurf/port/recycle.c/.h`). The service is the Files model's
  (`apps/files/recycle.inc`, `docs/design/recycle-bin.md`: the policy file of Recycle Bin Properties, RECYCLED or the private
  RECYCLER bin, INFO2 records, the quota, the `fm_job` engine): `ciuki_recycle_plan()` says how a delete goes (the policy and
  `rb_would_recycle`), `ciuki_recycle_delete()` runs `rb_delete_job` to its end like Files' `organize_delete`. The fixed
  drives come from the kernel media state (`MEDIA_GET_STATE`, as Files' `files_fixed`). Delete file asks "Send the file to the
  Recycle Bin?" (default Delete, as Explorer's Yes) unless "Display delete confirmation dialog" is off; Shift+Delete, a drive
  without a bin, "Do not move files to the Recycle Bin" and a file already in a bin delete for good, ask with "Delete file
  permanently" and default to Cancel. A file larger than the bin may hold (-EFBIG) or with a path above INFO2's 260 bytes
  (-ENAMETOOLONG) stays with its entry and the status line says to hold Shift; a failing file operation never turns into a
  permanent delete (tested by failing each operation of the job in turn). Build: `apps/files/model.c` and `vfs.c` join the
  toolkit archive (`libdeskui.a`, `sdk/netsurf/build.py`; the host build adds `smb_client.c`, which the host `vfs.c` needs),
  about 190 KiB of object code that a link pulls only through `recycle.c`; `ciuki/recycle.c` joins the frontend sources.
  Sources: Windows 98 Resource Kit ch. 10 `wrkc10_5.htm` (Shift bypasses the bin; the bin is per drive) and appendix G
  `wrkappg_1.htm` (Shift+Delete), already recorded in `recycle-bin.md`.
* **A new bookmark or folder goes right after the selected page** (patch 0046, `hotlist_node_add_entry_after`,
  `hotlist_node_add_folder_after`: the treeview relationship NEXT_SIBLING), in that page's folder, and the new row is selected.
  A selected folder still takes the new item inside it (first child); nothing selected: the top level. A stale selection is
  refused (`NSERROR_NOT_FOUND`). Firefox: the sources are mixed (a Searchfox test comment says new items go at the selected
  item's index; Bugzilla 415521 and the support threads describe earlier before/append behaviour), so the lead's decision rules.
* **An unloaded tab is dimmed in the strip.** `ciuki_chrome_ui_set_tabs` sets the item's `ghost` flag from `ciuki_tab.unloaded`;
  the toolkit's closable strip draws the label in `gray` (the theme's disabled ink) for a ghost item. No record or layout
  changed (`deskui.h` has a comment only). Firefox marks such a tab with the `pending` and `discarded` attributes and its own
  style dims it (Bugzilla 1961031 and 1984922 discuss the discarded look); the strip here dims the title only.
* **The caret chain is tested end to end.** The framebuffer front end's double-click rule (a second click within 500 ms is a
  double click that selects the word and hides the caret) reads the monotonic clock; the old test's click landed inside that
  window, which is why a click appeared not to place a caret. `tab_focus_checks` moves the test clock past the window, clicks the
  field (real mouse events, core, `gui_window_place_caret`), switches tabs and back, and types into the restored field.

### `window.open` contract with the B6 lane (for the merge)

Patch 0046 changes the body of `Window::open()` in `Window.bnd` (patch 0029 wrote it): it passes the third argument (the
features string) to `ciuki_chrome_script_open_features(base, url, name, features, out)`. Returns: 0 refused/blocked (the
script gets null and the status line says why), 1 the same window (`_self`, `_top`, `_parent`), 2 a tab or a window of its
own, a WindowProxy by the id left in `out`, 3 a tab opened with `noopener`/`noreferrer` (the script gets null).
`ciuki_chrome_script_open_named(base, url, name, out)` stays as a wrapper with empty features. A QuickJS binding of `open`
must pass the same third argument and treat 3 as null. The popup parser (`window_names.c`, `ciuki_window_popup_requested`,
`ciuki_window_noopener`) is engine-independent. Patch numbers 0044-0046 are free here; 0042/0043 are the B6 lane's.

## Round 5 (2026-11-19)

Last items of the lane: the download delete takes part in the shell's Undo journal, the page's icon in the tab strip (dimmed for
an unloaded tab), and the hidden-tab caret restore driven by a click.

* **A browser download delete records an Undo level, like Explorer** (`ciuki_recycle_delete_undo()` in `recycle.c`).
  Explorer's delete passes `FOF_ALLOWUNDO` and Edit > Undo (Ctrl+Z, Windows 98 Resource Kit appendix G `wrkappg_1.htm`) brings the
  file back; CiukiOS keeps the one shared ten-level journal of `docs/design/file-operations.md` (`FM_UNDO_FILE`, the broker guard
  `fm_registry_exchange`) for Files and the desktop. The delete job now sets `job->record_undo` as Files' `job_launch` does, so a
  recycled file is one `FM_DELETE` level that Files' Edit > Undo restores to its first path, and a delete for good (Shift) has no
  inverse and clears the journal, as in Files. Failure rules: a level that cannot be written never fails the delete (the journal
  is dropped, `undo_error`/`undo_lost`); a journal that cannot be created or locked (an unwritable settings folder) runs the same
  job again without a level, still through the Recycle Bin policy; a lock held by another job (a Files copy of a big tree) is waited
  for 80 steps (about two seconds), then the file stays and the status line says "Another file operation is in progress. Try
  again in a moment." (`-EBUSY`, Italian string added). The log line gains `undo=0|1`. `ciuki_recycle_delete()` is unchanged for
  callers that do not want a level. On the target `fm_registry_exchange` is wired to `files_registry_exchange` (the same broker
  Files uses). Host test (`frontend_test.c`, `download_delete_checks`): the level exists with kind `FM_DELETE` and the right source,
  `fm_undo_start` (what Edit > Undo runs) restores the file and empties the journal; two deletes stack newest first and undo in
  turn; Shift clears the journal and reports no level; a level whose original path is taken again returns `-EEXIST` and drops the
  level without overwriting the new file; a read-only settings folder still recycles without a level; a live lock held by a
  fake owner makes the delete wait at least 1.5 s and leave the file, then succeed once the lock goes.
* **The page's icon in the tab strip** (patch `0050-fx-browser2-favicon.patch`, `ciuki_chrome_icon` in `chrome.c`, `tabs.c`
  `ciuki_tab_icon_set`). NetSurf's core fetches `<link rel="icon">` (`browser_window_update_favicon`, `desktop/browser_window.c`)
  and hands it to `gui_window_table.set_icon`, which the framebuffer front end did not provide (the core's no-op default
  ran). The table now names `ciuki_chrome_icon`; the icon is reduced to 16x16 by an alpha-weighted box average, kept with the tab
  (bounded: 1 KiB per tab, bitmaps over 1024 pixels on a side are refused) and drawn by the toolkit before the title
  (`du_item.icon16`, already in `deskui.h`). An unloaded tab keeps its icon and draws it dimmed (`DU_ICON_GHOST`, the same
  treatment the toolkit gives other disabled icons) together with the dimmed title; a navigation starts with `set_icon(NULL)`
  and clears it. **Race found by the test:** the core starts the icon fetch for the page's link and again when the page ends, and
  delivers the result to the window whatever it shows by then, so an icon fetch still running when the user navigates puts the
  *previous page's* icon on the new page (the host test saw exactly this). `ciuki_chrome_icon` therefore keeps an icon only if
  the page being loaded (else the page shown) names it: its first `icon` or `shortcut icon` link, its `/favicon.ico`, or the
  `resource:` default; this reads `loading_content` and `current_content` (`desktop/browser_private.h`). No `favicon.png` ships in
  `/system/netsurf`, so a page without an icon shows none (Firefox would draw its globe; not done).
* **The hidden-tab caret restore is driven by a click.** The earlier test simulated the core moving a hidden tab's caret with a
  direct call to `gui_window_place_caret`. `tab_focus_checks` now sends the press and release the front end sends to the core
  (`browser_window_mouse_click` `PRESS_1`/`CLICK_1`) to the *hidden* window, on a second field below the first: the core places that
  field's caret, the hidden tab keeps the new place and shows nothing, and on switching back the caret is at the place the core
  chose (not the old one) and the next key moves it on.

## Tests

Round 4 additions: `chrome_ui_test unit` (`unit_unloaded_strip`: the item's `ghost` follows `unloaded`, and the rendered
title of an unloaded tab is paler than the same title loaded, which is unchanged), the `unloaded` frame scenario (4 more
frames, 40 pinned in all), and in `frontend_test`: `tab_focus_checks` (a real click places the field's caret, typing moves
it), `download_delete_checks` (the Recycle Bin service over the Files tests' in-memory FAT tree: the question and its default,
the INFO2 record and stored name, a second bin for a drive the media state calls fixed, policy nuke and no-confirm, a file
too large, a missing file, a folder, a failure injected into each file operation of the job in turn, Shift+Delete on a real
file), `library_move_checks` (new page and folder right after the selected page, stale selection refused) and
`tab_memory_checks` (the strip's `ghost` flag follows the unload and the reload). The suite links `tests/host/desktop/fake_vfs.c`.
Every new check was run against a mutant that restores the old behaviour (caret not placed on activation, Delete as unlink,
Shift ignored, confirmation ignored, new page/folder not after the selected page, dimming ignored, `ghost` not set): each
fails on its own assertion.

```bash
python3 -m unittest tests.host.netsurf.test_browser2.ChromeUiTests   # 4 tests, ASan+UBSan
python3 -m unittest tests.host.netsurf.test_amendment.SanitizerTests.test_real_frontend_input   # tabs, library, downloads list, history: the real core
python3 -m unittest tests.host.netsurf.test_download                  # the Downloads page cancels an arriving download
python3 -m unittest tests.host.netsurf.test_local.ProfileTests        # history read/forget, Downloads.lst bound
bash scripts/test/host_kernel_tests.sh --abi                          # du_widget.closable_tab_width, du_ui offsets
```

* `chrome_ui_test unit`: tab list, suggestion ranking, easing, control layout.
* `chrome_ui_test library`: the row filter, the tree rows (depth, indentation capped, search flat, the 512-row
  bound), the live download rows (percent, sizes, states), the time and size formats, the download ring (64) and
  the `Downloads.lst` text form: a round trip in order, a wrong header, a state out of range, numbers that do
  not parse or exceed 2^48, a field missing, a tab in the path, a line over the limit (nothing after it is
  trusted), a cut last line, more than 64 lines, running downloads never written.
* `chrome_ui_test interact`: input events through the toolkit: tab click, close box (`DU_EV_CANCEL`), hover;
  in the Library the search field, row selection, double click, the Open button, the tab control, the buttons of
  each page stacked in order, enabled or disabled for the selected row (folder, address, running download,
  saved file, nothing to clear), the tree's names and icons, and Esc.
* `chrome_ui_test frame`: 8 scenarios at 800x600 and 1024x768 in English and Italian (32 frames), SHA-256
  pinned in `CHROME_UI_FRAMES` after a visual review of the PNG copies (`CIUKI_B7_SHOTS=<dir>`;
  `CIUKI_B7_PRINT=1` prints the digests); the bookmark frames show two folders and a subfolder, the downloads
  frames a download in progress and one ready to save.
* `frontend_test` (real core, real hotlist, real profile, ASan+UBSan+leaks): **tabs** (a second and a third
  browser window; the first is hidden and keeps the same content object, title and scroll offset; text typed into a form control of a tab is still there, in the same control of the same content object, after two other tabs were shown; Ctrl+Tab,
  Ctrl+Shift+Tab, Ctrl+W, middle click; the last tab blank; the eight-tab limit; a tab that is not shown does
  not own the busy state); **library** (add a page, refuse a duplicate, no page in a blank tab, New folder
  through the stacked name dialog, an empty name or Esc creates nothing, add into a selected folder, subfolder,
  rename with F2 for an address and a folder, Open on a folder, Delete of an address takes that one only, the
  folder confirmation (Enter keeps it, Remove deletes it with its contents), the files read back, and a row made
  stale by another window is refused); **history** (newest first, dates, Forget page, the file); **downloads
  list** (kept in `Downloads.lst`, read back, merged with an entry another window wrote, Remove from list, Clear
  list, a damaged file leaves the memory list).
* `download_browser_test` (real download callbacks and the HTTPS fixture): an arriving download has no modal
  dialog, the Downloads page lists it with its bytes and total, updates it, and Cancel download aborts it and
  records it as Cancelled; the copy-to-disk dialogs, Escape cancel while I/O is stalled and the Save flows are
  unchanged.
* `profile_test`: the saved history by index, forgetting an address, and `Downloads.lst`: replaced, 64 KiB
  accepted, one byte more refused with the old file and no temporary left.
* Round 3, `chrome_ui_test unit`: the estimate (saturating), the budget clamps, the unload pick (over budget largest first,
  oldest when memory is short, never the tab shown, a loading one, one without a window, an unloaded one or a blank one),
  `ciuki_tabs_unloaded`. `interact`: the ten bookmark buttons stacked and enabled, Cut/Paste state, the row drag (start,
  `drop_hot`, the drop with its row or -1, a press inside the press square is only a click), the column header sort event, the
  Downloads buttons with Delete file. `frame`: the new `lib-move` scenario (a cut row, a drag over a folder) in both languages
  and sizes; the library frames were re-pinned after the review of the PNGs.
* Round 3, `frontend_test` (real core, real hotlist, profile and window list): **windows** (a `_blank` link opens a tab with no
  launch request; the owner returns on close; a named link opens a tab with that name and a second click shows the same tab;
  blocked until Allow pop-up opens a tab; `window.open` without features answers a proxy whose `closed/name/focus/location/
  close` act on the tab, a tab a link opened is not script-closable, the same name returns the same handle; pop-up features
  start a window launch and open no tab; `noopener`, `noreferrer`, `popup=0`, all toolbars on open tabs; the eight-tab limit
  refuses with a message); **focus** (the caret placed for a hidden window is kept and comes back at the same place, a removed
  caret does not, the page has the keys after Ctrl+Tab and after a click on the strip, the address box keeps its focus);
  **memory** (the estimate equals the ledger formula, nothing goes with 512 MiB free, the large tab goes with 20 MiB free,
  shown again it is loaded and scrolled back to 1200 px, a tab that cannot get a window stays unloaded and the shown tab stays active, the tab shown and a loading tab stay, with 8 MiB free the oldest goes
  and the next only after the wait, an unloaded tab keeps its name and a proxy navigation changes its address);
  **bookmarks** (a new page and a new folder go to the top level although the panel selected a folder, into a folder or beside
  a page when the user clicked it, and to the top level again after one; sort by name and address both ways at the top level
  and in a selected folder, by header; Cut and Paste with the buttons and with Ctrl+X/Ctrl+V, onto a folder, before a page,
  with nothing selected; a folder with its contents; refusals into itself and onto itself; drag onto a folder, onto a page, onto
  empty space, a drop where it was picked up, a folder onto its own content; every result in `Bookmarks.html` order);
  **downloads** (Delete file asks, Cancel and Esc keep the file and the entry, Delete removes both and the line of
  `Downloads.lst`, Remove from list keeps the file, a missing file leaves the list, a folder is refused, Shift+Delete).
  Each feature's checks were also run against the old behaviour (a mutated `chrome.c`/`gui.c`): all twelve mutants fail on
  the assertion named in `build/codex/browserui-report.md`.
* `window_features_test` (`test_amendment`): about 80 cases of the HTML tokenizer and popup test: empty and `noopener`, the
  aliases, `popup` as a boolean feature (empty, yes, true, signed integers, errors), each of location, toolbar, menubar,
  resizable, scrollbars and status on and off, the separators, case, repeated names, a 4 KiB string and a 2 KiB name.
* The interaction layer of the desktop surface (messages from the compositor) and the glue on a running target
  were not driven here (no QEMU in this package).

## Remaining

* No target (QEMU) run: the tab switch on the framebuffer surface, the Library on the compositor, the drag of a row with the
  real pointer, the downloads on the HTTPS stack and the memory policy against the kernel's free page count are covered by the
  host core and its model of free memory (`CIUKI_NETSURF_FREE_BYTES`), not by the target.
* The estimate of a tab's memory is a model of what the core exposes (source sizes, decoded image pixels), not a measurement of
  the heap: the DOM, box and style memory of a page is taken as eight times its source. A measurement of the real figure per
  page on the T23 would let the factor be checked.
* An unloaded tab loses its form fields, its script state and its history (the page is loaded again), as in Firefox; the
  strip dims its title and icon (rounds 4 and 5).
* A caret the page placed is kept per window; a page whose layout changed while it was hidden gets it back at the old
  place until the core moves it (it does on the next key or click).
* `window.open` returns a WindowProxy of the tab limited to the cross-origin members (`location`, `close`, `closed`, `focus`,
  `blur`, `name`); `document` and `postMessage` of the opened tab are not reachable (they are not across processes either).
* The Undo level of a download delete is not shown anywhere in the browser (Edit > Undo lives in Files and the desktop); the
  browser has no Undo command of its own. A page without an icon shows none (no default icon resource ships).
* Clearing the whole history stays in Control Panel > Internet Options.
* `CIUKI_TABS_MAX` stays 8.
