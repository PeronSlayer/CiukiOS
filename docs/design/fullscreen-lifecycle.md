# Fullscreen lifecycle (fx-fslife)

The common display transaction owns the neutral picture between owners. Clear
native mode entry and restore inside the held framebuffer change, as the VBE
path already does. Reusing the current mode needs the same handoff without
programming another mode. Driver families supply mode operations; they do not
decide USER visibility or application activation.

Sources checked before implementation:

- [Microsoft SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel),
  [SetDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setdisplaymode)
  and [RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode):
  cooperative access, physical mode selection and restoration are separate operations.
- [ChangeDisplaySettings](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa):
  CDS_FULLSCREEN is temporary; a null mode restores registry settings.
- [ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow)
  and [WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp):
  keep explicit visibility requests and application activation distinct.
- [OpenGL rendering contexts](https://learn.microsoft.com/en-us/windows/win32/opengl/rendering-contexts)
  and [pixel formats](https://learn.microsoft.com/en-us/windows/win32/opengl/pixel-format-tasks):
  WGL binds the window DC and its selected format; choosing an ICD does not
  authorize presenting an unrendered GDI backing surface as a game frame.
- [Wine 10 USER](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/window.c)
  and [DirectDraw](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/ddraw/ddraw.c)
  provide implementation comparisons, not a substitute for Windows 98 measurements.
- [VESA VBE 3.0](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
  function 4F02h: preserving display memory leaves clearing to the caller.

The Windows 98 Resource Kit, chapter 10, `wrkc10_6.htm` (VCACHE) and
`wrkc10_7.htm` (protected-mode file systems), describes a dynamic shared cache,
read-ahead and VFAT lazy writes. Chapter 26 `wrkc26_4.htm` describes path/name
caches and contiguous allocation. The licensed local text was consulted in
place; none is redistributed here. CiukiOS already has shared verified FAT
runs, bounded checkpoints and shared-cache read-ahead. Attribute load costs
per file before changing these policies or memory limits.
Chapter 28 `wrkc28_8.htm` describes the universal graphics driver/minidriver
split; this change keeps presentation policy in the common layers.

USER must not time out an offscreen CDS carrier into a fabricated GDI frame.
Real DC damage still drives GDI menus. A full-screen window with a selected
GL pixel format waits for its renderer, including when a GDI retry was pending;
its DC is not rebound to the GDI primary buffer. A hidden drawable with no
visible application peer retains exclusive presentation until it returns or
releases the mode. Existing foreign-topmost and system-dialog rules remain.

Diagnostics use monotonic `now_ms` on mode, lease, first-frame, presentation,
composition and USER show records. File-load records account small reads and
seeks by object/PID in four-second intervals and at close (or caller change),
with bytes, positions, cache/chain work, CPU/block time and waits. Intervals
are deltas; sum their sequence numbers, do not treat them as cumulative totals.
The existing 10-second first-frame contract in `f5-presenter-display.md`
remains; a slow renderer must be measured against it after removing the
synthetic GDI frame. Windows 98 load-time parity requires machine evidence.

[id Software's startup console](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_syscon.c)
explicitly calls ShowWindow(SW_SHOWDEFAULT), UpdateWindow and SetForegroundWindow.
[WinMain](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_main.c)
later hides it when viewlog is disabled. A hidden CREATE followed by a show
record is therefore insufficient evidence that the window manager invented
visibility. Preserve SW_HIDE and explicit show requests; do not special-case
the console class. The black transition is a project presentation policy;
the APIs do not promise an application's first-frame deadline or load time.
