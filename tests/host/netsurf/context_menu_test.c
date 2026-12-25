/* SPDX-License-Identifier: MIT
 * fx-nsresponsive: the browser's page context menu (sdk/netsurf/port/context_menu.c)
 * through the real toolkit (libdeskui).
 *
 *   context_menu_test unit                 every hit combination: groups, order, greyed items,
 *                                          separators, unique accelerators (current language)
 *   context_menu_test interact             keyboard and pointer through du_input: the chosen id
 *                                          is emitted, Escape emits nothing, greyed items are skipped
 *   context_menu_test frame <w> <h> <out.xrgb> <page|link-image|text|edge>
 *
 * The language comes from the environment (LC_MESSAGES, CIUKI_LOCALE_DIR). */
#include "../desktop/present_stub.h"
#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "apps/libdeskui/deskui.h"
#include "sdk/netsurf/port/context_menu.h"
#include "sdk/netsurf/port/l10n.h"

static int count_id(const struct du_menu_item *m, unsigned n, int id)
{
	int c = 0;
	for (unsigned i = 0; i < n; i++)
		c += m[i].id == id && !(m[i].flags & DU_ITEM_SEPARATOR);
	return c;
}
static int enabled(const struct du_menu_item *m, unsigned n, int id)
{
	for (unsigned i = 0; i < n; i++)
		if (m[i].id == id && !(m[i].flags & DU_ITEM_SEPARATOR))
			return !(m[i].flags & DU_ITEM_DISABLED);
	return -1;
}
static int position(const struct du_menu_item *m, unsigned n, int id)
{
	for (unsigned i = 0; i < n; i++)
		if (m[i].id == id && !(m[i].flags & DU_ITEM_SEPARATOR))
			return (int) i;
	return -1;
}
static void shape(const struct du_menu_item *m, unsigned n)
{
	unsigned char seen[256] = {0};
	assert(n > 0 && n <= CIUKI_CONTEXT_ITEMS_MAX);
	assert(!(m[0].flags & DU_ITEM_SEPARATOR) && !(m[n - 1].flags & DU_ITEM_SEPARATOR));
	for (unsigned i = 0; i < n; i++) {
		if (m[i].flags & DU_ITEM_SEPARATOR) {
			assert(i && !(m[i - 1].flags & DU_ITEM_SEPARATOR));
			continue;
		}
		assert(ciuki_context_id(m[i].id) && m[i].label && m[i].label[0]);
		const char *amp = strchr(m[i].label, '&');
		assert(amp && amp[1] && amp[1] != '&');		/* one accelerator per item */
		unsigned char key = (unsigned char) tolower((unsigned char) amp[1]);
		if (seen[key])
			fprintf(stderr, "duplicate accelerator '%c': %s\n", key, m[i].label);
		assert(!seen[key]);
		seen[key] = 1;
		assert(count_id(m, n, m[i].id) == 1);
	}
}

static void unit(void)
{
	struct du_menu_item m[CIUKI_CONTEXT_ITEMS_MAX];
	unsigned combos = 0;
	for (unsigned what = 0; what < 16; what++)
		for (unsigned edit = 0; edit < 8; edit++)
			for (unsigned flags = 0; flags < 64; flags++) {
				struct ciuki_context_hit h = { .what = what, .edit = edit, .back = flags & 1, .forward = (flags >> 1) & 1,
					.loading = (flags >> 2) & 1, .wallpaper = (flags >> 3) & 1, .printable = (flags >> 4) & 1,
					.saveable = (flags >> 5) & 1 };
				unsigned n = ciuki_context_menu_build(&h, m);
				shape(m, n);
				combos++;
				if (what & CIUKI_CTX_TEXT) {
					/* the edit control's menu, whatever else is under the pointer */
					assert(n == 8 && position(m, n, CTX_EDIT_UNDO) == 0 && position(m, n, CTX_EDIT_SELECT_ALL) == 7);
					assert(enabled(m, n, CTX_EDIT_CUT) == !!(edit & CIUKI_CTX_CAN_CUT));
					assert(enabled(m, n, CTX_EDIT_DELETE) == !!(edit & CIUKI_CTX_CAN_CUT));
					assert(enabled(m, n, CTX_EDIT_COPY) == !!(edit & CIUKI_CTX_CAN_COPY));
					assert(enabled(m, n, CTX_EDIT_PASTE) == !!(edit & CIUKI_CTX_CAN_PASTE));
					assert(count_id(m, n, CTX_BACK) == 0 && count_id(m, n, CTX_LINK_TAB) == 0);
					continue;
				}
				bool link = what & CIUKI_CTX_LINK, image = what & CIUKI_CTX_IMAGE, selection = what & CIUKI_CTX_SELECTION;
				assert(count_id(m, n, CTX_LINK_TAB) == link && count_id(m, n, CTX_LINK_WINDOW) == link &&
				       count_id(m, n, CTX_LINK_COPY) == link && count_id(m, n, CTX_LINK_SAVE) == link);
				assert(count_id(m, n, CTX_IMAGE_VIEW) == image && count_id(m, n, CTX_IMAGE_COPY) == image &&
				       count_id(m, n, CTX_IMAGE_SAVE) == image && count_id(m, n, CTX_IMAGE_COPY_ADDRESS) == image &&
				       count_id(m, n, CTX_IMAGE_WALLPAPER) == image);
				assert(count_id(m, n, CTX_COPY) == selection);
				if (image)
					assert(enabled(m, n, CTX_IMAGE_WALLPAPER) == h.wallpaper);
				if (link && image)
					assert(position(m, n, CTX_LINK_SAVE) < position(m, n, CTX_IMAGE_VIEW));
				bool page = !link && !image;
				assert(count_id(m, n, CTX_BACK) == page && count_id(m, n, CTX_FORWARD) == page &&
				       count_id(m, n, CTX_RELOAD) == page && count_id(m, n, CTX_STOP) == page &&
				       count_id(m, n, CTX_SAVE_PAGE) == page && count_id(m, n, CTX_PRINT) == page &&
				       count_id(m, n, CTX_VIEW_SOURCE) == page && count_id(m, n, CTX_SELECT_ALL) == page);
				if (page) {
					assert(position(m, n, CTX_BACK) == 0 && position(m, n, CTX_FORWARD) == 1 &&
					       position(m, n, CTX_RELOAD) == 2 && position(m, n, CTX_STOP) == 3);
					assert(enabled(m, n, CTX_BACK) == h.back && enabled(m, n, CTX_FORWARD) == h.forward);
					assert(enabled(m, n, CTX_STOP) == h.loading && enabled(m, n, CTX_RELOAD) == 1);
					assert(enabled(m, n, CTX_PRINT) == h.printable);
					assert(enabled(m, n, CTX_SAVE_PAGE) == h.saveable && enabled(m, n, CTX_VIEW_SOURCE) == h.saveable);
					assert(n == (selection ? 11u : 10u));
				}
			}
	/* Shift+F10 and the Menu key; never with Ctrl or Alt, never F10 alone. */
	assert(ciuki_context_menu_key(DU_KEY_F10, DU_SHIFT) && ciuki_context_menu_key(DU_KEY_MENU, 0));
	assert(ciuki_context_menu_key(DU_KEY_MENU, DU_SHIFT));
	assert(!ciuki_context_menu_key(DU_KEY_F10, 0) && !ciuki_context_menu_key(DU_KEY_F10, DU_SHIFT | DU_CTRL));
	assert(!ciuki_context_menu_key(DU_KEY_MENU, DU_ALT) && !ciuki_context_menu_key(DU_KEY_F5, DU_SHIFT));
	assert(ciuki_context_menu_build(NULL, m) == 0);
	struct ciuki_context_hit page = { .back = 1 };
	ciuki_context_menu_build(&page, m);
	printf("labels %s|%s|%s|%s\n", m[0].label, m[1].label, m[2].label, m[3].label);
	printf("combinations %u\n", combos);
}

static int emitted = -1, events;
static void record(struct du_ui *u, const struct du_event *e, void *p)
{
	(void) u; (void) p;
	if (e->type == DU_EV_ACTIVATE) { emitted = e->id; events++; }
}
static struct du_ui *new_ui(uint32_t **pixels, int w, int h)
{
	*pixels = calloc((size_t) w * h + 1, 4);
	struct du_ui *ui = calloc(1, sizeof(*ui));
	assert(*pixels && ui);
	(*pixels)[(size_t) w * h] = 0x5a5a5a5au;
	for (int i = 0; i < w * h; i++)
		(*pixels)[i] = 0xffffffu;	/* the page under the menu */
	du_init(ui, *pixels, w, h);
	ui->event = record;
	ui->focused_window = 1;
	return ui;
}
static void key(struct du_ui *ui, unsigned code)
{
	struct ciuki_input_event e = { .type = CIUKI_INPUT_KEY, .code = (int32_t) code, .value = 1 };
	du_input(ui, &e);
	e.value = 0;
	du_input(ui, &e);
}
static void interact(void)
{
	uint32_t *pixels;
	struct du_ui *ui = new_ui(&pixels, 640, 480);
	struct du_menu_item m[CIUKI_CONTEXT_ITEMS_MAX];
	/* page menu, Back greyed: highlighted by the arrows as in Windows, but
	 * Enter does not run it and the menu stays open; Forward runs. */
	struct ciuki_context_hit hit = { .forward = 1, .printable = 1, .saveable = 1 };
	unsigned n = ciuki_context_menu_build(&hit, m);
	du_popup(ui, m, n, 100, 100, -1);
	assert(ui->popup);
	key(ui, DU_KEY_DOWN);
	key(ui, DU_KEY_ENTER);
	assert(ui->popup && events == 0);
	key(ui, DU_KEY_DOWN);
	key(ui, DU_KEY_ENTER);
	assert(!ui->popup && events == 1 && emitted == CTX_FORWARD);
	/* Escape closes without a command. */
	du_popup(ui, m, n, 100, 100, -1);
	key(ui, DU_KEY_ESC);
	assert(!ui->popup && events == 1);
	/* Its accelerator chooses an item: Print. */
	du_popup(ui, m, n, 100, 100, -1);
	const char *amp = strchr(m[position(m, n, CTX_PRINT)].label, '&');
	unsigned letter = (unsigned) tolower((unsigned char) amp[1]);
	static const unsigned scan[26] = { 0x1e,0x30,0x2e,0x20,0x12,0x21,0x22,0x23,0x17,0x24,0x25,0x26,0x32,
		0x31,0x18,0x19,0x10,0x13,0x1f,0x14,0x16,0x2f,0x11,0x2d,0x15,0x2c };
	assert(letter >= 'a' && letter <= 'z');
	key(ui, scan[letter - 'a']);
	assert(!ui->popup && events == 2 && emitted == CTX_PRINT);
	/* A click on an item of the link menu: Copy Link Address. */
	struct ciuki_context_hit link = { .what = CIUKI_CTX_LINK };
	n = ciuki_context_menu_build(&link, m);
	du_popup(ui, m, n, 40, 40, -1);
	struct du_rect box = du_menu_box(ui, m, n, 40, 40);
	int row = position(m, n, CTX_LINK_COPY), y = box.y + 3;
	for (int i = 0; i < row; i++)
		y += (m[i].flags & DU_ITEM_SEPARATOR) ? DU_MENU_SEP_H : DU_MENU_ITEM_H;
	y += DU_MENU_ITEM_H / 2;
	struct ciuki_input_event e = { .type = CIUKI_INPUT_MOTION, .value = box.x + box.w / 2, .value2 = y };
	du_input(ui, &e);
	e = (struct ciuki_input_event){ .type = CIUKI_INPUT_BUTTON, .code = 1, .value = 1 };
	du_input(ui, &e);
	e.value = 0;
	du_input(ui, &e);
	assert(!ui->popup && events == 3 && emitted == CTX_LINK_COPY);
	free(ui);
	free(pixels);
}

static void frame(int w, int h, const char *path, const char *name)
{
	uint32_t *pixels;
	struct du_ui *ui = new_ui(&pixels, w, h);
	struct du_menu_item m[CIUKI_CONTEXT_ITEMS_MAX];
	struct ciuki_context_hit hit = { .back = 1, .loading = 1, .printable = 1, .saveable = 1, .what = CIUKI_CTX_SELECTION };
	int x = 120, y = 90;
	if (!strcmp(name, "link-image"))
		hit = (struct ciuki_context_hit){ .what = CIUKI_CTX_LINK | CIUKI_CTX_IMAGE, .wallpaper = 1 };
	else if (!strcmp(name, "text"))
		hit = (struct ciuki_context_hit){ .what = CIUKI_CTX_TEXT, .edit = CIUKI_CTX_CAN_PASTE | CIUKI_CTX_CAN_COPY };
	else if (!strcmp(name, "edge")) {	/* opened at the bottom right corner: it must stay inside */
		x = w - 4;
		y = h - 4;
	} else
		assert(!strcmp(name, "page"));
	unsigned n = ciuki_context_menu_build(&hit, m);
	/* The window without the menu, then with it: the menu changes only its
	 * own box and shadow. */
	du_render(ui);
	uint32_t *before = malloc((size_t) w * h * 4);
	assert(before);
	memcpy(before, pixels, (size_t) w * h * 4);
	du_popup(ui, m, n, x, y, -1);
	ui->menu_opened = 0;
	du_render(ui);
	assert(pixels[(size_t) w * h] == 0x5a5a5a5au);
	struct du_rect box = du_menu_box(ui, m, n, x, y);
	assert(box.x >= 0 && box.y >= 0 && box.x + box.w <= w && box.y + box.h <= h);
	unsigned changed = 0, outside = 0;
	for (int py = 0; py < h; py++)
		for (int px = 0; px < w; px++) {
			bool in = px >= box.x - 4 && px < box.x + box.w + 6 && py >= box.y - 4 && py < box.y + box.h + 6;
			bool differs = (pixels[(size_t) py * w + px] ^ before[(size_t) py * w + px]) & 0xffffffu;
			if (in && differs) changed++;
			if (!in && differs) outside++;
		}
	if (!(changed > (unsigned) (box.w * box.h) / 20 && !outside))
		fprintf(stderr, "box %d %d %d %d changed %u outside %u\n", box.x, box.y, box.w, box.h, changed, outside);
	assert(changed > (unsigned) (box.w * box.h) / 20 && !outside);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(pixels, 4, (size_t) w * h, f) == (size_t) w * h);
	fclose(f);
	printf("box %d %d %d %d items %u\n", box.x, box.y, box.w, box.h, n);
	free(before);
	free(ui);
	free(pixels);
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "unit")) {
		unit();
		puts("context_menu unit ok");
		return 0;
	}
	if (argc == 2 && !strcmp(argv[1], "interact")) {
		interact();
		puts("context_menu interact ok");
		return 0;
	}
	if (argc == 6 && !strcmp(argv[1], "frame")) {
		frame(atoi(argv[2]), atoi(argv[3]), argv[4], argv[5]);
		printf("context_menu frame ok %s\n", argv[5]);
		return 0;
	}
	fprintf(stderr, "usage\n");
	return 2;
}
