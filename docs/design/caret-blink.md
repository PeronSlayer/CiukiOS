# Caret blink contract

The fx-caretblink directive applies the desktop Keyboard blink interval to every
focused text insertion point. The interval is the time between inversions, not
a complete on/off cycle. Input, caret movement and activation restart visible.
The native setting uses zero for steady; the Win32 API maps that to INFINITE.
Inactive windows have neither a visible caret nor a caret wake deadline.

Primary references consulted before implementation:

- [Microsoft About Carets](https://learn.microsoft.com/en-us/windows/win32/menurc/about-carets):
  queue ownership, activation, visibility and the distinction between blink time
  and a full flash cycle.
- [GetCaretBlinkTime](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getcaretblinktime):
  milliseconds and INFINITE for no blink.
- [SetCaretBlinkTime](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcaretblinktime):
  the user preference is system wide and belongs to the Control Panel.
- [SetCaretPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcaretpos):
  queue ownership and moving a hidden caret.

The audit found main-window-only toolkit deadlines, full-field edit damage,
missing combo/dialog/canvas scheduling, fixed WordPad/serial clocks, and steady
Terminal, Paint, browser, taskbar and password carets. The implementation uses
`src/shared/caret_clock.h` for phase/deadline arithmetic. Render owners supply
their geometry and repaint the caret rectangle. The existing input_settings
broadcast updates main windows, owned tools, browser chrome/content and DOS
owners. Read-only textareas retain their existing navigation caret and now
publish its geometry to the same scheduler. Disabled/hidden controls and
unfocused windows have no active caret deadline.

Custom password painters register only measured mask width and text inset
through the private `du_masked_field` helper. The helper copies neither secrets nor mask strings
into widgets. The toolkit paints their caret after the application
or dialog painter, with the same focus, phase and deadline as ordinary edits.

The DOS window sends the existing owner-bound POLICY record with
`CIUKI_DOSVM_CARET_SYSTEM` and `caret_blink_ms`. Two reserved words become these
fields; record size remains 40 bytes. Zero flags preserve compatibility with
old clients. The VMM applies the preference only to windowed text cursor phase;
guest cursor shape/disable, character blinking and physical fullscreen VGA
remain separate. This is the existing Ciuki VMM DOS session, not NTVDM. No
guest-memory limits or VM architecture change is involved.

Win32 EDIT, RichEdit and authored CreateCaret clients retain the USER caret
service and system-wide preference, with shared phase arithmetic, activation
guards and visible restart on input, ShowCaret and even same-position
SetCaretPos. Native zero maps to Win32 INFINITE.

The secure LOGON_UI is a separate trusted display owner, with no desktop
application channel. Its fields now use the common clock and its renderer
clips blink repainting. It reads the saved machine cursor rate beside its
existing machine keyboard default. Delivering a locked user's live rate to
this trusted domain needs a lead-reviewed LOGON interface; this change does
not add an authority or a private-file dependency to that service. Standalone
Setup likewise owns direct display/input grants, rather than a desktop channel;
its native entry reads the saved machine rate and its bounded loop now ticks
the toolkit, including custom secret fields.

Other sources checked:

- [Microsoft Console Screen Buffers](https://learn.microsoft.com/en-us/windows/console/console-screen-buffers):
  per-buffer cursor position, percentage height and visibility are preserved by
  the desktop's Win32 console painter. This reference concerns Win32 console
  display state, not the architecture of Windows 95/98 DOS sessions.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc05_4.htm` and
  `wrkc31_3.htm`: CursorBlinkRate is a saved desktop preference. No book text or
  private media was copied into the repository.
