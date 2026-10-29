# Wallpaper Browse and application commands (fx-shell-gaps3 B)

Research checked on 2026-10-29. This note covers DT-9 only.

## Sources and decision

- Windows 98 Resource Kit, chapter 6, “Using an HTML Page as Wallpaper”,
  local read-only `build/rskt/wrkc06_2.htm`: Display Properties exposes Browse
  on Background and accepts a local or network file. The adjacent Active
  Desktop section describes JPEG and GIF graphics. Chapter 8,
  `wrkc08_5.htm`, describes wallpaper as a user policy/preference.
- Microsoft [SystemParametersInfoA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa):
  `SPI_SETDESKWALLPAPER` changes the wallpaper; `SPIF_UPDATEINIFILE` saves
  to the user profile and `SPIF_SENDCHANGE` broadcasts the change. This is
  API documentation, not evidence of the Windows 98 dialog's exact filters.
- NetSurf upstream [browser_window.h](https://github.com/netsurf-browser/netsurf/blob/master/include/netsurf/browser_window.h)
  and [content.h](https://github.com/netsurf-browser/netsurf/blob/master/include/netsurf/content.h):
  hit testing returns the image object (or main image document), and source
  bytes can be obtained from loaded content. The prepared pinned upstream
  source was also checked: framebuffer click coordinates include scroll;
  `browser_window_get_features` applies the browser scale itself.

CiukiOS keeps its existing five placements and wallpaper renderer. Browse
uses the shared Open dialog with BMP/PNG/JPEG/GIF filters, adds the selected
path without duplicates, and restores the configured external file in the
list on reopening. Apply/OK/Cancel retain Display Properties' existing
semantics. GIF uses the first frame, through the existing bounded stb decoder.
No Active Desktop HTML implementation is implied.

Paint and Image Viewer already expose the required File menu commands.
Their shared writer must use `profile_settings()` instead of the machine
settings file. Paint's generated BMP also belongs to the user's data folder;
a profile folder error must not fall back to machine storage. NetSurf adds
Set as Wallpaper on a picture's context menu, including remote pictures,
using cached image source bytes rather than fetching the URL again. It
stores a durable local picture and invokes the existing Control Panel
wallpaper command, which saves the session user's settings and requests a
desktop reload. Source size stays within the desktop's existing 24 MiB file limit. Two
slots per supported format avoid rewriting the currently selected browser
picture and bound the retained files. The launch remains within the existing
160-byte argument limit; the desktop's authorization gate accepts the same
formats and profile-length paths. Display's private preview path buffers now
match the 256-byte settings path capacity, without an ABI change.

Host evidence and integration work are recorded in
`build/codex/fx-wallbrowse-report.md`; guest and hardware verification belong
to the lead.
