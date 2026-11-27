# Editor text and caret tracking

Research checked 2026-11-04 before implementation:

- [CHOOSEFONT](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-choosefonta): accepted selections carry family, style and point size; Cancel leaves the editor unchanged.
- Windows 98 Resource Kit, Chapter 11, `wrkc11_3.htm`, “How Windows 98 Loads Fonts” and “How Windows 98 Matches Fonts” (owner's read-only `build/rskt`): enumerate installed faces, then match the requested family, size, weight and slant against actual usable faces.
- Windows 98 Resource Kit, Appendix H, `wrkapph_5.htm`, “Using Magnifier”: mouse cursor, keyboard focus and text-editing focus are independent tracking sources. The magnified panel is a display, not an input target.

The existing editor ignores family and size and uses fixed cells; the desktop maps text tracking to the window center. Replace those restrictions with real font advances and a bounded caret channel. Keep UTF-8 byte boundaries and document/printing semantics independent of presentation. Font fallback must report the face actually rendered. Use integer pixel advances for each glyph consistently in painting, selection, hit testing and wrapping; tabs use eight space advances. No shaping or pair kerning is introduced in the plain-text editor.

Caret packets use the existing authenticated connection (and v3 window id plus generation), never a client-supplied process identity. Rectangles are in backing-surface coordinates, clipped before scaling to the displayed client area. Only the focused, visible, live client may publish a caret; focus loss clears it. An explicit hidden rectangle clears the source. Blink and paint suppression do not change the logical active caret. Unchanged rectangles produce no wire traffic. Tracking chooses the most recently changed enabled source; text-only mode never substitutes the window center. Existing magnifier settings and panel avoidance remain in force.

Review follow-up: WordPad supplies its document caret through the optional
`du_ui.text_caret` canvas callback, independent of blink. The toolkit applies
focus, overlay, hidden/disabled and widget clipping rules before using the
existing transport. USER intersects every ancestor client and root surface,
matching its painting bounds. CiukNote starts catalog/settings discovery and
the initial face open in an isolated worker after its first submitted frame,
then adopts metrics on the UI thread while preserving document and undo state.
Open dialogs defer adoption. Missing catalogs retain the bitmap editor without
a retry loop; teardown joins workers before freeing the candidate or UI. See
[review validation decisions](../validation/fx-os-textaccess-review.md).
