/* SPDX-License-Identifier: MIT -- G8 controller, compiled into app.c. */
enum { D_OP_DEST=240,D_OP_LINK,D_OP_WITH,D_OP_BROWSE,D_OP_TYPES,D_OP_DDE,D_OP_DOCUMENTS=248 };
enum { OP_SEND_BASE=400,OP_NEW_BASE=460 };
struct files_operations {
    char **paths; unsigned count, type_index;
    int action, browse_with, dde_action, shortcut_stage;
    struct desk_launch_record shortcut;
    char program[260], selected[FM_PATH], sendto[FM_PATH];
    struct fm_filetype type;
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
    struct du_file_entry *e=&l->rows[l->count++]; strcpy(e->name,name); e->directory=meta->type==FM_DIR; e->size=meta->size; return 0;
}
static int operation_list(void *ctx,const char *path,struct du_file_entry *out,unsigned cap,unsigned *count)
{
    struct files_app *a=ctx;
    struct { struct du_file_entry *rows; unsigned count,capacity; int folders; } l={out,0,cap,a->operations && (a->operations->action==FILES_COPY_TO || a->operations->action==FILES_MOVE_TO)};
    char *native=malloc(FM_PATH); if (!native) return -ENOMEM;
    int e=fm_posix_path(native,path);
    if (!e) e=a->model.fs.list(a->model.fs.ctx,native,FM_LIST_NAMES_ONLY,operation_lister_emit,&l);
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
    if (e) { char message[160]; snprintf(message,sizeof(message),_("Cannot create the shortcut: %s"),ciuki_strerror(-e)); du_set_text(&u->dialog.items[6],message); }
    u->dialog.focus=4; du_invalidate(u,u->dialog.box); return 1;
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
    static const char *const buttons[]={"&Next >","Cancel","< &Back"};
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
    if (e) { char message[160]; snprintf(message,sizeof(message),_("Cannot change the document folder: %s"),ciuki_strerror(-e)); du_set_text(&u->dialog.items[6],message); return 1; }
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
    char *native=malloc(FM_PATH); if (!native) return 1;
    int e=fm_posix_path(native,o->program); struct fm_meta meta;
    if (!e) e=a->model.fs.stat_path(a->model.fs.ctx,native,&meta);
    if (!e && meta.type!=FM_FILE) e=-EINVAL;
    if (!e && u->dialog.items[4].value) e=fm_associate(o->selected,native);
    if (!e) {
        struct desk_launch_record *r=calloc(1,sizeof(*r));
        if (!r) e=-ENOMEM;
        else {
            r->show=1; snprintf(r->label,sizeof(r->label),"%.63s",fm_basename(o->selected));
            if (strlen(native)>=sizeof(r->target) || strlen(o->selected)+3>sizeof(r->arguments) || strchr(o->selected,'"')) e=-E2BIG;
            else { strcpy(r->target,native); snprintf(r->arguments,sizeof(r->arguments),"\"%s\"",o->selected); e=operation_spawn_record(a,r); }
            free(r);
        }
    }
    free(native);
    if (e<0) { snprintf(u->dialog.text,sizeof(u->dialog.text),_("Cannot open the file or save the association: %s (%d)"),ciuki_strerror(-e),-e); return 1; }
    return 0;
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
    du_dialog_place(a->ui,w,210);   /* fx-owned-dialogs-2: centred in the window, or its own owned window */
    for (unsigned i=0;i<3;i++) d->items[i].box=(struct du_rect){d->box.x+w-260+(int)i*82,d->box.y+176,78,23};
    bin_control(a,5,DU_LABEL,_("&Program (for example /Programs/ciuknote or C:\\Windows\\App.exe):"),14,66,w-28,38);
    bin_control(a,3,DU_EDIT,o->program,14,108,w-28,23);
    bin_control(a,4,DU_CHECKBOX,_("&Always use this program to open this type of file"),14,140,w-28,24);
    d->focus=3; d->accept=with_accept; d->accept_ctx=a;
    du_invalidate(a->ui,(struct du_rect){d->box.x-4,d->box.y-4,d->box.w+12,d->box.h+12});
}
enum { FT_EXT=5,FT_DESC=6,FT_ICON=7,FT_VERB=8,FT_OPEN=9,FT_EDIT=10,FT_PRINT=11,FT_CONFIRM=12 };
static void type_show(struct files_app *a)
{
    struct fm_filetype *t=&a->operations->type; struct du_dialog *d=&a->ui->dialog;
    du_set_text(&d->items[FT_EXT],t->extension); du_set_text(&d->items[FT_DESC],t->description);
    du_set_text(&d->items[FT_ICON],t->icon); du_set_text(&d->items[FT_VERB],t->verb);
    for (unsigned i=0;i<3;i++) du_set_text(&d->items[FT_OPEN+i],t->commands[i]);
    d->items[FT_CONFIRM].value=!(t->edit_flags&0x10000u);
}
static int type_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx; struct files_operations *o=a->operations; struct fm_filetype *t=&o->type;
    if (button==1) return 0;
    if (strlen(u->dialog.items[FT_EXT].text)>=sizeof(t->extension)) {
        snprintf(u->dialog.text,sizeof(u->dialog.text),_("The extension is too long.")); return 1;
    }
    if (strcasecmp(t->extension,u->dialog.items[FT_EXT].text)) {
        /* Editing the extension starts a different type. Never overwrite
         * the ProgID which belongs to the type previously displayed. */
        t->progid[0]=0; memset(t->command_types,0,sizeof(t->command_types));
    }
    snprintf(t->extension,sizeof(t->extension),"%.63s",u->dialog.items[FT_EXT].text);
    if (button==4) {
        int e=fm_filetype_remove(t->extension);
        if (e) { snprintf(u->dialog.text,sizeof(u->dialog.text),_("Cannot remove this association: %s (%d)"),ciuki_strerror(-e),-e); return 1; }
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
        if (e) snprintf(u->dialog.text,sizeof(u->dialog.text),_("Cannot read this registered type: %s (%d)"),ciuki_strerror(-e),-e);
        else { u->dialog.text[0]=0; type_show(a); }
        return 1;
    }
    if (!t->progid[0]) snprintf(t->progid,sizeof(t->progid),"CiukiOS%s",t->extension);
    for (unsigned i=0;i<3;i++) if (strlen(u->dialog.items[FT_OPEN+i].text)>=sizeof(t->commands[i])) {
        snprintf(u->dialog.text,sizeof(u->dialog.text),_("The application command is too long.")); return 1;
    }
    snprintf(t->description,sizeof(t->description),"%.259s",u->dialog.items[FT_DESC].text);
    snprintf(t->icon,sizeof(t->icon),"%.259s",u->dialog.items[FT_ICON].text);
    snprintf(t->verb,sizeof(t->verb),"%.63s",u->dialog.items[FT_VERB].text);
    for (unsigned i=0;i<3;i++) snprintf(t->commands[i],sizeof(t->commands[i]),"%s",u->dialog.items[FT_OPEN+i].text);
    if (u->dialog.items[FT_CONFIRM].value) t->edit_flags&=~0x10000u; else t->edit_flags|=0x10000u;
    int e=fm_filetype_set(t);
    if (e) { snprintf(u->dialog.text,sizeof(u->dialog.text),_("Cannot save this file type: %s (%d)"),ciuki_strerror(-e),-e); return 1; }
    return 0;
}
static void file_types_sheet(struct files_app *a);
static int type_dde_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx;struct files_operations *o=a->operations;
    if(button)return 0;
    char *fields[]={o->type.dde[o->dde_action].command,o->type.dde[o->dde_action].application,
                   o->type.dde[o->dde_action].topic,o->type.dde[o->dde_action].ifexec};
    unsigned caps[]={1024,260,260,1024};
    for(unsigned i=0;i<4;i++)if(strlen(u->dialog.items[2+i].text)>=caps[i]) {
        strcpy(u->dialog.text,_("The DDE field is too long."));return 1;
    }
    for(unsigned i=0;i<4;i++)snprintf(fields[i],caps[i],"%s",u->dialog.items[2+i].text);
    return 0;
}
static void type_dde(struct files_app *a)
{
    struct files_operations *o=a->operations;struct du_dialog *d=&a->ui->dialog;
    const char *verb=d->items[FT_VERB].text;
    o->dde_action=!strcasecmp(verb,"open")?0:!strcasecmp(verb,"edit")?1:!strcasecmp(verb,"print")?2:-1;
    if(o->dde_action<0) { strcpy(d->text,_("Select Open, Edit or Print in Default action to edit its DDE settings."));return; }
    if(strlen(d->items[FT_EXT].text)>=sizeof(o->type.extension)) { strcpy(d->text,_("The extension is too long."));return; }
    if(strcasecmp(o->type.extension,d->items[FT_EXT].text)) {o->type.progid[0]=0;memset(o->type.command_types,0,sizeof(o->type.command_types));}
    snprintf(o->type.extension,sizeof(o->type.extension),"%.63s",d->items[FT_EXT].text);
    snprintf(o->type.description,sizeof(o->type.description),"%.259s",d->items[FT_DESC].text);
    snprintf(o->type.icon,sizeof(o->type.icon),"%.259s",d->items[FT_ICON].text);
    snprintf(o->type.verb,sizeof(o->type.verb),"%.63s",d->items[FT_VERB].text);
    for(unsigned i=0;i<3;i++)snprintf(o->type.commands[i],sizeof(o->type.commands[i]),"%s",d->items[FT_OPEN+i].text);
    if(d->items[FT_CONFIRM].value)o->type.edit_flags&=~0x10000u;else o->type.edit_flags|=0x10000u;
    const char *buttons[] = {_("&OK"),_("Cancel")};
    char title[96];snprintf(title,sizeof(title),_("File Types - %s DDE"),o->type.verb);
    du_message(a->ui,D_OP_DDE,title,_("Leave DDE command empty to use only the application command."),0,buttons,2,0,1);
    d=&a->ui->dialog;int w=a->width-12<600?a->width-12:600;
    du_dialog_place(a->ui,w,280);   /* fx-owned-dialogs-2: owned by File Types (a dialog of a dialog) */
    for(unsigned i=0;i<2;i++)d->items[i].box=(struct du_rect){d->box.x+w-178+(int)i*82,d->box.y+246,78,23};
    const char *labels[]={_("DDE command:"),_("Application:"),_("Topic:"),_("If not running:")};
    const char *fields[]={o->type.dde[o->dde_action].command,o->type.dde[o->dde_action].application,
                         o->type.dde[o->dde_action].topic,o->type.dde[o->dde_action].ifexec};
    for(unsigned i=0;i<4;i++) {
        bin_control(a,6+i,DU_LABEL,labels[i],12,76+(int)i*37,112,22);
        bin_control(a,2+i,DU_EDIT,fields[i],128,76+(int)i*37,w-142,22);
    }
    d->focus=2;d->accept=type_dde_accept;d->accept_ctx=a;
    du_invalidate(a->ui,(struct du_rect){d->box.x-4,d->box.y-4,d->box.w+12,d->box.h+12});
}
static void file_types(struct files_app *a)
{
    struct files_operations *o=operations(a); if (!o) return;
    memset(&o->type,0,sizeof(o->type)); strcpy(o->type.extension,".txt");
    (void)fm_filetype_get(&o->type); if (!o->type.verb[0]) strcpy(o->type.verb,"open");
    file_types_sheet(a);
}
static int type_sheet_event(struct du_ui *u,const struct du_event *event)
{
    if (event->type==DU_EV_ACTIVATE && event->id==493) {
        type_dde(u->dialog.accept_ctx); return 1;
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
    static const char *const labels[]={N_("Extension:"),N_("Description:"),N_("Icon:"),N_("Default action:"),N_("Open command:"),N_("Edit command:"),N_("Print command:")};
    int y=62,step=(h-137)/8;
    for (unsigned i=0;i<7;i++) {
        bin_control(a,13+i,DU_LABEL,_(labels[i]),12,y,112,22);
        bin_control(a,FT_EXT+i,DU_EDIT,"",128,y,w-142,22); y+=step;
    }
    bin_control(a,FT_CONFIRM,DU_CHECKBOX,_("&Confirm open after download"),128,y,w-142,22);
    bin_control(a,20,DU_BUTTON,_("&DDE for default action..."),128,y+23,w-142,22)->id=493;
    d->focus=FT_EXT; d->accept=type_accept; d->accept_ctx=a; d->on_event=type_sheet_event; type_show(a);
    du_invalidate(a->ui,(struct du_rect){d->box.x-4,d->box.y-4,d->box.w+12,d->box.h+12});
}
#include "sendto_ui.inc"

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
    }
    if (i>=32) return 0;
    if (fm_join(o->targets[i],o->sendto,name)) return 0;
    if (i<5) return 0;
    snprintf(o->labels[i],sizeof(o->labels[i]),"%.95s",name);
    char *ext=strrchr(o->labels[i],'.'); if (ext && !strcasecmp(ext,".lnk")) *ext=0;
    o->target_count++; return 0;
}
static void sendto_menu(struct files_app *a)
{
    struct files_operations *o=operations(a); if (!o) return;
    o->target_count=0; a->popup_count=0;
    static const char *const names[]={N_("Desktop (create shortcut)"),N_("My Documents"),N_("Floppy (A:)"),N_("Mail Recipient"),N_("Briefcase")};
    for (unsigned i=0;i<5;i++) { snprintf(o->labels[i],sizeof(o->labels[i]),"%s",_(names[i])); o->targets[i][0]=0; }
    o->target_count=5;
    const char *root=profile_root_path();
    if (root) snprintf(o->sendto,sizeof(o->sendto),"%s/SendTo",root);
    else snprintf(o->sendto,sizeof(o->sendto),"%s",FM_SENDTO);
    int e=a->model.fs.mkdir(a->model.fs.ctx,o->sendto);
    if (!e || e==-EEXIST) (void)a->model.fs.list(a->model.fs.ctx,o->sendto,FM_LIST_NAMES_ONLY,sendto_emit,a);
    for (unsigned i=0;i<o->target_count;i++) popup_add(a,o->labels[i],OP_SEND_BASE+(int)i,0);
    du_popup(a->ui,a->popup,a->popup_count,40,60,W_LIST);
}
static int operations_send(struct files_app *a,unsigned index)
{
    struct files_operations *o=a->operations; if (!o || index>=o->target_count) return -EINVAL;
    operations_paths_free(o); int e=selection_paths(a,&o->paths,&o->count); if (e) return e;
    if (index==0) {
        struct fm_model *desktop=calloc(1,sizeof(*desktop)); if (!desktop) e=-ENOMEM;
        else { fm_init(desktop,&a->model.fs); profile_child(desktop->path,sizeof(desktop->path),"Desktop"); /* sec-user-04 */ e=fm_link_selection(desktop,o->paths,o->count); fm_destroy(desktop); free(desktop); }  /* l10n-ignore */
    } else if (index==1 || index==2) e=start_job(a,FM_COPY,o->paths,o->count,index==1?profile_home():"/mnt/a"); /* sec-user-04 */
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
                    e=index<5 ? -ENOEXEC : n==1?start_job(a,FM_COPY,o->paths,o->count,args[0]):-EINVAL;
                } else if (!e) {
                    size_t at=strlen(r->arguments);
                    for (unsigned i=0;i<o->count && !e;i++) {
                        size_t n=strlen(o->paths[i]);
                        if (at+n+4>sizeof(r->arguments) || strchr(o->paths[i],'"')) e=-E2BIG;
                        else { if (at) r->arguments[at++]=' '; r->arguments[at++]='"'; memcpy(r->arguments+at,o->paths[i],n); at+=n; r->arguments[at++]='"'; r->arguments[at]=0; }  /* l10n-ignore */
                    }
                    if (!e) e=operation_spawn_record(a,r);
                }
            }
            free(r);
        }
    }
    operations_paths_free(o); return e;
}
static void registered_new(struct files_app *a)
{
    struct files_operations *o=operations(a); if (!o) return;
    o->extension_count=0; a->popup_count=0;
    int failure=0;
    for (unsigned i=0;i<4096 && o->extension_count<32;i++) {
        char ext[260],key[300],value[FM_PATH]; int e=fm_registry_enum("",i,ext,sizeof(ext));
        if (e) { if(e!=-ENOENT)failure=e;break; }
        if (ext[0]!='.' || strlen(ext)>=64) continue;
        snprintf(key,sizeof(key),"%s\\ShellNew",ext);
        e=fm_registry_get(key,"FileName",value,sizeof(value));
        if(e==-ENOENT)e=fm_registry_get(key,"NullFile",value,sizeof(value));
        if(e) { if(e==-ENOENT)continue;failure=e;break; }
        unsigned n=o->extension_count++; strcpy(o->extensions[n],ext);
        snprintf(o->labels[n],sizeof(o->labels[n]),_("New %s document"),ext+1);
        popup_add(a,o->labels[n],OP_NEW_BASE+(int)n,0);
    }
    if(failure) { fm_operation_result("new-template",a->model.path,failure);error_box(a,_("New"),_("Cannot complete the file operation:"),failure);return; }
    if (a->popup_count) du_popup(a->ui,a->popup,a->popup_count,40,60,W_LIST);
    else du_message(a->ui,D_INFO,_("New"),_("No additional document templates are registered."),DU_DLG_ICON_INFO,NULL,0,0,0);
}
static int operations_undo_prepare(void *ctx)
{
    struct files_app *a=ctx; fm_job_destroy(&a->job);
    return fm_operation_result("undo",FM_UNDO_FILE,fm_undo_start(&a->job,&a->model.fs));
}
static int operations_command(struct files_app *a,int id)
{
    if(id==493 && du_dialog_id(a->ui)==D_OP_TYPES && a->operations) { type_dde(a);return 1; }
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
    if (id==FILES_SEND_TO) { sendto_menu(a); return 1; }
    if (id==FILES_NEW_REGISTERED) { registered_new(a); return 1; }
    if (id>=OP_SEND_BASE && id<OP_SEND_BASE+32) e=operations_send(a,(unsigned)(id-OP_SEND_BASE));
    else if (id>=OP_NEW_BASE && id<OP_NEW_BASE+32) {
        unsigned index=(unsigned)(id-OP_NEW_BASE); char *path=malloc(FM_PATH);
        e=!path?-ENOMEM:index>=o->extension_count?-EINVAL:fm_shellnew(&a->model,o->extensions[index],path); free(path);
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
