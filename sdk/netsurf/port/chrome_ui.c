/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: see chrome_ui.h. */
#include <stdio.h>
#include <string.h>
#include "chrome_ui.h"
#include "l10n.h"

const int ciuki_chrome_buttons[10] = { BACK, FORWARD, RELOAD, STOP, HOME, BOOKMARK, LIBRARY, NEW_TAB, NEW_WINDOW, WALLPAPER };

/* the rows the toolkit shows must outlive the widget */
static struct du_item tab_items[CIUKI_TABS_MAX];
static char tab_label[CIUKI_TABS_MAX][CIUKI_TAB_TITLE];
static const char *tab_text[CIUKI_TABS_MAX];
static struct du_item suggestion_items[CIUKI_SUGGEST_MAX];
static char suggestion_label[CIUKI_SUGGEST_MAX][CIUKI_SUGGEST_URL + CIUKI_SUGGEST_TITLE + 4];
static char suggestion_url[CIUKI_SUGGEST_MAX][CIUKI_SUGGEST_URL];

void ciuki_chrome_ui_build(struct du_ui *ui)
{
	const char *labels[] = { N_("Back"), N_("Forward"), N_("Reload"), N_("Stop"), N_("Home"),
		N_("Bookmark"), N_("Library"), N_("New tab"), N_("New window"), N_("Wallpaper") };
	const char *icons[] = { "actions/go-previous", "actions/go-next", "actions/view-refresh",
		"actions/process-stop", "actions/go-home", "actions/bookmark-new", "places/folder", "actions/tab-new",
		"actions/document-new", "preferences-desktop-wallpaper" };
	struct du_widget *w;

	w = du_add(ui, DU_TABS, TABS, (struct du_rect){ 0 }, "");
	w->closable_tab_width = CIUKI_CHROME_TAB_MAX_W;	/* closable browser tabs (libdeskui widgets.c) */
	for (unsigned i = 0; i < sizeof(ciuki_chrome_buttons) / sizeof(*ciuki_chrome_buttons); i++) {
		w = du_add(ui, DU_TOOLBUTTON, ciuki_chrome_buttons[i], (struct du_rect){ 0 }, "");
		/* icon-only buttons like IE5's compact bar; the name is the tooltip */
		snprintf(w->tip, sizeof(w->tip), "%s", _(labels[i]));
		w->icon = du_icon_argb(icons[i], 22);
		w->icon_size = 22;
	}
	/* an editable combo: typing filters the suggestions, Enter opens the typed address */
	w = du_add(ui, DU_COMBO, URL, (struct du_rect){ 0 }, "");
	w->editable = 1;
	w->suggestions = 2;
	w->value = -1;
	du_add(ui, DU_STATUS, STATUS, (struct du_rect){ 0 }, _("Ready"));
	du_add(ui, DU_BUTTON, POPUP_ALLOW, (struct du_rect){ 0 }, _("Allow pop-up"))->hidden = 1;
}

void ciuki_chrome_ui_layout(struct du_ui *ui, int w, int h, int tabs_shown, int allow_visible)
{
	int top = tabs_shown ? CIUKI_CHROME_TABS_H : 0, status = 22;
	struct du_widget *tabs = du_get(ui, TABS);
	struct du_widget *allow = du_get(ui, POPUP_ALLOW);
	int url_x;

	tabs->hidden = !tabs_shown;
	tabs->box = (struct du_rect){ 0, 0, w, CIUKI_CHROME_TABS_H };
	for (unsigned i = 0; i < sizeof(ciuki_chrome_buttons) / sizeof(*ciuki_chrome_buttons); i++)
		du_get(ui, ciuki_chrome_buttons[i])->box = (struct du_rect){ 4 + (int) i * 30, top + 4, 28, 28 };
	url_x = 8 + (int) (sizeof(ciuki_chrome_buttons) / sizeof(*ciuki_chrome_buttons)) * 30;
	du_get(ui, URL)->box = (struct du_rect){ url_x, top + 6, w - url_x - 6, 24 };
	du_get(ui, STATUS)->box = (struct du_rect){ 0, h - status, w, status };
	if (allow) {
		allow->box = (struct du_rect){ w - 142, h - status, 140, status };
		allow->hidden = !allow_visible;
		if (allow_visible)
			du_get(ui, STATUS)->box.w -= 144;
	}
}

void ciuki_chrome_ui_set_tabs(struct du_ui *ui, const struct ciuki_tabs *tabs)
{
	struct du_widget *w = du_get(ui, TABS);
	for (unsigned i = 0; i < tabs->count; i++) {
		ciuki_tab_label(&tabs->tab[i], _("New tab"), tab_label[i], sizeof(tab_label[i]));
		tab_text[i] = tab_label[i];
		/* dimmed title and icon: the page is not loaded */
		tab_items[i] = (struct du_item){ .text = { tab_label[i] }, .icon16 = tabs->tab[i].has_icon ? tabs->tab[i].icon : NULL, .ghost = tabs->tab[i].unloaded };
	}
	w->items = tab_items;
	w->count = tabs->count;
	w->active = tabs->active;
	du_invalidate(ui, w->box);
}

void ciuki_chrome_ui_set_suggestions(struct du_ui *ui, const struct ciuki_suggestion *s, unsigned count)
{
	struct du_widget *w = du_get(ui, URL);
	if (count > CIUKI_SUGGEST_MAX)
		count = CIUKI_SUGGEST_MAX;
	du_combo_drop(ui, w, 0);
	for (unsigned i = 0; i < count; i++) {
		ciuki_suggestion_label(&s[i], suggestion_label[i], sizeof(suggestion_label[i]));
		snprintf(suggestion_url[i], sizeof(suggestion_url[i]), "%s", s[i].url);
		suggestion_items[i] = (struct du_item){ .text = { suggestion_label[i] } };
	}
	du_combo_set(w, suggestion_items, count, -1);
	if (count)
		du_combo_drop(ui, w, 1);
}

const char *ciuki_chrome_ui_suggestion_url(unsigned index)
{
	return index < CIUKI_SUGGEST_MAX ? suggestion_url[index] : "";
}

/* ---- the Library panel -------------------------------------------------------
 * One form dialog: a tab control (Bookmarks, History, Downloads) whose page
 * holds the search field, the list and the command buttons. The controls sit in
 * the dialog's caller slots 4... */
enum { S_TABS = 4, S_SEARCH_LABEL, S_SEARCH, S_LIST, S_OPEN, S_OPEN_TAB, S_REMOVE, S_CLEAR, S_FOLDER, S_EMPTY, S_COUNT,
       S_ADD, S_NEW_FOLDER, S_RENAME,
       /* round 3: move and sort bookmarks, delete a downloaded file */
       S_CUT, S_PASTE, S_SORT_NAME, S_SORT_ADDRESS, S_DELETE_FILE };

static int library_can_paste;	/* something was cut and not yet pasted (ciuki_chrome_ui_library_set_cut) */

static struct du_item library_items[CIUKI_LIBRARY_MAX];
static struct du_item library_pages[CIUKI_LIB_PAGES];

static struct du_widget *slot(struct du_ui *ui, unsigned s)
{
	return &ui->dialog.items[s];
}

static const struct ciuki_library_row *selected_row(const struct du_ui *ui, const struct ciuki_library *lib)
{
	const struct du_widget *list = &ui->dialog.items[S_LIST];
	return list->count && list->active < lib->count ? &lib->row[list->active] : NULL;
}

static void set_label(struct du_ui *ui, unsigned s, const char *text)
{
	snprintf(slot(ui, s)->text, sizeof(slot(ui, s)->text), "%s", text);
}

static void library_labels(struct du_ui *ui, const struct ciuki_library *lib)
{
	const struct ciuki_library_row *r = selected_row(ui, lib);
	const char *remove;

	set_label(ui, S_OPEN, _("&Open"));
	set_label(ui, S_OPEN_TAB, _("Open in new &tab"));
	set_label(ui, S_ADD, _("&Add this page"));
	set_label(ui, S_NEW_FOLDER, _("New &folder"));
	set_label(ui, S_RENAME, _("Re&name"));
	set_label(ui, S_CUT, _("C&ut"));
	set_label(ui, S_PASTE, _("&Paste"));
	set_label(ui, S_SORT_NAME, _("Sort by na&me"));
	set_label(ui, S_SORT_ADDRESS, _("Sort by a&ddress"));
	set_label(ui, S_DELETE_FILE, _("&Delete file"));
	if (lib->page == CIUKI_LIB_BOOKMARKS)
		remove = r && r->folder ? _("&Remove folder") : _("&Remove bookmark");
	else if (lib->page == CIUKI_LIB_HISTORY)
		remove = _("&Forget page");
	else
		remove = r && ciuki_download_live(r->state) ? _("&Cancel download") : _("&Remove from list");
	set_label(ui, S_REMOVE, remove);
	set_label(ui, S_CLEAR, _("&Clear list"));
	set_label(ui, S_FOLDER, _("Show in &folder"));
}

void ciuki_chrome_ui_library_sync(struct du_ui *ui, const struct ciuki_library *lib)
{
	const struct ciuki_library_row *r = selected_row(ui, lib);
	int saved = r && lib->page == CIUKI_LIB_DOWNLOADS && r->state == CIUKI_DL_SAVED && r->url[0];
	unsigned finished = 0;

	for (unsigned i = 0; i < lib->count; i++)
		finished += lib->page == CIUKI_LIB_DOWNLOADS && !ciuki_download_live(lib->row[i].state);
	library_labels(ui, lib);
	slot(ui, S_OPEN)->disabled = lib->page == CIUKI_LIB_DOWNLOADS ? !saved : !r || r->folder;
	slot(ui, S_OPEN_TAB)->disabled = !r || r->folder;
	slot(ui, S_FOLDER)->disabled = !saved;
	slot(ui, S_REMOVE)->disabled = !r;
	slot(ui, S_RENAME)->disabled = !r;
	slot(ui, S_CUT)->disabled = !r;
	slot(ui, S_PASTE)->disabled = !library_can_paste;
	slot(ui, S_SORT_NAME)->disabled = lib->count < 2;
	slot(ui, S_SORT_ADDRESS)->disabled = lib->count < 2;
	slot(ui, S_DELETE_FILE)->disabled = !saved;
	slot(ui, S_ADD)->disabled = 0;
	slot(ui, S_NEW_FOLDER)->disabled = 0;
	slot(ui, S_CLEAR)->disabled = !finished;
	du_invalidate(ui, ui->dialog.box);
}

/* a column wide enough for its header and its widest sample, in the language shown */
static int column_for(const char *header, const char *a, const char *b, const char *c)
{
	int width = du_label_width(header);
	const char *sample[] = { a, b, c };

	for (unsigned i = 0; i < 3; i++)
		if (sample[i] && du_label_width(sample[i]) > width)
			width = du_label_width(sample[i]);
	return width + 24;
}

static void library_columns(struct du_widget *list, enum ciuki_library_page page)
{
	int body = list->box.w - 18;		/* the scroll bar */

	list->column_count = page == CIUKI_LIB_BOOKMARKS ? 2 : page == CIUKI_LIB_HISTORY ? 3 : 4;
	if (page == CIUKI_LIB_BOOKMARKS) {
		list->columns[0] = (struct du_column){ _("Name"), body * 2 / 5, 0 };
		list->columns[1] = (struct du_column){ _("Address"), body - body * 2 / 5, 0 };
	} else if (page == CIUKI_LIB_HISTORY) {
		char latest[CIUKI_LIBRARY_CELL];
		snprintf(latest, sizeof(latest), "%s 23:59", _("Yesterday"));
		int when = column_for(_("Last visited"), latest, "2026-11-18", NULL);
		list->columns[0] = (struct du_column){ _("Name"), (body - when) * 2 / 5, 0 };
		list->columns[1] = (struct du_column){ _("Address"), body - when - (body - when) * 2 / 5, 0 };
		list->columns[2] = (struct du_column){ _("Last visited"), when, 0 };
	} else {
		char running[CIUKI_LIBRARY_CELL];
		snprintf(running, sizeof(running), "%s 100%%", ciuki_download_state_name(CIUKI_DL_RUNNING));
		int status = column_for(_("Status"), running, ciuki_download_state_name(CIUKI_DL_READY),
				ciuki_download_state_name(CIUKI_DL_CANCELLED));
		char widest[CIUKI_LIBRARY_CELL];
		ciuki_library_size(1073000000ull, widest, sizeof(widest));	/* 1023.2 MB */
		int size = column_for(_("Size"), widest, NULL, NULL);
		int name = (body - status - size) / 2;
		list->columns[0] = (struct du_column){ _("Name"), name, 0 };
		list->columns[1] = (struct du_column){ _("Status"), status, 0 };
		list->columns[2] = (struct du_column){ _("Size"), size, 1 };
		list->columns[3] = (struct du_column){ _("Saved to"), body - status - size - name, 0 };
	}
}

void ciuki_chrome_ui_library_fill(struct du_ui *ui, struct ciuki_library *lib, uint64_t now, int tz, unsigned select)
{
	struct du_widget *list = slot(ui, S_LIST), *empty = slot(ui, S_EMPTY), *count = slot(ui, S_COUNT);
	struct du_widget *buttons[] = { slot(ui, S_OPEN), slot(ui, S_OPEN_TAB), slot(ui, S_ADD), slot(ui, S_NEW_FOLDER),
		slot(ui, S_RENAME), slot(ui, S_REMOVE), slot(ui, S_CLEAR), slot(ui, S_FOLDER),
		slot(ui, S_CUT), slot(ui, S_PASTE), slot(ui, S_SORT_NAME), slot(ui, S_SORT_ADDRESS), slot(ui, S_DELETE_FILE) };
	int shown[13], x = slot(ui, S_OPEN)->box.x, y = slot(ui, S_OPEN)->box.y, w = slot(ui, S_OPEN)->box.w;
	unsigned i, n = lib->count, entries = 0;
	int searching = lib->query[0] != 0;
	const uint32_t *folder_icon = du_icon_argb("places/folder", 16), *page_icon = du_icon_argb("mimetypes/text-html", 16);

	ciuki_library_format(lib, now, tz);
	for (i = 0; i < n; i++) {
		const struct ciuki_library_row *r = &lib->row[i];

		library_items[i] = (struct du_item){ 0 };
		if (lib->page == CIUKI_LIB_BOOKMARKS) {
			library_items[i].text[0] = lib->name[i];
			library_items[i].text[1] = r->url;
			library_items[i].icon16 = r->folder ? folder_icon : page_icon;
			entries += !r->folder;
		} else if (lib->page == CIUKI_LIB_HISTORY) {
			library_items[i].text[0] = lib->name[i];
			library_items[i].text[1] = r->url;
			library_items[i].text[2] = lib->cell[i][0];
		} else {
			library_items[i].text[0] = lib->name[i];
			library_items[i].text[1] = lib->cell[i][0];
			library_items[i].text[2] = lib->cell[i][1];
			library_items[i].text[3] = r->url;
		}
	}
	slot(ui, S_TABS)->active = lib->page;
	library_columns(list, lib->page);
	if (select >= n)
		select = n ? n - 1 : 0;
	if (n)
		library_items[select].selected = 1;
	list->items = library_items;
	list->count = n;
	list->active = select;
	list->scroll = 0;
	if (n)
		du_list_ensure(list, select);

	/* the buttons of the page, stacked from the top of the column */
	shown[0] = 1;						/* Open */
	shown[1] = lib->page != CIUKI_LIB_DOWNLOADS;		/* Open in new tab */
	shown[2] = lib->page == CIUKI_LIB_BOOKMARKS;		/* Add this page */
	shown[3] = lib->page == CIUKI_LIB_BOOKMARKS;		/* New folder */
	shown[4] = lib->page == CIUKI_LIB_BOOKMARKS;		/* Rename */
	shown[5] = 1;						/* Remove / Forget / Cancel */
	shown[6] = lib->page == CIUKI_LIB_DOWNLOADS;		/* Clear list */
	shown[7] = lib->page == CIUKI_LIB_DOWNLOADS;		/* Show in folder */
	shown[8] = shown[9] = shown[10] = shown[11] = lib->page == CIUKI_LIB_BOOKMARKS;	/* Cut, Paste, the two sorts */
	shown[12] = lib->page == CIUKI_LIB_DOWNLOADS;		/* Delete file */
	/* Show in folder sits second on the Downloads page, after Open; Delete file follows Remove from list */
	if (lib->page == CIUKI_LIB_DOWNLOADS) {
		struct du_widget *order[] = { buttons[0], buttons[7], buttons[5], buttons[12], buttons[6] };
		for (i = 0; i < 13; i++)
			buttons[i]->hidden = 1;
		for (i = 0; i < 5; i++) {
			order[i]->hidden = 0;
			order[i]->box = (struct du_rect){ x, y, w, 24 };
			y += 30;
		}
	} else {
		/* Remove is the last button of the bookmarks page, after Cut, Paste and the sorts */
		struct du_widget *order[] = { buttons[0], buttons[1], buttons[2], buttons[3], buttons[4], buttons[8], buttons[9],
			buttons[10], buttons[11], buttons[5], buttons[6], buttons[7], buttons[12] };
		int order_shown[] = { shown[0], shown[1], shown[2], shown[3], shown[4], shown[8], shown[9],
			shown[10], shown[11], shown[5], shown[6], shown[7], shown[12] };
		for (i = 0; i < 13; i++) {
			order[i]->hidden = !order_shown[i];
			if (order_shown[i]) {
				order[i]->box = (struct du_rect){ x, y, w, 24 };
				y += 30;
			}
		}
	}
	/* the rows of the bookmark tree can be dragged: onto a folder, or before an address */
	list->file_drag = lib->page == CIUKI_LIB_BOOKMARKS ? DU_FILE_DRAG_INTERNAL : 0;
	ciuki_chrome_ui_library_sync(ui, lib);

	empty->hidden = n != 0;
	if (!n) {
		const char *message = lib->page == CIUKI_LIB_BOOKMARKS ?
				(searching ? _("No bookmark matches your search.") : _("No bookmarks yet. Press the Bookmark button to add this page.")) :
			lib->page == CIUKI_LIB_HISTORY ?
				(searching ? _("No page in your history matches your search.") : _("No history yet. The pages you visit appear here.")) :
				(searching ? _("No download matches your search.") : _("No downloads yet."));
		snprintf(empty->text, sizeof(empty->text), "%s", message);
	}
	if (lib->page == CIUKI_LIB_BOOKMARKS)
		snprintf(count->text, sizeof(count->text), P_("%u bookmark", "%u bookmarks", entries), entries);
	else if (lib->page == CIUKI_LIB_HISTORY)
		snprintf(count->text, sizeof(count->text), P_("%u page", "%u pages", n), n);
	else
		snprintf(count->text, sizeof(count->text), P_("%u download", "%u downloads", n), n);
	if (lib->skipped) {
		size_t used = strlen(count->text);
		snprintf(count->text + used, sizeof(count->text) - used, _(" (the first %u are shown; type to narrow)"), (unsigned) CIUKI_LIBRARY_MAX);
	}
	du_invalidate(ui, ui->dialog.box);
}

int ciuki_chrome_ui_library_open(struct du_ui *ui, struct ciuki_library *lib, uint64_t now, int tz)
{
	const char *const close[] = { _("Close") };
	struct du_dialog *d;
	struct du_widget *w;
	int bw, tabs_h, list_x = 22, list_w, buttons_x, list_h;

	if (ui->dialog.kind)
		return -1;
	library_pages[CIUKI_LIB_BOOKMARKS] = (struct du_item){ .text = { _("Bookmarks") } };
	library_pages[CIUKI_LIB_HISTORY] = (struct du_item){ .text = { _("History") } };
	library_pages[CIUKI_LIB_DOWNLOADS] = (struct du_item){ .text = { _("Downloads") } };
	du_form_dialog(ui, LIBRARY_DIALOG, _("Library"), "", 640, 440, close, 1, 0);
	d = &ui->dialog;
	bw = d->box.w;
	tabs_h = d->box.h - 24 - 35 - 12;
	buttons_x = bw - 22 - 132;
	list_w = buttons_x - list_x - 10;
	list_h = tabs_h - 62 - 34;

	w = du_property_control(ui, S_TABS, DU_TABS, LIB_TABS, (struct du_rect){ 10, 4, bw - 20, tabs_h }, "");
	w->items = library_pages;
	w->count = CIUKI_LIB_PAGES;
	w->active = lib->page;
	du_property_control(ui, S_SEARCH_LABEL, DU_LABEL, LIB_SEARCH_LABEL, (struct du_rect){ list_x, 34, 70, 22 }, _("&Search:"));
	w = du_property_control(ui, S_SEARCH, DU_EDIT, LIB_SEARCH, (struct du_rect){ list_x + 70, 31, bw - 22 - list_x - 70, 24 }, lib->query);
	w->text_limit = CIUKI_LIBRARY_QUERY;
	w->cursor = strlen(w->text);
	w->anchor = w->cursor;
	slot(ui, S_SEARCH_LABEL)->buddy = LIB_SEARCH;
	w = du_property_control(ui, S_LIST, DU_LISTVIEW, LIB_LIST, (struct du_rect){ list_x, 62, list_w, list_h }, "");
	w->view = DU_DETAILS;
	w->focus_rect = 1;
	w->inactive_selection = 1;	/* the row stays marked while the search field has the focus */
	w->list_options = 0;
	du_property_control(ui, S_OPEN, DU_BUTTON, LIB_OPEN, (struct du_rect){ buttons_x, 62, 132, 24 }, "");
	du_property_control(ui, S_OPEN_TAB, DU_BUTTON, LIB_OPEN_TAB, (struct du_rect){ buttons_x, 92, 132, 24 }, "");
	du_property_control(ui, S_REMOVE, DU_BUTTON, LIB_REMOVE, (struct du_rect){ buttons_x, 122, 132, 24 }, "");
	du_property_control(ui, S_CLEAR, DU_BUTTON, LIB_CLEAR, (struct du_rect){ buttons_x, 152, 132, 24 }, "");
	du_property_control(ui, S_FOLDER, DU_BUTTON, LIB_FOLDER, (struct du_rect){ buttons_x, 182, 132, 24 }, "");
	du_property_control(ui, S_ADD, DU_BUTTON, LIB_ADD, (struct du_rect){ buttons_x, 212, 132, 24 }, "");
	du_property_control(ui, S_NEW_FOLDER, DU_BUTTON, LIB_NEW_FOLDER, (struct du_rect){ buttons_x, 242, 132, 24 }, "");
	du_property_control(ui, S_RENAME, DU_BUTTON, LIB_RENAME, (struct du_rect){ buttons_x, 272, 132, 24 }, "");
	du_property_control(ui, S_CUT, DU_BUTTON, LIB_CUT, (struct du_rect){ buttons_x, 302, 132, 24 }, "");
	du_property_control(ui, S_PASTE, DU_BUTTON, LIB_PASTE, (struct du_rect){ buttons_x, 332, 132, 24 }, "");
	du_property_control(ui, S_SORT_NAME, DU_BUTTON, LIB_SORT_NAME, (struct du_rect){ buttons_x, 362, 132, 24 }, "");
	du_property_control(ui, S_SORT_ADDRESS, DU_BUTTON, LIB_SORT_ADDRESS, (struct du_rect){ buttons_x, 392, 132, 24 }, "");
	du_property_control(ui, S_DELETE_FILE, DU_BUTTON, LIB_DELETE_FILE, (struct du_rect){ buttons_x, 422, 132, 24 }, "");
	w = du_property_control(ui, S_EMPTY, DU_LABEL, LIB_EMPTY, (struct du_rect){ list_x + 8, 62 + 26, list_w - 16, 40 }, "");
	w->disabled = 1;			/* secondary ink */
	du_property_control(ui, S_COUNT, DU_LABEL, LIB_COUNT, (struct du_rect){ list_x, 62 + list_h + 8, bw - 44, 18 }, "");
	d->focus = S_SEARCH;
	ciuki_chrome_ui_library_fill(ui, lib, now, tz, 0);
	return 0;
}

int ciuki_chrome_ui_library_row(const struct du_ui *ui)
{
	const struct du_widget *list = &ui->dialog.items[S_LIST];
	return list->count ? (int) list->active : -1;
}

const char *ciuki_chrome_ui_library_query(const struct du_ui *ui)
{
	return ui->dialog.items[S_SEARCH].text;
}

int ciuki_chrome_ui_library_focus(const struct du_ui *ui)
{
	int f = ui->dialog.focus;
	return f == S_SEARCH ? LIB_SEARCH : f == S_LIST ? LIB_LIST : 0;
}

void ciuki_chrome_ui_library_focus_list(struct du_ui *ui)
{
	ui->dialog.focus = S_LIST;
	du_invalidate(ui, ui->dialog.box);
}

void ciuki_chrome_ui_library_set_cut(struct du_ui *ui, const struct ciuki_library *lib, int cut)
{
	library_can_paste = cut != 0;
	if (ui->dialog.id == LIBRARY_DIALOG && ui->dialog.kind)
		ciuki_chrome_ui_library_sync(ui, lib);
}
