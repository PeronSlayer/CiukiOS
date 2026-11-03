# fx-os-metaview: render document and clipboard diagrams

- **Written:** 2026-11-04 01:00 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-os-metaview`, branch `wt/fx-os-metaview` from `wt/beta-img16` (`1a66f0be7`).
- **Source:** the lead-commissioned desktop-OS gap audit `build/codex/os-gap-audit.md` (main tree), item 10, reproduced below as the scope. Recheck each piece of evidence in your worktree before acting on it. Follow Windows 98 behaviour; the Windows 98 Resource Kit text is readable at `/home/peronslayer/Desktop/CiukiOS/build/rskt` (read-only, never copied into tracked files).

## Audit item 10: render document and clipboard diagrams

**Inventory rows:** AX-2 (WMF/EMF rendering portion), CB-8, AX-10. **Verified state:** substantive partial.

**Evidence:** `apps/wordpad/image.c:37` returns ENOTSUP for WMF, EMF and PICT. `apps/accessories/clipbrd_main.c:43` produces a metafile header summary; `:78` uses that instead of pixels. `tests/host/desktop/clipboard_viewer_test.c:54` explicitly tests summaries and disabled formats. `tests/host/desktop/wordpad_image_test.c:1` covers raster picture codecs. `docs/design/wordpad.md:232` and `docs/design/system-clipboard.md:219` retain these limits. Later `fx-clipview-report.md:21` explicitly says native playback is still missing. Win32 playback already exists in `sdk/win32/gdi32/metafile.c:1`; importing its format handling does not by itself expose it to native clients.

**Implement:** provide one bounded native WMF/EMF playback path usable by both WordPad and Clipboard Viewer, reusing the existing GDI record handling where suitable. Render dimensions, mapping modes, text, basic vector records, clipping and embedded DIBs; preserve original bytes during document/CLP save. Add a meaningful palette preview in Clipboard Viewer. Keep unsupported records explicit and non-destructive. PICT and OLE activation remain outside this scope.

**Windows behavior/source:** [PlayMetaFile](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-playmetafile), [PlayEnhMetaFile](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-playenhmetafile), and [METAFILEPICT](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-metafilepict) define playback and clipboard extents. Resource Kit's WordPad/Clipboard Viewer component records (`wrkappd_3.htm`) establish the accessory context.

**Host tests:** independent expected-pixel vector/text/DIB diagrams, anisotropic extents, clipping and palette fixtures; malformed/unknown records with bounded allocations. Publish the same metafile from a Win32 fixture, view it natively, paste it into WordPad and CLP-save/reload without changing its bytes. Extend clipboard-viewer and WordPad image/application suites.

**Size:** L. **Files/ownership:** `apps/wordpad/image.c`, `image.h`, document picture adapter, `apps/accessories/clipbrd_main.c`, a shared native playback module, `sdk/win32/gdi32/metafile.c` if factoring is required, relevant image/viewer tests. Consolidate both native consumers under this owner. No WordPad export, new tab-alignment UI or OLE engine is bundled here.

## Rules

Those of `launch-codex.sh`. Host tests only, one at a time, `nice -n 19`; run the focused tests that prove the change rather than whole-repository suites (owner instruction 2026-11-03: the workstation is shared). The report goes to `build/codex/fx-os-metaview-report.md`.
