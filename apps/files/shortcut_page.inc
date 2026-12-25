static void property_dos_switch(struct files_app *);
static void property_page(struct files_app *);
static int property_dos_target(struct files_app *,char [FM_PATH]);
/* fx-props: the shared Files/desktop/Start Properties Shortcut page.
 * Source metadata stays in General; a link never borrows its target's size.
 * Included by app.c. SPDX-License-Identifier: MIT */
enum { PROP_LINK_FIRST=460, PROP_LINK_FIND=480, PROP_LINK_ICON, PROP_ICON_PATH=482, PROP_ICON_INDEX, PROP_LINK_PROGRAM=485,
       PROP_LINK_CLOSE /* fx-areafix-life2: Close on exit */ };
#define PROP_LINK_SLOT 8u
#define PROP_LINK_CLOSE_SLOT 32u
/* fx-areafix-life2: the console program a shortcut opens ("lua"), or NULL. */
static const char *property_console_name(const struct desk_launch_record *r)
{
    char native[FM_PATH]; const struct desk_console_program *p=fm_posix_path(native,r->target) ? NULL : desk_console_program_target(native);
    return p ? p->name : NULL;
}
static int property_dos_launcher(const char *path)
{ char native[FM_PATH]; return !fm_posix_path(native,path) && !strcasecmp(native,"/Programs/dosbox"); }
/* fx-regcase (review r5 finding 1): the shared extension helper (sdk/libreg/extfold.h), as HKCR compares the
 * name; a bare ".lnk" still matches, as before. */
static int property_suffix(const char *p,const char *ext)
{ return ciuki_reg_suffix(p,ext)!=NULL; }
static void property_add_page(struct files_app *a,const char *text)
{
    struct du_item *p=&a->property_pages[a->property_page_count++];
    memset(p,0,sizeof(*p)); p->text[0]=_(text);
}
static void property_hotkey(char out[64],uint32_t key)
{
    du_hotkey_format(out,64,key);
}
static void property_link_controls(struct files_app *a)
{
    static const char *const labels[]={N_("Target type:"),N_("Target location:"),N_("&Target:"),N_("&Arguments:"),N_("&Start in:"),N_("Shortcut &key:"),N_("&Run:"),N_("Co&mment:"),N_("&Icon path:"),N_("Icon inde&x:")};
    struct desk_launch_record *r=&a->property_link;
    char hotkey[64],number[16];
    property_hotkey(hotkey,r->hotkey);
    snprintf(number,sizeof(number),"%d",r->icon_index);
    const char *values[]={a->property_target_kind,a->property_target_folder,r->target,r->arguments,r->directory,hotkey,
        r->show==3 ? _("Maximized") : r->show==7 ? _("Minimized") : _("Normal window"),r->label,r->icon,number};
    for (unsigned i=0;i<10;i++) {
        du_property_control(a->ui,PROP_LINK_SLOT+i*2,DU_LABEL,PROP_LINK_FIRST+(int)i*2,
            (struct du_rect){24,42+(int)i*26,136,22},_(labels[i]));
        struct du_widget *w=du_property_control(a->ui,PROP_LINK_SLOT+i*2+1,i==6 ? DU_BUTTON : DU_EDIT,PROP_LINK_FIRST+(int)i*2+1,
            (struct du_rect){164,40+(int)i*26,410,23},values[i]);
        w->disabled=i<2;
        static const char *const help[]={N_("Shows the type of object this shortcut opens."),N_("Shows the folder containing the target."),
            N_("Specifies the program, document or folder that this shortcut opens."),N_("Specifies command-line arguments passed to the program."),
            N_("Specifies the working directory used when the program starts."),N_("Press the key combination that will open this shortcut. Backspace clears it."),
            N_("Chooses whether the program starts in a normal, minimized or maximized window."),N_("Describes this shortcut."),
            N_("Specifies the file containing the shortcut icon."),N_("Selects an icon inside the icon file.")};
        w->help=_(help[i]);
        if (i==5) { w->hotkey_capture=1; w->value=(int)r->hotkey; }

    }
    du_property_control(a->ui,28,DU_BUTTON,PROP_LINK_FIND,(struct du_rect){24,310,180,26},_("&Find Target..."))->help=_("Opens the target folder and selects the object this shortcut opens.");
    du_property_control(a->ui,29,DU_BUTTON,PROP_LINK_ICON,(struct du_rect){216,310,180,26},_("&Change Icon..."))->help=_("Chooses the picture used to display this shortcut.");
    if (a->property_game || a->property_link_dos) {
        struct du_widget *w=du_property_control(a->ui,30,DU_BUTTON,PROP_LINK_PROGRAM,(struct du_rect){408,310,166,26},_("&Program settings..."));
        w->disabled=a->property_game ? !a->dos_command_settings : !a->dos_settings;
    }
    /* fx-areafix-life2: Windows 98 PIF Program tab "Close on exit" for a
     * console program: checked closes the window when the program ends
     * (the program's default comes from console_program.h). */
    const char *console=a->property_link_console ? property_console_name(r) : NULL;
    if (console) {
        struct du_widget *w=du_property_control(a->ui,PROP_LINK_CLOSE_SLOT,DU_CHECKBOX,PROP_LINK_CLOSE,(struct du_rect){24,346,550,22},_("Close on e&xit"));
        w->value=!desk_console_keep_open(console,r->console);
        w->help=_("Closes the program's window when the program ends. Clear it to keep the window and the program's last output open.");
    }
}
static int property_link_draft(struct files_app *a)
{
    if (a->property_dos && a->property_last_page!=1) return desk_launch_valid(&a->property_link) ? 0 : -EINVAL;
    struct du_widget *w=a->ui->dialog.items;
    struct desk_launch_record *r=&a->property_link;
    const unsigned rows[]={2,3,4,7,8};
    char *fields[]={r->target,r->arguments,r->directory,r->label,r->icon};
    const size_t caps[]={sizeof(r->target),sizeof(r->arguments),sizeof(r->directory),sizeof(r->label),sizeof(r->icon)};
    for (unsigned i=0;i<5;i++) {
        const char *s=w[PROP_LINK_SLOT+rows[i]*2+1].text;
        if (strlen(s)>=caps[i]) return -ENAMETOOLONG;
        strcpy(fields[i],s);
    }
    r->hotkey=(uint32_t)w[PROP_LINK_SLOT+11].value;
    if (!desk_link_hotkey_valid(r->hotkey)) return -EINVAL;
    char *end; errno=0; long n=strtol(w[PROP_LINK_SLOT+19].text,&end,10);
    if (errno || !w[PROP_LINK_SLOT+19].text[0] || *end || n<INT32_MIN || n>INT32_MAX) return -EINVAL;
    r->icon_index=(int32_t)n;
    /* fx-areafix-life2: Close on exit; the program's default stays implicit
     * until the user chooses otherwise. */
    const char *console=a->property_link_console ? property_console_name(r) : NULL;
    if (console && a->ui->dialog.count>PROP_LINK_CLOSE_SLOT && w[PROP_LINK_CLOSE_SLOT].id==PROP_LINK_CLOSE) {
        int keep=!w[PROP_LINK_CLOSE_SLOT].value;
        if (keep!=desk_console_keep_open(console,r->console))
            r->console=keep==desk_console_keep_open(console,DESK_LINK_CONSOLE_DEFAULT) ? DESK_LINK_CONSOLE_DEFAULT : keep ? DESK_LINK_CONSOLE_KEEP : DESK_LINK_CONSOLE_CLOSE;
    } else if (!console) r->console=DESK_LINK_CONSOLE_DEFAULT;
    return desk_launch_valid(r) ? 0 : -EINVAL;
}
static int property_link_source_check(struct files_app *a)
{
    if (a->property_source_media<0) return -EIO;
    if (a->property_source_media>0) {
        struct ciuki_media_state *state=malloc(sizeof(*state)); if (!state) return -ENOMEM;
        int e=a->media_read ? a->media_read(state) : -EIO;
        int drive=fm_volume(a->job.sources[0])-'A';
        if (!e && (drive<0 || drive>=26 || state->generation[drive]!=a->property_source_generation)) e=-EIO;
        free(state); if (e) return e;
    }
    struct fm_meta current,*before=&a->property_link_source;
    int e=a->model.fs.stat_path(a->model.fs.ctx,a->job.sources[0],&current);
    if (!e && (current.dev!=before->dev || current.ino!=before->ino || current.type!=before->type ||
        current.size!=before->size || current.modified!=before->modified)) e=-EBUSY;
    return e;
}
static int property_icon_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx;
    if (button==1) return 0;
    const char *path=u->dialog.items[5].text,*number=u->dialog.items[7].text;
    char *end; errno=0; long n=strtol(number,&end,10);
    if (strlen(path)>=sizeof(a->property_link.icon) || errno || !*number || *end || n<INT32_MIN || n>INT32_MAX) {
        return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("Enter a valid icon path and signed icon index."));
    }
    char icon[260],index[16]; strcpy(icon,path); snprintf(index,sizeof(index),"%ld",n);
    du_dialog_close(u); /* restores the parent, including its pending edits */
    du_set_text(&u->dialog.items[PROP_LINK_SLOT+17],icon);
    du_set_text(&u->dialog.items[PROP_LINK_SLOT+19],index);
    u->dialog.items[2].disabled=0; du_invalidate(u,u->dialog.box);
    return 1;
}
static void property_link_action(struct files_app *a,int id)
{
    struct du_ui *u=a->ui;
    if (id==PROP_LINK_PROGRAM && a->property_dos) {
        u->dialog.items[3].active=(unsigned)a->property_dos_page; property_dos_switch(a); property_page(a); return;
    }
    if (id==PROP_LINK_PROGRAM) {
        int e=a->property_game && a->dos_command_settings ? a->dos_command_settings(a,desk_games[a->property_game-1].command) :
            a->property_link_dos && a->dos_settings ? a->dos_settings(a,a->property_dos_target) : -ENOSYS;
        if (e>=0) du_dialog_close(u);
        return;
    }
    if (id==PROP_LINK_FIND) {
        if (a->property_target_state || a->property_launch_serial) return;
        char target[FM_PATH];
        int error=0;
        if (a->property_dos && (a->property_dos_command[0] || property_suffix(a->job.sources[0],".pif")))
            error=property_dos_target(a,target);
        else {
            const char *path=a->property_have_link ? (u->dialog.items[3].active==1 ? u->dialog.items[PROP_LINK_SLOT+5].text : a->property_link.target) : a->job.sources[0];
            error=fm_posix_path(target,path);
        }
        if (error || target[0]!='/') {
            a->property_find_pending=0;
            du_dialog_alert(u,DU_DLG_ICON_ERROR,_("Find Target"),_("Enter an absolute file or folder target.")); return;
        }
        a->property_target_serial=u->dialog.serial;
        a->property_target_temporary=a->property_find_pending==2;
        a->property_target_state=4; /* worker checking the target */
        error=scan_submit(a,SCAN_FIND_TARGET,target,(int)u->dialog.serial);
        if (error) {
            a->property_target_state=0;
            a->property_find_pending=0;
            du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot find the target: %s"),ciuki_strerror(-error));
        }
    } else if (id==PROP_LINK_ICON) {
        char icon[260],number[16];
        snprintf(icon,sizeof(icon),"%.259s",u->dialog.items[PROP_LINK_SLOT+17].text);
        snprintf(number,sizeof(number),"%.15s",u->dialog.items[PROP_LINK_SLOT+19].text);
        const char *buttons[]={_("OK"),_("Cancel")};
        du_dialog_nest(u);
        du_form_dialog(u,484,_("Change Icon"),_("Choose an icon file (.ico, .exe or .dll) and its index."),560,220,buttons,2,1);
        du_property_control(u,4,DU_LABEL,PROP_ICON_PATH,(struct du_rect){20,48,130,22},_("Icon path:"));
        du_property_control(u,5,DU_EDIT,PROP_ICON_PATH+10,(struct du_rect){156,46,380,23},icon);
        du_property_control(u,6,DU_LABEL,PROP_ICON_INDEX,(struct du_rect){20,82,130,22},_("Icon index:"));
        du_property_control(u,7,DU_EDIT,PROP_ICON_INDEX+10,(struct du_rect){156,80,130,23},number);
        u->dialog.accept=property_icon_accept; u->dialog.accept_ctx=a;
    } else if (id==PROP_LINK_FIRST+13) {
        struct desk_launch_record *r=&a->property_link;
        r->show=r->show==1 ? 7 : r->show==7 ? 3 : 1;
        du_set_text(&u->dialog.items[PROP_LINK_SLOT+13],r->show==3 ? _("Maximized") : r->show==7 ? _("Minimized") : _("Normal window"));
        u->dialog.items[2].disabled=0;
    }
}

/* A child dialog temporarily covers its sheet; only a removed sheet is stale. */
static int property_target_owner(struct files_app *a)
{
    struct du_ui *u=a->ui;
    if (u->dialog.sheet && u->dialog.serial==a->property_target_serial) return 1;
    for (unsigned k=0;k<u->dialog_depth;k++)
        if (u->dialog_stack[k]->dialog.sheet && u->dialog_stack[k]->dialog.serial==a->property_target_serial) return 2;
    return 0;
}
static void property_target_service(struct files_app *a)
{
    if (!a->property_target_state) return;
    int owner=property_target_owner(a);
    if (owner==2) return;
    if (!owner) { a->property_target_state=0; a->property_find_pending=0; return; }
    if (a->property_target_state==2 || a->property_target_state==4) return;
    struct du_ui *u=a->ui;
    int stage=a->property_target_state, error=a->property_target_error;
    a->property_target_state=0; a->property_find_pending=0;
    if (error) {
        if (stage==1 && (error==-ENOENT || error==-ENOTDIR)) {
            char shown[FM_PATH]; fm_display_path(shown,a->property_target_path);
            du_dialog_problem(u,DU_DLG_ICON_ERROR,_("The item '%s' that this shortcut refers to has been changed or moved."),shown);
        } else if (stage==1) du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot find the target: %s"),ciuki_strerror(-error));
        else du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot open the target folder: %s"),ciuki_strerror(-error));
        return;
    }
    if (stage==3) {
        if (a->property_target_temporary) du_dialog_close(u);
    } else if (a->target_open) {
        error=a->target_open(a,a->property_target_path);
        if (error==-EINPROGRESS) { a->property_target_state=2; return; }
        if (error<0) du_dialog_problem(u,DU_DLG_ICON_ERROR,_("Cannot open the target folder: %s"),ciuki_strerror(-error));
        else if (a->property_target_temporary) du_dialog_close(u);
    } else {
        du_dialog_close(u);
        (void)files_select_target(a,a->property_target_path);
    }
}
/* UI completion of the worker's existence check. */
static void property_target_result(struct files_app *a,const char *target,int error,unsigned serial)
{
    if (serial!=a->property_target_serial || !a->property_target_state) return;
    snprintf(a->property_target_path,sizeof(a->property_target_path),"%s",target);
    a->property_target_error=error; a->property_target_state=1;
    property_target_service(a);
}
/* Consume even a cancelled sheet's reply, so a generic error cannot replace a new sheet. */
int files_target_launch_result(struct files_app *a,unsigned serial,int result)
{
    if (!serial || serial!=a->property_launch_serial) return 0;
    a->property_launch_serial=0;
    if (a->property_target_state==2) {
        a->property_target_error=result<0 ? result : 0; a->property_target_state=3;
        property_target_service(a);
    }
    return 1;
}
