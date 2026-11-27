# Kernel review corrections

Research checked on 2026-11-15 before implementation; clock checked with
`date -Is`.

- Microsoft's [FAT specification 1.03](https://www.pcjs.org/documents/papers/microsoft/MS_FAT_OVERVIEW_103-2000-12-06.pdf),
  directory entries and timestamps (pages 23–25), separates attributes from
  file contents. Migration protection must use pristine base entries, not
  attributes supplied by the old private journal. Preserve shipped executable
  and driver files (`COM`, `EXE`, `SYS`), system-attributed files and the boot
  scripts `AUTOEXEC.BAT`/`FDAUTO.BAT` from either base inventory. Do not restore
  removed runtime files or let an old user file replace a newly shipped one.
  Continue migrating changed data and user-added executables; export remains
  a recovery copy of all changed files, including old runtime files.
- The Windows 98 Resource Kit, read-only `build/rskt/wrkc28_5.htm`, IFS
  Manager/VFAT/VCACHE sections, supports keeping file migration on the shared
  protected-mode VFS/cache path. This is a Windows 9x DOS-session model.
- X.Org's [Savage XAA source](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/master/src/savage_xaa.c)
  and [acceleration source](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/master/src/savage_accel.c)
  separate submission from engine synchronization. That upstream policy does
  not override CiukiOS's v1 per-record completion/failure-prefix contract in
  `display-command-semantics.md`. Wait after each record before submitting the
  next, including on queued drivers. Retain batching of requests and driver
  FIFO submission within a record; a wider uncertain suffix needs a separately
  reviewed protocol version.
- Microsoft's [GetKeyboardLayout](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getkeyboardlayout)
  and [ActivateKeyboardLayout](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-activatekeyboardlayout)
  define thread/process locale state. [WM_INPUTLANGCHANGEREQUEST](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-inputlangchangerequest)
  describes focused-window hotkey/taskbar selection. The Windows 98 Resource
  Kit `wrkappa_4.htm`, Using Alternate Keyboards, also distinguishes switching
  the active keyboard from Set as Default. Keep connection-anchor preference
  snapshots and additionally send one window-scoped state snapshot to the
  selected Win32 GUI thread; USER updates all of that thread's windows. Avoid
  duplicate locale/appearance snapshots for its other windows and leave other
  GUI threads alone. Reuse the existing flag and packet layout.

Host evidence, regressions against the original code, decisions and remaining
integration work are recorded in `build/codex/fx-revfix-kernel-report.md`.
