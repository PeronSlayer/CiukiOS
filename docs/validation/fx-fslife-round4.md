# Fullscreen lifecycle: Round 4 host acceptance

Round 4 changes tests, not the accepted production policy. A family name and
an independently passing register test do not establish that the lifecycle
test used that model. The replacement boundary must supply the actual model's
VRAM and callbacks to the lifecycle stimuli. Unknown families must fail.

Primary sources checked before implementation:

- [DirectDraw cooperative level](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel),
  [mode set](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setdisplaymode)
  and [restore](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode):
  exclusive ownership and mode restoration belong to the common runtime;
  page changes do not request new display modes.
- [ChangeDisplaySettings](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa),
  [ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow)
  and [WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp):
  preserve explicit application show requests and distinguish activation from
  presentation. A mode request or allocated backing store is not a game frame.
- [id Software's console](https://raw.githubusercontent.com/id-Software/Quake-III-Arena/master/code/win32/win_syscon.c):
  the application explicitly shows and updates its startup console. Test the
  interval after that request, rather than only updates to a hidden window.
- [WGL contexts](https://learn.microsoft.com/en-us/windows/win32/opengl/rendering-context-functions):
  context creation/binding and buffer presentation are distinct boundaries.
- [Quake III's Windows GL initialization](https://raw.githubusercontent.com/id-Software/Quake-III-Arena/master/code/win32/win_glimp.c)
  supplies the contemporary CDS, pixel-format, context and swap sequence.
  Microsoft's current ICD-loading page describes Vista registry/DDI details;
  those details are not used as a Windows 98 contract.
- [Wine 10.0 window management](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/window.c)
  keeps visibility, positioning and exposure separate. The host checks keep
  explicit shows, hidden updates and actual composition as separate work.
- The licensed Windows 98 Resource Kit was read in place at
  `/home/peronslayer/Desktop/CiukiOS/build/rskt`: `wrkc10_6.htm:539`,
  `wrkc10_7.htm:24` and `wrkc26_4.htm:106`. It describes shared caching,
  read-ahead and VFAT name/path caches; it supplies no absolute application
  startup-time promise. No kit text or private application data is reproduced.

Host time bounds are regression budgets for the authored workload. They are
not measured Windows 98 startup or map-load times. The report retains the
integrated image and physical evidence requirements from the previous rounds.

The kernel harness maps the real model's VRAM and presents through that
model's driver callback. USER/desktop use the same selected model: its
rectangle callback produces the full background of each submitted frame,
then mapped uploads add painted details. Uniform installer pages remain
entirely driver-produced. Pixel checks leave those background bytes
untouched before comparing them with the logical frame; a broken driver fill
cannot be hidden by copying the whole image over it. Indexed frames retain
their palette; XRGB's reserved byte is excluded from colour comparisons.
KMS framebuffer reuse is exercised on the production i915 owner/module
model, and VESA on the ported VESA DDX/VBE model. These are H0 boundaries;
the i386 ICD/H1 and physical qualification tiers remain separate.
