/* SPDX-License-Identifier: MIT
 * Shared criteria builder for the retained tabbed Find window. */
static void find_text(char *out, size_t size, const struct du_dialog *d, unsigned index)
{ snprintf(out, size, "%s", d->items[index].text); }
/* fx-explorer: "Of type" lists the registered types like Windows 98's Find:
 * each description once with all its extensions (".htm;.html"). */
static void find_types_build(struct files_app *a)
{
    free(a->find_type_items); free(a->find_type_labels); free(a->find_type_values);
    a->find_type_items=NULL; a->find_type_labels=NULL; a->find_type_values=NULL; a->find_type_count=0;
    const struct files_type_catalog *t=a->type_catalog; unsigned cap=2+(t ? t->count : 0);
    a->find_type_items=calloc(cap,sizeof(*a->find_type_items)); a->find_type_labels=calloc(cap,sizeof(*a->find_type_labels));
    a->find_type_values=calloc(cap,sizeof(*a->find_type_values));
    if (!a->find_type_items || !a->find_type_labels || !a->find_type_values) {
        free(a->find_type_items); free(a->find_type_labels); free(a->find_type_values);
        a->find_type_items=NULL; a->find_type_labels=NULL; a->find_type_values=NULL; return;
    }
    snprintf(a->find_type_labels[0],96,"%s",_("All Files and Folders")); strcpy(a->find_type_values[0],"all");
    snprintf(a->find_type_labels[1],96,"%s",_("Folder")); strcpy(a->find_type_values[1],"folders");
    unsigned n=2;
    for (unsigned i=0;t && i<t->count;i++) {
        unsigned k=2; while (k<n && strcasecmp(a->find_type_labels[k],t->names[i].description)) k++;
        if (k==n) { snprintf(a->find_type_labels[n],96,"%.95s",t->names[i].description); a->find_type_values[n][0]=0; n++; }
        size_t used=strlen(a->find_type_values[k]);
        if (used+strlen(t->names[i].extension)+2<256) snprintf(a->find_type_values[k]+used,256-used,"%s%s",used ? ";" : "",t->names[i].extension);
    }
    for (unsigned i=0;i<n;i++) a->find_type_items[i]=(struct du_item){.text={a->find_type_labels[i]}};
    a->find_type_count=n;
}
static void find_types_value(struct files_app *a, const char *text)
{
    for (unsigned i=0;i<a->find_type_count;i++) if (!strcmp(text,a->find_type_labels[i])) {
        snprintf(a->find_edit.type,sizeof(a->find_edit.type),"%s",a->find_type_values[i]); return;
    }
    snprintf(a->find_edit.type,sizeof(a->find_edit.type),"%s",text);
}
/* "During the previous N month(s)/day(s)": calendar months, whole days. */
static int find_previous(int months, const char *text, int64_t *out)
{
    char *end; long n=strtol(text,&end,10);
    if (!*text || *end || n<1 || n>999) return -EINVAL;
    time_t now=(time_t)files_now(); struct tm tm;
    if (!localtime_r(&now,&tm)) return -EINVAL;
    if (months) tm.tm_mon-=(int)n; else tm.tm_mday-=(int)n;
    tm.tm_isdst=-1; time_t from=mktime(&tm);
    if (from==(time_t)-1) return -EINVAL;
    *out=(int64_t)from; return 0;
}
static int find_accept(struct du_ui *u, int button, void *ctx)
{
    struct files_app *a = ctx; struct du_dialog *d = &u->dialog;
    if (button == 1) return 0;
    if (a->find_page == 0) {
        find_text(a->find_edit.named, sizeof(a->find_edit.named), d, 4);
        find_text(a->find_edit.containing, sizeof(a->find_edit.containing), d, 6);
        find_text(a->find_edit.look_in, sizeof(a->find_edit.look_in), d, 8);
        a->find_edit.recursive = d->items[9].value;
    } else if (a->find_page == 1) {
        find_text(a->find_from, sizeof(a->find_from), d, 4); find_text(a->find_to, sizeof(a->find_to), d, 6);
        a->find_edit.date_kind=d->items[9].value ? 1u : d->items[10].value ? 2u : 0u;
        a->find_date_mode=d->items[11].value ? 0 : d->items[13].value ? 2 : d->items[15].value ? 3 : 1;
        find_text(a->find_months, sizeof(a->find_months), d, 14); find_text(a->find_days, sizeof(a->find_days), d, 16);
    } else {
        find_types_value(a, d->items[4].text); find_text(a->find_size, sizeof(a->find_size), d, 6);
        a->find_edit.size_mode = d->items[7].value ? 2 : 1;
    }
    if (button == 2) return 0;
    int invalid = 0;
    if (a->find_date_mode == 0) a->find_edit.date_from_set = a->find_edit.date_to_set = 0;
    else if (a->find_date_mode >= 2) {
        a->find_edit.date_to_set = 0; a->find_edit.date_from_set = 1;
        invalid = !!find_previous(a->find_date_mode == 2, a->find_date_mode == 2 ? a->find_months : a->find_days, &a->find_edit.date_from);
    } else {
        a->find_edit.date_from_set = !!*a->find_from; a->find_edit.date_to_set = !!*a->find_to;
        invalid = (a->find_edit.date_from_set && fm_search_date(a->find_from, 0, &a->find_edit.date_from)) ||
            (a->find_edit.date_to_set && fm_search_date(a->find_to, 1, &a->find_edit.date_to)) ||
            (a->find_edit.date_from_set && a->find_edit.date_to_set && a->find_edit.date_from > a->find_edit.date_to);
    }
    if (!*a->find_size) a->find_edit.size_mode = 0;
    else {
        if (!a->find_edit.size_mode) a->find_edit.size_mode = 1;
        invalid |= !!fm_search_size(a->find_size, &a->find_edit.size_bytes);
    }
    if (invalid) { snprintf(d->title, sizeof(d->title), "%s",ciuki_intl_language()==CIUKI_LANG_IT ? _("Find - Check dates (DD/MM/YYYY) and size (KiB)") : _("Find - Check dates (YYYY-MM-DD) and size (KiB)")); u->dirty = 1; return 1; }
    return 0;
}
static void find_pair(struct files_app *a, unsigned index, const char *label, const char *text, int y)
{
    int w = a->ui->dialog.box.w;
    bin_control(a, index, DU_LABEL, label, 16, y, w-32, 20);
    bin_control(a, index+1, DU_EDIT, text, 16, y+20, w-32, 24);
}
static void find_dialog(struct files_app *a)
{
    const char *buttons[] = {_("&Find Now"), _("Cancel"), _("&Next Page")};
    char title[96];   /* the ampersand is an argument: it is not an accelerator */
    if (a->find_page == 0) snprintf(title, sizeof(title), _("Find: Name %c Location"), '&');
    else snprintf(title, sizeof(title), "%s", a->find_page == 1 ? _("Find: Date") : _("Find: Advanced"));
    du_message(a->ui, D_FIND, title, "", 0, buttons, 3, 0, 1);
    struct du_dialog *d = &a->ui->dialog;
    int w = a->width-16 < 540 ? a->width-16 : 540, h = 306;
    du_dialog_place(a->ui, w, h);   /* fx-owned-dialogs-2: centred in the window, or its own owned window */
    for (unsigned i = 0; i < 3; i++) d->items[i].box = (struct du_rect){d->box.x+w-300+(int)i*96, d->box.y+h-34, 90, 24};
    if (a->find_page == 0) {
        find_pair(a, 3, _("&Named (wildcards, or part of a name):"), a->find_edit.named, 36);
        find_pair(a, 5, _("&Containing text:"), a->find_edit.containing, 92);
        find_pair(a, 7, _("&Look in (folder, drive or Computer):"), a->find_edit.look_in, 148);
        bin_control(a, 9, DU_CHECKBOX, _("Include &subfolders"), 16, 210, w-32, 24)->value = (uint8_t)a->find_edit.recursive;
    } else if (a->find_page == 1) {
        find_pair(a, 3, ciuki_intl_language()==CIUKI_LANG_IT ? _("&From (DD/MM/YYYY, inclusive):") : _("&From (YYYY-MM-DD, inclusive):"), a->find_from, 36);
        find_pair(a, 5, ciuki_intl_language()==CIUKI_LANG_IT ? _("&Through (DD/MM/YYYY, inclusive):") : _("&Through (YYYY-MM-DD, inclusive):"), a->find_to, 84);
        bin_control(a, 7, DU_LABEL, _("Leave either date empty for no limit."), 16, 132, w-32, 20);
        static const char *const dates[]={N_("&Modified"),N_("&Created"),N_("Last &accessed")};
        int column=(w-32)/3;
        for (unsigned i=0;i<3;i++)
            bin_control(a,8+i,DU_RADIO,_(dates[i]),16+(int)i*column,156,column,24)->value=a->find_edit.date_kind==i;
        /* fx-explorer: Windows 98's All files / between / previous months / previous days. */
        int half=(w-32)/2;
        struct du_widget *r=bin_control(a,11,DU_RADIO,_("All f&iles"),16,190,half,24); r->total=2; r->value=a->find_date_mode==0;
        r=bin_control(a,12,DU_RADIO,_("Bet&ween the dates above"),16+half,190,half,24); r->total=2; r->value=a->find_date_mode==1;
        r=bin_control(a,13,DU_RADIO,_("Previous m&onths:"),16,220,half-70,24); r->total=2; r->value=a->find_date_mode==2;
        bin_control(a,14,DU_EDIT,a->find_months[0] ? a->find_months : "1",16+half-66,220,56,24);
        r=bin_control(a,15,DU_RADIO,_("Previous da&ys:"),16+half,220,half-70,24); r->total=2; r->value=a->find_date_mode==3;
        bin_control(a,16,DU_EDIT,a->find_days[0] ? a->find_days : "1",16+2*half-66,220,56,24);
    } else {
        bin_control(a, 3, DU_LABEL, _("Of &type (a registered type, or .txt or *.txt):"), 16, 36, w-32, 20);
        struct du_widget *type = bin_control(a, 4, DU_COMBO, "", 16, 56, w-32, 24);
        find_types_build(a); type->editable = 1; du_combo_set(type, a->find_type_items, a->find_type_count, -1);
        const char *shown = a->find_edit.type[0] ? a->find_edit.type : a->find_type_count ? a->find_type_labels[0] : "";
        for (unsigned i=0;i<a->find_type_count;i++) if (!strcmp(a->find_edit.type,a->find_type_values[i])) shown=a->find_type_labels[i];
        du_set_text(type, shown);
        find_pair(a, 5, _("&Size in KiB (blank for any size):"), a->find_size, 104);
        bin_control(a, 7, DU_CHECKBOX, _("At &most (unchecked: at least)"), 16, 176, w-32, 24)->value = a->find_edit.size_mode == 2;
    }
    d->focus = 4; d->accept = find_accept; d->accept_ctx = a; a->ui->dirty = 1;
}
static void find_stop(struct files_app *a)
{
    struct files_worker *w = a->worker;
    pthread_mutex_lock(&w->lock);
    __atomic_add_fetch(&w->revision, 1, __ATOMIC_RELEASE);
    struct files_scan *pending = w->pending, *result = w->result;
    w->pending = w->result = NULL;
    pthread_mutex_unlock(&w->lock);
    scan_free(pending); scan_free(result);
    a->loading = a->reading = a->find_running = 0;
    snprintf(a->note, sizeof(a->note), _("Search stopped. Previous results retained."));
    files_update(a);
}
static void find_criteria_dialog(struct files_app *a)
{
    if (a->find_running) { find_stop(a); return; }
    if (a->loading) { a->find_initial = 1; return; }
    if (du_dialog_id(a->ui) || a->job_active) return;
    if (!a->find_again) {
        memset(&a->find_edit, 0, sizeof(a->find_edit)); a->find_edit.recursive = 1; a->find_date_mode = 1;
        fm_display_path(a->find_edit.look_in, fm_is_recycle(a->model.path) ? FM_COMPUTER : a->model.path);
        a->find_again = 1;
    }
    if (!a->model.searching) fm_display_path(a->find_edit.look_in, fm_is_recycle(a->model.path) || fm_is_namespace(a->model.path) ? FM_COMPUTER : a->model.path);
    if (!a->type_catalog && !a->reading) (void)scan_submit(a, SCAN_TYPES, NULL, 0);   /* the Of type list */
    a->find_page = 0; find_dialog(a);
}

/* The dedicated Find window retains criteria above its ordinary results list.
 * The form builder is shared with property/dialog fixtures, but its controls
 * here are ordinary modeless widgets. Reuse the hidden Links/Web slots: no
 * global widget or memory limit changes are needed. */
static struct du_widget *find_control(struct files_app *a,unsigned index)
{ return W(a,index<15 ? W_LINK0+(int)index-3 : W_WEB_NAME+(int)index-15); }
static void find_panel_build(struct files_app *a,int initial)
{
    struct du_ui *real=a->ui;
    a->find_form->canvas.width=a->width-120; a->find_form->canvas.height=a->height;
    a->ui=a->find_form; int width=a->width; a->width-=120;
    if (initial) find_criteria_dialog(a); else find_dialog(a);
    a->width=width; a->ui=real; a->find_panel_dirty=1;
}
static int find_panel_save(struct files_app *a,int validate)
{
    struct du_dialog *d=&a->find_form->dialog;
    for (unsigned i=3;i<d->count;i++) {
        struct du_rect box=d->items[i].box; d->items[i]=*find_control(a,i); d->items[i].box=box;
    }
    int invalid=find_accept(a->find_form,validate ? 0 : 2,a);
    if (invalid) snprintf(a->note,sizeof(a->note),"%s",d->title);
    return invalid;
}
static void find_panel_layout(struct files_app *a)
{
    struct du_ui *u=a->ui; struct du_dialog *d=&a->find_form->dialog;
    if (a->find_form->canvas.width!=a->width-120) { find_panel_save(a,0); find_panel_build(a,0); }
    for (unsigned i=0;i<u->count;i++) u->widgets[i].hidden=1;
    struct du_widget *tabs=W(a,W_WEB_INFO);
    a->find_tabs[0]=(struct du_item){.text={_("Name & Location")}};
    a->find_tabs[1]=(struct du_item){.text={_("Date")}};
    a->find_tabs[2]=(struct du_item){.text={_("Advanced")}};
    *tabs=(struct du_widget){.id=W_WEB_INFO,.kind=DU_TABS,.box={6,24,a->width-12,DU_TAB_H},.items=a->find_tabs,.count=3,.active=(unsigned)a->find_page};
    for (unsigned i=3;i<d->count;i++) {
        struct du_widget *w=find_control(a,i); int id=w->id;
        if (a->find_panel_dirty) { *w=d->items[i]; w->id=id; }
        w->hidden=0;
        w->box=d->items[i].box; w->box.x-=d->box.x-6; w->box.y-=d->box.y-20;
    }
    struct du_widget *now=W(a,W_LINK_MORE), *stop=W(a,W_LINKS_LABEL), *fresh=W(a,W_WEB_DATE);
    *now=(struct du_widget){.id=W_LINK_MORE,.kind=DU_BUTTON,.box={a->width-112,60,100,26},.def=1,.disabled=(uint8_t)a->find_running};
    *stop=(struct du_widget){.id=W_LINKS_LABEL,.kind=DU_BUTTON,.box={a->width-112,94,100,26},.disabled=(uint8_t)!a->find_running};
    /* fx-w98audit: Windows 98's third Find button, New Search: clears the criteria and the results. */
    *fresh=(struct du_widget){.id=W_WEB_DATE,.kind=DU_BUTTON,.box={a->width-112,128,100,26},.disabled=(uint8_t)a->find_running};
    du_set_text(now,_("&Find Now")); du_set_text(stop,C_("menu:files-findwin","&Stop Search")); du_set_text(fresh,C_("menu:files-findwin","N&ew Search"));
    int panel=284, bottom=a->height-STATUS_H-1;
    struct du_widget *list=W(a,W_LIST); list->hidden=0; list->box=(struct du_rect){0,panel,a->width,bottom-panel};
    struct du_widget *status=W(a,W_STATUS); status->hidden=0; status->box=(struct du_rect){0,bottom,a->width,STATUS_H};
    a->find_panel_dirty=0; u->dirty=1;
}
static int find_panel_event(struct files_app *a,const struct du_event *e)
{
    if (!a->find_window || !a->find_form) return 0;
    if (e->type==DU_EV_SELECT && e->id==W_WEB_INFO && e->index>=0 && e->index<3) {
        find_panel_save(a,0); a->find_page=e->index; find_panel_build(a,0); files_update(a); return 1;
    }
    if (e->type==DU_EV_ACTIVATE && e->id==W_LINK_MORE) {
        if (a->find_running || find_panel_save(a,1)) { files_update(a); return 1; }
        a->note[0]=0;
        int e=scan_submit(a,SCAN_SEARCH,NULL,0);
        if (e) error_box(a,_("Find"),_("Cannot start the search:"),e);
        return 1;
    }
    if (e->type==DU_EV_ACTIVATE && e->id==W_LINKS_LABEL) { if (a->find_running) find_stop(a); return 1; }
    if (e->type==DU_EV_ACTIVATE && e->id==W_WEB_DATE) {
        if (a->find_running || a->loading) return 1;
        char *folder=malloc(FM_PATH); if (!folder) return 1;
        snprintf(folder,FM_PATH,"%s",a->model.searching ? a->model.query.look_in : a->model.path);
        int match_case=a->find_edit.match_case;   /* an Options menu choice, not a criterion */
        memset(&a->find_edit,0,sizeof(a->find_edit)); a->find_edit.recursive=1; a->find_edit.match_case=match_case; a->find_date_mode=1;
        a->find_from[0]=a->find_to[0]=a->find_months[0]=a->find_days[0]=a->find_size[0]=0;
        fm_display_path(a->find_edit.look_in,fm_is_recycle(folder) || fm_is_namespace(folder) ? FM_COMPUTER : folder);
        a->find_page=0; a->note[0]=0; find_panel_build(a,0);
        if (a->model.searching) (void)files_navigate(a,folder);   /* the results go; the Find window shows its starting state again */
        free(folder); files_update(a); du_focus(a->ui,find_control(a,4)->id);
        return 1;
    }
    return 0;
}
void files_find(struct files_app *a)
{
    if (a->find_running) { find_stop(a); return; }
    if (a->loading) { a->find_initial=1; return; }
    if (du_dialog_id(a->ui) || a->job_active) return;
    if (!a->find_window && a->spawn) {
        char argument[FM_PATH+6]; snprintf(argument,sizeof(argument),"find:%s",a->model.searching ? a->model.query.look_in : a->model.path);
        char *argv[]={"files",argument,NULL}; int e=spawn(a,"/Programs/files",argv);
        if (e<0) files_launch_failed(a,e);
        return;
    }
    if (!a->find_form) {
        a->find_form=calloc(1,sizeof(*a->find_form)); if (!a->find_form) { error_box(a,_("Find"),_("Cannot start the search:"),-ENOMEM); return; }
        du_init(a->find_form,a->ui->canvas.pixels,a->width-120,a->height);
        find_panel_build(a,1);
    }
    a->find_window=1; files_update(a); du_focus(a->ui,find_control(a,4)->id);
}
