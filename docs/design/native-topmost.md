# Native topmost windows and taskbar stacking (fx-shell-gaps6 B)

Research and implementation follow the lead's shell-over-v3 decision in
`docs/directives/fx-shell-gaps6.md`.

Sources consulted before implementation:

- Windows 98 Resource Kit, chapter 26, System Monitor, “Identifying Performance
  Problems with System Monitor”, `wrkc26_9.htm` in the read-only Resource Kit
  extraction: a View command keeps the monitor above other windows.
- [SetWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos):
  HWND_TOPMOST retains the band on deactivation; activation raises a window
  within its band. Existing Win32 ownership propagation remains in use.
- [Extended Window Styles](https://learn.microsoft.com/en-us/windows/win32/winmsg/extended-window-styles):
  WS_EX_TOPMOST identifies the band.
- [Window Features](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#z-order):
  topmost windows precede ordinary windows; activation changes order within
  each group.
- [The Taskbar](https://learn.microsoft.com/en-us/windows/win32/shell/taskbar#taskbar-display-options):
  the historical taskbar has independent Always On Top and Auto-Hide options.

The repository already implements the Win32 band, but native windows lack a
style request and the taskbar is painted after every window. Native protocol
v2 gains an own-window flags request with additive SDK constants and no kernel
ABI record changes.
The toolkit exposes topmost and optional window-menu flags. Clock and Task
Manager offer the checked “Always on Top” menu command. The taskbar participates
in the same activation order as native and Win32 windows; Auto hide or clearing
Always on top puts it in the ordinary band, as the lead explicitly requires.
Shell menus, tooltips and secure shell screens retain their overlay priority.
Minimization does not clear a window's band. Painting, hit testing and stacking
damage use the same order; accelerated copies conservatively exclude the bar.

The Close Program list is the existing Task Manager invocation for Ctrl+Alt+Del.
It gets shell priority for that invocation, including its asynchronous launch;
switching back to a program dismisses that priority. Its own Always on Top choice
is independent. The separate, previously documented question of general
built-in shell-dialog bands remains outside this directive; their existing
v3-dependent priority is preserved. This change implements the explicitly
specified taskbar, menu, tooltip and Close Program ordering.

Both Clock and Task Manager offer the option without enabling it automatically.
The toolkit request can enable topmost directly, independently of menu exposure.
All added public constants are pinned in `tests/host/abi_layout_test.c`; no
kernel ABI record or existing wire payload changes.
