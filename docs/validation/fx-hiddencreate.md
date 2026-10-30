# Hidden creation and message-only windows

The V3 CREATE implementation originally focused every window, then USER32
sent a separate hidden PLACE. This exposed a window and focus change before
ShowWindow, including while the window procedure was still being created.

Primary sources:

- [Microsoft Window Features](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#window-visibility):
  CreateWindowEx defaults to hidden unless WS_VISIBLE is supplied.
- [Microsoft ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow):
  show commands distinguish activation from showing without activation.
- [Microsoft SetWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos):
  SWP_SHOWWINDOW shows; SWP_NOACTIVATE preserves activation.
- [Microsoft message-only windows](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#message-only-windows)
  and [CreateWindowEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-createwindowexa):
  HWND_MESSAGE (or an existing message-only parent) creates a window without
  visibility, desktop z-order, top-level enumeration or broadcast reception.
- [Microsoft SetParent](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setparent):
  HWND_MESSAGE changes a window to message-only; a null parent restores the
  desktop relationship without implicitly changing WS_CHILD/WS_POPUP.

Decision: add an explicitly versioned initial-state tail to V3 CREATE, retain
the old packet's shown default, and initialize the desktop's existing hidden
state before configuration, window records and focus handling. Activation
must not turn hidden windows into shown windows. Message-only windows retain
their parent identity in the shared window directory and never publish a
desktop surface. No kernel ABI record changes are needed.

The local Windows 98 Resource Kit HTML was searched for WS_VISIBLE,
ShowWindow and message-only terminology; it has no matching API material.
The API semantics above come from Microsoft's Win32 documentation; this is
host evidence, not a claim of hardware acceptance or historical Win98
availability of HWND_MESSAGE.

Focus-record audit: `desk_focus` validates the target's window and hidden or
minimized state before changing focus and emitting its diagnostic record.
Taskbar and Alt+Tab share `desk_task_visible`, which excludes V3 hidden
state 2. The defect bypassed that protection by first creating state 0;
initializing the state atomically removes the false focus record. The V3
ACTIVATE handler also formerly reset hidden state to 0; it now refuses that
request. USER32 ignores a deferred activation gain after the window has
been hidden, and message-only parents are rejected as focus roots.
