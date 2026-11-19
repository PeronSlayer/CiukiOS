# nsband: black band under the browser tab strip (2026-11-19)

Symptom (trial build 5aa45cc4): in the normal window the tab strip shows and the
toolbar rows (y 22..58 of the canvas) stay black; maximizing shows the controls.

Root cause: `ciuki_chrome_render` (sdk/netsurf/port/chrome.c) asks for a full chrome
repaint with `ui.dirty=3; ui.invalid=strip`, but `du_render` (apps/libdeskui/widgets.c)
paints the regions in `ui.updates[0..update_count)`, and uses `invalid` only when
`update_count` is 0. `tab_show` calls `ciuki_chrome_ui_set_tabs` (a `du_invalidate` of the
tab strip: dirty 3, one update) and then sets `ui.dirty=1`; the stale update stayed, so the
"full" frame repainted the 22 px tab strip alone. A resize (maximize) goes through
`du_resize`, which found `update_count` 0 and painted everything. The partial path also
passed unclipped updates, which could repaint the page area with the face colour.

Fix: the chrome renderer now rewrites `ui.updates` itself: a full repaint is exactly the
chrome strip; a partial one keeps the updates clipped to the strip (none left, no render);
the status strip is one update. No dependency on resize/maximize remains.

Test: `tests/host/netsurf/frontend_test.c` `toolbar_first_frame_checks` (real chrome, real
frame at the 640x480 run size, canvas zeroed first): after set_tabs + dirty=1, with and
without a stale tab-strip update, every toolbar pixel, the address box, the Back and
Wallpaper buttons and the tab strip must be painted. It fails on the old chrome.c
(assertion at the toolbar region) and passes now.

Scroll bars: the green arrows are NetSurf's fbtk page scroll bars (framebuffer resource
bitmaps), not toolkit widgets; the design language (scroll bar 14-16 px, Tango/Ciuki Blue)
is not met there. Not part of this urgent fix; see the report.
