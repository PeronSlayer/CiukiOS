# G18 Win32 shell integration

The binding scope is inventory item G18. Implementation extends the existing
desktop v3 transport and shell worker; it introduces no kernel service.

Expected behaviour, researched before implementation:

- [Shell_NotifyIcon](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shell_notifyicona)
  and [NOTIFYICONDATA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-notifyicondataa):
  ADD, MODIFY and DELETE identify an icon by its window and numeric ID. MODIFY
  changes only flagged fields. The shell owns a pixel copy, delivers mouse
  messages through the selected callback (wParam=ID, lParam=mouse message), and
  removes icons when their owner window dies. ANSI and Unicode text are decoded
  separately. Unknown operations and malformed sizes fail.
- [The Taskbar](https://learn.microsoft.com/en-us/windows/win32/shell/taskbar):
  notification icons have tooltips and application-handled menus. Balloon
  notifications are a later Shell extension explicitly required by G18, not a
  claim about the base Windows 98 API. A bounded FIFO defers program balloons
  while another balloon is visible; entries are removed with their icon.
- [FlashWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-flashwindow):
  TRUE toggles the drawn caption/task button once, FALSE restores its normal
  appearance, return is its previously drawn active state; focus never changes.
  The application supplies a timer if it wants repeated flashes.
- [WM_DROPFILES](https://learn.microsoft.com/en-us/windows/win32/shell/wm-dropfiles):
  DragAcceptFiles enables a target. A successful desktop drop posts WM_DROPFILES
  with a process-owned HDROP and zero lParam. File names and client point survive
  until DragFinish. Native data-object paths are translated to Windows drives
  and encoded as UTF-16 DROPFILES; malformed lists are rejected atomically.
- [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links):
  shortcut launch retains target, arguments, working directory, show mode, icon
  location and hotkey. Properties allow explicit correction of a missing target;
  an unrelated executable must never be guessed as a replacement.

The local Windows 98 Resource Kit `wrkc06_2.htm`, “Configuring the Start and
Programs Menus” (read from the owner's read-only extraction), describes
alphabetical cascading program groups backed by folders. G18 retains those
folders instead of flattening the first eight links. Native built-in menu
categories remain available. Startup execution belongs to G21.

Wire additions follow DESK_V3_PRESENT (79), G5 clipboard (80/81) and G4 limits
(82) and G12 input settings/state (83/84): TRAY_ICON=85, TRAY_BALLOON=86, TRAY_EVENT=87, FLASH=88. Existing
ACCEPT_FILES=47 and DROP_FILES=48 gain v3
envelopes. Requests remain bound to the authenticated peer, window ID and
generation. No pointer/Win32 handle is interpreted by the shell. Icon pixels
travel through a read-only mapped 16×16 surface and are copied before release.

Each v3 DROP_FILES owns a surface containing a length word and an independent
serialized copy of the shell-owned path list. The producer unmaps its writable
mapping before enqueueing. Existing kernel channel attachment rules
(`proc/channel.c:channel_send`, `proc/surface.c:surface_attachment`) accept only
surface grants and cap the receiver at PROT_READ; regular file descriptors cannot
cross this boundary. USER validates SURFACE_INFO, maps read-only, copies the
counted bytes, unmaps and closes the transferred descriptor before constructing
HDROP. The sender closes on successful send or queue teardown. A subsequent drag
cannot replace an earlier queued drop's bytes. No kernel policy or ABI changes.

Integration review (2026-10-24): rechecked the Microsoft Shell_NotifyIcon and
IShellLink::SetHotkey sources linked above. Retain G12 input messages 83/84
and append G18 at 85–88; retain the self-contained link codec while adding
the validated hotkey at byte 36. Language and application tray icons coexist.

The combined production-gate idle test also checks shutdown suspension. Preserve
the existing shutdown deadline contract when merging G10: saver polling and
animation supply deadlines only outside a shutdown phase. The [WM_SYSCOMMAND
reference](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-syscommand)
defines screen-saver and monitor-power commands; `screen-saver.md` already
lists session shutdown among suppression conditions. The merged scheduler
must not let that suspended service impose periodic Busy-panel wakeups.

## Shell links and special folders

Expected behavior is based on Microsoft's [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links), [IShellLink::SetHotkey](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-sethotkey), [IShellLink::GetHotkey](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-gethotkey), and [CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl) documentation.

Shell links preserve launch metadata, including their shortcut key, through
IPersistFile Save and Load. The shortcut key's low byte is a virtual key; its
high byte holds Shift, Control, Alt and extended-key flags. Zero removes the
shortcut key. Unknown flag bits, a modifier without a virtual key, and bits
outside the 16-bit key encoding are invalid in CiukiOS. Failed loads preserve
the existing object, and failed setters preserve the previous key.

CIUKLNK3 keeps its existing 40-byte header and five counted UTF-8 fields. The
formerly reserved word at byte 36 now stores this validated 16-bit hotkey;
the upper 16 bits remain zero. Existing links with a zero reserved word keep
working. Both the desktop and IShellLink writer use the same encoding. This
is CiukiOS's existing link format, not Microsoft's MS-SHLLINK file format.

CSIDL_RECENT (8) identifies the directory of recent-document shortcuts;
CSIDL_SENDTO (9) identifies the directory of user Send To items. CiukiOS's
single-user Windows 98 layout maps them to `C:\WINDOWS\Recent` and
`C:\WINDOWS\SendTo`, respectively. A/W folder APIs return the same paths;
the existing create flag creates those directories. New registry hives seed
matching Recent and SendTo values in Explorer Shell Folders and User Shell
Folders. Existing persistent hives retain their user changes. Returning a
Recent folder does not itself insert documents or implement SHAddToRecentDocs.

Large temporary encoding and file buffers in the touched IShellLink methods
use checked heap allocations so every touched SDK C file compiles with the
4 KiB frame limit.

## Shortcut launch and persistence

The Microsoft [Shell Links contract](https://learn.microsoft.com/en-us/windows/win32/shell/links)
records target, arguments, working directory, show command, icon location and
hotkey independently. Activating the link uses its saved initial show command.
[STARTUPINFO](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/ns-processthreadsapi-startupinfoa)
with `STARTF_USESHOWWINDOW` supplies the first ShowWindow state. The existing
native shell helper passed only target/arguments/cwd to a native spawn and lost
this state. G18 passes a validated private `CIUKI_SHELL_SHOW=1`, `3`, or `7`
environment handoff into the initial PE startup. The personality converts it
into normal process parameters only when no explicit Win32 startup record is
present. Subsequent CreateProcess startup data takes precedence, even if the
record does not set STARTF_USESHOWWINDOW. USER applies
those parameters to the first ShowWindow call and SW_SHOWDEFAULT.

The shortcut sheet edits the cached record and submits persistence to the
existing sleeping shortcut worker. The input thread performs no disk writes.
A successful same-directory temporary-file rename replaces the shortcut;
failures before replacement retain the prior file and produce a visible error.
The existing durable writer also checks the replacement file's fsync result.
The worker validates
all fields before writing and rescans after completion. Repair is explicit:
the user replaces Target and Start in in the sheet, preserving arguments,
hotkey, icon and Run mode. Automatic object-ID tracking after a move is not
claimed; no unrelated executable is selected by name.

[Microsoft's resource format](https://learn.microsoft.com/en-us/windows/win32/menurc/resource-file-formats)
stores icon DIB XOR pixels followed by the monochrome AND mask.
The shell decodes bounded classic ICO images with 1/4/8/24/32-bit BI_RGB DIBs,
selects the nearest suitable size, and publishes 16/32 pixel ARGB snapshots.
[About Icons](https://learn.microsoft.com/en-us/windows/win32/menurc/about-icons)
describes choosing the image matching display size and depth. Unsupported PNG
or compressed DIB entries retain the Tango executable fallback. The exact Ciuki
identity assets are unchanged. Cached pixels are copied to a main-thread
snapshot before rendering; no decoder or file I/O runs in paint.

## Shortcut property sheet and Programs menu

The G18 shortcut sheet edits the persisted target, arguments, working folder,
shortcut key, initial show command, icon path and icon index. OK saves and closes;
Apply saves without closing; Cancel leaves the source unchanged. Change Icon
focuses the icon path/index controls. Find Target opens the containing folder.
Repair Target explicitly saves the edited absolute target; the shell never guesses
an executable by scanning unrelated directories. Save requests run on the existing
shortcut worker, and errors are reported by its completion path.

This follows Microsoft's [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
contract for the working directory, arguments, show command, icon and hotkey.
[IShellLink::SetHotkey](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishelllinka-sethotkey)
stores a virtual key in the low byte and HOTKEYF modifiers in the high byte.
The sheet captures Ctrl/Alt/Shift combinations; a bare printable key is assigned
Ctrl+Alt so ordinary typing does not launch applications. Desktop and Programs
links participate; repeats do not repeatedly launch a shortcut.

The Programs menu projects installed shortcut source paths beneath
both the active profile's Programs directory and the shared
`/Windows/Start Menu/Programs` directory into nested submenus. Each submenu identifies its
full folder path, so identical folder names at different levels stay separate.
The native Accessories, System Tools and Games menus also include installed
links in the corresponding folders. Other inventory roots remain direct Programs
entries. Discovery remains bounded by the existing 64-link worker snapshot.
The separate Programs window provides access when a menu exceeds screen height.
A displayed menu retains its link snapshot until dismissed, so an installer
cannot reorder a visible item onto another target before the next click.

The Windows 98 Resource Kit, chapter 6, “Configuring the Active Desktop”
(`wrkc06_2.htm`, “Customizing the Programs Menu”), describes the Programs menu
as cascading program groups and applications, with folders alphabetically
arranged initially. The implementation preserves the native catalogue order,
then sorts each installed portion with folders first and alphabetic names.
The local read-only kit was consulted; no Resource Kit content is redistributed.
