# Text accessibility review follow-up

The follow-up to committed `b13fac91a` addresses the three P2 findings in
`fx-os-textaccess-review-0441.md`. The original directive, including both
subparts, remains the acceptance scope.

## Research and implementation decisions

- Microsoft [CHOOSEFONTA](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-choosefonta)
  returns selected family, style and point size. Windows 98 Resource Kit,
  chapter 11, `wrkc11_3.htm`, “How Windows 98 Loads Fonts” and “How Windows 98
  Matches Fonts”, describes registry font registrations and actual installed
  font matching. Preserve the installed-font catalog and supported metrics;
  move discovery and the initial face open to an isolated background job,
  started after a submitted first frame. Adopt its result on the UI thread.
  Keep the existing editor and service desktop messages while discovery waits.
- Windows 98 Resource Kit, Appendix H, `wrkapph_5.htm`, “Using Magnifier”,
  distinguishes mouse, keyboard focus and text editing focus. WordPad's
  document is an application-drawn canvas, so provide a toolkit callback for
  its logical document caret. Apply the toolkit's existing focus, overlay,
  widget visibility and transport rules, and clip to the document viewport.
- Microsoft [About Carets](https://learn.microsoft.com/en-us/windows/win32/menurc/about-carets)
  specifies focus ownership and client coordinates. Microsoft
  [Window Regions](https://learn.microsoft.com/en-us/windows/win32/gdi/window-regions)
  describes visible-region clipping. USER's painting implementation already
  intersects every ancestor client and the root backing surface. Apply those
  same intersections before publishing a caret to Magnifier; publish an empty
  rectangle for complete clipping and the visible intersection for partial
  clipping. Preserve unchanged-packet suppression.

The Resource Kit sections were read in the owner's read-only extracted book;
no book text or media is copied into this repository. Verification commands,
red/green evidence and integration limits are recorded in
`build/codex/fx-os-textaccess2-report.md`.
