/* SPDX-License-Identifier: MIT
 * Welcome to CiukiOS window (fx-bc-ux1, BT-14): the three Welcome items on
 * the left (no Register Now: CiukiOS is free and nothing is registered,
 * fx-noregister), their description or the tour on the right, "Show this screen each time CiukiOS starts" and Close. */
#include "welcome.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

const char *const welcome_item_labels[WELCOME_ITEMS] = {
    N_("&Connect to the Internet"), N_("&Discover CiukiOS"), N_("&Maintain Your Computer")
};
static const char *const item_texts[WELCOME_ITEMS] = {
    N_("Connect to the World Wide Web and the Internet. Internet Properties sets up the connection: a network card "
       "with DHCP or fixed addresses, a dial-up modem or a proxy server, and the browser's home page."),
    N_("Take a tour. Whether or not you are new to CiukiOS, the tour shows the desktop, the Start menu, files and "
       "folders, programs and games, the Internet, and how to keep the computer healthy."),
    N_("Improve your computer's performance. The Maintenance Wizard schedules ScanDisk, Disk Defragmenter and Disk "
       "Cleanup so that programs run faster and the hard disk stays free of errors and unneeded files."),
};
static const char *const tour[WELCOME_TOUR_PAGES][2] = {
    { N_("The desktop"),
      N_("My Computer shows the drives, the Control Panel, the printers and the dial-up connections. My Documents keeps "
         "your files, the Recycle Bin keeps deleted files until you empty it, and Network Neighborhood shows the computers "
         "of your workgroup. Right-click an icon or the desktop to see what you can do with it; Properties on the desktop "
         "changes the background, the screen saver and the appearance.") },
    { N_("The Start menu and the taskbar"),
      N_("Click Start to open Programs, Favorites, Documents, Settings, Find, Help and Run, to log off or to shut down. "
         "Each open window has a button on the taskbar: click it to switch. The Windows key opens Start; Windows+E opens "
         "the Explorer, Windows+F finds files, Windows+R runs a program, Windows+M minimizes all the windows and "
         "Windows+Break shows System Properties.") },
    { N_("Files and folders"),
      N_("Files opens drives and folders; Explore shows the folder tree beside them. Drag files to copy or move them, "
         "right-click for Send To, Cut, Copy, Create Shortcut, Rename and Properties, and press F1 for Help. Deleted "
         "files go to the Recycle Bin, where Restore puts them back.") },
    { N_("Programs and games"),
      N_("Programs > Accessories holds the everyday tools: WordPad, CiukPaint, Calculator and the System Tools. "
         "DOS programs and games run in a window or in CiukiDOS mode, and Windows programs install with their own Setup. "
         "Add/Remove Programs in the Control Panel installs and removes them.") },
    { N_("The Internet and the network"),
      N_("Connect to the Internet through a network card or a modem, then browse the Web with NetSurf. Network "
         "Neighborhood opens the shared folders and printers of the other computers; share your own folders from their "
         "Sharing tab.") },
    { N_("Keeping CiukiOS healthy"),
      N_("The Maintenance Wizard runs ScanDisk, Disk Defragmenter and Disk Cleanup on a schedule. CiukiOS Update, at the "
         "top of the Start menu, installs the signed CiukiOS updates and can restore the previous version. Help on the "
         "Start menu, or F1 in any program, explains every part of CiukiOS.") },
};
unsigned welcome_tour_count(void) { return WELCOME_TOUR_PAGES; }
const char *welcome_tour_title(unsigned i) { return i < WELCOME_TOUR_PAGES ? _(tour[i][0]) : ""; }
const char *welcome_tour_text(unsigned i) { return i < WELCOME_TOUR_PAGES ? _(tour[i][1]) : ""; }

static void hide(struct welcome_app *a, int id, int hidden)
{
    struct du_widget *w = du_get(a->ui, id);
    if (w && w->hidden != !!hidden) { w->hidden = (uint8_t)!!hidden; du_invalidate(a->ui, w->box); }
}
static void set_text(struct welcome_app *a, int id, const char *text)
{
    struct du_widget *w = du_get(a->ui, id);
    if (w && strcmp(w->text, text)) { du_set_text(w, text); du_invalidate(a->ui, w->box); }
}
static void show(struct welcome_app *a)
{
    int tour_page = a->page == WELCOME_TOUR;
    hide(a, WELCOME_BACK, !tour_page); hide(a, WELCOME_NEXT, !tour_page); hide(a, WELCOME_CONTENTS, !tour_page);
    if (tour_page) {
        snprintf(a->text, sizeof(a->text), _("%s (%u of %u)\n\n%s"), welcome_tour_title((unsigned)a->tour), (unsigned)a->tour + 1,
                 welcome_tour_count(), welcome_tour_text((unsigned)a->tour));
        du_get(a->ui, WELCOME_BACK)->disabled = a->tour == 0;
        set_text(a, WELCOME_NEXT, a->tour + 1 < (int)welcome_tour_count() ? _("&Next >") : _("&Finish"));
    } else snprintf(a->text, sizeof(a->text), "%s", a->item >= 0 && a->item < WELCOME_ITEMS ? _(item_texts[a->item]) : "");
    struct du_widget *text = du_get(a->ui, WELCOME_TEXT);
    du_invalidate(a->ui, text->box);
    text->box.h = tour_page ? 206 : 254;   /* the tour buttons sit below it */
    set_text(a, WELCOME_TEXT, a->text);
    du_invalidate(a->ui, (struct du_rect){ 240, 80, 340, 254 });
}
static void launch(struct welcome_app *a, const char *program, const char *argument)
{
    int r = a->host && a->host->launch ? a->host->launch(a->host->ctx, program, argument) : -ENOSYS;
    if (r) du_message(a->ui, WELCOME_D_INFO, _("Welcome to CiukiOS"), _("The program could not be started."), DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
}
void welcome_activate(struct welcome_app *a, enum welcome_item item)
{
    a->item = (int)item;
    switch (item) {
    case WELCOME_ITEM_INTERNET: a->page = WELCOME_HOME; show(a); launch(a, "control", "--panel=internet"); return;
    case WELCOME_ITEM_TOUR: a->page = WELCOME_TOUR; a->tour = 0; show(a); du_focus(a->ui, WELCOME_NEXT); return;
    case WELCOME_ITEM_MAINTAIN: a->page = WELCOME_HOME; show(a); launch(a, "schedtask", "--maintenance"); return;
    default: return;
    }
}
void welcome_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct welcome_app *a = user;
    if ((e->type == DU_EV_KEY && e->key == DU_KEY_ESC) || e->type == DU_EV_CANCEL) {
        a->closing = 1;
        return;
    }
    if (e->type == DU_EV_TICK) {
        /* Windows 98 describes the item under the pointer; the keyboard
         * focus does the same here. Checked four times a second. */
        if (a->page != WELCOME_HOME) return;
        int item = -1;
        for (int i = 0; i < WELCOME_ITEMS && item < 0; i++) if (du_get(u, WELCOME_ITEM_BASE + i)->hot) item = i;
        for (int i = 0; i < WELCOME_ITEMS && item < 0; i++)
            if (u->focus >= 0 && (unsigned)u->focus < u->count && u->widgets[u->focus].id == WELCOME_ITEM_BASE + i) item = i;
        if (item >= 0 && item != a->item) { a->item = item; show(a); }
        return;
    }
    if (e->type == DU_EV_CHANGE && e->id == WELCOME_SHOW) {
        a->show = du_get(u, WELCOME_SHOW)->value;
        int r = a->host && a->host->save_show ? a->host->save_show(a->host->ctx, a->show) : -ENOSYS;
        if (r) du_message(u, WELCOME_D_INFO, _("Welcome to CiukiOS"), _("The setting could not be saved."), DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
        return;
    }
    if (e->type != DU_EV_ACTIVATE) return;
    if (e->id >= WELCOME_ITEM_BASE && e->id < WELCOME_ITEM_BASE + WELCOME_ITEMS) { welcome_activate(a, (enum welcome_item)(e->id - WELCOME_ITEM_BASE)); return; }
    switch (e->id) {
    case WELCOME_BACK: if (a->tour > 0) { a->tour--; show(a); } break;
    case WELCOME_NEXT:
        if (a->tour + 1 < (int)welcome_tour_count()) a->tour++;
        else { a->page = WELCOME_HOME; a->item = WELCOME_ITEM_TOUR; du_focus(u, WELCOME_ITEM_BASE + WELCOME_ITEM_TOUR); }
        show(a); break;
    case WELCOME_CONTENTS: a->page = WELCOME_HOME; a->item = WELCOME_ITEM_TOUR; show(a); break;
    case WELCOME_CLOSE: a->closing = 1; break;
    default: break;
    }
}
void welcome_paint(struct du_ui *u, void *user)
{
    (void)user;
    /* The banner over the items, as the Windows 98 screen's: drawn after the
     * widgets, so the title and the tagline are drawn here too. */
    du_fill(&u->canvas, (struct du_rect){ 0, 0, WELCOME_W, 64 }, desk_theme->accent);
    du_text_font(&u->canvas, desk_theme->font_large, 20, 12, _("Welcome to CiukiOS"), DU_WINDOW);
    du_text(&u->canvas, 20, 42, "Classic computing, one woof at a time.", DU_WINDOW); /* l10n-ignore: the project tagline stays English */
    struct du_widget *w = du_get(u, WELCOME_TEXT);
    if (w && !w->hidden) {
        du_fill(&u->canvas, w->box, DU_WINDOW);
        du_text_wrap(&u->canvas, (struct du_rect){ w->box.x + 8, w->box.y + 8, w->box.w - 16, w->box.h - 16 }, w->text, DU_INK);
    }
}
void welcome_attach(struct welcome_app *a, struct du_ui *u, const struct welcome_host *host)
{
    memset(a, 0, sizeof(*a)); a->ui = u; a->host = host; a->item = WELCOME_ITEM_INTERNET; a->show = 1;
    if (host && host->load) (void)host->load(host->ctx, &a->show);
    struct du_widget *w;
    for (int i = 0; i < WELCOME_ITEMS; i++)
        du_add(u, DU_BUTTON, WELCOME_ITEM_BASE + i, (struct du_rect){ 20, 80 + i * 46, 200, 36 }, _(welcome_item_labels[i]));
    du_add(u, DU_CANVAS, WELCOME_TEXT, (struct du_rect){ 240, 80, 340, 254 }, "")->no_tabstop=1;
    du_add(u, DU_BUTTON, WELCOME_BACK, (struct du_rect){ 252, 298, 96, 28 }, _("< &Back"));
    du_add(u, DU_BUTTON, WELCOME_NEXT, (struct du_rect){ 356, 298, 96, 28 }, _("&Next >"));
    du_add(u, DU_BUTTON, WELCOME_CONTENTS, (struct du_rect){ 460, 298, 108, 28 }, _("&Contents"));
    w = du_add(u, DU_CHECKBOX, WELCOME_SHOW, (struct du_rect){ 20, 354, 420, 24 }, _("&Show this screen each time CiukiOS starts"));
    w->value = a->show;
    w = du_add(u, DU_BUTTON, WELCOME_CLOSE, (struct du_rect){ 500, 352, 80, 28 }, _("Close")); w->def = 1;
    u->event = welcome_event; u->user = a; u->paint = welcome_paint;
    show(a);
    /* fx-uipolish: the keyboard starts on Close, the default button. Enter
     * presses the focused push button (any button becomes the default when it
     * has the focus), so focus on Connect to the Internet opened Internet
     * Properties on Enter. The first item's description stays shown; Tab
     * reaches the items. Win32 makes Enter invoke the default button, a
     * button that takes the focus becomes the default, and the safest
     * choice should be the default (Microsoft Learn, Win32 guidelines for
     * buttons; quoted in docs/validation/fx-uipolish.md). */
    du_focus(u, WELCOME_CLOSE);
    du_timer_start(u, 1, 250000000ull, 1);
}
