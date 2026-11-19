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

## Round 2: the page scroll bars are the toolkit's

The green arrows were NetSurf's fbtk scroll widgets (frontends/framebuffer/fbtk/scroll.c: bitmap arrow
buttons, a grey well, a hand-drawn thumb, 18 px). Patch `0050-nsband-toolkit-scrollbars.patch` replaces
them: one widget per bar draws and handles arrows, track and thumb through `sdk/netsurf/port/scrollbar.c`,
which calls libdeskui's own `du_sb_draw`, `du_sb_part`, `du_sb_apply`, `du_sb_grab`, `du_sb_drag`
(`apps/libdeskui/widgets.c`), so the 16 px size (design language, section 5 table), theme colours
(both themes: Platinum groove and thumb, Ciuki Blue checker track) and the pressed arrow / page / thumb
states are the toolkit's, not a copy. `fb_furniture_size` is 16 (options.h) and `CIUKI_SCROLLBAR_PX` 16.

Behaviour: arrow = one `page` step of fbtk (100 px); track click = the toolkit's page step; the thumb is
proportional with the toolkit's 8 px minimum and drags with the toolkit's grab offset; a held arrow or track
repeats after 400 ms every 100 ms (the toolkit's REPEAT_FIRST_NS / REPEAT_NEXT_NS), a page repeat stops where
the thumb reaches the pointer; the pointer is grabbed until release. The toolkit's scroll bar has no hover
state (du_sb_draw takes only the pressed part), so none is drawn: reusing it means the same look.

Tests: `scrollbar_test.c` (test_browser2 `test_scrollbar_is_the_toolkits`): frames at 800x700 and 640x480,
vertical and horizontal, every theme, all pressed parts and five thumb states equal du_sb_draw's frame and touch
no pixel outside the bar; part, step, page, drag semantics. `frontend_test.c` `scrollbar_checks`: the real fbtk
window's bars are 16 px and the frame under them equals the toolkit's drawing of their state, also while the up
arrow is held and after release.
