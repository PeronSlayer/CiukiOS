/* SPDX-License-Identifier: MIT
 * fx-cpia: navigation metadata. Persistence belongs to the existing applets.
 * Bilingual setting-name index is generated from the owning page controls.
 */
#include "../desktop/utf8_match.h"
#include "setting_search.h"
struct cp_topic { int page; const char *description; };
/* Navigation aliases reuse their owner's transaction, handlers and tabs. */
static int taxonomy_page(const struct cp_app *a)
{
    if(a->page==CP_SYSTEM && a->system_tab==4) return CP_PERFORMANCE;
    if(a->page==CP_ACCESS && a->ac_view==AC_V_WIZARD) return CP_ACCESS_WIZARD;
    return a->page;
}
const char *cp_window_title(const struct cp_app *a)
{
    int page=taxonomy_page(a);
    switch(page) {
    case CP_DISPLAY: case CP_ADAPTER: return _("Display Properties");
    case CP_MOUSE: return _("Mouse Properties");
    case CP_KEYBOARD: return _("Keyboard Properties");
    case CP_SYSTEM: return _("System Properties");
    case CP_PASSWORDS: return _("Passwords Properties");   /* fx-areafix-life2: Windows 98 Control Panel > Passwords */
    case CP_DATETIME: return D_("desktop","Date and Time"); /* l10n-ignore: shared desktop catalog, marked in l10n_shared.inc */
    default: return page>=0 && page<CP_PAGES ? _(page_labels[page]) : _("Control Panel");
    }
}
static const struct cp_topic cp_topics[] = {
    {CP_DISPLAY,N_("Background, colors and screen setup.")},
    {CP_TASKBAR,N_("Taskbar and Start menu choices.")},
    {CP_DESKTOP_THEMES,N_("Choose or save a complete theme.")},
    {CP_VISUAL_EFFECTS,N_("Animation, text smoothing and icons.")},
    {CP_FONTS,N_("Install and preview typefaces.")},
    {CP_PRINTERS_PAGE,N_("Printers, jobs and default printer.")},
    {CP_SOUNDS,N_("Event sounds and volume.")},
    {CP_MULTIMEDIA,N_("Audio devices, MIDI and SoundFonts.")},
    {CP_MOUSE,N_("Buttons, motion and pointers.")},
    {CP_KEYBOARD,N_("Layouts, repeat speed and caret.")},
    {CP_JOYSTICK,N_("Test and calibrate controllers.")},
    {CP_PCCARD,N_("Sockets, cards and safe removal.")},
    {CP_ACCESS,N_("Tools for seeing, hearing and input.")},
    {CP_DATETIME,N_("Clock, time zone and synchronization.")},
    {CP_REGIONAL,N_("Language and regional formats.")},
    {CP_DESKTOP_WEB,N_("Web pages shown on the desktop.")},
    {CP_INTERNET,N_("Browser, privacy and desktop Web.")},
    {CP_NETWORK,N_("Adapters, addressing and sharing.")},
    {CP_MODEMS,N_("Modem devices and connections.")},
    {CP_TELEPHONY,N_("Locations and dialing rules.")},
    {CP_POWER,N_("Energy use, battery and sleep.")},
    {CP_AUTOPLAY,N_("Removable media and AutoPlay.")},
    {CP_ADDHW,N_("Find and install hardware.")},
    {CP_UNINSTALL,N_("Programs and system components.")},
    {CP_USERS,N_("Accounts, passwords and permissions.")},
    {CP_NOTIFICATIONS,N_("Alerts, sounds and quiet time.")},
    {CP_SYSTEM,N_("System information and maintenance.")},
    {CP_DEVICES,N_("Device status, resources and drivers.")},
    {CP_DRIVERS,N_("Installed drivers and resource use.")},
    {CP_PERFORMANCE,N_("Memory, file system and graphics.")},
    {CP_UPDATE,N_("Updates, update packages and history.")},
    {CP_DEFAULT_PROGRAMS,N_("Web, e-mail and music programs.")},
    {CP_ACCESS_WIZARD,N_("Guided accessibility setup.")}
};
struct cp_task { int page, tab; const char *label; };
static const struct cp_task cp_tasks[CP_CATEGORIES][2] = {
    {{CP_DESKTOP_THEMES,0,N_("Change the theme")},{CP_DISPLAY,CP_BACKGROUND,N_("Change the background")}},
    {{CP_MULTIMEDIA,0,N_("Choose audio devices")},{CP_MOUSE,0,N_("Change mouse settings")}},
    {{CP_INTERNET,0,N_("Change Internet options")},{CP_NETWORK,0,N_("Set up a connection")}},
    {{CP_USERS,0,N_("Manage user accounts")},{CP_PASSWORDS,0,N_("Change your password")}},
    {{CP_DATETIME,0,N_("Set the date and time")},{CP_REGIONAL,0,N_("Change language and formats")}},
    {{CP_ACCESS,0,N_("Open accessibility options")},{CP_ACCESS,2,N_("Adjust contrast and magnification")}},
    {{CP_UNINSTALL,0,N_("Remove a program")},{CP_UNINSTALL,1,N_("Add system components")}},
    {{CP_SYSTEM,0,N_("View system information")},{CP_DEVICES,0,N_("Manage hardware devices")}}
};
static const char *taxonomy_description(int page)
{
    for(unsigned i=0;i<sizeof(cp_topics)/sizeof(*cp_topics);i++)
        if(cp_topics[i].page==page) return _(cp_topics[i].description);
    return "";
}
static int taxonomy_contains(const char *text,const char *query,size_t n)
{
    for(size_t at=0;text[at];) {
        if(ciuki_match_prefix(text+at,query,n)) return 1;
        (void)ciuki_match_next(text,&at);
    }
    return 0;
}
/* All query words must occur, in either language, in this topic's index.
 * Matching folds Latin case without depending on the session's locale. */
static int taxonomy_matches(const struct cp_applet *topic,const char *query)
{
    while(*query) {
        while(*query==' ')query++;
        size_t n=0;while(query[n] && query[n]!=' ')n++;
        if(!n) break;
        int found=taxonomy_contains(topic->label,query,n) ||
            taxonomy_contains(D_("desktop",topic->label),query,n) ||
            taxonomy_contains(taxonomy_description(topic->page),query,n);
        for(unsigned i=0;!found && i<sizeof(cp_setting_search)/sizeof(*cp_setting_search);i++)
            if(cp_setting_search[i].page==topic->page) found=taxonomy_contains(cp_setting_search[i].names,query,n);
        if(!found) return 0;
        query+=n;
    }
    return 1;
}
static void taxonomy_task(struct cp_app *a,int task)
{
    const struct cp_task *t=&cp_tasks[a->category][task];
    cp_open(a,t->page);
    if(a->page!=t->page) return; /* An outstanding save may defer navigation. */
    if(t->page==CP_DISPLAY) a->display_tab=t->tab;
    if(t->page==CP_ACCESS) a->ac_tab=t->tab;
    if(t->page==CP_UNINSTALL) a->setup_tab=(unsigned)t->tab;
    build(a);
}
/* Local navigation links use the toolkit's focusable/captured canvas rather
 * than a push-button face. Keep hit targets as wide as their icon and text. */
static void taxonomy_link_event(struct cp_app *a,const struct du_event *e)
{
    struct du_widget *w=du_get(a->ui,e->id);
    if(a->page!=CP_HOME || !w || w->hidden || w->disabled) return;
    int activate=e->type==DU_EV_ACTIVATE ||
        (e->type==DU_EV_KEY && !(e->modifiers&(DU_CTRL|DU_ALT)) &&
         (e->key==DU_KEY_ENTER || e->key==DU_KEY_SPACE));
    if(e->type==DU_EV_POINTER) {
        int inside=du_contains(w->box,e->x,e->y);
        if(e->index==DU_POINTER_DOWN && e->key==1) w->pressed=1;
        if(e->index==DU_POINTER_UP && e->key==1) {
            activate=w->pressed && inside;w->pressed=0;
        }
        if(e->index==DU_POINTER_CANCEL) w->pressed=0;
        w->hot=(uint8_t)(e->index!=DU_POINTER_CANCEL && inside);
        du_invalidate(a->ui,w->box);
    }
    if(activate) taxonomy_task(a,e->id-CP_HOME_TASK0);
}
static void taxonomy_paint(struct cp_app *a)
{
    if(a->page!=CP_HOME) return;
    struct du_ui *u=a->ui;
    for(int i=0;i<2;i++) {
        const struct du_widget *w=du_get(u,CP_HOME_TASK0+i);
        if(!w || w->hidden) continue;
        int x=w->box.x+22,y=w->box.y+(w->box.h-DU_GLYPH_H)/2;
        uint32_t ink=w->disabled ? DU_GRAY : DU_SELECT;
        du_icon_blit(&u->canvas,w->box.x+2,w->box.y+(w->box.h-16)/2,w->icon,16,
                     w->disabled ? DU_ICON_DISABLED : DU_ICON_NORMAL);
        du_text_fit(&u->canvas,x,y,w->box.w-26,w->text,ink);
        if(w->hot && !w->disabled)
            du_hline(&u->canvas,x,y+DU_GLYPH_H,du_text_width(w->text),ink);
        if(du_focused(u)==w->id && u->focused_window) {
            if(desk_theme->focus_style==DESK_FOCUS_RING) du_focus_ring(&u->canvas,w->box);
            else du_dotted(&u->canvas,w->box);
        }
    }
}
/* fx-animfluid round 4: the Home page's icons. A deferred start draws its
 * first frame before the icon files are read: the tiles and the tree keep
 * the same boxes with or without them (fixed gutters), so the icons appear in
 * place one frame later, as Windows fills the Control Panel's icons after
 * its window is up. */
static const uint32_t *taxonomy_icon(const struct cp_app *a,const char *name,unsigned size)
{ return a->startup_pending&(1u<<CP_START_ICONS) ? NULL : du_icon_argb(du_icon_name(name),size); }
static int taxonomy_shown(const struct cp_app *a,const struct cp_applet *topic)
{ return a->search[0] ? taxonomy_matches(topic,a->search) : topic->category==a->category; }
static void taxonomy_icons(struct cp_app *a)
{
    if(a->page!=CP_HOME || !du_get(a->ui,C_APPLETS)) return;
    for(int k=0;k<CP_CATEGORIES;k++) a->category_items[k].icon16=taxonomy_icon(a,cp_categories[k].icon,16);
    unsigned count=0;
    for(unsigned k=0;k<CP_APPLETS;k++) {
        const struct cp_applet *topic=&cp_applets[k];
        if(!taxonomy_shown(a,topic)) continue;
        a->applet_items[count].icon16=taxonomy_icon(a,topic->icon,16);
        a->applet_items[count++].icon32=taxonomy_icon(a,topic->icon,32);
    }
    for(int i=0;i<2;i++) {
        struct du_widget *task=du_get(a->ui,CP_HOME_TASK0+i);
        if(task) task->icon=taxonomy_icon(a,"go-next",16);
    }
    a->ui->dirty=1;
}
static void taxonomy_filter(struct cp_app *a)
{
    struct du_widget *tree=du_get(a->ui,CP_CATEGORY);
    if(tree) {
        tree->selection_external=1;
        tree->active=a->search[0] ? tree->count : (unsigned)a->category;
        for(unsigned k=0;k<tree->count;k++)
            a->category_items[k].selected=!a->search[0] && (int)k==a->category;
    }
    unsigned count=0;
    for(unsigned k=0;k<CP_APPLETS;k++) {
        const struct cp_applet *topic=&cp_applets[k];
        if(!taxonomy_shown(a,topic)) continue;
        a->applet_pages[count]=topic->page;
        a->applet_items[count++]=(struct du_item){.text={D_("desktop",topic->label),taxonomy_description(topic->page)},
            .icon16=taxonomy_icon(a,topic->icon,16),.icon32=taxonomy_icon(a,topic->icon,32)};
    }
    struct du_widget *list=du_get(a->ui,C_APPLETS);
    if(!list) return;
    list->items=a->applet_items;list->count=count;
    list->active=0;list->scroll=list->hscroll=0;
    int y=a->search[0] ? 72 : 158;
    list->box.y=y;list->box.h=(a->building ? CP_HEIGHT : a->ui->canvas.height)-28-y;
    for(int i=0;i<2;i++) du_get(a->ui,CP_HOME_TASK0+i)->hidden=!!a->search[0];
    du_get(a->ui,CP_HOME_DESCRIPTION)->hidden=!!a->search[0];
    text(a,C_HOME_TITLE,a->search[0] ? _("Search results") : D_("desktop",cp_categories[a->category].label));
    snprintf(a->status,sizeof(a->status),count ? P_("%u setting","%u settings",count) : _("No settings match your search."),count);
    text(a,C_STATUS,a->status);
    a->ui->dirty=1;
}
static void taxonomy_home(struct cp_app *a)
{
    for(int k=0;k<CP_CATEGORIES;k++)
        a->category_items[k]=(struct du_item){.text={D_("desktop",cp_categories[k].label)},
            .icon16=taxonomy_icon(a,cp_categories[k].icon,16),.selected=k==a->category};
    struct du_widget *tree=add(a,DU_TREE,CP_CATEGORY,8,8,182,CP_HEIGHT-36,"");
    tree->items=a->category_items;tree->count=CP_CATEGORIES;tree->active=(unsigned)a->category;
    int pane=du_list_text_width(tree,0)+54;
    if(pane<182)pane=182;
    tree->box.w=pane;tree->inactive_selection=1;tree->anchors=DU_ANCHOR_GROW_Y;
    int x=pane+16,width=CP_WIDTH-x-8;
    add(a,DU_HEADER,C_HOME_TITLE,x,8,width,24,a->search[0] ? _("Search results") :
        D_("desktop",cp_categories[a->category].label))->anchors=DU_ANCHOR_GROW_X;
    struct du_widget *label=add(a,DU_LABEL,CP_HOME_SEARCH_LABEL,x,42,64,18,_("&Search:"));
    label->buddy=CP_HOME_SEARCH;
    struct du_widget *edit=add(a,DU_EDIT,CP_HOME_SEARCH,x+72,38,width-72,24,a->search);
    edit->anchors=DU_ANCHOR_GROW_X;edit->text_limit=sizeof(a->search);
    add(a,DU_GROUP,CP_HOME_DESCRIPTION,x,72,width,78,_("Tasks"))->anchors=DU_ANCHOR_GROW_X;
    for(int i=0;i<2;i++) {
        const char *caption=_(cp_tasks[a->category][i].label);
        struct du_widget *task=add(a,DU_CANVAS,CP_HOME_TASK0+i,x+12,90+i*24,du_text_width(caption)+26,22,caption);
        task->icon=taxonomy_icon(a,"go-next",16);task->icon_size=16;
        task->pointer_cursor=DESK_CURSOR_HAND;task->help=caption;
        snprintf(task->tip,sizeof(task->tip),"%s",caption);
        task->hidden=!!a->search[0];
    }
    struct du_widget *list=add(a,DU_LISTVIEW,C_APPLETS,x,158,width,CP_HEIGHT-186,"");
    list->view=DU_TILES;list->anchors=DU_ANCHOR_GROW_X|DU_ANCHOR_GROW_Y;
    taxonomy_filter(a);
}
/* The footer is a label: a literal "&" of an applet name ("Taskbar & Start Menu") is doubled, or it is drawn as a
 * mnemonic underline (upd13 self-test: "Taskbar _Start Menu"). */
static void crumb_part(char *out,size_t cap,const char *in)
{
    size_t n=0;
    for(;*in && n+2<cap;in++) { if(*in=='&') out[n++]='&'; out[n++]=*in; }
    out[n]=0;
}
static void taxonomy_breadcrumb(struct cp_app *a)
{
    int page=taxonomy_page(a),category=a->category;
    if(page==CP_DESKTOP_WEB) category=CP_CAT_CONNECTIONS;
    else for(unsigned k=0;k<CP_APPLETS;k++) if(cp_applets[k].page==page) { category=cp_applets[k].category;break; }
    if(page==CP_DEVICES || page==CP_DRIVERS) category=CP_CAT_SYSTEM;
    if(page==CP_PASSWORDS) category=CP_CAT_ACCOUNTS;
    if(!a->search[0]) a->category=category;
    const char *label=_(page_labels[page]);
    for(unsigned k=0;k<CP_APPLETS;k++) if(cp_applets[k].page==page) { label=D_("desktop",cp_applets[k].label);break; }
    char first[120],second[120];
    crumb_part(first,sizeof(first),page==CP_DESKTOP_WEB ? _("Internet Options") : D_("desktop",cp_categories[category].label));
    crumb_part(second,sizeof(second),page==CP_DESKTOP_WEB ? _("Desktop Web") : label);
    snprintf(a->breadcrumb,sizeof(a->breadcrumb),"%s > %s",first,second);
    /* A completion adopted by cp_tick can rebuild the page before this footer. */
    struct du_widget *crumb=du_get(a->ui,CP_BREADCRUMB);
    if(!crumb) crumb=add(a,DU_LABEL,CP_BREADCRUMB,12,CP_HEIGHT-62,CP_WIDTH-24,14,a->breadcrumb);
    if(crumb) { du_set_text(crumb,a->breadcrumb);crumb->box=(struct du_rect){12,CP_HEIGHT-62,CP_WIDTH-24,14};crumb->anchors=DU_ANCHOR_GROW_X|DU_ANCHOR_BOTTOM; }
    struct du_widget *status=du_get(a->ui,C_STATUS);
    if(status) status->box=(struct du_rect){12,CP_HEIGHT-48,CP_WIDTH-24,14};
    if(page==CP_DESKTOP_WEB) {
        struct du_widget *back=du_get(a->ui,C_BACK);
        if(back) { back->id=CP_INTERNET_PARENT;du_set_text(back,_("Internet Options"));fit(back); }
    }
}
