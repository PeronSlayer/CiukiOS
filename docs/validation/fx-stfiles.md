# Files and DOS self-test corrections

Research checked on 2026-12-02 before implementation. This lane uses host
evidence; the hardware checks still require an integrated image.

The read-only Windows 98 Resource Kit, Appendix G (`wrkappg_1.htm`, lines
12–44), specifies Ctrl-drag for copy, Ctrl+Shift-drag for shortcuts,
Ctrl-double-click for a separate folder window and Shift-Close for parents.
Keep these operations and their file/lifecycle witnesses. A pointer must land
inside the actual item hit area, rather than a row's unused whitespace.

Primary sources and resulting implementation decisions:

- [Microsoft Shell drag and drop](https://learn.microsoft.com/en-us/windows/win32/shell/dragdrop)
  and [right-button drag](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/mmc/using-right-button-drag-and-drop):
  retain actual pointer delivery, modifier effects and the right-drop menu.
  Activate the owned test window before resolving its points; never send
  pointer input through a covering unrelated window.
- [Microsoft message queues](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-messages-and-message-queues)
  and [WaitForInputIdle](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-waitforinputidle):
  observe a real first paint for every window, including subsequent windows
  on a V3 connection. A transport's first launch paint is not every window's
  first paint. Keep the existing quiet-period and responsiveness requirements.
- [Microsoft GetDiskFreeSpaceEx](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdiskfreespaceexa)
  and [volume information](https://learn.microsoft.com/en-us/windows/win32/fileio/obtaining-volume-information):
  fixed-drive and already mounted ISO capacity/free space come from the
  mounted-volume cache before publishing Computer rows. ISO capacity and zero
  free space are held by `iso_space`; this is not a request to mount a disc.
  Warm their own drive icons on the Files worker before the first Computer
  listing. Empty drives, USB and floppy probes stay deferred. A cold custom
  icon may delay that listing while the rest of the window remains responsive.
  Resource Kit chapter 10 (`wrkc10_9.htm`, lines 289–293) distinguishes the
  extended space API from the older 2 GiB-limited API; retain 64-bit totals.
- [Microsoft folder picker](https://learn.microsoft.com/en-us/windows/win32/shell/folder-id):
  honor the caller's initial selection. The initial path was compared with
  enumerated names using case-sensitive comparisons despite FAT's case-insensitive
  lookup. A host replay of Copy To with a differently cased current path
  reproduces a copy into the wrong folder. Match initial path components
  case-insensitively and retain the tree-based Copy To/Move To recipes.
  [Microsoft naming rules](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
  and Resource Kit chapter 10 (`wrkc10_7.htm`) support that case policy.
- [Microsoft WinExec](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-winexec):
  executable and arguments are distinct launch inputs. Files' headless ZIP
  command must accept the desktop transport option without treating it as
  an archive or starting a GUI. ZIP tests explicitly choose the built-in
  compressed-folder namespace; a user's archive association remains valid.
- Resource Kit chapter 25 and [FreeCOM's command loop](https://github.com/FDOS/freecom/blob/master/shell/command.c)
  describe the DOS shell's command/prompt boundary. This is a Windows 98 DOS
  session model, not NTVDM.
  An observed EXEC that blocks for its first key has started even when its
  parent shell does not announce prompt state. The silent-shell unknown-command
  failure remains applicable at shell level.

Detailed per-check evidence, verification commands, and outstanding integration
work are recorded in `build/codex/stfiles-report.md`.
