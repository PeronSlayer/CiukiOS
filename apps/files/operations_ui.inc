/* SPDX-License-Identifier: MIT -- G8 controller, compiled into app.c. */
enum { D_OP_DEST=240,D_OP_LINK,D_OP_WITH,D_OP_BROWSE,D_OP_TYPES,D_OP_DDE,D_OP_DOCUMENTS=248 };
enum { OP_SEND_BASE=400,OP_NEW_BASE=460 };
struct files_operations {
    char **paths; unsigned count, type_index;
    int action, browse_with, dde_action, shortcut_stage;
    struct desk_launch_record shortcut;
    struct du_item with_rows[128]; char with_targets[128][FM_PATH], with_labels[128][128]; unsigned with_count;
    char program[260], selected[FM_PATH], sendto[FM_PATH];
    struct fm_filetype type;
    /* fx-explorer: the Edit File Type dialog's Actions list. */
    struct du_item action_rows[3+FM_VERBS]; char action_text[3+FM_VERBS][160]; int action_ref[3+FM_VERBS]; unsigned action_count; int action_edit;
    char targets[32][FM_PATH], labels[32][96], extensions[32][64];
    unsigned target_count, extension_count;
    int service,briefcase_button;
    unsigned briefcase_index,briefcase_all;
    struct fm_briefcase_record briefcase_selection;
    enum fm_briefcase_action briefcase_action;
    char service_root[FM_PATH],draft[FM_PATH];
    struct desk_launch_record mail_record;
    struct fm_briefcase briefcase;
    enum fm_briefcase_state *briefcase_states;
    struct du_item *briefcase_rows;
};
static struct files_operations *operations(struct files_app *a)
{
    if (!a->operations) a->operations=calloc(1,sizeof(*a->operations));
    return a->operations;
}
static void operations_paths_free(struct files_operations *o)
{
    for (unsigned i=0;i<o->count;i++) free(o->paths[i]);
    free(o->paths); o->paths=NULL; o->count=0;
}
static void send_service_clear(struct files_operations *);
static void operations_destroy(struct files_app *a)
{ if (a->operations) { operations_paths_free(a->operations); send_service_clear(a->operations); free(a->operations); a->operations=NULL; } }
static int operation_lister_emit(const char *name,const struct fm_meta *meta,void *ctx)
{
    struct { struct du_file_entry *rows; unsigned count,capacity; int folders; } *l=ctx;
    if (!strcmp(name,".") || !strcmp(name,"..") || (l->folders && meta->type!=FM_DIR)) return 0;
    if (l->count==l->capacity) return 0;
    if (strlen(name)>=sizeof(l->rows[0].name)) return 0;
    struct du_file_entry *e=&l->rows[l->count++]; strcpy(e->name,name); e->directory=meta->type==FM_DIR; e->size=meta->size;
#if defined(__ciuki__) || defined(__i386__)
    /* fx-sshchk round 4: the native listing carries the FAT attributes (and the internal folders'), Files' own;
     * FM_ATTR_VIEW shares the top bit with DU_FILE_ATTR_KNOWN, so only the attribute bits pass */
    e->attributes=(meta->attributes&0xffffu)|DU_FILE_ATTR_KNOWN;
#else
    e->attributes=0;   /* host listings without metadata: the dialog reads them when needed */
#endif
    return 0;
}
static int operation_list(void *ctx,const char *path,struct du_file_entry *out,unsigned cap,unsigned *count)
{
    struct files_app *a=ctx;
    struct { struct du_file_entry *rows; unsigned count,capacity; int folders; } l={out,0,cap,a->operations && (a->operations->action==FILES_COPY_TO || a->operations->action==FILES_MOVE_TO)};
    char *native=malloc(FM_PATH); if (!native) return -ENOMEM;
    int e=fm_posix_path(native,path);
    if (!e) e=a->model.fs.list(a->model.fs.ctx,native,FM_LIST_NAMES_ONLY,operation_lister_emit,&l);
    /* The initial folder may traverse lookup-only namespace views, e.g.
     * /Documents -> the session's physical Documents directory. Like
     * fm_canonical, admit the next verified directory even if its parent
     * does not enumerate that alias. Otherwise the picker stops at C: and
     * the unchanged keyboard recipe can select an unrelated destination. */
    if (!e && l.folders && fm_beneath(a->model.path,native)) {
        size_t n=strlen(native); const char *part=a->model.path+n;
        if (n==1 || *part=='/') {
            while (*part=='/') part++;
            size_t len=strcspn(part,"/");
            if (len && len<FM_NAME) {
                char name[FM_NAME]; memcpy(name,part,len); name[len]=0;
                int found=0;
                for (unsigned i=0;i<l.count;i++) if (!strcasecmp(l.rows[i].name,name)) { found=1; break; }
                char next[FM_PATH]; struct fm_meta meta;
                if (!found && l.count<cap && !fm_join(next,native,name) &&
                    !a->model.fs.stat_path(a->model.fs.ctx,next,&meta) && meta.type==FM_DIR)
                    (void)operation_lister_emit(name,&meta,&l);
            }
        }
    }
    free(native); *count=l.count; return e;
}
static int operation_spawn_record(struct files_app *a,struct desk_launch_record *r)
{
    if (a->shell_record) return a->shell_record(a,r);
    char *argv[9]; argv[0]=(char *)fm_basename(r->target);
    int n=fm_launch_arguments(r->arguments,argv+1,7); if (n<0) return n;
    argv[n+1]=NULL; return spawn(a,r->target,argv);
}
static int operation_open(struct files_app *a,const char *path)
{
    if (a->shell_open) return a->shell_open(a,path);
    struct desk_launch_record *r=calloc(1,sizeof(*r)); if (!r) return -ENOMEM;
    int e=fm_launch_resolve(&a->model.fs,path,NULL,r);
    if (e==1) {
        char *arg[2]; int n=fm_launch_arguments(r->arguments,arg,1);
        e=n==1 ? files_navigate(a,arg[0]) : -EINVAL;
    } else if (!e && !strcmp(r->target,"/Programs/files") && a->zip_list && !strncmp(r->arguments,"\"zip:/",6)) {
        char *arg[2]; int n=fm_launch_arguments(r->arguments,arg,1);
        e=n==1 ? files_navigate(a,arg[0]) : -EINVAL;
    } else if (!e) e=operation_spawn_record(a,r);
    free(r); return e;
}
static void operations_refreshed(struct files_app *a,int e)
{
    if (e<0) { fm_operation_result("shell-operation",a->model.path,e); error_box(a,_("Files"),_("Cannot complete the file operation:"),e); }
    else { a->tree_dirty=1; scan_submit(a,SCAN_REFRESH,NULL,0); }
}
enum { SHORTCUT_EDIT=4800, SHORTCUT_BROWSE };
static void shortcut_browsed(struct du_ui *u,int index,const char *text,void *ctx)
{
    (void)ctx;
    if (index==0 && text && !strchr(text,'"')) {
        char command[DU_TEXT_MAX];
        if (snprintf(command,sizeof(command),"\"%s\"",text)<(int)sizeof(command)) { du_set_text(&u->dialog.items[4],command); u->dialog.focus=4; }
    }
}
static int shortcut_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx; struct files_operations *o=a->operations;
    if (button==1) return 0;
    int e=0;
    if (button==2) {
        o->shortcut_stage=0;
        u->dialog.items[2].disabled=1;
        du_set_text(&u->dialog.items[0],_("&Next >"));
        char command[DU_TEXT_MAX];
        snprintf(command,sizeof(command),"\"%s\"%s%s",o->shortcut.target,o->shortcut.arguments[0] ? " " : "",o->shortcut.arguments);
        du_set_text(&u->dialog.items[4],command); u->dialog.items[5].hidden=0;
        du_set_text(&u->dialog.items[6],_("Type the target path and any arguments, or click Browse."));
        return 1;
    }
    if (!o->shortcut_stage) {
        char path[FM_PATH]; struct fm_meta meta;
        e=fm_command_record(u->dialog.items[4].text,_("Shortcut"),&o->shortcut);
        if (!e) e=fm_posix_path(path,o->shortcut.target);
        if (!e) e=a->model.fs.stat_path(a->model.fs.ctx,path,&meta);
        if (!e && strlen(path)>=sizeof(o->shortcut.target)) e=-ENAMETOOLONG;
        if (!e) {
            strcpy(o->shortcut.target,path); o->shortcut_stage=1;
            du_set_text(&u->dialog.items[0],_("&Finish"));
            du_set_text(&u->dialog.items[4],fm_basename(path)); u->dialog.items[4].anchor=0;
            u->dialog.items[5].hidden=1; u->dialog.items[2].disabled=0;
            du_set_text(&u->dialog.items[6],_("Type a name for this shortcut, then click Finish."));
        }
    } else {
        const char *name=u->dialog.items[4].text; size_t n=strlen(name);
        char path[FM_PATH];
        if (!n || n>=sizeof(o->shortcut.label) || strpbrk(name,"/\\:*?\"<>|") || name[n-1]==' ' || name[n-1]=='.') e=-EINVAL;
        for (const unsigned char *c=(const unsigned char *)name; !e && *c; c++) if (*c<32 || *c==127) e=-EINVAL;
        if (!e) { strcpy(o->shortcut.label,name); e=fm_shortcut_named(&a->model,&o->shortcut,name,path); }
        if (!e) return 0;
    }
    u->dialog.focus=4; du_invalidate(u,u->dialog.box);
    if (e) du_dialog_problem(u,DU_DLG_ICON_WARNING,_("Cannot create the shortcut: %s"),ciuki_strerror(-e));
    return 1;
}
static void shortcut_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct files_app *a=ctx;
    if (e->type==DU_EV_ACTIVATE && e->id==SHORTCUT_BROWSE) {
        du_dialog_nest(u);
        if (!du_file_dialog(u,D_OP_BROWSE,0,_("Browse"),a->model.path,"",operation_list,a)) {
            u->dialog.on_result=shortcut_browsed; u->dialog.result_ctx=a;
        }
    }
}
static void shortcut_wizard(struct files_app *a)
{
    struct files_operations *o=a->operations; o->action=FILES_NEW_SHORTCUT; o->shortcut_stage=0; memset(&o->shortcut,0,sizeof(o->shortcut));
    const char *const buttons[]={_("&Next >"),_("Cancel"),_("< &Back")};
    du_form_dialog(a->ui,D_OP_LINK,_("Create Shortcut"),"",460,220,buttons,3,1);
    struct du_dialog *d=&a->ui->dialog;
    d->accept=shortcut_accept; d->accept_ctx=a; d->changed=shortcut_changed; d->sheet_ctx=a;
    du_property_control(a->ui,4,DU_EDIT,SHORTCUT_EDIT,(struct du_rect){16,70,320,24},"");
    du_property_control(a->ui,5,DU_BUTTON,SHORTCUT_BROWSE,(struct du_rect){344,70,96,24},_("&Browse..."));
    du_property_control(a->ui,6,DU_LABEL,0,(struct du_rect){16,24,424,40},_("Type the target path and any arguments, or click Browse."));
    d->items[2].disabled=1; d->focus=4;
}
enum { DOCUMENTS_TARGET=4820, DOCUMENTS_BROWSE };
static int documents_accept(struct du_ui *u,int button,void *ctx)
{
    (void)ctx; if (button==1) return 0;
    int e=documents_set(u->dialog.items[4].text);
    if (e) { u->dialog.focus=4; return du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot change the document folder: %s"),ciuki_strerror(-e)); }
    return 0;
}
static void documents_browsed(struct du_ui *u,int index,const char *text,void *ctx)
{ (void)ctx; if (!index) { du_set_text(&u->dialog.items[4],text); u->dialog.focus=4; } }
static void documents_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct files_app *a=ctx;
    if (e->type==DU_EV_ACTIVATE && e->id==DOCUMENTS_BROWSE) {
        char initial[DU_TEXT_MAX]; snprintf(initial,sizeof(initial),"%s",u->dialog.items[4].text);
        struct du_folder_options o={.title=_("Select a document folder"),.initial=initial,.flags=DU_FOLDER_EDITBOX,.lister=operation_list,.lister_ctx=a};
        du_dialog_nest(u);
        if (!du_folder_dialog(u,D_OP_DEST,&o)) { u->dialog.on_result=documents_browsed; u->dialog.result_ctx=a; }
    }
}
void files_documents_properties(struct files_app *a)
{
    if (!operations(a)) return;
    a->operations->action=0;
    static const char *const buttons[]={"OK","Cancel"};
    du_form_dialog(a->ui,D_OP_DOCUMENTS,_("My Documents Properties"),"",460,200,buttons,2,1);
    struct du_dialog *d=&a->ui->dialog;
    d->accept=documents_accept; d->accept_ctx=a; d->changed=documents_changed; d->sheet_ctx=a;
    char documents[161];
    du_property_control(a->ui,4,DU_EDIT,DOCUMENTS_TARGET,(struct du_rect){16,65,320,24},profile_documents(documents));
    du_property_control(a->ui,5,DU_BUTTON,DOCUMENTS_BROWSE,(struct du_rect){344,65,96,24},_("&Browse..."));
    du_property_control(a->ui,6,DU_LABEL,0,(struct du_rect){16,22,424,38},_("&Target folder for new documents:"))->buddy=DOCUMENTS_TARGET;
    d->focus=4;
}
static int with_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx; struct files_operations *o=a->operations;
    if (button==1) return 0;
    if (strlen(u->dialog.items[3].text)>=sizeof(o->program)) return 1;
    strcpy(o->program,u->dialog.items[3].text);
    if (button==2) { o->browse_with=1; return 0; }
    if (a->zip_list && zip_file(o->selected) && !strcmp(o->program,_("Compressed (zipped) Folders"))) {
        int error=0;
        if (u->dialog.items[4].value) error=fm_registry_set(".zip","","CompressedFolder");
        if (error<0) return du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot open the file or save the association: %s (%d)"),ciuki_strerror(-error),-error);
        zip_open_folder(a,o->selected); return 0;
    }
    char *native=malloc(FM_PATH); if (!native) return 1;
    int e=fm_posix_path(native,o->program); struct fm_meta meta;
    if (!e) e=a->model.fs.stat_path(a->model.fs.ctx,native,&meta);
    if (!e && meta.type!=FM_FILE) e=-EINVAL;
    if (!e && u->dialog.items[4].value) e=fm_associate(o->selected,native);
    if (!e) {
        struct desk_launch_record *r=calloc(1,sizeof(*r));
        if (!r) e=-ENOMEM;
        else {
            if (strchr(o->selected,'"') || strlen(native)>=sizeof(r->target)) e=-E2BIG;
            else {
                /* fx-openwith round 2: a program the Open With list names (Applications\<name>\shell\open\command) applies its
                 * registered command: its own switches and the position of %1, as Windows 98's Open With does. A program typed or
                 * browsed that no such key names, or a template this launcher cannot expand, gets the file as its only argument in
                 * the spelling the program takes (a Win32 program: its full Win32 path). */
                e=-ENOENT;
                for (unsigned i=0;i<4096 && e;i++) {
                    char name[260],key[340],command[FM_PATH],*args[8],program[FM_PATH];
                    if (fm_registry_enum("Applications",i,name,sizeof(name))) break;
                    snprintf(key,sizeof(key),"Applications\\%s\\shell\\open\\command",name);
                    if (fm_registry_get(key,"",command,sizeof(command))) continue;
                    char first[FM_PATH]; strcpy(first,command);
                    int n=fm_launch_arguments(first,args,8);
                    if (n<1 || fm_posix_path(program,args[0]) || !fm_same_path(program,native)) continue;
                    e=fm_command_record(command,o->selected,r);
                    if (!e) strcpy(r->target,native);
                }
                if (e) {
                    memset(r,0,sizeof(*r)); strcpy(r->target,native);
                    e=lp_append_document(r,lp_target_kind(native),o->selected);
                }
                if (!e) { r->show=1; snprintf(r->label,sizeof(r->label),"%.63s",fm_basename(o->selected)); e=operation_spawn_record(a,r); }
            }
            free(r);
        }
    }
    free(native);
    if (e<0) return du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot open the file or save the association: %s (%d)"),ciuki_strerror(-e),-e);
    return 0;
}
static int with_program_emit(const char *name,const struct fm_meta *meta,void *ctx)
{
    struct files_operations *o=ctx;
    if (meta->type!=FM_FILE || o->with_count==128) return 0;
    unsigned n=o->with_count;
    if (snprintf(o->with_targets[n],FM_PATH,"/Programs/%s",name)>=FM_PATH) return 0;
    const struct desk_catalog_entry *app=desk_catalog_find(name);
    snprintf(o->with_labels[n],sizeof(o->with_labels[n]),"%s",app ? D_("desktop",app->label) : name);
    o->with_rows[n]=(struct du_item){.text={o->with_labels[n]}}; o->with_count++; return 0;
}
static void with_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct files_app *a=ctx; struct files_operations *o=a->operations;
    if (e->id!=4802 || e->index<0 || (unsigned)e->index>=o->with_count) return;
    if (e->type!=DU_EV_SELECT && e->type!=DU_EV_OPEN) return;
    for (unsigned i=0;i<o->with_count;i++) o->with_rows[i].selected=i==(unsigned)e->index;
    du_set_text(&u->dialog.items[3],o->with_targets[e->index]); u->dirty=1;
}
static void with_programs(struct files_app *a)
{
    struct files_operations *o=a->operations; o->with_count=0;
    if (a->zip_list && zip_file(o->selected)) {
        snprintf(o->with_targets[0],FM_PATH,"%s",_("Compressed (zipped) Folders"));
        snprintf(o->with_labels[0],sizeof(o->with_labels[0]),"%s",_("Compressed (zipped) Folders"));
        o->with_rows[0]=(struct du_item){.text={o->with_labels[0]}}; o->with_count=1;
    }
    (void)a->model.fs.list(a->model.fs.ctx,"/Programs",FM_LIST_NAMES_ONLY,with_program_emit,o);
    for (unsigned i=0;i<4096 && o->with_count<128;i++) {
        char name[260],key[340],command[FM_PATH];
        int e=fm_registry_enum("Applications",i,name,sizeof(name)); if (e) break;
        snprintf(key,sizeof(key),"Applications\\%s\\shell\\open\\command",name);
        if (fm_registry_get(key,"",command,sizeof(command))) continue;
        char *args[8]; int n=fm_launch_arguments(command,args,8); if (n<1) continue;
        char native[FM_PATH]; if (fm_posix_path(native,args[0])) continue;
        unsigned k=0; while (k<o->with_count && !fm_same_path(native,o->with_targets[k])) k++;
        if (k<o->with_count) continue;
        strcpy(o->with_targets[k],native); snprintf(o->with_labels[k],sizeof(o->with_labels[k]),"%s",name);
        o->with_rows[k]=(struct du_item){.text={o->with_labels[k]}}; o->with_count++;
    }
}
static void open_with(struct files_app *a,const char *path)
{
    struct files_operations *o=operations(a); if (!o) return;
    if (path!=o->selected) snprintf(o->selected,sizeof(o->selected),"%s",path);
    if (!o->program[0]) strcpy(o->program,"/Programs/ciuknote");
    o->action=FILES_OPEN_WITH; o->browse_with=0;
    const char *buttons[] = {_("&Open"),_("Cancel"),_("&Browse...")};
    du_message(a->ui,D_OP_WITH,_("Open With"),_("Choose the program to open this file."),DU_DLG_ICON_NONE,buttons,3,0,1);
    struct du_dialog *d=&a->ui->dialog; int w=a->width-12<510?a->width-12:510;
    int height=a->height<430 ? a->height-12 : 410;
    du_dialog_place(a->ui,w,height);   /* fx-owned-dialogs-2: centred in the window, or its own owned window */
    for (unsigned i=0;i<3;i++) d->items[i].box=(struct du_rect){d->box.x+w-260+(int)i*82,d->box.y+height-34,78,23};
    bin_control(a,5,DU_LABEL,_("&Program (for example ciuknote or C:\\Windows\\App.exe):"),14,height-140,w-28,38);
    bin_control(a,3,DU_EDIT,o->program,14,height-98,w-28,23);
    bin_control(a,4,DU_CHECKBOX,_("&Always use this program to open this type of file"),14,height-66,w-28,24);
    with_programs(a);
    struct du_widget *list=bin_control(a,6,DU_LISTVIEW,"",14,60,w-28,height-206);
    list->id=4802; list->view=DU_LIST; list->items=o->with_rows; list->count=o->with_count;
    d->changed=with_changed; d->sheet_ctx=a;
    d->focus=o->with_count ? 6 : 3; d->accept=with_accept; d->accept_ctx=a;
    du_invalidate(a->ui,(struct du_rect){d->box.x-4,d->box.y-4,d->box.w+12,d->box.h+12});
}
/* fx-explorer: Windows 98's Edit File Type dialog. Description, icon and
 * the Actions list (New, Edit, Remove, Set Default); each action names its
 * application and optional DDE conversation (Windows 98 Resource Kit,
 * "Associating File Types with Applications"; docs/validation/fx-explorer.md). */
enum { TY_EXT=5,TY_DESC=6,TY_ICON=7,TY_ACTIONS=8,TY_NEW=9,TY_EDIT=10,TY_REMOVE=11,TY_DEFAULT=12,TY_CONFIRM=13,TY_LABEL=14 };
enum { TY_ID_NEW=494,TY_ID_EDIT,TY_ID_REMOVE,TY_ID_DEFAULT,TY_ID_ACTIONS };
static const char *const type_standard[]={"open","edit","print"};
static const char *type_action_name(const struct fm_filetype *t,int ref)
{ return ref<3 ? type_standard[ref] : t->verbs[ref-3].name; }
static const char *type_action_label(const struct fm_filetype *t,int ref)
{
    if (ref<3) return t->labels[ref][0] ? t->labels[ref] : ref==0 ? _("&Open") : ref==1 ? _("&Edit") : _("&Print");
    return t->verbs[ref-3].label[0] ? t->verbs[ref-3].label : t->verbs[ref-3].name;
}
/* The rows of the Actions list: the standard verbs with a command and every other verb. */
static void type_rows(struct files_app *a)
{
    struct files_operations *o=a->operations; struct fm_filetype *t=&o->type; o->action_count=0;
    for (int ref=0;ref<3+(int)t->verb_count;ref++) {
        if (ref<3 && (t->removed[ref] || !t->commands[ref][0])) continue;
        unsigned n=o->action_count++; o->action_ref[n]=ref;
        char label[128]; unsigned k=0;
        for (const char *p=type_action_label(t,ref);*p && k+1<sizeof(label);p++) if (*p!='&' || p[1]=='&') label[k++]=*p;
        label[k]=0;
        snprintf(o->action_text[n],sizeof(o->action_text[n]),"%s%s",label,!strcasecmp(type_action_name(t,ref),t->verb)?_(" (default)"):"");
        o->action_rows[n]=(struct du_item){.text={o->action_text[n]}};
    }
    struct du_widget *list=&a->ui->dialog.items[TY_ACTIONS];
    list->items=o->action_rows; list->count=o->action_count; if (list->active>=list->count) list->active=0;
    int none=!o->action_count;
    a->ui->dialog.items[TY_EDIT].disabled=a->ui->dialog.items[TY_REMOVE].disabled=a->ui->dialog.items[TY_DEFAULT].disabled=(uint8_t)none;
}
static void type_show(struct files_app *a)
{
    struct fm_filetype *t=&a->operations->type; struct du_dialog *d=&a->ui->dialog;
    du_set_text(&d->items[TY_EXT],t->extension); du_set_text(&d->items[TY_DESC],t->description);
    du_set_text(&d->items[TY_ICON],t->icon);
    d->items[TY_CONFIRM].value=!(t->edit_flags&0x10000u);
    type_rows(a);
}
/* The sheet's edits go into the record before a nested dialog replaces it. */
static int type_capture(struct files_app *a,char *text,size_t cap)
{
    struct du_dialog *d=&a->ui->dialog; struct fm_filetype *t=&a->operations->type;
    if (strlen(d->items[TY_EXT].text)>=sizeof(t->extension)) { snprintf(text,cap,"%s",_("The extension is too long.")); return -1; }
    if (strcasecmp(t->extension,d->items[TY_EXT].text)) {
        /* Editing the extension starts a different type. Never overwrite
         * the ProgID which belongs to the type previously displayed. */
        t->progid[0]=0; memset(t->command_types,0,sizeof(t->command_types)); t->loaded_count=0;
    }
    snprintf(t->extension,sizeof(t->extension),"%.63s",d->items[TY_EXT].text);
    snprintf(t->description,sizeof(t->description),"%.259s",d->items[TY_DESC].text);
    snprintf(t->icon,sizeof(t->icon),"%.259s",d->items[TY_ICON].text);
    if (d->items[TY_CONFIRM].value) t->edit_flags&=~0x10000u; else t->edit_flags|=0x10000u;
    return 0;
}
static int type_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx; struct files_operations *o=a->operations; struct fm_filetype *t=&o->type;
    if (button==1) return 0;
    char problem[96];
    if (type_capture(a,problem,sizeof(problem))) return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",problem);
    if (button==4) {
        int e=fm_filetype_remove(t->extension);
        if (e) return du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot remove this association: %s (%d)"),ciuki_strerror(-e),-e);
        return 0;
    }
    if (button==2 || button==3) {
        int e=0;
        if (button==3) {
            for (unsigned i=0;i<4096;i++) {
                char name[260]; e=fm_registry_enum("",o->type_index++,name,sizeof(name));
                if (e) { o->type_index=0; break; }
                if (name[0]=='.' && strlen(name)<sizeof(t->extension)) {
                    strcpy(t->extension,name);
                    e=fm_filetype_get(t);
                    if (e==-ENOENT) continue;
                    break;
                }
            }
        }
        if (!e) e=fm_filetype_get(t);
        if (e) du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot read this registered type: %s (%d)"),ciuki_strerror(-e),-e);
        else { u->dialog.text[0]=0; type_show(a); }
        return 1;
    }
    if (!t->progid[0]) snprintf(t->progid,sizeof(t->progid),"CiukiOS%s",t->extension);
    if (!t->verb[0]) strcpy(t->verb,"open");
    int e=fm_filetype_set(t);
    if (e) return du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot save this file type: %s (%d)"),ciuki_strerror(-e),-e);
    return 0;
}
static void file_types_sheet(struct files_app *a);
enum { TA_LABEL=2,TA_COMMAND=3,TA_DDE=4,TA_MESSAGE=5,TA_APPLICATION=6,TA_IFEXEC=7,TA_TOPIC=8 };
static int type_action_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx; struct files_operations *o=a->operations; struct fm_filetype *t=&o->type;
    if (button) return 0;
    struct du_dialog *d=&u->dialog; const char *label=d->items[TA_LABEL].text,*command=d->items[TA_COMMAND].text;
    if (!label[0] || !command[0]) return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("Type the action's name and the application that performs it."));
    if (strlen(label)>=128 || strlen(command)>=1024) return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("The application command is too long."));
    for (unsigned i=0;i<4;i++) if (strlen(d->items[TA_MESSAGE+i].text)>=(i==0 || i==2 ? 1024u : 260u))
        return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("The DDE field is too long."));
    int ref=o->action_edit;
    if (ref<0) {
        /* A new action's key is its name without the access-key ampersands. */
        char name[64]; unsigned k=0;
        for (const char *p=label;*p && k+1<sizeof(name);p++) if (*p!='&' && *p!='\\' && *p!='/' && (unsigned char)*p>=32) name[k++]=*p;
        name[k]=0;
        int standard=!strcasecmp(name,"open") ? 0 : !strcasecmp(name,"edit") ? 1 : !strcasecmp(name,"print") ? 2 : -1;
        int duplicate=standard>=0 && !t->removed[standard] && t->commands[standard][0];
        for (unsigned i=0;i<t->verb_count;i++) duplicate|=!strcasecmp(t->verbs[i].name,name);
        if (!name[0] || duplicate) return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("An action with this name already exists."));
        if (standard>=0) { ref=standard; t->removed[standard]=0; }
        else {
            if (t->verb_count>=FM_VERBS) return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("This file type cannot have more actions."));
            ref=3+(int)t->verb_count++; memset(&t->verbs[ref-3],0,sizeof(t->verbs[ref-3])); snprintf(t->verbs[ref-3].name,64,"%s",name);
        }
    }
    int dde=d->items[TA_DDE].value;
    char *fields[4]; unsigned caps[4]={1024,260,1024,260};
    if (ref<3) {
        snprintf(t->labels[ref],sizeof(t->labels[ref]),"%s",label); snprintf(t->commands[ref],sizeof(t->commands[ref]),"%s",command);
        fields[0]=t->dde[ref].command; fields[1]=t->dde[ref].application; fields[2]=t->dde[ref].ifexec; fields[3]=t->dde[ref].topic;
    } else {
        struct fm_verb *v=&t->verbs[ref-3];
        snprintf(v->label,sizeof(v->label),"%s",label); snprintf(v->command,sizeof(v->command),"%s",command);
        fields[0]=v->dde.command; fields[1]=v->dde.application; fields[2]=v->dde.ifexec; fields[3]=v->dde.topic;
    }
    for (unsigned i=0;i<4;i++) snprintf(fields[i],caps[i],"%s",dde ? d->items[TA_MESSAGE+i].text : "");
    return 0;
}
static int type_action_event(struct du_ui *u,const struct du_event *e)
{
    struct du_dialog *d=&u->dialog;
    if (e->type==DU_EV_CHANGE && e->id==d->items[TA_DDE].id) {
        for (unsigned i=0;i<4;i++) d->items[TA_MESSAGE+i].disabled=d->items[9+i].disabled=(uint8_t)!d->items[TA_DDE].value;
        du_invalidate(u,d->box);
    }
    return 0;
}
/* The New Action / Editing action dialog; ref -1 adds an action. */
static void type_action(struct files_app *a,int ref)
{
    struct files_operations *o=a->operations; struct fm_filetype *t=&o->type;
    char problem[96];
    if (type_capture(a,problem,sizeof(problem))) { du_dialog_problem(a->ui,DU_DLG_ICON_WARNING,"%s",problem); return; }   /* fx-nestdlg */
    o->action_edit=ref;
    const char *label=ref<0 ? "" : type_action_label(t,ref),*command=ref<0 ? "" : ref<3 ? t->commands[ref] : t->verbs[ref-3].command;
    const char *fields[4]={"","","",""};
    if (ref>=0 && ref<3) { fields[0]=t->dde[ref].command; fields[1]=t->dde[ref].application; fields[2]=t->dde[ref].ifexec; fields[3]=t->dde[ref].topic; }
    else if (ref>=3) { const struct fm_verb *v=&t->verbs[ref-3]; fields[0]=v->dde.command; fields[1]=v->dde.application; fields[2]=v->dde.ifexec; fields[3]=v->dde.topic; }
    const char *buttons[] = {_("&OK"),_("Cancel")};
    du_message(a->ui,D_OP_DDE,ref<0 ? _("New Action") : _("Editing action for type"),"",0,buttons,2,0,1);
    struct du_dialog *d=&a->ui->dialog; int w=a->width-12<560?a->width-12:560;
    du_dialog_place(a->ui,w,330);   /* fx-owned-dialogs-2: owned by File Types (a dialog of a dialog) */
    for (unsigned i=0;i<2;i++) d->items[i].box=(struct du_rect){d->box.x+w-178+(int)i*82,d->box.y+296,78,23};
    bin_control(a,13,DU_LABEL,_("&Action:"),12,40,w-24,20);
    bin_control(a,TA_LABEL,DU_EDIT,label,12,60,w-24,23);
    bin_control(a,14,DU_LABEL,_("A&pplication used to perform action:"),12,90,w-24,20);
    bin_control(a,TA_COMMAND,DU_EDIT,command,12,110,w-24,23);
    int dde=fields[0][0] || fields[1][0] || fields[2][0] || fields[3][0];
    bin_control(a,TA_DDE,DU_CHECKBOX,_("&Use DDE"),12,140,w-24,22)->value=(uint8_t)dde;
    const char *labels[]={_("DDE &Message:"),_("Appl&ication:"),_("DDE Application &Not Running:"),_("&Topic:")};
    for (unsigned i=0;i<4;i++) {
        bin_control(a,9+i,DU_LABEL,labels[i],28,170+(int)i*30,200,22)->disabled=(uint8_t)!dde;
        bin_control(a,TA_MESSAGE+i,DU_EDIT,fields[i],232,170+(int)i*30,w-244,22)->disabled=(uint8_t)!dde;
    }
    d->focus=TA_LABEL; d->accept=type_action_accept; d->accept_ctx=a; d->on_event=type_action_event;
    du_invalidate(a->ui,(struct du_rect){d->box.x-4,d->box.y-4,d->box.w+12,d->box.h+12});
}
static void file_types(struct files_app *a)
{
    struct files_operations *o=operations(a); if (!o) return;
    memset(&o->type,0,sizeof(o->type));
    strcpy(o->type.extension,a->type_extension[0]?a->type_extension:".txt"); a->type_extension[0]=0;
    (void)fm_filetype_get(&o->type); if (!o->type.verb[0]) strcpy(o->type.verb,"open");
    file_types_sheet(a);
}
static int type_sheet_event(struct du_ui *u,const struct du_event *event)
{
    struct files_app *a=u->dialog.accept_ctx; struct files_operations *o=a->operations; struct fm_filetype *t=&o->type;
    struct du_widget *list=&u->dialog.items[TY_ACTIONS];
    int ref=list->active<o->action_count ? o->action_ref[list->active] : -1;
    if ((event->type==DU_EV_ACTIVATE && event->id==TY_ID_EDIT) || (event->type==DU_EV_OPEN && event->id==TY_ID_ACTIONS)) {
        if (ref>=0) type_action(a,ref);
        return 1;
    }
    if (event->type==DU_EV_ACTIVATE && event->id==TY_ID_NEW) { type_action(a,-1); return 1; }
    if (event->type==DU_EV_ACTIVATE && event->id==TY_ID_REMOVE && ref>=0) {
        if (ref<3) t->removed[ref]=1;
        else { memmove(&t->verbs[ref-3],&t->verbs[ref-2],(t->verb_count-(unsigned)ref+2)*sizeof(t->verbs[0])); t->verb_count--; }
        type_rows(a); du_invalidate(u,u->dialog.box); return 1;
    }
    if (event->type==DU_EV_ACTIVATE && event->id==TY_ID_DEFAULT && ref>=0) {
        snprintf(t->verb,sizeof(t->verb),"%s",type_action_name(t,ref)); type_rows(a); du_invalidate(u,u->dialog.box); return 1;
    }
    return 0;
}
static void file_types_sheet(struct files_app *a)
{
    const char *buttons[] = {_("&Save"),_("Cancel"),_("&Load"),_("&Next Type"),_("&Remove")};
    du_message(a->ui,D_OP_TYPES,_("Folder Options - File Types"),"",0,buttons,4,0,1);
    struct du_dialog *d=&a->ui->dialog; int w=a->width-12<600?a->width-12:600;
    int h=a->height-12<390?a->height-12:390;
    du_dialog_place(a->ui,w,h);   /* fx-owned-dialogs-2: centred in the window, or its own owned window */
    /* du_message's stock row holds four buttons; this custom sheet lays
     * out five and supplies the fifth closing-button identity explicitly. */
    bin_control(a,4,DU_BUTTON,buttons[4],0,0,1,1)->id=d->items[0].id-4;
    d->buttons=5;
    int bw=(w-24)/5;
    for (unsigned i=0;i<5;i++) d->items[i].box=(struct du_rect){d->box.x+12+(int)i*bw,d->box.y+h-30,bw-4,23};
    static const char *const labels[]={N_("Extension:"),N_("Description:"),N_("Icon:"),N_("&Actions:")};
    for (unsigned i=0;i<3;i++) {
        bin_control(a,TY_LABEL+i,DU_LABEL,_(labels[i]),12,40+(int)i*28,112,22);
        bin_control(a,TY_EXT+i,DU_EDIT,"",128,40+(int)i*28,w-142,22);
    }
    bin_control(a,TY_LABEL+3,DU_LABEL,_(labels[3]),12,124,112,22);
    int list_h=h-124-30-34-8, bx=w-12-120;
    struct du_widget *list=bin_control(a,TY_ACTIONS,DU_LISTVIEW,"",128,124,bx-128-8,list_h);
    list->id=TY_ID_ACTIONS; list->view=DU_LIST;
    static const char *const actions[]={N_("&New..."),N_("&Edit..."),N_("Re&move"),N_("&Set Default")};
    for (unsigned i=0;i<4;i++) bin_control(a,TY_NEW+i,DU_BUTTON,_(actions[i]),bx,124+(int)i*28,120,24)->id=TY_ID_NEW+(int)i;
    bin_control(a,TY_CONFIRM,DU_CHECKBOX,_("&Confirm open after download"),128,124+list_h+6,w-142,22);
    d->focus=TY_EXT; d->accept=type_accept; d->accept_ctx=a; d->on_event=type_sheet_event; type_show(a);
    du_invalidate(a->ui,(struct du_rect){d->box.x-4,d->box.y-4,d->box.w+12,d->box.h+12});
}
#include "sendto_ui.inc"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */

static int sendto_emit(const char *name,const struct fm_meta *meta,void *ctx)
{
    struct files_app *a=ctx; struct files_operations *o=a->operations;
    if (name[0]=='.') return 0;
    unsigned i=o->target_count;
    /* A registered provider replaces its built-in item, rather than leaving
     * an always-unavailable Mail/Briefcase entry next to a working one. */
    if (meta->type==FM_FILE) {
        if (!strcasecmp(name,"Mail Recipient.lnk")) i=3;
        else if (!strcasecmp(name,"Briefcase.lnk")) i=4;
        else if (!strcasecmp(name,"Compressed (zipped) Folder.ZFSendToTarget")) i=5;   /* Windows XP's SendTo entry */
    }
    if (i>=32) return 0;
    if (fm_join(o->targets[i],o->sendto,name)) return 0;
    if (i<6) return 0;
    snprintf(o->labels[i],sizeof(o->labels[i]),"%.95s",name);
    char *ext=(char *)ciuki_reg_suffix(o->labels[i],".lnk"); if (ext) *ext=0;
    o->target_count++; return 0;
}
static void sendto_menu_build(struct files_app *a,int show)
{
    struct files_operations *o=operations(a); if (!o) return;
    o->target_count=0; a->popup_count=0;
    /* fx-explorerperf round 5: Windows XP's Send To > Compressed (zipped) Folder (zip_edit.inc zip_edit_sendto) */
    static const char *const names[]={N_("Desktop (create shortcut)"),N_("My Documents"),N_("Floppy (A:)"),N_("Mail Recipient"),N_("Briefcase"),N_("Compressed (zipped) Folder")};
    for (unsigned i=0;i<6;i++) { snprintf(o->labels[i],sizeof(o->labels[i]),"%s",_(names[i])); o->targets[i][0]=0; }
    o->target_count=6;
    const char *root=profile_root_path();
    if (root) snprintf(o->sendto,sizeof(o->sendto),"%s/SendTo",root);
    else snprintf(o->sendto,sizeof(o->sendto),"%s",FM_SENDTO);
    /* Accelerator discovery also asks for cascades. Enumeration must not
     * create a folder and reorder a listing during an unrelated action. */
    if (show) (void)a->model.fs.mkdir(a->model.fs.ctx,o->sendto);
    (void)a->model.fs.list(a->model.fs.ctx,o->sendto,FM_LIST_NAMES_ONLY,sendto_emit,a);
    for (unsigned i=0;i<o->target_count;i++) popup_add(a,o->labels[i],OP_SEND_BASE+(int)i,i==5 && !a->zip_update ? DU_ITEM_DISABLED : 0);
    if (show) du_popup(a->ui,a->popup,a->popup_count,40,60,W_LIST);
}
static int operations_send(struct files_app *a,unsigned index)
{
    struct files_operations *o=a->operations; if (!o || index>=o->target_count) return -EINVAL;
    operations_paths_free(o); int e=selection_paths(a,&o->paths,&o->count); if (e) return e;
    if (index==0) {
        struct fm_model *desktop=calloc(1,sizeof(*desktop)); if (!desktop) e=-ENOMEM;
        else { fm_init(desktop,&a->model.fs); profile_child(desktop->path,sizeof(desktop->path),"Desktop"); /* sec-user-04 */ e=fm_link_selection(desktop,o->paths,o->count); fm_destroy(desktop); free(desktop); }  /* l10n-ignore */
    } else if (index==1 || index==2) {
        char documents[161];
        e=start_job(a,FM_COPY,o->paths,o->count,index==1?profile_documents(documents):"/mnt/a");
    }
    else if (index==5) { e=zip_edit_sendto(a,o->paths,o->count); operations_paths_free(o); return e; }
    else if ((index==3 || index==4) && !o->targets[index][0]) {
        if(index==3)snprintf(o->service_root,sizeof(o->service_root),"%s/Mail Drafts",profile_home());
        else { o->service_root[0]=0;briefcase_default(o); }
        e=send_service_start(a,index==3?OP_SERVICE_MAIL:OP_SERVICE_ADD);
        if(!e)return 0;
    } else {
        struct desk_launch_record *r=calloc(1,sizeof(*r)); struct fm_meta meta;
        if (!r) e=-ENOMEM;
        else {
            e=a->model.fs.stat_path(a->model.fs.ctx,o->targets[index],&meta);
            if (!e && meta.type==FM_DIR) e=start_job(a,FM_COPY,o->paths,o->count,o->targets[index]);
            else if (!e) {
                e=fm_launch_resolve(&a->model.fs,o->targets[index],NULL,r);
                if (e==1) {
                    char *args[1]; int n=fm_launch_arguments(r->arguments,args,1);
                    e=index<6 ? -ENOEXEC : n==1?start_job(a,FM_COPY,o->paths,o->count,args[0]):-EINVAL;
                } else if (!e) {
                    /* fx-openwith: each dropped file in the spelling the program takes. */
                    int kind=lp_target_kind(r->target);
                    for (unsigned i=0;i<o->count && !e;i++) {
                        if (strchr(o->paths[i],'"')) e=-E2BIG;
                        else e=lp_append_document(r,kind,o->paths[i]);
                    }
                    if (!e) e=operation_spawn_record(a,r);
                }
            }
            free(r);
        }
    }
    operations_paths_free(o); return e;
}
static void registered_new_build(struct files_app *a,int show)
{
    struct files_operations *o=operations(a); if (!o) return;
    o->extension_count=0; a->popup_count=0;
    int failure=0;
    for (unsigned i=0;i<4096 && o->extension_count<32;i++) {
        char ext[260],key[300],value[FM_PATH]; int e=fm_registry_enum("",i,ext,sizeof(ext));
        if (e) { if(e!=-ENOENT)failure=e;break; }
        if (ext[0]!='.' || strlen(ext)>=64) continue;
        snprintf(key,sizeof(key),"%s\\ShellNew",ext);
        /* fx-explorer: any ShellNew form (Command, Data, FileName, NullFile)
         * under the type's description, as Windows 98's New menu shows it. */
        static const char *const forms[]={"Command","Data","FileName","NullFile"};
        e=-ENOENT;
        for (unsigned f=0;f<4 && e==-ENOENT;f++) {
            e=fm_registry_get(key,forms[f],value,sizeof(value));
            if (e==-EINVAL) e=0;   /* a REG_BINARY Data value exists */
        }
        if(e) { if(e==-ENOENT)continue;failure=e;break; }
        unsigned n=o->extension_count++; strcpy(o->extensions[n],ext);
        char label[260]; e=fm_shellnew_label(ext,label,sizeof(label)); if (e) { failure=e; break; }
        snprintf(o->labels[n],sizeof(o->labels[n]),"%.95s",label);
        popup_add(a,o->labels[n],OP_NEW_BASE+(int)n,0);
    }
    if (failure && !show) { a->popup_count=0; return; }
    if(failure) { fm_operation_result("new-template",a->model.path,failure);error_box(a,_("New"),_("Cannot complete the file operation:"),failure);return; }
    if (!show) return;
    if (a->popup_count) du_popup(a->ui,a->popup,a->popup_count,40,60,W_LIST);
    else du_message(a->ui,D_INFO,_("New"),_("No additional document templates are registered."),DU_DLG_ICON_INFO,NULL,0,0,0);
}
static const struct du_menu_item *operations_submenu(struct files_app *a,int id,unsigned *count)
{
    if (id==FILES_SEND_TO) {
        sendto_menu_build(a,0); *count=a->popup_count;
        memcpy(a->send_items,a->popup,*count*sizeof(*a->send_items)); return a->send_items;
    }
    registered_new_build(a,0);
    unsigned n=a->popup_count;
    memcpy(a->new_items+4,a->popup,n*sizeof(*a->new_items));
    a->new_items[0]=(struct du_menu_item){C_("menu:files-new","New &Folder"),C_NEW_FOLDER,0,0,0};
    a->new_items[1]=(struct du_menu_item){C_("menu:files-new","New &Text Document"),C_NEW_TEXT,0,0,0};
    a->new_items[2]=(struct du_menu_item){C_("menu:files-new","New &Shortcut..."),FILES_NEW_SHORTCUT,0,0,0};
    a->new_items[3]=(struct du_menu_item){C_("menu:files-new","New &Bitmap Image"),FILES_NEW_BITMAP,0,0,0};
    *count=n+4; return a->new_items;
}
static int operations_undo_prepare(void *ctx)
{
    struct files_app *a=ctx; fm_job_destroy(&a->job);
    return fm_operation_result("undo",FM_UNDO_FILE,fm_undo_start(&a->job,&a->model.fs));
}
static int operations_command(struct files_app *a,int id)
{
    if (!((id>=FILES_UNDO && id<=FILES_BRIEFCASE_STATUS) || (id>=OP_SEND_BASE && id<OP_SEND_BASE+32) || (id>=OP_NEW_BASE && id<OP_NEW_BASE+32))) return 0;
    if (a->loading || a->job_active || du_dialog_id(a->ui)) return 1;
    struct files_operations *o=operations(a); if (!o) { error_box(a,_("Files"),_("Cannot open the file operation:"),-ENOMEM); return 1; }
    if (id==FILES_TYPES) { file_types(a); return 1; }
    if (id==FILES_BRIEFCASE_STATUS) {
        o->service_root[0]=0;briefcase_default(o);int e=send_service_start(a,OP_SERVICE_STATUS);
        if(e)error_box(a,_("Briefcase"),_("Cannot open the Briefcase:"),e);return 1;
    }
    if (id==FILES_UNDO) {
        int e=job_begin(a); char *paths[]={(char *)FM_UNDO_FILE};
        if (!e) e=fm_job_start(&a->job,&a->model.fs,FM_MOVE,paths,1,a->model.path[0]?a->model.path:"/");
        if (!e) { a->transfer->prepare=operations_undo_prepare; a->transfer->ctx=a; job_launch(a); }
        else error_box(a,_("Undo"),_("Cannot undo the last file operation:"),e);
        return 1;
    }
    if (!a->model.path[0] || fm_is_recycle(a->model.path)) return 1;
    /* A results view has no creation/paste destination. Selected-item actions
     * below use fm_entry_path and retain each result's actual parent. */
    if (a->model.searching && (id==FILES_PASTE_SHORTCUT || id==FILES_NEW_SHORTCUT ||
        id==FILES_NEW_BITMAP || id==FILES_NEW_REGISTERED ||
        (id>=OP_NEW_BASE && id<OP_NEW_BASE+32))) return 1;
    int e=0;
    if (id==FILES_SEND_TO) { sendto_menu_build(a,1); return 1; }
    if (id==FILES_NEW_REGISTERED) { registered_new_build(a,1); return 1; }
    if (id>=OP_SEND_BASE && id<OP_SEND_BASE+32) e=operations_send(a,(unsigned)(id-OP_SEND_BASE));
    else if (id>=OP_NEW_BASE && id<OP_NEW_BASE+32) {
        unsigned index=(unsigned)(id-OP_NEW_BASE); char *path=malloc(FM_PATH); struct desk_launch_record *command=calloc(1,sizeof(*command));
        e=!path || !command?-ENOMEM:index>=o->extension_count?-EINVAL:fm_shellnew_ex(&a->model,o->extensions[index],path,command);
        int created=!e;
        if (e==1) e=operation_spawn_record(a,command);   /* ShellNew\\Command: the program creates the item */
        if (created) { e=files_select_target(a,path); if (!e) a->tree_pending=C_RENAME; }
        free(path); free(command);
        if (created && !e) return 1;
    } else if (id==FILES_NEW_SHORTCUT) {
        shortcut_wizard(a); return 1;
    } else if (id==FILES_NEW_BITMAP) {
        char name[FM_NAME]; e=fm_unique(&a->model,_("New Bitmap Image"),".bmp",name); if (!e) e=fm_bitmap(&a->model,name);
    } else if (id==FILES_COPY_TO || id==FILES_MOVE_TO) {
        operations_paths_free(o); e=selection_paths(a,&o->paths,&o->count);
        if (!e) { o->action=id; struct du_folder_options options={.title=id==FILES_COPY_TO?_("Copy To Folder"):_("Move To Folder"),.prompt=_("Select a destination folder:"),.root="/",.initial=a->model.path,.lister=operation_list,.lister_ctx=a}; e=du_folder_dialog(a->ui,D_OP_DEST,&options); }
        if (!e) return 1;
    } else if (id==FILES_OPEN_WITH) {
        if (a->model.active<a->model.count && !fm_entry_path(&a->model,a->model.active,o->selected)) open_with(a,o->selected);
        return 1;
    } else if (id==FILES_PASTE_SHORTCUT) {
        e=fm_clipboard_load(&a->model); if (!e) e=fm_link_selection(&a->model,a->model.clipboard,a->model.clipboard_count);
        if (e==-EINPROGRESS) e=0;   /* fx-explorerperf round 3: files still being extracted to Temp make no shortcut */
    } else if (id==FILES_SHORTCUT) {
        operations_paths_free(o); e=selection_paths(a,&o->paths,&o->count);
        if (!e) e=fm_link_selection(&a->model,o->paths,o->count);
        operations_paths_free(o);
    }
    operations_refreshed(a,e); return 1;
}
static int operations_result(struct files_app *a,const struct du_event *event)
{
    if (event->id<D_OP_DEST || event->id>D_OP_BRIEFCASE) return 0;
    struct files_operations *o=a->operations; if (!o) return 1;
    int e=0;
    if(event->id==D_OP_BRIEFCASE) {
        e=briefcase_result(a,event);if(e<0)error_box(a,_("Briefcase"),_("Cannot complete the operation:"),e);return 1;
    }
    if(event->id==D_OP_DDE) { file_types_sheet(a);return 1; }
    if (event->id==D_OP_DEST) {
        if (event->index==0) {
            char *destination=malloc(FM_PATH); e=destination?fm_posix_path(destination,event->text):-ENOMEM;
            if (!e) e=start_job(a,o->action==FILES_MOVE_TO?FM_MOVE:FM_COPY,o->paths,o->count,destination);
            free(destination);
        }
        if (event->index!=0 || e) zip_watch_abandon(a,o->paths,o->count);   /* fx-explorerperf round 5: no move out of an archive after all */
        operations_paths_free(o);
    } else if (event->id==D_OP_LINK && event->index==0) {
        operations_refreshed(a,0); return 1;
    } else if (event->id==D_OP_WITH && o->browse_with) {
        o->browse_with=0; o->action=FILES_OPEN_WITH;
        e=du_file_dialog(a->ui,D_OP_BROWSE,0,_("Choose a program"),"/Programs","",operation_list,a);
    } else if (event->id==D_OP_TYPES && (event->index==0 || event->index==4)) {
        operations_refreshed(a,0);
    } else if (event->id==D_OP_BROWSE) {
        if (event->index==0) snprintf(o->program,sizeof(o->program),"%.259s",event->text);
        open_with(a,o->selected);
    }
    if (e<0) error_box(a,_("Files"),_("Cannot complete the file operation:"),e);
    return 1;
}
void files_shell_action(struct files_app *a,int action,const char *path)
{
    if (a->shell_count) { a->shell_action=action; return; }
    if (path && path[0]) {
        char parent[FM_PATH]; if (!fm_parent(parent,path)) {
            /* The initial scan publishes before it replays the action. */
            snprintf(a->shell_action_path,sizeof(a->shell_action_path),"%s",path);
            a->shell_action=action;
            if (!a->loading) { fm_select_name(&a->model,fm_basename(path),0); command(a,action); a->shell_action=0; }
            return;
        }
    }
    if (a->loading) a->pending_command=action; else command(a,action);
}
void files_open_document(struct files_app *a,const char *path)
{
    int e=operation_open(a,path);
    if(e<0)error_box(a,_("Open"),_("Cannot open the saved document:"),e);
}
