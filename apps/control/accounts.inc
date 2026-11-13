/* SPDX-License-Identifier: MIT
 * fx-accountsui: report list and owned modal account tasks (Win98/2000).
 * The SYSTEM account service re-checks every mutation. Secrets exist only
 * in account_request; canvases paint a mask and every exit wipes the request.
 */
enum { UA_LIST=1620, UA_HEAD, UA_LINE0, UA_LINE1, UA_LINE2, UA_TASK_HEAD, UA_TASK0=1630,
       UA_FORM_HEAD=1640, UA_NAME_LABEL, UA_NAME, UA_ADMIN, UA_OLD_LABEL, UA_OLD, UA_NEW_LABEL, UA_NEW, UA_CONFIRM_LABEL, UA_CONFIRM,
       UA_GO, UA_CANCEL, UA_NOTE, UA_TEXT, UA_NOTE2, UA_PROPERTIES, UA_PASSWORD_GROUP };
enum { UA_TASKS=7 };
static const unsigned account_actions[UA_TASKS]={CPA_CREATE,CPA_RENAME,CPA_PASSWORD,CPA_PICTURE,CPA_TYPE,CPA_ENABLE,CPA_DELETE};
static int accounts_mode(const struct cp_app *a) { return a->host.accounts_begin!=NULL; }
/* Secret length bounded by the 64-byte request field (plain C17: some host
 * builds of app.c define no POSIX feature level). */
static size_t accounts_secret_len(const char *s) { size_t n=0; while (n<CPA_SECRET-1 && s[n]) n++; return n; }
static void accounts_wipe(struct cp_app *a)
{
    cpa_wipe(a->account_request.old_password,sizeof(a->account_request.old_password));
    cpa_wipe(a->account_request.password,sizeof(a->account_request.password));
    cpa_wipe(a->account_request.confirm,sizeof(a->account_request.confirm));
}
static const struct cpa_record *accounts_target(const struct cp_app *a) { return cpa_find(&a->accounts,a->account_uid); }
static const char *account_type(const struct cpa_record *r)
{ return r->groups==4u || r->uid==CPA_UID_GUEST ? _("Guest") : (r->flags&CPA_ADMIN) ? _("Computer administrator") : _("Standard user"); }
static const char *account_list_type(const struct cpa_record *r)
{ return r->groups==4u || r->uid==CPA_UID_GUEST ? _("Guest") : (r->flags&CPA_ADMIN) ? _("Admin") : _("Standard"); }
static struct du_widget *accounts_widget(struct cp_app *a, int id)
{
    struct du_dialog *d=&a->ui->dialog;
    if (d->kind && d->id==UA_FORM_HEAD)
        for (unsigned i=0;i<d->count;i++) if (d->items[i].id==id) return &d->items[i];
    return du_get(a->ui,id);
}
static void accounts_note(struct cp_app *a, const char *s)
{
    snprintf(a->account_note,sizeof(a->account_note),"%s",s);
    text(a,UA_NOTE,a->account_note);
}
/* fx-accguest: a User Accounts step on the serial line, at most 64 per
 * process, no names or secrets. The acceptance cases wait for these records
 * instead of counting Tab stops (disabled buttons leave the Tab order). */
static void accounts_trace(struct cp_app *a, const char *what, unsigned task, int allowed)
{
    static unsigned sent;
    static const char *const names[]={"read","create","delete","rename","type","password","picture","enable"};
    if (!a->host.accounts_trace || sent>=64) return;
    const struct cpa_record *t=accounts_target(a); char line[128];
    sent++;
    snprintf(line,sizeof(line),"[control] accounts %s task=%s uid=%u on=%d allowed=%d\n",what,task<8 ? names[task] : "?",
             (unsigned)a->account_uid,t ? !!(t->flags&CPA_ENABLED) : -1,allowed);
    a->host.accounts_trace(a->host.ctx,line);
}
static void accounts_submit(struct cp_app *a, unsigned action)
{
    if (a->account_busy || !a->host.accounts_begin) return;
    struct cpa_request *q=&a->account_request;
    q->action=action; q->uid=action==CPA_CREATE || action==CPA_READ ? 0 : a->account_uid;
    struct du_widget *w;
    if ((w=accounts_widget(a,UA_NAME))) snprintf(q->name,sizeof(q->name),"%s",w->text);
    if ((w=accounts_widget(a,UA_ADMIN))) q->admin=!!w->value;
    if (action==CPA_CREATE) q->enable=1;
    if (action==CPA_ENABLE) { const struct cpa_record *r=accounts_target(a); q->enable=r && !(r->flags&CPA_ENABLED); }
    if (action==CPA_PICTURE) q->picture[0]=0;   /* the default picture: no installed picture set yet */
    int e=a->host.accounts_begin(a->host.ctx,q);
    accounts_wipe(a);
    a->account_action=action; a->account_submitted_uid=q->uid;
    if (e) { char line[96]; snprintf(line,sizeof(line),_("The account service is not available (%d)."),e); accounts_note(a,line); }
    else { a->account_busy=1; accounts_note(a,action==CPA_READ ? _("Reading the accounts...") : _("Applying the change...")); }
    du_invalidate(a->ui,(struct du_rect){0,0,a->ui->canvas.width,a->ui->canvas.height});
}
static const char *accounts_result(const struct cp_app *a, int e)
{
    unsigned action=a->account_action;
    switch (e) {
    case 0:
        return action==CPA_CREATE ? _("The account was created.") : action==CPA_DELETE ? _("The account was deleted. Its files were kept.") :
               action==CPA_RENAME ? _("The name was changed.") : action==CPA_TYPE ? _("The account type was changed.") :
               action==CPA_PASSWORD ? _("The password was changed.") : action==CPA_PICTURE ? _("The picture was changed.") :
               action==CPA_ENABLE ? _("The account was turned on or off.") : "";
    case -EPERM:
        if (!a->accounts.self_admin) return _("You must be an administrator to change this setting.");
        return action==CPA_RENAME || action==CPA_TYPE ? _("Not allowed: give this account a password first, or keep another enabled administrator with a password.") :
               _("CiukiOS needs at least one enabled administrator with a password; this change would leave none.");
    case -EBUSY: return _("This account is logged on. It can be changed after the user logs off.");
    case -EACCES: return action==CPA_PASSWORD ? _("The current password is incorrect.") : _("You must be an administrator to change this setting.");
    case -EINVAL: return action==CPA_ENABLE ? _("Give the account a password before turning it on.") :
                         action==CPA_CREATE || action==CPA_RENAME ? _("Use 1 to 31 letters, digits, _ or -, not a name already in use or reserved, and a password of 8 to 63 characters typed twice.") :
                         _("Type a password of 8 to 63 characters, the same in both boxes.");
    case -EAGAIN: return _("The accounts changed meanwhile or the service is busy. Review the list and try again.");
    case -ENOSPC: return _("No more accounts can be created on this computer.");
    case -ENOENT: return _("That account no longer exists.");
    case -ENOTCONN: return _("The change did not reach the account service. Try again.");
    default: return _("The change could not be confirmed. Review the list before trying again.");
    }
}
static int accounts_line(void) { return desk_font_line(desk_theme->font_ui)+1; }
static int accounts_button_width(const char *label)
{ int width=du_label_width(label)+16; return width<80 ? 80 : width; }
static void accounts_open_task(struct cp_app *, unsigned);
static void accounts_build(struct cp_app *a)
{
    const struct cpa_view *v=&a->accounts;
    if (!a->account_loaded && !a->account_busy) accounts_submit(a,CPA_READ);
    a->account_count=0;
    if (v->valid && !accounts_target(a)) a->account_uid=v->self_uid;
    for (unsigned i=0;i<v->count && a->account_count<CPA_MAX;i++) {
        const struct cpa_record *r=&v->records[i];
        if (!v->self_admin && r->uid!=v->self_uid) continue;
        unsigned k=a->account_count++;
        snprintf(a->account_labels[k],sizeof(a->account_labels[k]),"%s",r->name);
        a->account_shown[k]=r->uid;
        a->account_items[k]=(struct du_item){.text={a->account_labels[k],account_list_type(r),
            r->flags&CPA_ENABLED ? C_("account status","Active") : C_("account status","Inactive")},.selected=r->uid==a->account_uid};
    }
    /* This page has no tabs; layout starts at the client margin. */
    du_get(a->ui,C_TABS)->hidden=1;
    int line=accounts_line(), y=8, width=CP_WIDTH-16;
    add(a,DU_LABEL,UA_HEAD,8,y,width,line,v->self_admin ? _("Pick an account to change:") : _("Your account:"));
    y+=line+4;
    struct du_widget *w=add(a,DU_LISTVIEW,UA_LIST,8,y,width,7*DU_ROW+4,"");
    w->view=DU_DETAILS; w->items=a->account_items; w->count=a->account_count; w->column_count=3;
    w->inactive_selection=1;
    for(unsigned i=0;i<a->account_count;i++)if(a->account_items[i].selected)w->active=i;
    /* Reserve the worst legal name, independent of current fixture contents. */
    char widest[CPA_NAME]; int glyph=0;
    for (unsigned c=32;c<127;c++) {
        if (!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_' || c=='-')) continue;
        char probe[2]={(char)c,0}; if (du_text_width(probe)>glyph) {glyph=du_text_width(probe);memset(widest,(int)c,CPA_NAME-1);}
    }
    widest[CPA_NAME-1]=0;
    int name=du_text_width(widest)+26, type=du_text_width(_("Standard"))+12;
    int status=du_text_width(C_("account status","Inactive"))+14;
    if (type<du_text_width(_("Admin"))+12) type=du_text_width(_("Admin"))+12;
    if (type<du_text_width(_("Guest"))+12) type=du_text_width(_("Guest"))+12;
    if (status<du_text_width(C_("account status","Active"))+14) status=du_text_width(C_("account status","Active"))+14;
    if (status<du_text_width(_("Status"))+14) status=du_text_width(_("Status"))+14;
    if (type<du_text_width(_("Type"))+14) type=du_text_width(_("Type"))+14;
    /* Keep the vertical scrollbar's room even when all 18 slots are used. */
    if (name<width-type-status-20) name=width-type-status-20;
    w->columns[0]=(struct du_column){_("Name"),name,0};
    w->columns[1]=(struct du_column){_("Type"),type,0};
    w->columns[2]=(struct du_column){_("Status"),status,0};
    y+=w->box.h+8;
    const struct cpa_record *t=accounts_target(a);
    int busy=a->account_busy || !v->valid, x=8;
    const char *labels[]={C_("dialog:accounts main","&Add..."),C_("dialog:accounts main","&Remove"),C_("dialog:accounts main","Propert&ies")};
    const int ids[]={UA_TASK0,UA_TASK0+6,UA_PROPERTIES};
    for(unsigned i=0;i<3;i++) {
        int bw=accounts_button_width(labels[i]);
        w=add(a,DU_BUTTON,ids[i],x,y,bw,24,labels[i]);
        w->disabled=busy || (i==2 ? !t : !cpa_allowed(v,i ? CPA_DELETE : CPA_CREATE,i ? t : NULL));
        x+=bw+4;
    }
    y+=24+8;
    static char heading[128];
    snprintf(heading,sizeof(heading),_("Password for %s"),t ? t->name : "");
    int group_h=line+4+line+8+24+8;
    add(a,DU_GROUP,UA_PASSWORD_GROUP,8,y,width,group_h,heading);
    add(a,DU_LABEL,UA_LINE0,16,y+line+4,width-16,line,_("Set or change the selected account's password."));
    const char *password_label=C_("dialog:accounts main","Set &Password...");
    w=add(a,DU_BUTTON,UA_TASK0+2,16,y+2*line+12,accounts_button_width(password_label),24,password_label);
    w->disabled=busy || !cpa_allowed(v,CPA_PASSWORD,t);
    y+=group_h+8; x=8;
    if(a->host.provider_begin) { int bw=accounts_button_width(_("Other Passwords..."));
        add(a,DU_BUTTON,CP_PROVIDER_OPEN,x,y,bw,24,_("Other Passwords..."))->disabled=busy;x+=bw+4; }
    if(a->host.np_begin) add(a,DU_BUTTON,CP_NP_PASSWORDS,x,y,accounts_button_width(_("Network Password...")),24,_("Network Password..."))->disabled=busy;
    y+=24+8;
    if(!a->account_note[0] && !busy) {
        const char *why=!v->self_admin ? _("You must be an administrator to change this setting.") :
            t && t->uid==v->self_uid ? _("You cannot delete, change the type of or turn off the account you are using.") :
            t && (t->uid==CPA_UID_RECOVERY || t->uid==CPA_UID_GUEST) ? _("The built-in CiukiAdministrator and Guest accounts keep their name and type.") : "";
        snprintf(a->account_note,sizeof(a->account_note),"%s",why);
    }
    add(a,DU_LABEL,UA_NOTE,8,y,width,3*line,a->account_note);
    /* The common footer provides Close and the Control Panel navigation. */
}
static void accounts_secret_paint(struct du_ui *u, void *ctx)
{
    struct cp_app *a=ctx;
    for (unsigned i=4;i<u->dialog.count;i++) {
        struct du_widget *w=&u->dialog.items[i]; int id=w->id;
        if (id!=UA_OLD && id!=UA_NEW && id!=UA_CONFIRM) continue;
        const char *value=id==UA_OLD ? a->account_request.old_password : id==UA_NEW ? a->account_request.password : a->account_request.confirm;
        char mask[CPA_SECRET]; size_t n=accounts_secret_len(value); memset(mask,'*',n); mask[n]=0;
        struct du_canvas *c=&u->canvas;
        du_fill(c,w->box,DU_WINDOW); du_edge(c,w->box,DU_SUNKEN);
        if (u->dialog.focus==(int)i) du_outline(c,(struct du_rect){w->box.x+2,w->box.y+2,w->box.w-4,w->box.h-4},DU_SELECT);
        du_text_fit(c,w->box.x+6,w->box.y+5,w->box.w-12,mask,DU_INK);
        cpa_wipe(mask,sizeof(mask));
    }
}
static void accounts_paint(struct cp_app *a) { (void)a; }
static int accounts_secret_key(struct du_ui *u, unsigned code)
{
    struct du_dialog *d=&u->dialog; struct cp_app *a=d->sheet_ctx;
    if(d->focus<0 || (unsigned)d->focus>=d->count) return 0;
    int id=d->items[d->focus].id;
    if(id!=UA_OLD && id!=UA_NEW && id!=UA_CONFIRM) return 0;
    if(code==DU_KEY_TAB || code==DU_KEY_ESC || code==DU_KEY_ENTER) return 0;
    char *p=id==UA_OLD ? a->account_request.old_password : id==UA_NEW ? a->account_request.password : a->account_request.confirm;
    size_t n=accounts_secret_len(p);
    if(code==DU_KEY_BACKSPACE && n) p[n-1]=0;
    else if(!(u->modifiers&(DU_ALT|DU_CTRL))) {
        unsigned count=u->input_text_ready ? u->input_text_count : 1;
        for(unsigned k=0;k<count;k++) {
            unsigned ch=u->input_text_ready ? u->input_text[k] : du_key_char(u,code);
            if(ch>=32 && ch<=126 && n+1<CPA_SECRET) {p[n++]=(char)ch;p[n]=0;}
        }
    }
    u->dialog_dirty=1;du_invalidate(u,d->box);return 1;
}
static int accounts_accept(struct du_ui *u, int button, void *ctx)
{
    struct cp_app *a=ctx;
    if(!button && a->account_task) {
        unsigned action=account_actions[a->account_task-1];
        const struct cpa_record *t=accounts_target(a);
        if(!a->account_busy && cpa_allowed(&a->accounts,action,action==CPA_CREATE ? NULL : t)) {
            accounts_trace(a,"submit",action,1);accounts_submit(a,action);
        }
    } else if(a->account_task) accounts_trace(a,"cancel",account_actions[a->account_task-1],1);
    accounts_wipe(a);a->account_task=0;(void)u;return 0;
}
static struct du_widget *accounts_control(struct cp_app *a, unsigned *slot, enum du_kind kind, int id, int y, int h, const char *label)
{ return du_property_control(a->ui,(*slot)++,kind,id,(struct du_rect){DESK_FRAME_BORDER+8,y,a->ui->dialog.box.w-2*DESK_FRAME_BORDER-16,h},label); }
static void accounts_open_task(struct cp_app *a, unsigned k)
{
    accounts_wipe(a);a->account_task=(int)k+1;a->account_note[0]=0;
    const struct cpa_record *t=accounts_target(a);unsigned action=account_actions[k];
    const char *title=action==CPA_CREATE ? _("Create a new account") : action==CPA_RENAME ? _("Change Name") :
        action==CPA_TYPE ? _("Change Account Type") : action==CPA_PASSWORD ? _("Set Password...") :
        action==CPA_PICTURE ? _("Change Picture") : action==CPA_ENABLE ? _("Account Status") : _("Delete Account");
    const char *buttons[]={_("OK"),_("Cancel")};
    /* 8 px margins; labels follow the font line, fields 24 px, rows 8 px. */
    int line=accounts_line(), y=8;unsigned slot=4;
    du_form_dialog(a->ui,UA_FORM_HEAD,title,"",CP_WIDTH-16,CP_HEIGHT-16,buttons,2,1);
    struct du_dialog *d=&a->ui->dialog;
    d->accept=accounts_accept;d->accept_ctx=a;d->sheet_ctx=a;d->paint=accounts_secret_paint;d->on_key=accounts_secret_key;
    if(action!=CPA_CREATE) {accounts_control(a,&slot,DU_LABEL,UA_FORM_HEAD,y,line,t ? t->name : "");y+=line+8;}
    if(action==CPA_CREATE || action==CPA_RENAME) {
        accounts_control(a,&slot,DU_LABEL,UA_NAME_LABEL,y,line,action==CPA_CREATE ? _("Name (letters, digits, _ or -):") : _("New name:"));y+=line+4;
        accounts_control(a,&slot,DU_EDIT,UA_NAME,y,24,action==CPA_RENAME && t ? t->name : "");y+=24+8;
    }
    if(action==CPA_CREATE || action==CPA_TYPE) {
        accounts_control(a,&slot,DU_CHECKBOX,UA_ADMIN,y,24,_("Computer administrator"))->value=action==CPA_TYPE && t ? !!(t->flags&CPA_ADMIN) : 0;y+=24+8;
    }
    if(action==CPA_PASSWORD && t && t->uid==a->accounts.self_uid) {
        accounts_control(a,&slot,DU_LABEL,UA_OLD_LABEL,y,line,_("Current password (empty if you have none):"));y+=line+4;
        accounts_control(a,&slot,DU_CANVAS,UA_OLD,y,24,"");y+=24+8;
    }
    if(action==CPA_CREATE || action==CPA_PASSWORD) {
        accounts_control(a,&slot,DU_LABEL,UA_NEW_LABEL,y,line,_("New password (8 to 63 characters):"));y+=line+4;
        accounts_control(a,&slot,DU_CANVAS,UA_NEW,y,24,"");y+=24+8;
        accounts_control(a,&slot,DU_LABEL,UA_CONFIRM_LABEL,y,line,_("Type the password again to confirm:"));y+=line+4;
        accounts_control(a,&slot,DU_CANVAS,UA_CONFIRM,y,24,"");y+=24+8;
    }
    const char *help=action==CPA_CREATE || action==CPA_RENAME ? _("Use 1 to 31 letters, digits, _ or -. Choose a unique name that is not reserved.") :
        action==CPA_TYPE ? _("Administrators can change every setting; standard users only their own.") :
        action==CPA_PASSWORD ? _("Type a password of 8 to 63 characters, the same in both boxes.") :
        action==CPA_PICTURE ? _("No account pictures are installed yet. The account shows the approved Ciuki portrait.") :
        action==CPA_ENABLE ? (t && t->flags&CPA_ENABLED ? _("The account will not appear on the Welcome screen and cannot log on.") :
            _("The account will appear on the Welcome screen. It needs a password first.")) :
        _("The account is removed from this computer. Its documents and settings stay on the disk.");
    int lines=du_text_wrap(NULL,(struct du_rect){0,0,d->box.w-2*DESK_FRAME_BORDER-16,32767},help,0);
    accounts_control(a,&slot,DU_LABEL,UA_TEXT,y,lines*line,help);y+=lines*line+8;
    /* Shrink the form to its content, preserving control positions relative to its body. */
    struct du_rect old=d->box;
    du_dialog_place(a->ui,old.w,DESK_FRAME_TITLE+y+24+8+DESK_FRAME_BORDER);
    for(unsigned i=4;i<d->count;i++){d->items[i].box.x+=d->box.x-old.x;d->items[i].box.y+=d->box.y-old.y;}
    int bw=accounts_button_width(_("Cancel"));
    for(unsigned i=0;i<2;i++)d->items[i].box=(struct du_rect){d->box.x+d->box.w-DESK_FRAME_BORDER-8-(2-(int)i)*bw-(1-(int)i)*4,d->box.y+d->box.h-DESK_FRAME_BORDER-8-24,bw,24};
    d->focus=0;
    for(unsigned i=4;i<d->count;i++)if(d->items[i].kind==DU_EDIT || d->items[i].kind==DU_CANVAS || d->items[i].kind==DU_CHECKBOX){d->focus=(int)i;break;}
}
static void accounts_properties_change(struct du_ui *u, const struct du_event *e, void *ctx)
{
    struct cp_app *a=ctx;
    if(e->type!=DU_EV_ACTIVATE || e->id<UA_TASK0 || e->id>=UA_TASK0+UA_TASKS)return;
    unsigned k=(unsigned)(e->id-UA_TASK0);const struct cpa_record *t=accounts_target(a);
    if(!cpa_allowed(&a->accounts,account_actions[k],t))return;
    accounts_trace(a,"open",account_actions[k],1);
    du_dialog_close(u);accounts_open_task(a,k);
}
static void accounts_properties(struct cp_app *a)
{
    const struct cpa_record *t=accounts_target(a);if(!t)return;
    const char *buttons[]={_("Close")};int line=accounts_line(),y=8;unsigned slot=4;
    du_form_dialog(a->ui,UA_PROPERTIES,_("Properties"),"",CP_WIDTH-16,DESK_FRAME_TITLE+6*(24+8)+3*line+48,buttons,1,0);
    struct du_dialog *d=&a->ui->dialog;d->changed=accounts_properties_change;d->sheet_ctx=a;
    accounts_control(a,&slot,DU_LABEL,UA_LINE0,y,line,t->name);y+=line+4;
    accounts_control(a,&slot,DU_LABEL,UA_LINE1,y,line,account_type(t));y+=line+4;
    accounts_control(a,&slot,DU_LABEL,UA_LINE2,y,line,t->flags&CPA_ENABLED ? _("The account is on.") : _("The account is off."));y+=line+8;
    const unsigned tasks[]={1,4,3,5,6};
    const char *labels[]={C_("dialog:accounts properties","Change the &name"),C_("dialog:accounts properties","Change the account &type"),
        C_("dialog:accounts properties","Change the p&icture"),t->flags&CPA_ENABLED ? C_("dialog:accounts properties","Turn o&ff the account") :
        C_("dialog:accounts properties","Turn &on the account"),C_("dialog:accounts properties","&Delete the account")};
    for(unsigned i=0;i<5;i++) {
        unsigned k=tasks[i];accounts_control(a,&slot,DU_BUTTON,UA_TASK0+(int)k,y,24,labels[i])->disabled=!cpa_allowed(&a->accounts,account_actions[k],t);y+=24+8;
    }
}
static int accounts_event(struct cp_app *a, const struct du_event *e)
{
    if(e->type==DU_EV_DIALOG && (e->id==UA_FORM_HEAD || e->id==UA_PROPERTIES)){build(a);return 1;}
    if(e->id==UA_LIST && e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->account_count) {
        a->account_uid=a->account_shown[e->index];a->account_note[0]=0;accounts_wipe(a);build(a);
        accounts_trace(a,"select",CPA_READ,1);return 1;
    }
    if(e->type!=DU_EV_ACTIVATE)return 0;
    if(e->id==UA_PROPERTIES){if(!a->account_busy && accounts_target(a))accounts_properties(a);return 1;}
    if(e->id>=UA_TASK0 && e->id<UA_TASK0+UA_TASKS) {
        unsigned k=(unsigned)(e->id-UA_TASK0);const struct cpa_record *t=accounts_target(a);
        int ok=!a->account_busy && cpa_allowed(&a->accounts,account_actions[k],account_actions[k]==CPA_CREATE ? NULL : t);
        accounts_trace(a,ok ? "open" : "refused",account_actions[k],ok);
        if(ok)accounts_open_task(a,k);return 1;
    }
    return 0;
}
static void accounts_notice(struct cp_app *a)
{
    if (a->account_notice_pending && a->host.apply &&
        !a->host.apply(a->host.ctx,DESK_SETTINGS_PASSWORD_SET,0,0)) a->account_notice_pending=0;
}
static void accounts_poll(struct cp_app *a)
{
    if (a->building) return;
    /* A full window FIFO defers the notice, and normal close, until a turn
     * has flushed it. Never repeat the committed service operation. */
    accounts_notice(a);
    if (!a->account_busy || !a->host.accounts_poll) return;
    struct cpa_view v; int e=0;
    if (!a->host.accounts_poll(a->host.ctx,&v,&e)) return;
    a->account_busy=0;
    if (v.valid) { a->accounts=v; a->account_loaded=1; }
    if (e==-EPERM && !a->accounts.valid) e=-EIO;
    int open_password=0;
    if (a->account_action==CPA_READ) {
        /* fx-uaccounts: a finished READ, failed or not, is not re-submitted
         * by the rebuild below (that loop kept "Reading the accounts..." on
         * the page and hid the error); opening the page again retries. */
        a->account_loaded=1;
        a->account_note[0]=0;
        if (e) { char line[96]; snprintf(line,sizeof(line),_("The account service is not available (%d). Try again later."),e); accounts_note(a,line); }
        if (!a->account_uid) a->account_uid=a->accounts.self_uid;
        if (a->account_password_page && !e) {
            /* --panel=passwords: the caller's own password task. */
            a->account_password_page=0; a->account_uid=a->accounts.self_uid;
            open_password=1;
        }
    } else {
        accounts_note(a,accounts_result(a,e));
        if (!e) {
            /* A changed own password: tell LOGON through the session desktop
             * that Lock and the protected saver can now lock (SESSION_EVENT
             * notice PASSWORD); the account service already holds it. */
            if (a->account_action==CPA_PASSWORD && a->account_submitted_uid==a->accounts.self_uid && a->host.apply)
                a->account_notice_pending=1;
            accounts_notice(a);
            if (a->account_action==CPA_DELETE && a->account_uid==a->account_submitted_uid) a->account_uid=a->accounts.self_uid;
            a->account_task=0;
        }
    }
    if (user_page(a)) build(a);
    else if (a->page==CP_DISPLAY && a->display_tab==CP_SCREEN_SAVER) build(a);
    if(open_password && user_page(a))accounts_open_task(a,2);
}
