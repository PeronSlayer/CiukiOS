/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: see chrome_ui.h. */
#include <stdio.h>
#include <string.h>
#include "chrome_ui.h"
#include "l10n.h"

const int ciuki_chrome_buttons[9] = { BACK, FORWARD, RELOAD, STOP, HOME, BOOKMARK, NEW_TAB, NEW_WINDOW, WALLPAPER };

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
		N_("Bookmark"), N_("New tab"), N_("New window"), N_("Wallpaper") };
	const char *icons[] = { "actions/go-previous", "actions/go-next", "actions/view-refresh",
		"actions/process-stop", "actions/go-home", "actions/bookmark-new", "actions/tab-new", "actions/document-new",
		"preferences-desktop-wallpaper" };
	struct du_widget *w;

	du_add(ui, DU_TABS, TABS, (struct du_rect){ 0 }, "");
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
		tab_items[i] = (struct du_item){ .text = { tab_label[i] } };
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
