# Windows 98 behaviour corrections (fx-w98func2)

Research decisions, checked before implementation:

- Microsoft's [hot key control](https://learn.microsoft.com/en-us/windows/win32/controls/hot-key-controls)
  captures a virtual key and modifier flags, including function and arrow keys.
  Shortcut Properties must capture the chord, display its names and persist the
  existing Shell Link word; typing a hexadecimal value is not the interaction.
- [GetSystemMenu](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsystemmenu)
  exposes the application's editable system menu; commands are WM_SYSCOMMAND,
  including application additions. Task buttons must delegate to that provider.
- [Show Desktop](https://devblogs.microsoft.com/oldnewthing/20040527-00/?p=39153)
  raises the desktop above ordinary windows after minimizing eligible windows;
  activating a window lowers it again. Shift+Win+M only reverses Minimize All.
- The review's [Alt+Esc source](https://devblogs.microsoft.com/oldnewthing/20031020-00/?p=42093)
  returned HTTP 403 in this session. The owner's read-only Resource Kit Appendix G,
  `wrkappg_1.htm`, `wrkappg_2.htm` and `wrkappg_4.htm`, supplies the period
  keyboard conventions (including Shift+Win+M and Alt+double-click Properties).
- [Wine 10.0 move/size handling](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/defwnd.c)
  and Microsoft's [WM_SYSCOMMAND](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-syscommand)
  distinguish keyboard edge selection from pointer tracking. Reuse USER's
  existing tracked geometry loop for top-level windows and retain cancellation.
- Microsoft's [Shell data transfer](https://learn.microsoft.com/en-us/windows/win32/shell/dragdrop)
  permits namespace providers as both sources and targets. A valid UNC share
  must have a distinct volume classification rather than the invalid-volume
  sentinel; default transfers crossing a network boundary copy.

Evidence is host-only. Exact commands, failures and remaining qualification are
recorded in `build/codex/fx-w98func2-report.md`; no guest acceptance is implied.

Implementation notes for review:

- The desktop forwards a held Alt before content-button packets, including
  reactivation after the previous recipient received its synthetic key release.
  Explorer Bar Properties resolve the focused reference and reject group headings.
- Shortcut fields store the captured VK/modifier word directly. Field labels have
  unique English/Italian access keys and field-specific Help. USER system-menu
  Italian labels use the existing native `menu:window` catalog wording.
- USER's tracker now applies top-level proposals through SetWindowPos. Its
  existing GetMinMaxInfo, moving/sizing notifications and capture cancellation
  remain in the path. A new authenticated server-only v3 opcode (116) opens
  the application's own system menu from task buttons; application additions
  and disabled custom commands remain owned by USER.
- Show Desktop uses one scene-visibility rule for painting, hit testing, damage,
  retained caches and direct surfaces. It covers ordinary nonminimizable windows,
  retains topmost windows and lowers on activation. Shift+Win+M checks the saved
  operation kind. Alt+Esc rotates complete owner families without restoring
  minimized windows; reverse traversal raises the bottom root.
- Task paging exposes arrow buttons and wheel navigation in both taskbar
  orientations. Keyboard/task activation resumes automatic page selection.
- Run and both desktop rename routes use DU_EDIT, including its selection,
  click counting, Undo, popup menu and production clipboard hook. The desktop
  already binds that hook to `desk_clip_local` rather than a channel to itself.
  Shut Down uses the shared form and radio group with its existing outer shell
  frame; the form routes Tab, mnemonics, arrows, focused Enter and Escape.
- Undo state is appended to each widget and copied with nested dialog snapshots.
  Existing widget member offsets are preserved. It is bounded inline storage,
  with no per-keystroke allocation. The target layout oracle covers every new
  record field, hotkey control mode and wire constant; UI extents are updated.
- Recent items use the same asynchronous launch resolver as Files, including
  registered verbs and DDE. Start Explore passes the selected folder and
  `--explore`. Valid UNC shares use a non-letter identity, while drive-only
  helpers still return zero for them. Network transfers default to Copy;
  explicit modifier/right-drag choices still obey the allowed effects.

Completion notes (Claude, 2026-11-15, after the Codex session stopped):

- Keyboard Size keeps the edge chosen by the first arrow for the whole operation.
  [Wine 10.0 `start_size_move`/`sys_command_size_move`](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/defwnd.c)
  sets `hittest` once (HTTOP/HTBOTTOM/HTLEFT/HTRIGHT) and later arrows only move
  the pointer; a perpendicular arrow does not make a corner. The interaction
  golden `keyboard-size` changed for this reason only.
- The desktop's own shortcut editor and the Files hot key control share
  `du_hotkey_format`. Key names reuse the toolkit's existing `key` catalogue
  entries (Italian `Sinistra`, `PgSu`, `Canc`, `Maiusc+`), and a modifier pressed
  alone does not replace the stored chord, as in the Windows hot key control.
