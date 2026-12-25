/* SPDX-License-Identifier: MIT
 * fx-bc-fm1 round 2. Included by app.c. Windows 98 Explorer Favorites at
 * every depth, the Favorites and History Explorer Bars, the Links toolbar and
 * the Add Favorite and Organize Favorites dialogs (docs/validation/fx-bc-fm1.md).
 *
 * Favorites subfolders are listed on demand by the scan worker through a
 * side queue (like thumbnails), so a cascade, a bar folder or the Links
 * toolbar never waits on, or cancels, a folder listing. A shown list keeps
 * its cached rows while a fresh listing is read; a changed listing reloads
 * the cascade, popup, bar or toolbar that shows it. The two dialogs act on
 * the user's explicit command and use the VFS directly, as the Copy To and
 * New Shortcut dialogs do. */
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */

enum { BAR_ROOT=1, BAR_ENTRY, BAR_INFO, BAR_DAY, BAR_SITE, BAR_VISIT, BAR_MORE };
enum { D_FAV_ORGANIZE=231, D_FAV_NEWFOLDER, D_FAV_RENAME, D_FAV_MOVE, D_FAV_DELETE, D_FAV_CREATE_IN, D_FAV_ERROR };
enum { OG_LIST=1950, OG_UP, OG_CREATE, OG_RENAME, OG_MOVE, OG_DELETE, OG_PATH, AF_NAME=1970, AF_IN, AF_NOTE };

static void history_open_document(struct files_app *,const char *);
struct files_organize {
    char folder[FM_PATH], selected[FM_NAME];
    struct files_favent *v; unsigned count;
    struct du_item *rows;
    char target[FM_PATH];          /* the item a Rename, Move or Delete acts on */
};

static int64_t files_now(void) { return rb_clock_hook ? rb_clock_hook() : (int64_t)time(NULL); }

/* ---- names ---- */
static void favent_free(struct files_favent *v,unsigned count)
{
    for (unsigned i=0;v && i<count;i++) { free(v[i].name); free(v[i].label); }
    free(v);
}
/* The menu label: no ".lnk", '&' doubled (the Favorites menu shows names
 * literally). */
static char *favorite_label(const char *name,int dir)
{
    size_t n=strlen(name), length=dir?n:n-4, used=0;
    char *label=malloc(2*length+1); if (!label) return NULL;
    for (size_t i=0;i<length;i++) { if (name[i]=='&') label[used++]='&'; label[used++]=name[i]; }
    label[used]=0; return label;
}
static int favorite_entry(const char *name,const struct fm_meta *meta)
{
    size_t n=strlen(name);
    if (!strcmp(name,".") || !strcmp(name,"..") || n>=FM_NAME) return 0;
    const char *lnk=ciuki_reg_suffix(name,".lnk");
    return meta->type==FM_DIR || (meta->type==FM_FILE && lnk && lnk>name);
}
static int favent_order(const void *x,const void *y)
{
    const struct files_favent *a=x,*b=y;
    return a->dir!=b->dir ? b->dir-a->dir : strcasecmp(a->name,b->name);
}
static int favjob_emit(const char *name,const struct fm_meta *meta,void *ctx)
{
    struct files_favjob *j=ctx;
    if (!favorite_entry(name,meta)) return 0;
    if (j->count==FILES_FAVDIR_MAX) { j->truncated=1; return 0; }
    if (j->count==j->capacity) {
        unsigned capacity=j->capacity?j->capacity*2:16;
        struct files_favent *v=realloc(j->v,capacity*sizeof(*v));
        if (!v) { j->truncated=1; return 0; }
        j->v=v; j->capacity=capacity;
    }
    struct files_favent *e=&j->v[j->count];
    e->dir=meta->type==FM_DIR; e->name=strdup(name); e->label=e->name?favorite_label(name,e->dir):NULL;
    if (!e->name || !e->label) { free(e->name); free(e->label); j->truncated=1; return 0; }
    j->count++; return 0;
}
/* Worker side: one folder, folders first and then shortcuts, each by name
 * (the Windows 98 Favorites order). */
static void favjob_run(struct files_favjob *j)
{
    j->error=j->fs.list(j->fs.ctx,j->path,FM_LIST_NAMES_ONLY,favjob_emit,j);
    if (j->count>1) qsort(j->v,j->count,sizeof(*j->v),favent_order);
}
static void favjob_free(struct files_favjob *j)
{
    while (j) { struct files_favjob *next=j->next; favent_free(j->v,j->count); free(j); j=next; }
}

/* Validates a whole typed name for a shortcut file "<name>.lnk" (Windows
 * long file names: 255 bytes here, the VFS limit, and no \ / : * ? " < > |).
 * fx-bc-fm1 round 2: the complete text is checked; it is never cut first. */
static int favorite_name_check(const char *name)
{
    size_t n=strlen(name);
    if (!n) return -EINVAL;
    if (n+4>=FM_NAME) return -ENAMETOOLONG;
    char *file=malloc(n+5); if (!file) return -ENOMEM;
    memcpy(file,name,n); memcpy(file+n,".lnk",5);
    int r=fm_valid_name(name);
    if (!r) r=fm_valid_name(file);
    free(file); return r;
}
static const char *favorite_name_reason(int r)
{
    return r==-ENAMETOOLONG ? _("The name is too long. Type a shorter name.") :
           _("A name cannot be empty, end with a space or a period, or contain any of the following characters:\n\\ / : * ? \" < > |");
}

/* ---- the subfolder cache ---- */
static void favdir_free(struct files_favdir *d) { if (d) { favent_free(d->v,d->count); free(d); } }
static int favdir_find(const struct files_app *a,const char *path)
{
    for (int i=0;i<FILES_FAVDIRS;i++) if (a->favdirs[i] && fm_same_path(a->favdirs[i]->path,path)) return i;
    return -1;
}
static int favorites_links_path(char *out)
{
    char *root=malloc(FM_PATH); if (!root) return -ENOMEM;
    sh_favorites_path(root,FM_PATH); int r=fm_join(out,root,"Links"); free(root); return r;  /* l10n-ignore */
}
static int bar_is_open(const struct files_app *a,const char *path)
{
    for (unsigned i=0;i<a->bar_open_count;i++) if (fm_same_path(a->bar_open[i],path)) return 1;
    return 0;
}
static int fav_slot_shown(const struct files_app *a,unsigned slot)
{
    if (!a->fav_slot_items[slot]) return 0;
    if (!slot) return a->ui->popup==a->fav_slot_items[0];
    return a->ui->cascades>=slot && a->ui->cascade[slot-1].items==a->fav_slot_items[slot];
}
/* A listing that is shown (cascade, popup, open bar folder, Links) stays. */
static int favdir_pinned(const struct files_app *a,int i)
{
    for (unsigned s=0;s<FILES_FAV_SLOTS;s++) if (a->fav_slot_dir[s]==i && fav_slot_shown(a,s)) return 1;
    const struct files_favdir *d=a->favdirs[i];
    if ((a->navigation.hidden&FM_BAR_MASK)==FM_BAR_FAVORITES && bar_is_open(a,d->path)) return 1;
    if (a->navigation.hidden&FM_SHOW_LINKS) {
        char *links=malloc(FM_PATH); int pinned=links && !favorites_links_path(links) && fm_same_path(links,d->path);
        free(links); if (pinned) return 1;
    }
    return 0;
}
/* The cache entry of a folder, created (unloaded) when missing. */
static int favdir_slot(struct files_app *a,const char *path)
{
    int i=favdir_find(a,path);
    if (i<0) {
        for (int k=0;k<FILES_FAVDIRS && i<0;k++) if (!a->favdirs[k]) i=k;
        for (int k=0;k<FILES_FAVDIRS;k++) if (a->favdirs[k] && !favdir_pinned(a,k) && !a->favdirs[k]->requested &&
            (i<0 || (a->favdirs[i] && a->favdirs[k]->used<a->favdirs[i]->used))) i=k;
        if (i<0) return -1;
        struct files_favdir *fresh=calloc(1,sizeof(*fresh));
        if (!fresh) return -1;   /* keep the previous listing on allocation failure */
        favdir_free(a->favdirs[i]);
        for (unsigned s=0;s<FILES_FAV_SLOTS;s++) if (a->fav_slot_dir[s]==i) a->fav_slot_dir[s]=-1;
        a->favdirs[i]=fresh;
        snprintf(a->favdirs[i]->path,FM_PATH,"%s",path);
    }
    a->favdirs[i]->used=++a->favdir_clock;
    return i;
}
static void favdir_request(struct files_app *a,int i)
{
    struct files_worker *w=a->worker;
    if (i<0 || !a->favdirs[i] || a->favdirs[i]->requested || !w || a->favdir_quiet) return;
    struct files_favjob *j=calloc(1,sizeof(*j)); if (!j) return;
    j->fs=a->model.fs; snprintf(j->path,FM_PATH,"%s",a->favdirs[i]->path);
    pthread_mutex_lock(&w->lock);
    struct files_favjob **tail=&w->fav_pending; while (*tail) tail=&(*tail)->next;
    *tail=j; pthread_cond_signal(&w->changed);
    pthread_mutex_unlock(&w->lock);
    a->favdirs[i]->requested=1; a->favorites_pending++;
}
/* Every cached listing is read again when next shown (after Add Favorite,
 * Organize Favorites or Refresh Favorites). */
static void favdirs_stale(struct files_app *a)
{
    for (int i=0;i<FILES_FAVDIRS;i++) if (a->favdirs[i] && !a->favdirs[i]->requested && favdir_pinned(a,i)) favdir_request(a,i);
    for (int i=0;i<FILES_FAVDIRS;i++) if (a->favdirs[i] && !a->favdirs[i]->requested && !favdir_pinned(a,i)) {
        favdir_free(a->favdirs[i]); a->favdirs[i]=NULL;
        for (unsigned s=0;s<FILES_FAV_SLOTS;s++) if (a->fav_slot_dir[s]==i) a->fav_slot_dir[s]=-1;
    }
}
static int favdir_same(const struct files_favdir *d,const struct files_favjob *j)
{
    if (!d->loaded || d->count!=j->count || d->truncated!=j->truncated || d->error!=j->error) return 0;
    for (unsigned i=0;i<j->count;i++) if (d->v[i].dir!=j->v[i].dir || strcmp(d->v[i].name,j->v[i].name)) return 0;
    return 1;
}

/* ---- lists built from a listing ---- */
static const char *const fav_info[]={N_("(Empty)"),N_("(Loading...)")};
/* The items of slot `slot` from listing `dir`, entries from `first`; a folder
 * cascades while another level fits (DU_SUBMENU_DEPTH), else it opens. */
static unsigned fav_items(struct files_app *a,unsigned slot,int dir,unsigned first)
{
    if (!a->fav_slot_items[slot]) {
        a->fav_slot_items[slot]=calloc(FILES_FAVDIR_MAX+2,sizeof(struct du_menu_item));
        if (!a->fav_slot_items[slot]) return 0;
    }
    struct du_menu_item *items=a->fav_slot_items[slot];
    const struct files_favdir *d=dir>=0 ? a->favdirs[dir] : NULL;
    a->fav_slot_dir[slot]=dir; a->fav_slot_first[slot]=first;
    if (!d || !d->loaded) { items[0]=(struct du_menu_item){_(fav_info[1]),0,0,0,DU_ITEM_DISABLED}; return 1; }
    int fit=(a->height-6)/DU_MENU_ITEM_H; unsigned maximum=fit<2?2u:(unsigned)fit, n=0;
    if (maximum>FILES_FAVDIR_MAX) maximum=FILES_FAVDIR_MAX;
    int more=d->truncated;
    for (unsigned k=first;k<d->count;k++) {
        if (n+1>=maximum && k+1<d->count) { more=1; break; }
        items[n++]=(struct du_menu_item){d->v[k].label,FAV_ITEM(slot,k),0,0,d->v[k].dir && slot<DU_SUBMENU_DEPTH?DU_ITEM_SUBMENU:0};
    }
    /* Windows 98 menus scroll past the screen; here the rest opens the folder. */
    if (more) items[n++]=(struct du_menu_item){_("More..."),FAV_ITEM(slot,FAV_MORE_INDEX),0,0,0};
    if (!n) items[n++]=(struct du_menu_item){_(fav_info[0]),0,0,0,DU_ITEM_DISABLED};
    return n;
}
/* The folder a Favorites menu item stands for. */
static int fav_folder_of(const struct files_app *a,int id,char *path)
{
    if (id>=C_FAVORITE_BASE && id<C_FAVORITE_BASE+(int)a->favorite_count && a->favorite_folder[id-C_FAVORITE_BASE]) {
        snprintf(path,FM_PATH,"%s",a->favorite_paths[id-C_FAVORITE_BASE]); return 0;
    }
    if (id<FAV_ITEM_BASE || id>=FAV_ITEM(FILES_FAV_SLOTS,0)) return -ENOENT;
    unsigned slot=(unsigned)(id-FAV_ITEM_BASE)/FAV_ITEM_SPAN, k=(unsigned)(id-FAV_ITEM_BASE)%FAV_ITEM_SPAN;
    int dir=a->fav_slot_dir[slot]; const struct files_favdir *d=dir>=0?a->favdirs[dir]:NULL;
    if (!d || !d->loaded || k>=d->count || !d->v[k].dir) return -ENOENT;
    return fm_join(path,d->path,d->v[k].name);
}
static const struct du_menu_item *favorites_cascade(struct files_app *a,int id,unsigned level,unsigned *count)
{
    *count=0;
    if (level==DU_SUBMENU_PROBE || level+1>=FILES_FAV_SLOTS) return NULL;   /* no accelerators, no I/O */
    char *path=malloc(FM_PATH); if (!path) return NULL;
    if (fav_folder_of(a,id,path)) { free(path); return NULL; }
    int dir=favdir_slot(a,path);
    free(path);
    if (dir<0) {
        /* Open bar folders can pin every cache slot. Keep the folder
         * reachable through its original command instead of an inert arrow. */
        *count=fav_items(a,level+1,-1,0);
        if (*count) a->fav_slot_items[level+1][0]=(struct du_menu_item){_("Open Folder..."),id,0,0,0};
        return *count ? a->fav_slot_items[level+1] : NULL;
    }
    favdir_request(a,dir);   /* shown from the cache meanwhile; re-read each time it opens */
    *count=fav_items(a,level+1,dir,0);
    return *count ? a->fav_slot_items[level+1] : NULL;
}
static void favorite_item(struct files_app *a,int id)
{
    unsigned slot=(unsigned)(id-FAV_ITEM_BASE)/FAV_ITEM_SPAN, k=(unsigned)(id-FAV_ITEM_BASE)%FAV_ITEM_SPAN;
    int dir=slot<FILES_FAV_SLOTS?a->fav_slot_dir[slot]:-1; const struct files_favdir *d=dir>=0?a->favdirs[dir]:NULL;
    if (!d) return;
    char *path=malloc(FM_PATH); if (!path) return;
    if (k==FAV_MORE_INDEX) files_navigate(a,d->path);
    else if (k<d->count && !fm_join(path,d->path,d->v[k].name)) {
        if (d->v[k].dir) files_navigate(a,path);
        else if (a->loading) { a->pending_command=C_FAVORITE_BASE; snprintf(a->pending_favorite,FM_PATH,"%s",path); }
        else favorite_open(a,path);
    }
    free(path);
}

/* ---- the Links toolbar (View > Toolbars > Links): Favorites\Links ---- */
static int links_dir(struct files_app *a,int create)
{
    char *path=malloc(FM_PATH); int i=-1;
    if (path && !favorites_links_path(path)) i=create ? favdir_slot(a,path) : favdir_find(a,path);
    free(path); return i;
}
/* Buttons fit from x to `right`; the rest go to the >> menu (Internet
 * Explorer 5's chevron). Returns the band height. */
static int links_layout(struct files_app *a,int y,int right)
{
    int shown=!!(a->navigation.hidden&FM_SHOW_LINKS);
    W(a,W_LINKS_LABEL)->hidden=W(a,W_BAND4)->hidden=!shown;
    int dir=shown ? links_dir(a,1) : -1;
    const struct files_favdir *d=dir>=0?a->favdirs[dir]:NULL;
    if (shown && dir>=0 && !d->loaded && !d->requested) favdir_request(a,dir);
    a->link_count=d && d->loaded ? d->count : 0; a->link_shown=0;
    W(a,W_LINKS_LABEL)->box=(struct du_rect){6,y+1,36,22};
    int x=44, more_w=24;
    for (unsigned i=0;i<FILES_LINKS;i++) {
        struct du_widget *b=W(a,W_LINK0+(int)i);
        b->hidden=1; b->box=(struct du_rect){0,0,0,0};
        if (!shown || i>=a->link_count) continue;
        int width=du_text_width(d->v[i].label)+36; if (width>150) width=150;
        int last=i+1==a->link_count && !d->truncated;
        if (x+width>(last?right:right-more_w)) continue;
        if (a->link_shown!=i) continue;   /* keep the order: once one is left out, the rest go to >> */
        /* The button shows the name itself ('&' is not a mnemonic here). */
        size_t n=strlen(d->v[i].name)-(d->v[i].dir?0:4); if (n>=sizeof(b->text)) n=sizeof(b->text)-1;
        memcpy(b->text,d->v[i].name,n); b->text[n]=0;
        snprintf(b->tip,sizeof(b->tip),"%s",b->text);
        b->icon=named(d->v[i].dir?"place:folder":"action:bookmark",16); b->icon_size=16;
        b->hidden=0; b->box=(struct du_rect){x,y+1,width,22}; x+=width+1; a->link_shown=i+1;
    }
    struct du_widget *more=W(a,W_LINK_MORE);
    more->hidden=!shown || (dir>=0 && a->link_shown>=a->link_count && !(d && d->truncated));
    more->box=more->hidden?(struct du_rect){0,0,0,0}:(struct du_rect){right-more_w+2,y+1,more_w-2,22};
    W(a,W_BAND4)->box=(struct du_rect){0,y+24,a->width,2};
    return shown ? 27 : 0;
}
static void links_popup(struct files_app *a,int dir,unsigned first,struct du_rect under,int owner)
{
    /* du_popup measures the old menu. Close it before overwriting its
     * reusable items, while every old label and descendant is still alive. */
    du_menu_close(a->ui);
    unsigned n=fav_items(a,0,dir,first);
    if (n) du_popup(a->ui,a->fav_slot_items[0],n,under.x,under.y+under.h,owner);
}
static void links_click(struct files_app *a,int id)
{
    int dir=links_dir(a,0); struct files_favdir *d=dir>=0?a->favdirs[dir]:NULL;
    if (!d) {
        char *root=malloc(FM_PATH);
        if (root && !favorites_links_path(root)) files_navigate(a,root);
        free(root); return;
    }
    if (!d->loaded) return;
    struct du_rect box=W(a,id)->box;
    if (id==W_LINK_MORE) { links_popup(a,dir,a->link_shown,box,id); return; }
    unsigned k=(unsigned)(id-W_LINK0); if (k>=d->count) return;
    char *path=malloc(FM_PATH); if (!path) return;
    if (!fm_join(path,d->path,d->v[k].name)) {
        if (d->v[k].dir) {   /* a folder on the Links bar drops down its contents (KB 179232) */
            int sub=favdir_slot(a,path);
            if (sub>=0) { favdir_request(a,sub); links_popup(a,sub,0,box,id); }
            else files_navigate(a,path);
        } else if (a->loading) { a->pending_command=C_FAVORITE_BASE; snprintf(a->pending_favorite,FM_PATH,"%s",path); }
        else favorite_open(a,path);
    }
    free(path);
}

/* ---- Explorer Bars: Favorites (folders expand in place) and History ---- */
static int bar_add(struct files_app *a,unsigned *n,struct du_item item,struct files_barref ref)
{
    if (*n+1>=FILES_BAR_ROWS) {
        if (*n+1==FILES_BAR_ROWS) {   /* the rest: open the Favorites folder */
            a->bar_rows[*n]=(struct du_item){.text={_("More...")},.icon16=named("place:folder",16)};
            a->bar_refs[(*n)++]=(struct files_barref){-1,0,BAR_MORE,0};
        }
        return 0;
    }
    a->bar_rows[*n]=item; a->bar_refs[(*n)++]=ref; return 1;
}
static void bar_children(struct files_app *a,const char *path,unsigned depth,unsigned *n)
{
    int dir=favdir_find(a,path); const struct files_favdir *d=dir>=0?a->favdirs[dir]:NULL;
    if (!d || !d->loaded || !d->count) {
        bar_add(a,n,(struct du_item){.text={_(fav_info[d && d->loaded?0:1])},.depth=(uint8_t)depth},(struct files_barref){-1,0,BAR_INFO,0});
        return;
    }
    char *child=malloc(FM_PATH); if (!child) return;
    for (unsigned k=0;k<d->count;k++) {
        int open=d->v[k].dir && !fm_join(child,d->path,d->v[k].name) && bar_is_open(a,child);
        struct du_item item={.text={d->v[k].label},.icon16=named(d->v[k].dir?(open?"type:folder-open":"place:folder"):"action:bookmark",16),
                             .depth=(uint8_t)depth,.children=d->v[k].dir,.expanded=(uint8_t)open};
        if (!bar_add(a,n,item,(struct files_barref){(int16_t)dir,(uint16_t)k,BAR_ENTRY,0})) break;
        if (open && depth<DU_SUBMENU_DEPTH) bar_children(a,child,depth+1,n);
    }
    free(child);
}
static const char *const weekdays[]={N_("Sunday"),N_("Monday"),N_("Tuesday"),N_("Wednesday"),N_("Thursday"),N_("Friday"),N_("Saturday")};
static const char *const weeks_ago[]={N_("Last Week"),N_("2 Weeks Ago"),N_("3 Weeks Ago"),N_("4 Weeks Ago")};
/* History groups (Internet Explorer's History bar by date): key 0 Today,
 * 1..6 an earlier day of this week (weeks start on Monday), 7.. the weeks
 * before ("Last Week", "2 Weeks Ago", ...). */
static unsigned history_key(long today,int weekday,long day)
{
    long diff=today-day, monday=(weekday+6)%7;
    if (diff<=0) return 0;
    if (diff<=monday) return (unsigned)diff;
    long weeks=(diff-monday-1)/7+1; return weeks>24?31u:(unsigned)(6+weeks);
}
static const char *history_group(unsigned key,long today,int weekday)
{
    if (!key) return _("Today");
    if (key<=6) return _(weekdays[((weekday-(int)key)%7+7)%7]);
    (void)today; return key-7<4 ? _(weeks_ago[key-7]) : _("Earlier");
}
static const char *const root_labels[]={"A:\\","B:\\","C:\\","D:\\","E:\\","F:\\","G:\\","H:\\","I:\\","J:\\","K:\\","L:\\","M:\\",
                                        "N:\\","O:\\","P:\\","Q:\\","R:\\","S:\\","T:\\","U:\\","V:\\","W:\\","X:\\","Y:\\","Z:\\"};
static const char *visit_label(const char *path)
{
    if (!strcmp(path,"/")) return root_labels[2];
    if (fm_drive_root(path) && !strncmp(path,"/mnt/",5)) {
        unsigned c=(unsigned char)path[5]; if (c>='a' && c<='z') return root_labels[c-'a'];
    }
    return fm_basename(path);
}
static const uint32_t *visit_icon(const struct fm_visit *v)
{
    if (!v->document) return named("type:folder",16);
    const char *dot=strrchr(fm_basename(v->path),'.'); char object[24];
    const uint32_t *icon=NULL;
    if (dot && strlen(dot)<12) {
        snprintf(object,sizeof(object),"type:%s",dot);
        for (char *p=object+5;*p;p++) if (*p>='A' && *p<='Z') *p=(char)(*p+32);
        icon=named(object,16);
    }
    return icon ? icon : named("type:unknown",16);
}
static void bar_history(struct files_app *a,unsigned *n)
{
    int weekday; long today=fm_local_day(files_now(),&weekday);
    uint32_t present=0; const struct fm_navigation *nav=&a->navigation;
    for (unsigned i=0;i<nav->visits;i++) present|=1u<<history_key(today,weekday,fm_local_day(nav->visit[i].when,NULL));
    if (!a->history_init) { a->history_init=1; a->history_open=a->history_sites=1u; }   /* Today and its sites open */
    const char *site=a->system_labels[0][0] ? a->system_labels[0] : _("Computer");
    /* Oldest first, Today last, as Internet Explorer's History bar lists them. */
    for (int key=31;key>=0;key--) {
        if (!(present&(1u<<key))) continue;
        int open=!!(a->history_open&(1u<<key)), sites=!!(a->history_sites&(1u<<key));
        if (!bar_add(a,n,(struct du_item){.text={history_group((unsigned)key,today,weekday)},.icon16=named(open?"type:folder-open":"type:folder",16),
                                          .children=1,.expanded=(uint8_t)open},(struct files_barref){-1,0,BAR_DAY,(uint8_t)key})) return;
        if (!open) continue;
        /* Internet Explorer groups a day's items by site; local folders and
         * documents are the computer's. */
        if (!bar_add(a,n,(struct du_item){.text={site},.icon16=a->ciuki?a->ciuki16:named("place:computer",16),.depth=1,.children=1,.expanded=(uint8_t)sites},
                     (struct files_barref){-1,0,BAR_SITE,(uint8_t)key})) return;
        if (!sites) continue;
        /* The day's items by name. */
        unsigned last=FM_VISITS;
        for (;;) {
            unsigned best=FM_VISITS;
            for (unsigned i=0;i<nav->visits;i++) {
                if (history_key(today,weekday,fm_local_day(nav->visit[i].when,NULL))!=(unsigned)key) continue;
                const char *label=visit_label(nav->visit[i].path);
                if (last<FM_VISITS) {
                    int c=strcasecmp(label,visit_label(nav->visit[last].path));
                    if (c<0 || (c==0 && i<=last)) continue;
                }
                if (best==FM_VISITS) { best=i; continue; }
                int c=strcasecmp(label,visit_label(nav->visit[best].path));
                if (c<0 || (c==0 && i<best)) best=i;
            }
            if (best==FM_VISITS) break;
            last=best;
            int here=!nav->visit[best].document && !a->model.searching && fm_same_path(nav->visit[best].path,a->model.path);
            if (!bar_add(a,n,(struct du_item){.text={visit_label(nav->visit[best].path)},.icon16=visit_icon(&nav->visit[best]),.depth=2,.selected=(uint8_t)here},
                         (struct files_barref){-1,(uint16_t)best,BAR_VISIT,(uint8_t)key})) return;
        }
    }
}
static void bar_rows(struct files_app *a)
{
    struct du_widget *w=W(a,W_BAR); unsigned bar=a->navigation.hidden&FM_BAR_MASK, n=0;
    if (!w) return;
    if (!a->bar_rows) {
        a->bar_rows=calloc(FILES_BAR_ROWS,sizeof(*a->bar_rows)); a->bar_refs=calloc(FILES_BAR_ROWS,sizeof(*a->bar_refs));
        if (!a->bar_rows || !a->bar_refs) { free(a->bar_rows); free(a->bar_refs); a->bar_rows=NULL; a->bar_refs=NULL; w->items=NULL; w->count=0; return; }
    }
    if (!(a->navigation.hidden&FM_HIDE_TREE) && bar==FM_BAR_FAVORITES) {
        char *root=malloc(FM_PATH); if (root) sh_favorites_path(root,FM_PATH);
        for (unsigned i=0;root && i<a->favorite_count;i++) {
            int folder=a->favorite_folder[i], open=folder && bar_is_open(a,a->favorite_paths[i]);
            struct du_item item={.text={a->favorite_labels[i]},.icon16=named(folder?(open?"type:folder-open":"place:folder"):"action:bookmark",16),
                                 .children=(uint8_t)folder,.expanded=(uint8_t)open};
            if (!bar_add(a,&n,item,(struct files_barref){-1,(uint16_t)i,BAR_ROOT,0})) break;
            if (open) bar_children(a,a->favorite_paths[i],1,&n);
        }
        if (root && a->favorite_more) bar_add(a,&n,(struct du_item){.text={_("More...")},.icon16=named("place:folder",16)},(struct files_barref){-1,0,BAR_MORE,0});
        free(root);
    } else if (!(a->navigation.hidden&FM_HIDE_TREE) && bar==FM_BAR_HISTORY) bar_history(a,&n);
    a->bar_count=n; w->items=a->bar_rows; w->count=n;
    int active=-1;
    for (unsigned i=0;i<n;i++) if (a->bar_rows[i].selected) active=(int)i;
    if (active>=0) w->active=(unsigned)active;
    if (w->active>=n) w->active=0;
}
static void bar_refresh(struct files_app *a)
{
    /* Hidden widgets must drop their borrowed labels as well. */
    bar_rows(a);
    if (!W(a,W_BAR)->hidden) du_invalidate(a->ui,W(a,W_BAR)->box);
}
static void bar_folder_toggle(struct files_app *a,const char *path,unsigned depth)
{
    if (bar_is_open(a,path)) {   /* closes it and every folder inside it */
        for (unsigned i=0;i<a->bar_open_count;)
            if (fm_beneath(a->bar_open[i],path)) { memmove(a->bar_open[i],a->bar_open[i+1],(a->bar_open_count-i-1)*FM_PATH); a->bar_open_count--; }
            else i++;
    } else {
        /* bar_children cannot display children below this depth. Keep the
         * folder reachable without pinning an invisible listing or claiming
         * expansion, just as when the listing cache is full. */
        if (depth>=DU_SUBMENU_DEPTH) { files_navigate(a,path); return; }
        if (!a->bar_open) { a->bar_open=calloc(FILES_BAR_OPEN,FM_PATH); if (!a->bar_open) return; }
        int dir=favdir_slot(a,path);
        /* All cached listings may be pinned by other open folders, menus
         * and the Links band. Open the folder without claiming expansion. */
        if (dir<0) { files_navigate(a,path); return; }
        if (a->bar_open_count==FILES_BAR_OPEN) { memmove(a->bar_open[0],a->bar_open[1],(FILES_BAR_OPEN-1)*FM_PATH); a->bar_open_count--; }
        snprintf(a->bar_open[a->bar_open_count++],FM_PATH,"%s",path);
        favdir_request(a,dir);
    }
    bar_refresh(a);
}
/* A click (or Enter): a folder or a History group opens or closes in place,
 * an entry opens (Windows 98 Explorer Bars use single clicks). */
static void bar_open_row(struct files_app *a,unsigned row,int toggle_only)
{
    if (row>=a->bar_count) return;
    struct files_barref r=a->bar_refs[row];
    char *path=malloc(FM_PATH); if (!path) return;
    const struct files_favdir *d=r.dir>=0?a->favdirs[r.dir]:NULL;
    if (r.kind==BAR_ROOT && r.index<a->favorite_count) {
        if (a->favorite_folder[r.index]) bar_folder_toggle(a,a->favorite_paths[r.index],a->bar_rows[row].depth);
        else if (!toggle_only) command(a,C_FAVORITE_BASE+r.index);
    } else if (r.kind==BAR_ENTRY && d && r.index<d->count && !fm_join(path,d->path,d->v[r.index].name)) {
        if (d->v[r.index].dir) bar_folder_toggle(a,path,a->bar_rows[row].depth);
        else if (!toggle_only) {
            if (a->loading) { a->pending_command=C_FAVORITE_BASE; snprintf(a->pending_favorite,FM_PATH,"%s",path); }
            else favorite_open(a,path);
        }
    } else if (r.kind==BAR_DAY) { a->history_open^=1u<<r.group; bar_refresh(a); }
    else if (r.kind==BAR_SITE) { a->history_sites^=1u<<r.group; bar_refresh(a); }
    else if (r.kind==BAR_VISIT && !toggle_only && r.index<a->navigation.visits) {
        const struct fm_visit *v=&a->navigation.visit[r.index];
        snprintf(path,FM_PATH,"%s",v->path);
        if (!v->document) { if (!fm_same_path(path,a->model.path) || a->model.searching) files_navigate(a,path); }
        else history_open_document(a,path);
    } else if (r.kind==BAR_MORE && !toggle_only) { sh_favorites_path(path,FM_PATH); files_navigate(a,path); }
    free(path);
}

/* ---- results from the worker ---- */
static void favorites_service(struct files_app *a)
{
    struct files_worker *w=a->worker;
    if (!w) return;
    pthread_mutex_lock(&w->lock);
    struct files_favjob *done=w->fav_done; w->fav_done=NULL;
    pthread_mutex_unlock(&w->lock);
    char *links=malloc(FM_PATH); if (links && favorites_links_path(links)) links[0]=0;
    while (done) {
        struct files_favjob *j=done; done=j->next; j->next=NULL;
        if (a->favorites_pending) a->favorites_pending--;
        int i=favdir_find(a,j->path);
        if (i<0) i=favdir_slot(a,j->path);
        if (i<0) { favjob_free(j); continue; }
        struct files_favdir *d=a->favdirs[i];
        d->requested=0;
        if (favdir_same(d,j)) { favjob_free(j); continue; }
        /* Menu damage measures the previous rows, including descendants.
         * Publish first, but retain the old labels until every borrower has
         * been rebuilt or closed. No rendering runs between these steps. */
        struct files_favent *old=d->v; unsigned old_count=d->count;
        d->v=j->v; d->count=j->count; d->truncated=j->truncated; d->error=j->error; d->loaded=1;
        j->v=NULL; j->count=0; favjob_free(j);
        /* The cascades and popup showing it read it again. */
        a->favdir_quiet=1;
        for (unsigned level=0;level<a->ui->cascades;level++)
            if (a->fav_slot_dir[level+1]==i && fav_slot_shown(a,level+1)) du_submenu_reload(a->ui,level);
        if (fav_slot_shown(a,0) && a->fav_slot_dir[0]==i) {
            int x=a->ui->popup_x, y=a->ui->popup_y, owner=a->ui->popup_owner;
            unsigned first=a->fav_slot_first[0];
            /* Parent rows may have moved. Invalidate/close their cascades
             * before replacing slot 0, then reopen the refreshed popup. */
            du_menu_close(a->ui);
            unsigned count=fav_items(a,0,i,first);
            if (count) du_popup(a->ui,a->fav_slot_items[0],count,x,y,owner);
        }
        a->favdir_quiet=0;
        if (links && links[0] && fm_same_path(links,d->path) && (a->navigation.hidden&FM_SHOW_LINKS)) {
            files_layout(a); a->ui->dirty=1;
        }
        if (bar_is_open(a,d->path)) bar_refresh(a);
        favent_free(old,old_count);
    }
    free(links);
}

/* ---- Add Favorite: name and "Create in" ---- */
static void favorite_root(char *out) { sh_favorites_path(out,FM_PATH); }
static void favorite_in_text(struct files_app *a,char *out,size_t cap)
{
    char *root=malloc(FM_PATH); if (!root) { snprintf(out,cap,_("Favorites")); return; }
    favorite_root(root);
    size_t n=strlen(root);
    if (a->favorite_in[0] && fm_beneath(a->favorite_in,root) && !fm_same_path(a->favorite_in,root))
        snprintf(out,cap,_("Create in:  Favorites%s"),a->favorite_in+n);
    else snprintf(out,cap,_("Create in:  Favorites"));
    for (char *p=out;*p;p++) if (*p=='/') *p='\\';
    free(root);
}
static int favorite_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx;
    if (button==1) return 0;
    const char *name=u->dialog.items[5].text;
    if (button==0) {
        int r=favorite_name_check(name);
        if (r) { du_set_text(&u->dialog.items[7],favorite_name_reason(r)); return 1; }   /* stays open */
    }
    snprintf(a->favorite_name,sizeof(a->favorite_name),"%s",name);
    return 0;
}
/* Windows 98's Add Favorite: the name (the folder's by default) and the
 * Favorites folder to create it in. */
static void favorite_dialog(struct files_app *a,const char *name)
{
    const char *buttons[] = {"OK",_("Cancel"),_("Create &in...")};
    du_form_dialog(a->ui,D_FAVORITE,_("Add Favorite"),_("Files will add this folder to your Favorites list."),440,206,buttons,3,1);
    struct du_dialog *d=&a->ui->dialog; d->accept=favorite_accept; d->accept_ctx=a;
    du_property_control(a->ui,4,DU_LABEL,0,(struct du_rect){14,42,50,22},_("&Name:"));
    du_property_control(a->ui,5,DU_EDIT,AF_NAME,(struct du_rect){66,42,356,22},name);
    char text[FM_PATH+32]; favorite_in_text(a,text,sizeof(text));
    du_property_control(a->ui,6,DU_LABEL,AF_IN,(struct du_rect){14,74,408,22},text);
    du_property_control(a->ui,7,DU_LABEL,AF_NOTE,(struct du_rect){14,100,408,44},"");
    d->focus=5;
    struct du_widget *edit=&d->items[5]; edit->anchor=0; edit->cursor=strlen(edit->text);
}
static int favorite_folders(void *ctx,const char *path,struct du_file_entry *out,unsigned cap,unsigned *count)
{
    struct files_app *a=ctx;
    struct { struct du_file_entry *rows; unsigned count,capacity; int folders; } l={out,0,cap,1};
    char *native=malloc(FM_PATH); if (!native) return -ENOMEM;
    int e=fm_posix_path(native,path);
    if (!e) e=a->model.fs.list(a->model.fs.ctx,native,FM_LIST_NAMES_ONLY,operation_lister_emit,&l);
    free(native); *count=l.count; return e;
}
static int favorite_mkdir(void *ctx,const char *path)
{
    struct files_app *a=ctx; char *native=malloc(FM_PATH); if (!native) return -ENOMEM;
    int e=fm_posix_path(native,path); if (!e) e=a->model.fs.mkdir(a->model.fs.ctx,native);
    free(native); return e;
}
static int favorite_rename_dir(void *ctx,const char *from,const char *to)
{
    struct files_app *a=ctx; char *x=malloc(FM_PATH),*y=malloc(FM_PATH); int e=x && y?0:-ENOMEM;
    if (!e) e=fm_posix_path(x,from);
    if (!e) e=fm_posix_path(y,to);
    if (!e) e=a->model.fs.rename(a->model.fs.ctx,x,y);
    free(x); free(y); return e;
}
/* Browse for Folder over Favorites, with Make New Folder: Windows 98's
 * "Create in" tree and New Folder button. */
static int favorites_browse(struct files_app *a,int id,const char *title,const char *prompt,const char *initial)
{
    char *root=malloc(FM_PATH); if (!root) return -ENOMEM;
    favorite_root(root);
    int e=a->model.fs.mkdir(a->model.fs.ctx,root); if (e==-EEXIST) e=0;
    struct du_folder_options options={.title=title,.prompt=prompt,.root=root,.initial=initial && initial[0]?initial:root,
        .lister=favorite_folders,.lister_ctx=a,.make_dir=favorite_mkdir,.make_dir_ctx=a,.rename_dir=favorite_rename_dir,.rename_dir_ctx=a};
    if (!e) e=du_folder_dialog(a->ui,id,&options);
    free(root); return e;
}

/* ---- Organize Favorites ---- */
static int organize_emit(const char *name,const struct fm_meta *meta,void *ctx)
{
    struct files_favjob *j=ctx; return favjob_emit(name,meta,j);
}
static void organize_show(struct files_app *a);
static void organize_free(struct files_app *a)
{
    struct files_organize *o=a->organize; if (!o) return;
    favent_free(o->v,o->count); free(o->rows); free(o); a->organize=NULL;
}
static int organize_selected(struct files_app *a)
{
    struct files_organize *o=a->organize;
    if (!o || !du_dialog_id(a->ui)) return -1;
    struct du_widget *list=&a->ui->dialog.items[6];
    return list->count && list->active<o->count && o->rows[list->active].selected ? (int)list->active : -1;
}
static int organize_links(const struct files_app *a,unsigned k)
{
    /* The Links folder cannot be renamed, moved or deleted (KB 179599). */
    char *root=malloc(FM_PATH); if (!root) return 0;
    favorite_root(root);
    int links=k<a->organize->count && a->organize->v[k].dir && fm_same_path(root,a->organize->folder) && !strcasecmp(a->organize->v[k].name,"Links");
    free(root); return links;
}
static void organize_buttons(struct files_app *a)
{
    struct du_dialog *d=&a->ui->dialog; int k=organize_selected(a);
    int fixed=k<0 || organize_links(a,(unsigned)k);
    d->items[9].disabled=d->items[10].disabled=d->items[11].disabled=(uint8_t)fixed;
    char *root=malloc(FM_PATH);
    if (root) { favorite_root(root); d->items[7].disabled=(uint8_t)fm_same_path(root,a->organize->folder); free(root); }
}
static void organize_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct files_app *a=ctx; struct files_organize *o=a->organize;
    if (!o) return;
    struct du_widget *list=&u->dialog.items[6];
    if (e->type==DU_EV_SELECT && e->id==OG_LIST) {
        for (unsigned i=0;i<o->count;i++) o->rows[i].selected=(int)i==e->index;
        organize_buttons(a); return;
    }
    if (e->type==DU_EV_OPEN && e->id==OG_LIST && e->index>=0 && (unsigned)e->index<o->count && o->v[e->index].dir) {
        char *path=malloc(FM_PATH);
        if (path && !fm_join(path,o->folder,o->v[e->index].name)) { snprintf(o->folder,FM_PATH,"%s",path); o->selected[0]=0; organize_show(a); }
        free(path); return;
    }
    if (e->type!=DU_EV_ACTIVATE) return;
    (void)list;
    int k=organize_selected(a);
    if (e->id==OG_UP) {
        char *root=malloc(FM_PATH);
        if (root) {
            favorite_root(root);
            if (!fm_same_path(root,o->folder)) {
                snprintf(o->selected,FM_NAME,"%s",fm_basename(o->folder)); fm_parent(o->folder,o->folder); organize_show(a);
            }
        }
        free(root);
    } else if (e->id==OG_CREATE) {
        du_input_box(u,D_FAV_NEWFOLDER,_("Create New Folder"),_("Type the name of the new folder:"),_("New Folder"));
    } else if (k>=0 && !organize_links(a,(unsigned)k) && !fm_join(o->target,o->folder,o->v[k].name)) {
        snprintf(o->selected,FM_NAME,"%s",o->v[k].name);
        if (e->id==OG_RENAME) {
            char *name=strdup(o->v[k].name);
            if (name) { size_t n=strlen(name); if (!o->v[k].dir && n>4) name[n-4]=0; du_input_box(u,D_FAV_RENAME,_("Rename"),_("Type the new name:"),name); }
            free(name);
        } else if (e->id==OG_MOVE) {
            int r=favorites_browse(a,D_FAV_MOVE,_("Browse for Folder"),_("Choose the folder you want to move this item to:"),o->folder);
            if (r) organize_show(a);
        } else if (e->id==OG_DELETE) {
            if (rb_policy_load(&a->model.fs,&a->policy)) rb_policy_default(&a->policy);
            char title[96], text[DU_DIALOG_TEXT]; char *name=favorite_label(o->v[k].name,o->v[k].dir);
            rb_delete_prompt(1,o->v[k].dir,name?name:o->v[k].name,rb_would_recycle(&a->policy,a->model.fixed,0,o->target),title,sizeof(title),text,sizeof(text));
            free(name);
            const char *yes_no[] = {_("&Yes"),_("&No")};
            du_message(u,D_FAV_DELETE,title,text,DU_DLG_ICON_QUESTION,yes_no,2,0,1);
        }
    }
}
/* Windows 98 Organize Favorites (Resource Kit chapter 6, "To organize
 * Favorites"): create, rename, move and delete favorites and subfolders. */
/* fx-w98audit: Enter in a dialog list presses the default button (libdeskui);
 * this list is a folder view, so Enter on a folder opens it, as a double click does. */
static int organize_key(struct du_ui *u, unsigned code)
{
    struct files_app *a=u->dialog.sheet_ctx; struct files_organize *o=a ? a->organize : NULL;
    if (code!=DU_KEY_ENTER || !o || u->dialog.focus!=6 || (u->modifiers&DU_ALT)) return 0;
    unsigned row=u->dialog.items[6].active;
    if (row>=o->count || !o->v[row].dir) return 0;
    struct du_event open={.type=DU_EV_OPEN,.id=OG_LIST,.index=(int)row,.keyboard=1};
    organize_changed(u,&open,a); return 1;
}
static void organize_show(struct files_app *a)
{
    struct files_organize *o=a->organize; if (!o) return;
    favent_free(o->v,o->count); o->v=NULL; o->count=0; free(o->rows); o->rows=NULL;
    struct files_favjob *j=calloc(1,sizeof(*j));
    if (j) {
        int r=a->model.fs.list(a->model.fs.ctx,o->folder,FM_LIST_NAMES_ONLY,organize_emit,j);
        if (r==-ENOENT) { int m=a->model.fs.mkdir(a->model.fs.ctx,o->folder); (void)m; r=0; }
        if (j->count>1) qsort(j->v,j->count,sizeof(*j->v),favent_order);
        o->v=j->v; o->count=j->count; j->v=NULL; j->count=0; favjob_free(j);
    }
    o->rows=calloc(o->count?o->count:1,sizeof(*o->rows));
    const char *close[]={_("Close")};
    du_form_dialog(a->ui,D_FAV_ORGANIZE,_("Organize Favorites"),
        _("To create a new folder, click Create Folder. To rename, move or delete\nan item, select it and click Rename, Move to Folder or Delete."),
        480,340,close,1,0);
    struct du_dialog *d=&a->ui->dialog; d->changed=organize_changed; d->sheet_ctx=a; d->on_key=organize_key;
    char text[FM_PATH+16], *root=malloc(FM_PATH);
    if (root) {
        favorite_root(root); size_t n=strlen(root);
        snprintf(text,sizeof(text),"%s%s",_("Favorites"),fm_beneath(o->folder,root)?o->folder+n:"");
        for (char *p=text;*p;p++) if (*p=='/') *p='\\';
    } else snprintf(text,sizeof(text),_("Favorites"));
    free(root);
    du_property_control(a->ui,4,DU_LABEL,OG_PATH,(struct du_rect){14,52,260,22},text);
    du_property_control(a->ui,5,DU_LABEL,0,(struct du_rect){0,0,0,0},"")->hidden=1;
    struct du_widget *list=du_property_control(a->ui,6,DU_LISTVIEW,OG_LIST,(struct du_rect){14,76,300,204},"");
    list->view=DU_LIST; list->items=o->rows; list->count=o->count; list->active=0;
    for (unsigned i=0;o->rows && i<o->count;i++) {
        o->rows[i]=(struct du_item){.text={o->v[i].label},.icon16=named(o->v[i].dir?"place:folder":"action:bookmark",16)};
        if (o->selected[0] && !strcmp(o->selected,o->v[i].name)) { o->rows[i].selected=1; list->active=i; }
    }
    if (!o->rows) list->count=0;
    du_property_control(a->ui,7,DU_BUTTON,OG_UP,(struct du_rect){324,50,140,24},C_("dialog:files-organize", "&Up One Level"));
    du_property_control(a->ui,8,DU_BUTTON,OG_CREATE,(struct du_rect){324,80,140,24},C_("dialog:files-organize", "Create &Folder"));
    du_property_control(a->ui,9,DU_BUTTON,OG_RENAME,(struct du_rect){324,110,140,24},C_("dialog:files-organize", "&Rename"));
    du_property_control(a->ui,10,DU_BUTTON,OG_MOVE,(struct du_rect){324,140,140,24},C_("dialog:files-organize", "&Move to Folder..."));
    du_property_control(a->ui,11,DU_BUTTON,OG_DELETE,(struct du_rect){324,170,140,24},C_("dialog:files-organize", "&Delete"));
    d->focus=6; organize_buttons(a);
}
static void favorites_organize(struct files_app *a)
{
    if (!a->organize) {
        a->organize=calloc(1,sizeof(*a->organize)); if (!a->organize) { error_box(a,_("Favorites"),_("Cannot organize Favorites:"),-ENOMEM); return; }
        favorite_root(a->organize->folder);
    }
    int e=a->model.fs.mkdir(a->model.fs.ctx,a->organize->folder); (void)e;
    organize_show(a);
}
/* Deletes through the Recycle Bin policy, as Explorer would. */
static int organize_delete(struct files_app *a,const char *path)
{
    struct fm_job *j=calloc(1,sizeof(*j)); if (!j) return -ENOMEM;
    if (rb_policy_load(&a->model.fs,&a->policy)) rb_policy_default(&a->policy);
    char *paths[]={(char *)path};
    int e=rb_delete_job(j,&a->model.fs,paths,1,&a->policy,a->model.fixed,0);
    for (unsigned i=0;!e && (j->state==FM_RUNNING || j->state==FM_REPLACE) && i<1000000;i++) {
        if (j->state==FM_REPLACE) fm_job_answer(j,FM_CANCEL); else fm_job_step(j);
    }
    if (!e && j->state!=FM_DONE) e=j->error ? -abs(j->error) : -EIO;
    fm_job_destroy(j); free(j); return e;
}
static void organize_error(struct files_app *a,const char *what,int e)
{
    char text[DU_DIALOG_TEXT]; snprintf(text,sizeof(text),"%s\n\n%s",what,e==-EINVAL||e==-ENAMETOOLONG?favorite_name_reason(e):reason(e));
    du_message(a->ui,D_FAV_ERROR,_("Organize Favorites"),text,DU_DLG_ICON_ERROR,NULL,0,0,0);
}
static void favorites_changed(struct files_app *a)
{
    favdirs_stale(a);
    if (!a->loading) { int r=scan_submit(a,SCAN_FAVORITES,NULL,0); (void)r; }
    else a->pending_command=C_FAVORITE_REFRESH;
}
/* The organize dialogs' results; returns 1 when the event was one of them. */
static int favorites_dialog_result(struct files_app *a,const struct du_event *e)
{
    struct files_organize *o=a->organize;
    if (e->id==D_FAVORITE) {
        if (e->index==0) {
            int r=scan_submit(a,SCAN_FAVORITES,a->favorite_name,1);
            if (r) error_box(a,_("Favorites"),_("Cannot use Favorites:"),r);
        } else if (e->index==2) {
            int r=favorites_browse(a,D_FAV_CREATE_IN,_("Create in"),_("Choose the Favorites folder the new favorite goes in:"),a->favorite_in);
            if (r) { error_box(a,_("Favorites"),_("Cannot use Favorites:"),r); return 1; }
        }
        return 1;
    }
    if (e->id==D_FAV_CREATE_IN) {
        if (e->index==0 && e->text) {
            char *path=malloc(FM_PATH), *root=malloc(FM_PATH);
            if (path && root && !fm_posix_path(path,e->text)) {
                favorite_root(root);
                if (fm_beneath(path,root)) snprintf(a->favorite_in,FM_PATH,"%s",path);
            }
            free(path); free(root);
            favdirs_stale(a);
        }
        favorite_dialog(a,a->favorite_name);   /* back to Add Favorite with the name kept */
        return 1;
    }
    if (e->id<D_FAV_ORGANIZE || e->id>D_FAV_ERROR) return 0;
    if (!o) return 1;
    if (e->id==D_FAV_ORGANIZE) { organize_free(a); favorites_changed(a); return 1; }
    int r=0; const char *what=NULL;
    char *path=malloc(FM_PATH), *to=malloc(FM_PATH);
    if (!path || !to) r=-ENOMEM;
    else if (e->id==D_FAV_NEWFOLDER && e->index==0) {
        what=_("Cannot create the folder.");
        r=fm_valid_name(e->text?e->text:"");
        if (!r) r=fm_join(path,o->folder,e->text);
        if (!r) r=a->model.fs.mkdir(a->model.fs.ctx,path);
        if (!r) snprintf(o->selected,FM_NAME,"%s",e->text);
    } else if (e->id==D_FAV_RENAME && e->index==0) {
        what=_("Cannot rename the item.");
        int dir=0; for (unsigned i=0;i<o->count;i++) if (!strcmp(o->v[i].name,o->selected)) dir=o->v[i].dir;
        const char *name=e->text?e->text:"";
        r=dir?fm_valid_name(name):favorite_name_check(name);
        if (!r && strlen(name)+5>FM_NAME) r=-ENAMETOOLONG;
        if (!r) { char *file=malloc(FM_NAME); if (!file) r=-ENOMEM; else {
            snprintf(file,FM_NAME,"%s%s",name,dir?"":".lnk");
            r=fm_parent(to,o->target); if (!r) r=fm_join(to,to,file);
            struct fm_meta meta; if (!r && strcasecmp(file,o->selected) && !a->model.fs.stat_path(a->model.fs.ctx,to,&meta)) r=-EEXIST;
            if (!r) r=a->model.fs.rename(a->model.fs.ctx,o->target,to);
            if (!r) snprintf(o->selected,FM_NAME,"%s",file);
            free(file); } }
    } else if (e->id==D_FAV_MOVE && e->index==0 && e->text) {
        what=_("Cannot move the item.");
        r=fm_posix_path(path,e->text);
        if (!r) r=fm_join(to,path,fm_basename(o->target));
        struct fm_meta meta;
        if (!r && (fm_same_path(to,o->target) || fm_beneath(path,o->target))) r=fm_same_path(to,o->target)?0:-EINVAL;
        else if (!r && !a->model.fs.stat_path(a->model.fs.ctx,to,&meta)) r=-EEXIST;
        else if (!r) r=a->model.fs.rename(a->model.fs.ctx,o->target,to);
    } else if (e->id==D_FAV_DELETE && e->index==0) {
        what=_("Cannot delete the item.");
        r=organize_delete(a,o->target);
        if (!r) o->selected[0]=0;
    }
    free(path); free(to);
    if (e->id!=D_FAV_ERROR && e->index==0) favdirs_stale(a);
    if (r && what) { organize_error(a,what,r); return 1; }
    organize_show(a);
    return 1;
}

/* ---- History: documents opened ---- */
static void history_document(struct files_app *a,const char *path)
{
    if (!a->navigation_loaded || !path || path[0]!='/') return;
    fm_history_visit(&a->navigation,path,1,files_now()); navigation_changed(a);
    if ((a->navigation.hidden&FM_BAR_MASK)==FM_BAR_HISTORY) bar_refresh(a);
}
static void history_open_document(struct files_app *a,const char *path)
{
    history_document(a,path);
    int r=operation_open(a,path);
    if (r==-ENOEXEC) open_with(a,path);
    else if (r<0) files_launch_failed(a,r);
}

static void favorites_free(struct files_app *a)
{
    if (a->ui && (a->ui->popup || a->ui->cascades)) du_menu_close(a->ui);
    for (int i=0;i<FILES_FAVDIRS;i++) { favdir_free(a->favdirs[i]); a->favdirs[i]=NULL; }
    for (unsigned s=0;s<FILES_FAV_SLOTS;s++) { free(a->fav_slot_items[s]); a->fav_slot_items[s]=NULL; a->fav_slot_dir[s]=-1; }
    struct du_widget *w=W(a,W_BAR); if (w) { w->items=NULL; w->count=0; }
    free(a->bar_rows); free(a->bar_refs); free(a->bar_open); a->bar_rows=NULL; a->bar_refs=NULL; a->bar_open=NULL;
    a->bar_count=a->bar_open_count=0; a->favorites_pending=0;
    organize_free(a);
}
