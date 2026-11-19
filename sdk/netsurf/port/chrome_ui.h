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
#include "library.h"

/* widget ids */
enum { BACK=1,FORWARD,RELOAD,STOP,BOOKMARK,URL,STATUS,HOME,WALLPAPER,NEW_WINDOW=10,OPEN=20,
       FILE_PICKER,NOTICE,SAVE_DOWNLOAD,DOWNLOAD_PROGRESS,SAVED_DOWNLOAD,PICTURE_WALLPAPER,
       POPUP_ALLOW=40,PROXY_USER,PROXY_PASSWORD,
       TABS=60,NEW_TAB,LIBRARY,
       /* the Library panel: dialog and its controls (fx-browser2-ui) */
       LIBRARY_DIALOG=70,LIB_TABS,LIB_SEARCH_LABEL,LIB_SEARCH,LIB_LIST,LIB_OPEN,LIB_OPEN_TAB,LIB_REMOVE,
       LIB_CLEAR,LIB_FOLDER,LIB_EMPTY,LIB_COUNT,LIB_ADD,LIB_NEW_FOLDER,LIB_RENAME,
       /* dialogs the Library opens: a name to type, a deletion to confirm */
       LIB_NAME_DIALOG,LIB_CONFIRM_DIALOG,
       /* round 3: Cut, Paste, the two sorts, Delete file; the confirmation of a file deletion */
       LIB_CUT,LIB_PASTE,LIB_SORT_NAME,LIB_SORT_ADDRESS,LIB_DELETE_FILE,LIB_DELETE_DIALOG };

#define CIUKI_CHROME_TABS_H (DU_TAB_H + 2)	/* the tab strip */
#define CIUKI_CHROME_TAB_MAX_W 200	/* the widest tab; they shrink to fit */
#define CIUKI_CHROME_TOOLBAR_H 36
#define CIUKI_CHROME_TOP(tabs) (CIUKI_CHROME_TOOLBAR_H + ((tabs) ? CIUKI_CHROME_TABS_H : 0))

/** Buttons of the toolbar, left to right. */
extern const int ciuki_chrome_buttons[10];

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

/** Open the Library panel (a form dialog with a Close button) on \a lib's
 *  page, with the rows of \a lib; the caller then sets dialog.changed /
 *  on_key / sheet_ctx. \a now and \a tz (seconds east of UTC) format times.
 *  Returns 0, or -1 when a dialog is already open. */
int ciuki_chrome_ui_library_open(struct du_ui *ui, struct ciuki_library *lib, uint64_t now, int tz);
/** Show \a lib's rows (after the caller refilled it for another page or
 *  search text): tab, list, buttons, empty message and count follow. Row
 *  \a select (clamped) is selected. */
void ciuki_chrome_ui_library_fill(struct du_ui *ui, struct ciuki_library *lib, uint64_t now, int tz,
		unsigned select);
/** Enable the buttons for the selected row (call when the selection changes):
 *  Open needs an address or a saved file, Rename a bookmark, Remove names what it
 *  removes (or cancels, for a download in progress). */
void ciuki_chrome_ui_library_sync(struct du_ui *ui, const struct ciuki_library *lib);
/** Tell the panel that a bookmark was cut (\a cut != 0) and waits for Paste, or that it was pasted
 *  or the cut was dropped; the Paste button follows. */
void ciuki_chrome_ui_library_set_cut(struct du_ui *ui, const struct ciuki_library *lib, int cut);
/** The selected row of the list, or -1 when it is empty. */
int ciuki_chrome_ui_library_row(const struct du_ui *ui);
/** The id (LIB_SEARCH, LIB_LIST) of the control with the focus, 0 for any other. */
int ciuki_chrome_ui_library_focus(const struct du_ui *ui);
/** Move the focus to the list (Down from the search field). */
void ciuki_chrome_ui_library_focus_list(struct du_ui *ui);
/** The search text typed in the panel. */
const char *ciuki_chrome_ui_library_query(const struct du_ui *ui);
#endif
