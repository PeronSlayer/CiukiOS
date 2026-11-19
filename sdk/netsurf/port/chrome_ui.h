/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: the browser window's controls in the CiukiOS design
 * language (docs/design/ciukios-design-language.md): a tab strip, the
 * toolbar, an address box with suggestions and the status bar.
 *
 * chrome.c builds the same controls with these functions that the host
 * frame test renders (tests/host/netsurf/chrome_ui_test.c). The module knows
 * the toolkit only (libdeskui), not NetSurf. */
#ifndef CIUKI_NETSURF_CHROME_UI_H
#define CIUKI_NETSURF_CHROME_UI_H
#include "apps/libdeskui/deskui.h"
#include "tabs.h"
#include "suggest.h"

/* widget ids */
enum { BACK=1,FORWARD,RELOAD,STOP,BOOKMARK,URL,STATUS,HOME,WALLPAPER,NEW_WINDOW=10,OPEN=20,
       FILE_PICKER,NOTICE,SAVE_DOWNLOAD,DOWNLOAD_PROGRESS,SAVED_DOWNLOAD,PICTURE_WALLPAPER,
       POPUP_ALLOW=40,PROXY_USER,PROXY_PASSWORD,
       TABS=60,NEW_TAB };

#define CIUKI_CHROME_TABS_H (DU_TAB_H + 2)	/* the tab strip */
#define CIUKI_CHROME_TOOLBAR_H 36
#define CIUKI_CHROME_TOP(tabs) (CIUKI_CHROME_TOOLBAR_H + ((tabs) ? CIUKI_CHROME_TABS_H : 0))

/** Buttons of the toolbar, left to right. */
extern const int ciuki_chrome_buttons[9];

/** Build the tab strip, toolbar buttons, address box and status bar. */
void ciuki_chrome_ui_build(struct du_ui *ui);
/** Place them in a canvas of \a w x \a h; \a allow_visible makes room for the
 *  "Allow pop-up" button in the status bar. */
void ciuki_chrome_ui_layout(struct du_ui *ui, int w, int h, int tabs_shown, int allow_visible);
/** Show \a tabs (a one-tab list hides the strip when \a tabs_shown is 0). */
void ciuki_chrome_ui_set_tabs(struct du_ui *ui, const struct ciuki_tabs *tabs);
/** Fill the address box's drop-down with suggestions for the typed text and
 *  open it; no suggestion closes it. */
void ciuki_chrome_ui_set_suggestions(struct du_ui *ui,
		const struct ciuki_suggestion *s, unsigned count);
/** The address of suggestion \a index of the last set_suggestions. */
const char *ciuki_chrome_ui_suggestion_url(unsigned index);
#endif
