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

## Round 2: startup and load accounting

Keep the application's explicit console show request and the existing 10-second
first-frame deadline. The exclusive-primary GDI/DirectDraw implementation belongs
to fx-hlaccel round 2; this lane must not build a competing present path.

The licensed Windows 98 Resource Kit, chapter 10 (File System Management, VFAT
and VCACHE) and chapter 26 (disk performance), describes a shared, dynamically
sized cache and filesystem read-ahead. It does not specify a map-load deadline
or an exact FAT checkpoint algorithm. Keep the existing verified FAT runs,
checkpoints and memory limits. [Quake III's archive reader](https://github.com/id-Software/Quake-III-Arena/blob/master/code/qcommon/unzip.c)
performs many small reads and seeks. A warm sequential stream must not rescan
the same resident read-ahead window on every tiny read: remember how far the
planner examined, refill at half-window consumption, and discard that advice
on cancellation, seek, pressure or media change. This stores advice only;
demand reads still consult the authoritative shared cache on every access.
Cold reads and every FAT link remain validated by the existing paths.

Per-file interval records alone cannot identify the end of a load whose archive
handles stay open. Add cumulative, process-wide file-call snapshots (all threads,
all file handles), including failed calls and sub-millisecond work, to the
existing once-per-second diagnostic poll. Publish changed totals at four-second
busy windows, after one second without file calls, and at teardown. At idle,
also flush the completed per-file intervals of handles that remain open,
retaining one handle chunk at a time and copying under the namespace lock.
Duplicate handles share one interval; do not drain activity newer than the
snapshot's last completed call. Snapshot
under interrupt exclusion, then format/log with interrupts restored and no VFS
lock. Difference consecutive snapshots to measure a phase; an idle snapshot is
an I/O boundary, not a game-engine map-ready or first-play marker. Correlate with
engine output, loader records, activity CPU/waits and actual presentation.

## Round 3: every successful handoff and idle boundary

[Linux 6.1 i915 fbdev](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/i915/display/intel_fbdev.c)
can keep its existing framebuffer; CiukiOS's `ciuki_i915_fbdev.inc` and
`fbdev_kms_publish` similarly preserve a reused mapping. The common display
service must neutralize a successful KMS handoff too, including a reused
generation. A failed provider bind on an unchanged firmware layout is a
usable software handoff only after the same synchronous black clear. A clear
failure is a refused grant, never success with stale contents.

Startup dialogs may be composed above a GL target. The compositor must omit
pixel-format window backing stores even when another top-level window overlaps
them; untouched screen pixels remain black until a renderer frame. Keep the
existing no-popup wait and retry rules, with no change to the exclusive VRAM
primary implementation owned by fx-hlaccel.

Busy-window and idle publications track completion independently. An idle
boundary after the final busy snapshot still publishes once and drains open
archives even if no subsequent file call completes. Repeated idle polls do
not publish again. Warm read-ahead advice is tested against exact returned
bytes after write, rename, truncate and zero extension through production VFS,
FAT and demand cache; advice never substitutes for those authoritative reads.

The upd13d integration's host fixtures bind the merged display service's `kms`
provider pointer. Their local handoff-case selector is named `use_kms`, so it
cannot shadow that pointer. The fixtures expose their accepted mode inventory
through `query`, which identifies the native-inventory branch in the merged KMS
service; their setters and black-frame assertions remain active. Both
reused-mapping and failed same-layout-bind paths
retain the black-frame assertions, grant/revoke checks and all 22 family models.
The existing restore behavior is consistent with Microsoft's
[RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode)
and [ChangeDisplaySettings](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
contracts, rechecked for this integration. The rename changes only the fixtures.
