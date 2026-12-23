/* SPDX-License-Identifier: MIT
 * fx-accountsui: report list and owned modal account tasks (Win98/2000).
 * The SYSTEM account service re-checks every mutation. Secrets exist only
 * in account_request; canvases paint a mask and every exit wipes the request.
 */
enum { UA_LIST=1620, UA_HEAD, UA_LINE0, UA_LINE1, UA_LINE2, UA_TASK_HEAD, UA_TASK0=1630,
       UA_FORM_HEAD=1640, UA_NAME_LABEL, UA_NAME, UA_ADMIN, UA_OLD_LABEL, UA_OLD, UA_NEW_LABEL, UA_NEW, UA_CONFIRM_LABEL, UA_CONFIRM,
       UA_GO, UA_CANCEL, UA_NOTE, UA_TEXT, UA_NOTE2, UA_PROPERTIES, UA_PASSWORD_GROUP, UA_PASSWORD_STATE,
       UA_PICTURES /* fx-acctpics: the Change Picture grid */, UA_PROFILES /* fx-gap61: Passwords > User Profiles */,
       /* fx-areafix-life2: the Passwords Properties sheet (Windows 98 Control Panel > Passwords). */
       UA_PW_TABS, UA_PW_WINDOWS, UA_PW_WIN_GROUP, UA_PW_WIN_TEXT, UA_PW_OTHER_GROUP, UA_PW_OTHER_TEXT,
       UA_PW_SAME, UA_PW_CUSTOM, UA_PW_SETTINGS, UA_PW_DESKTOP, UA_PW_START };
/* fx-areafix-life2: the sheet's pages, in Windows 98 order. */
enum { UA_PAGE_CHANGE, UA_PAGE_REMOTE, UA_PAGE_PROFILES };
/* fx-acctpics: account pictures (libdeskui account_picture.inc). The page
 * shows the selected account's picture beside the list and a 16 px picture
 * on every row; Properties shows it at 48 px; Change Picture is a grid of
 * the catalogue (Windows XP "Pick a new picture for your account"). */
#define UA_WELL 64                     /* the page's picture, inside a 2 px sunken frame */
#define UA_PROPERTIES_PICTURE 48
/* fx-accounts2: task 7 is Remove Password (a CPA_PASSWORD with both boxes
 * empty), as Windows XP's "Remove the password" task. */
enum { UA_TASKS=8, UA_TASK_REMOVE=7 };
static const unsigned account_actions[UA_TASKS]={CPA_CREATE,CPA_RENAME,CPA_PASSWORD,CPA_PICTURE,CPA_TYPE,CPA_ENABLE,CPA_DELETE,CPA_PASSWORD};
static int accounts_mode(const struct cp_app *a) { return a->host.accounts_begin!=NULL; }
/* Secret length bounded by the bounded UTF-8 request field (plain C17: some host
 * builds of app.c define no POSIX feature level). */
static size_t accounts_secret_len(const char *s) { size_t n=0; while (n<CPA_SECRET-1 && s[n]) n++; return n; }
/* Characters (UTF-8 scalars) of a typed secret: one mask star each. */
static size_t accounts_secret_chars(const char *s)
{ size_t n=accounts_secret_len(s), k=0; for (size_t i=0;i<n;i++) k+=((unsigned char)s[i]&0xc0)!=0x80; return k; }
static void accounts_wipe(struct cp_app *a)
{
    cpa_wipe(a->account_request.old_password,sizeof(a->account_request.old_password));
    cpa_wipe(a->account_request.password,sizeof(a->account_request.password));
    cpa_wipe(a->account_request.confirm,sizeof(a->account_request.confirm));
}
static const struct cpa_record *accounts_target(const struct cp_app *a) { return cpa_find(&a->accounts,a->account_uid); }
/* fx-uipolish: in a Safe Mode boot the CiukiAdministrator shown on is on
 * because of the boot (M-Q1; Microsoft Learn "Local accounts": "Even when the
 * Administrator account is disabled, you can still use it to gain access to a
 * computer if you start it in safe mode"). Turning it off would change
 * nothing this boot shows (the review's misleading "turned on or off"). */
static int accounts_safe_recovery(const struct cp_app *a, const struct cpa_record *t)
{ return a->account_safe && t && t->uid==CPA_UID_RECOVERY && (t->flags&CPA_ENABLED); }
/* fx-uipolish: whether task k (account_actions) is offered for t. The
 * caller's role (cpa_allowed; the service decides again), Remove Password
 * only for an account that has a password (Windows XP's "Remove the
 * password"), and no Turn off for CiukiAdministrator in Safe Mode. One rule
 * for the buttons, their activation and the form's OK. */
static int accounts_task_allowed(const struct cp_app *a, unsigned k, const struct cpa_record *t)
{
    if (k>=UA_TASKS) return 0;
    unsigned action=account_actions[k];
    if (!cpa_allowed(&a->accounts,action,action==CPA_CREATE ? NULL : t)) return 0;
    if (k==UA_TASK_REMOVE) return cpa_has_password(t);
    return !(action==CPA_ENABLE && accounts_safe_recovery(a,t));
}
static const char *account_type(const struct cpa_record *r)
{ return r->groups==4u || r->uid==CPA_UID_GUEST ? _("Guest") : (r->flags&CPA_ADMIN) ? _("Computer administrator") : _("Standard user"); }
static const char *account_list_type(const struct cpa_record *r)
{ return r->groups==4u || r->uid==CPA_UID_GUEST ? _("Guest") : (r->flags&CPA_ADMIN) ? _("Administrator") : _("Standard"); }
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
    int long_name=0;
    if ((w=accounts_widget(a,UA_NAME))) {
        /* fx-accounts2: trim the blanks around the name (Windows does); a name
         * that does not fit the 31-byte field is refused, never cut. */
        const char *t=w->text; size_t n=strlen(t);
        while (*t==' ') { t++; n--; }
        while (n && t[n-1]==' ') n--;
        if (n>=sizeof(q->name)) long_name=1;
        else { memset(q->name,0,sizeof(q->name)); memcpy(q->name,t,n); }
    }
    if ((w=accounts_widget(a,UA_ADMIN))) q->admin=!!w->value;
    if (action==CPA_CREATE) q->enable=1;
    if (action==CPA_ENABLE) { const struct cpa_record *r=accounts_target(a); q->enable=r && !(r->flags&CPA_ENABLED); }
    /* fx-acctpics: the grid's choice, a catalogue name the service checks
     * again; empty (no catalogue installed) keeps the default picture. */
    if (action==CPA_PICTURE) snprintf(q->picture,sizeof(q->picture),"%s",a->account_picture);
    if (a->account_remove) { cpa_wipe(q->password,sizeof(q->password)); cpa_wipe(q->confirm,sizeof(q->confirm)); }
    int e=long_name ? -ENAMETOOLONG : a->host.accounts_begin(a->host.ctx,q);
    accounts_wipe(a);
    a->account_action=action; a->account_submitted_uid=q->uid;
    if (long_name) accounts_note(a,_("The name is too long: use at most 20 characters."));
    else if (e) { char line[96]; snprintf(line,sizeof(line),_("The account service is not available (%d)."),e); accounts_note(a,line); }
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
               action==CPA_PASSWORD ? (a->account_remove ? _("The password was removed. The account now logs on at this computer without a password.") :
                                       _("The password was changed.")) :
               action==CPA_PICTURE ? _("The picture was changed.") :
               action==CPA_ENABLE ? _("The account was turned on or off.") : "";
    case -EPERM:
        if (!a->accounts.self_admin) return _("Only a computer administrator can make this change. Log off and log on as an administrator, then try again.");
        return _("Not allowed: CiukiOS needs at least one enabled computer administrator, and the built-in CiukiAdministrator and Guest accounts keep their name and type.");
    case -EBUSY: return _("This account is logged on. It can be changed after the user logs off.");
    case -EACCES: return action==CPA_PASSWORD ? _("The current password is incorrect.") : _("Only a computer administrator can make this change. Log off and log on as an administrator, then try again.");
    /* fx-accounts2: one reason per rule, checked before the request. */
    case -ENAMETOOLONG: return _("The name is too long: use at most 20 characters.");
    case -EILSEQ: return _("A name cannot contain \" / \\ [ ] : ; | = , + * ? < >, cannot start or end with a space and cannot end with a period.");
    case -EEXIST: return _("Another account already has this name, or the name is reserved. Choose a different name.");
    case -EDOM: return _("The two passwords do not match. Type the same password in both boxes.");
    case -EINVAL: return action==CPA_ENABLE ? _("This account cannot be turned on until it has been converted at the Welcome screen.") :
                         action==CPA_CREATE || action==CPA_RENAME ? _("Type a name of up to 20 characters that is not already in use.") :
                         _("The password cannot be used: type up to 127 characters (letters, digits, spaces and symbols), the same in both boxes.");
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
/* fx-areafix-life2 (CP-14, SS-2): Control Panel > Passwords is Windows 98's
 * Passwords Properties sheet (Resource Kit ch. 7 "To enable user profiles",
 * ch. 9 "Changing Passwords", ch. 23 "To enable remote administration
 * manually"): Change Passwords (Change CiukiOS Password... opens the
 * own-password task, Change Other Passwords... the File and Printer Sharing
 * resource passwords), Remote Administration (File and Printer Sharing's
 * ADMIN$/C$, offered to computer administrators where the network service
 * exists) and User Profiles (fixed: CiukiOS keeps a profile per user). */
static unsigned passwords_pages(const struct cp_app *a, int kinds[3])
{
    unsigned n=0; kinds[n++]=UA_PAGE_CHANGE;
    if (a->host.provider_begin && a->accounts.valid && a->accounts.self_admin) kinds[n++]=UA_PAGE_REMOTE;
    kinds[n++]=UA_PAGE_PROFILES; return n;
}
static void passwords_build(struct cp_app *a)
{
    const struct cpa_view *v=&a->accounts;
    if (!a->account_loaded && !a->account_busy) accounts_submit(a,CPA_READ);
    if (v->valid) a->account_uid=v->self_uid;
    int kinds[3]; unsigned n=passwords_pages(a,kinds), active=0;
    for (unsigned k=0;k<n;k++) if (kinds[k]==a->password_tab) active=k;
    a->password_tab=kinds[active];   /* Remote Administration is offered after READ */
    static const char *const names[]={N_("Change Passwords"),N_("Remote Administration"),N_("User Profiles")};
    for (unsigned k=0;k<n;k++) a->tab_items[k].text[0]=_(names[kinds[k]]);
    struct du_widget *w=du_get(a->ui,C_TABS);
    if (w) { w->id=UA_PW_TABS; w->items=a->tab_items; w->count=(int)n; w->active=active; }
    if (a->password_tab==UA_PAGE_REMOTE) {
        if (!a->provider_active || !a->provider_remote) {
            a->provider_active=1; a->provider_remote=1; provider_secrets_clear(a);
            if (!a->provider_busy) provider_begin(a,CP_PROVIDER_READ);
        }
        provider_build(a); return;
    }
    if (a->provider_active) { provider_build(a); return; }   /* Change Other Passwords... (Back returns here) */
    int line=accounts_line(), x=24, width=CP_WIDTH-48, y=44;
    if (a->password_tab==UA_PAGE_PROFILES) {
        static const char *const radios[]={N_("&All users of this computer use the same preferences and desktop settings"),
            N_("&Users can customize their preferences and desktop settings. CiukiOS switches to your personal settings whenever you log on.")};
        for (unsigned k=0;k<2;k++) {
            int h=du_text_wrap(NULL,(struct du_rect){0,0,width-32,32767},_(radios[k]),0)*line+4;
            w=add(a,DU_RADIO,UA_PW_SAME+(int)k,x+8,y,width-8,h<22 ? 22 : h,_(radios[k]));
            w->total=UA_PW_SAME; w->value=k==1; w->disabled=1; y+=(h<22 ? 22 : h)+8;
        }
        y+=4;
        add(a,DU_GROUP,UA_PW_SETTINGS,x,y,width,24+2*30,_("User profile settings"));
        add(a,DU_CHECKBOX,UA_PW_DESKTOP,x+16,y+24,width-32,22,_("Include &desktop icons and Network Neighborhood contents in user settings"))->value=1;
        add(a,DU_CHECKBOX,UA_PW_START,x+16,y+54,width-32,22,_("Include &Start menu and Program groups in user settings"))->value=1;
        du_get(a->ui,UA_PW_DESKTOP)->disabled=1; du_get(a->ui,UA_PW_START)->disabled=1;
        y+=24+2*30+12;
        add(a,DU_LABEL,UA_PROFILES,x,y,width,3*line,_("CiukiOS always keeps a separate profile for every user account: its own preferences, desktop icons, Network Neighborhood, Start menu and program groups. These settings cannot be changed."));
        return;
    }
    const struct cpa_record *self=v->valid ? cpa_find(v,v->self_uid) : NULL;
    int busy=a->account_busy || !v->valid, group_h=line+8+2*line+8+24+12;
    add(a,DU_GROUP,UA_PW_WIN_GROUP,x,y,width,group_h,_("CiukiOS password"));
    add(a,DU_LABEL,UA_PW_WIN_TEXT,x+16,y+line+8,width-32,2*line,_("Click this button to change your CiukiOS password."));
    const char *change=_("Change &CiukiOS Password...");
    w=add(a,DU_BUTTON,UA_PW_WINDOWS,x+16,y+line+8+2*line+8,accounts_button_width(change),24,change);
    w->disabled=busy || !self || !cpa_allowed(v,CPA_PASSWORD,self);
    y+=group_h+12;
    add(a,DU_GROUP,UA_PW_OTHER_GROUP,x,y,width,group_h,_("Other passwords"));
    add(a,DU_LABEL,UA_PW_OTHER_TEXT,x+16,y+line+8,width-32,2*line,_("Click this button to change your password for other password-protected services."));
    int bx=x+16, by=y+line+8+2*line+8;
    const char *other=_("Change &Other Passwords...");
    w=add(a,DU_BUTTON,CP_PROVIDER_OPEN,bx,by,accounts_button_width(other),24,other);
    w->disabled=busy || !a->host.provider_begin; bx+=w->box.w+8;
    if (a->host.np_begin) { const char *network=_("&Network Password..."); add(a,DU_BUTTON,CP_NP_PASSWORDS,bx,by,accounts_button_width(network),24,network)->disabled=busy; }
    y+=group_h+12;
    add(a,DU_LABEL,UA_NOTE,x,y,width,3*line,a->account_note);
}
static int passwords_event(struct cp_app *a, const struct du_event *e)
{
    if (a->page!=CP_PASSWORDS) return 0;
    if (e->id==UA_PW_TABS && e->type==DU_EV_SELECT) {
        int kinds[3]; unsigned n=passwords_pages(a,kinds);
        if (e->index>=0 && (unsigned)e->index<n && kinds[e->index]!=a->password_tab) {
            if (a->provider_active) { provider_secrets_clear(a); a->provider_active=0; a->provider_remote=0; }
            a->password_tab=kinds[e->index]; a->account_note[0]=0; build(a);
        }
        return 1;
    }
    if (e->id==UA_PW_WINDOWS && e->type==DU_EV_ACTIVATE) {
        const struct cpa_record *self=a->accounts.valid ? cpa_find(&a->accounts,a->accounts.self_uid) : NULL;
        int ok=!a->account_busy && self && cpa_allowed(&a->accounts,CPA_PASSWORD,self);
        accounts_trace(a,ok ? "open" : "refused",CPA_PASSWORD,ok);
        if (ok) { a->account_uid=self->uid; accounts_open_task(a,2); }
        return 1;
    }
    return 0;
}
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
        const struct du_icon *picture=du_account_picture(r->picture,r->uid,16,0);
        a->account_items[k]=(struct du_item){.text={a->account_labels[k],account_list_type(r),
            r->flags&CPA_ENABLED ? C_("account status","Active") : C_("account status","Inactive")},
            .icon16=picture ? picture->argb : NULL,.selected=r->uid==a->account_uid};
    }
    /* This page has no tabs; layout starts at the client margin. */
    du_get(a->ui,C_TABS)->hidden=1;
    int line=accounts_line(), y=8, width=CP_WIDTH-16;
    add(a,DU_LABEL,UA_HEAD,8,y,width,line,v->self_admin ? _("Pick an account to change:") : _("Your account:"));
    y+=line+4;
    /* fx-acctpics: the list leaves room on its right for the picture well. */
    int list_width=width-UA_WELL-12;
    /* upd13b: five rows (were six) give the two-line password state below its room above the breadcrumb. */
    struct du_widget *w=add(a,DU_LISTVIEW,UA_LIST,8,y,list_width,5*DU_ROW+4,"");
    w->view=DU_DETAILS; w->items=a->account_items; w->count=a->account_count; w->column_count=3;
    w->inactive_selection=1;
    for(unsigned i=0;i<a->account_count;i++)if(a->account_items[i].selected)w->active=i;
    /* lead review: Type and Status take their widest label in the UI language; Name gets the
     * rest, as a Windows details view does (a name wider than that ends in an ellipsis). The old
     * reservation for 31 'W' pushed Status out of the list with the Italian labels. */
    int name=0, type=du_text_width(_("Standard"))+12;
    int status=du_text_width(C_("account status","Inactive"))+14;
    if (type<du_text_width(_("Administrator"))+12) type=du_text_width(_("Administrator"))+12;
    if (type<du_text_width(_("Guest"))+12) type=du_text_width(_("Guest"))+12;
    if (status<du_text_width(C_("account status","Active"))+14) status=du_text_width(C_("account status","Active"))+14;
    if (status<du_text_width(_("Status"))+14) status=du_text_width(_("Status"))+14;
    if (type<du_text_width(_("Type"))+14) type=du_text_width(_("Type"))+14;
    /* Keep the vertical scrollbar's room even when all 18 slots are used. */
    name=list_width-type-status-20;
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
        w->disabled=busy || (i==2 ? !t : !accounts_task_allowed(a,i ? 6u : 0u,t));
        x+=bw+4;
    }
    y+=24+8;
    static char heading[128];
    snprintf(heading,sizeof(heading),_("Password for %s"),t ? t->name : "");
    /* upd13b: the state is two lines (the blank-password sentence was clipped at the group's edge in one line). */
    int group_h=line+4+2*line+8+24+8;
    add(a,DU_GROUP,UA_PASSWORD_GROUP,8,y,width,group_h,heading);
    /* fx-accounts2: whether the account has a password, and Remove. */
    add(a,DU_LABEL,UA_PASSWORD_STATE,16,y+line+4,width-24,2*line,!t ? "" : (t->flags&CPA_BLANK) ?
        _("This account has no password: it logs on at this computer by pressing Enter, not over the network.") :
        /* fx-uipolish: no password at all (ready image's CiukiAdministrator and Guest). */
        (t->flags&CPA_NO_PASSWORD) ? _("This account has no password yet. Click Set Password to create one.") :
        _("Set or change the selected account's password."));
    const char *password_label=C_("dialog:accounts main","Set &Password...");
    int px=16, pw=accounts_button_width(password_label);
    w=add(a,DU_BUTTON,UA_TASK0+2,px,y+3*line+12,pw,24,password_label);
    w->disabled=busy || !accounts_task_allowed(a,2,t);
    const char *remove_label=C_("dialog:accounts main","Re&move Password...");
    px+=pw+4;
    w=add(a,DU_BUTTON,UA_TASK0+UA_TASK_REMOVE,px,y+3*line+12,accounts_button_width(remove_label),24,remove_label);
    w->disabled=busy || !accounts_task_allowed(a,UA_TASK_REMOVE,t);
    y+=group_h+8; x=8;
    if(a->host.provider_begin) { int bw=accounts_button_width(_("Other Passwords..."));
        add(a,DU_BUTTON,CP_PROVIDER_OPEN,x,y,bw,24,_("Other Passwords..."))->disabled=busy;x+=bw+4; }
    if(a->host.np_begin) { int bw=accounts_button_width(_("Network Password..."));
        add(a,DU_BUTTON,CP_NP_PASSWORDS,x,y,bw,24,_("Network Password..."))->disabled=busy;x+=bw+4; }
    /* fx-areafix-life2: Remote Administration and User Profiles are pages of
     * the Passwords Properties sheet (passwords_build), no longer of this page. */
    y+=24+8;
    if(!a->account_note[0] && !busy) {
        const char *why=!v->self_admin ? _("Only a computer administrator can add, remove or change other accounts. To do it, log off and log on as an administrator.") :
            t && t->uid==v->self_uid ? _("You cannot delete, change the type of or turn off the account you are using.") :
            t && (t->uid==CPA_UID_RECOVERY || t->uid==CPA_UID_GUEST) ? _("The built-in CiukiAdministrator and Guest accounts keep their name and type.") : "";
        /* fx-uipolish: why Turn off is grey for CiukiAdministrator in Safe Mode. */
        const char *safe=v->self_admin && t && t->uid!=v->self_uid && accounts_safe_recovery(a,t) ?
            _("In Safe Mode CiukiAdministrator is always on. To turn it off, restart CiukiOS normally.") : "";
        snprintf(a->account_note,sizeof(a->account_note),"%s%s%s",why,why[0] && safe[0] ? " " : "",safe);
    }
    /* Keep the full four-line service notice above the common breadcrumb. */
    add(a,DU_LABEL,UA_NOTE,8,y,width,4*line,a->account_note);
    /* The common footer provides Close and the Control Panel navigation. */
}
static void accounts_secret_paint(struct du_ui *u, void *ctx)
{
    struct cp_app *a=ctx;
    for (unsigned i=4;i<u->dialog.count;i++) {
        struct du_widget *w=&u->dialog.items[i]; int id=w->id;
        if (id!=UA_OLD && id!=UA_NEW && id!=UA_CONFIRM) continue;
        const char *value=id==UA_OLD ? a->account_request.old_password : id==UA_NEW ? a->account_request.password : a->account_request.confirm;
        char mask[CPA_SECRET]; size_t n=accounts_secret_chars(value); memset(mask,'*',n); mask[n]=0;du_masked_field(w,mask,6);
        struct du_canvas *c=&u->canvas;
        du_fill(c,w->box,DU_WINDOW); du_edge(c,w->box,DU_SUNKEN);
        if (u->dialog.focus==(int)i) du_outline(c,(struct du_rect){w->box.x+2,w->box.y+2,w->box.w-4,w->box.h-4},DU_SELECT);
        du_text_fit(c,w->box.x+6,w->box.y+5,w->box.w-12,mask,DU_INK);
        cpa_wipe(mask,sizeof(mask));
    }
}
/* fx-acctpics: the selected account's picture beside the list, in a sunken
 * frame like the System page's portrait. */
static void accounts_paint(struct cp_app *a)
{
    const struct du_widget *list=du_get(a->ui,UA_LIST);
    const struct cpa_record *t=accounts_target(a);
    if (!list || list->hidden || !t) return;
    struct du_canvas *c=&a->ui->canvas;
    int x=list->box.x+list->box.w+8, y=list->box.y;
    du_edge(c,(struct du_rect){x,y,UA_WELL+4,UA_WELL+4},DU_SUNKEN);
    du_account_picture_draw(c,x+2,y+2,UA_WELL,t->picture,t->uid,t->name,0);
}
static int accounts_secret_key(struct du_ui *u, unsigned code)
{
    struct du_dialog *d=&u->dialog; struct cp_app *a=d->sheet_ctx;
    if(d->focus<0 || (unsigned)d->focus>=d->count) return 0;
    int id=d->items[d->focus].id;
    if(id!=UA_OLD && id!=UA_NEW && id!=UA_CONFIRM) return 0;
    if(code==DU_KEY_TAB || code==DU_KEY_ESC || code==DU_KEY_ENTER) return 0;
    char *p=id==UA_OLD ? a->account_request.old_password : id==UA_NEW ? a->account_request.password : a->account_request.confirm;
    size_t n=accounts_secret_len(p);
    if(code==DU_KEY_BACKSPACE && n) { size_t k=acct_rule_last(p,n); while(k--) p[--n]=0; }
    else if(!(u->modifiers&(DU_ALT|DU_CTRL))) {
        /* fx-accounts2: any printable character (accented letters too), as
         * UTF-8, up to 127 characters; AltGr characters arrive in input_text. */
        unsigned count=u->input_text_ready ? u->input_text_count : 1;
        for(unsigned k=0;k<count;k++) {
            unsigned ch=u->input_text_ready ? u->input_text[k] : du_key_char(u,code);
            char utf8[4]; unsigned len=acct_rule_encode(ch,utf8);
            if(len && n+len<CPA_SECRET && accounts_secret_chars(p)<ACCT_RULE_PASSWORD_MAX) { memcpy(p+n,utf8,len); n+=len; p[n]=0; }
        }
    }
    u->dialog_dirty=1;du_invalidate(u,d->box);return 1;
}
static int accounts_accept(struct du_ui *u, int button, void *ctx)
{
    struct cp_app *a=ctx;
    if(!button && a->account_task) {
        unsigned action=account_actions[a->account_task-1];
        if(action==CPA_PICTURE) {
            const struct du_widget *grid=accounts_widget(a,UA_PICTURES);
            const char *name=grid && grid->count ? du_account_picture_name(grid->active) : NULL;
            snprintf(a->account_picture,sizeof(a->account_picture),"%s",name ? name : "");
        }
        const struct cpa_record *t=accounts_target(a);
        if(!a->account_busy && accounts_task_allowed(a,(unsigned)a->account_task-1,t)) {
            accounts_trace(a,"submit",action,1);accounts_submit(a,action);
        }
    } else if(a->account_task) accounts_trace(a,"cancel",account_actions[a->account_task-1],1);
    accounts_wipe(a);a->account_task=0;(void)u;return 0;
}
static struct du_widget *accounts_control(struct cp_app *a, unsigned *slot, enum du_kind kind, int id, int y, int h, const char *label)
{ return du_property_control(a->ui,(*slot)++,kind,id,(struct du_rect){DESK_FRAME_BORDER+8,y,a->ui->dialog.box.w-2*DESK_FRAME_BORDER-16,h},label); }
/* fx-acctpics: the catalogue as a 5 x 3 grid of 64 px pictures (96 px
 * cells), centred in the form; arrows, Home/End and type-ahead move the
 * choice, Enter presses OK. 0 when no catalogue picture can be read. */
static int accounts_picture_grid(struct cp_app *a, unsigned *slot, int y, const struct cpa_record *t)
{
    const char *current=t ? du_account_picture_resolve(t->picture,t->uid) : NULL;
    unsigned shown=0; int chosen=0;
    for (unsigned i=0;i<DU_ACCOUNT_PICTURES;i++) {
        const struct du_icon *p=du_account_picture(du_account_picture_name(i),0,64,DU_ACCOUNT_PICTURE_EXACT);
        a->account_previews[i]=p ? p->argb : NULL; shown+=p!=NULL;
        a->account_pictures[i]=(struct du_item){.text={du_account_picture_label(i)}};
        if (current && !strcmp(current,du_account_picture_name(i))) chosen=(int)i;
    }
    if (!shown) return 0;
    int inner=a->ui->dialog.box.w-2*DESK_FRAME_BORDER-16, w=5*96+4;
    struct du_widget *g=du_property_control(a->ui,(*slot)++,DU_LISTVIEW,UA_PICTURES,
        (struct du_rect){DESK_FRAME_BORDER+8+(inner-w)/2,y,w,3*96+4},"");
    g->view=DU_THUMBS; g->items=a->account_pictures; g->count=DU_ACCOUNT_PICTURES; g->previews=a->account_previews;
    g->active=(unsigned)chosen; g->selection_active=1;
    return 1;
}
static void accounts_open_task(struct cp_app *a, unsigned k)
{
    accounts_wipe(a);a->account_task=(int)k+1;a->account_note[0]=0;a->account_remove=k==UA_TASK_REMOVE;
    const struct cpa_record *t=accounts_target(a);unsigned action=account_actions[k];
    int remove=a->account_remove;
    const char *title=action==CPA_CREATE ? _("Create a new account") : action==CPA_RENAME ? _("Change Name") :
        action==CPA_TYPE ? _("Change Account Type") : remove ? _("Remove Password") : action==CPA_PASSWORD ? _("Set Password...") :
        action==CPA_PICTURE ? _("Change Picture") : action==CPA_ENABLE ? _("Account Status") : _("Delete Account");
    const char *buttons[]={_("OK"),_("Cancel")};
    /* 8 px margins; labels follow the font line, fields 24 px, rows 8 px. */
    int line=accounts_line(), y=8;unsigned slot=4;
    du_form_dialog(a->ui,UA_FORM_HEAD,title,"",CP_WIDTH-16,CP_HEIGHT-16,buttons,2,1);
    struct du_dialog *d=&a->ui->dialog;
    d->accept=accounts_accept;d->accept_ctx=a;d->sheet_ctx=a;d->paint=accounts_secret_paint;d->on_key=accounts_secret_key;
    if(action!=CPA_CREATE) {accounts_control(a,&slot,DU_LABEL,UA_FORM_HEAD,y,line,t ? t->name : "");y+=line+8;}
    if(action==CPA_CREATE || action==CPA_RENAME) {
        accounts_control(a,&slot,DU_LABEL,UA_NAME_LABEL,y,line,action==CPA_CREATE ? _("Name (up to 20 characters):") : _("New name (up to 20 characters):"));y+=line+4;
        accounts_control(a,&slot,DU_EDIT,UA_NAME,y,24,action==CPA_RENAME && t ? t->name : "");y+=24+8;
    }
    if(action==CPA_CREATE || action==CPA_TYPE) {
        accounts_control(a,&slot,DU_CHECKBOX,UA_ADMIN,y,24,_("Computer administrator"))->value=action==CPA_TYPE && t ? !!(t->flags&CPA_ADMIN) : 0;y+=24+8;
    }
    if(action==CPA_PASSWORD && t && t->uid==a->accounts.self_uid && !(t->flags&CPA_BLANK)) {
        accounts_control(a,&slot,DU_LABEL,UA_OLD_LABEL,y,line,_("Current password (empty if you have none):"));y+=line+4;
        accounts_control(a,&slot,DU_CANVAS,UA_OLD,y,24,"");y+=24+8;
    }
    if(action==CPA_CREATE || (action==CPA_PASSWORD && !remove)) {
        accounts_control(a,&slot,DU_LABEL,UA_NEW_LABEL,y,line,_("New password (optional, up to 127 characters):"));y+=line+4;
        accounts_control(a,&slot,DU_CANVAS,UA_NEW,y,24,"");y+=24+8;
        accounts_control(a,&slot,DU_LABEL,UA_CONFIRM_LABEL,y,line,_("Type the password again to confirm:"));y+=line+4;
        accounts_control(a,&slot,DU_CANVAS,UA_CONFIRM,y,24,"");y+=24+8;
    }
    int pictures=action==CPA_PICTURE && accounts_picture_grid(a,&slot,y,t);
    if(pictures) y+=3*96+4+8;
    const char *help=action==CPA_CREATE ? _("The name can have up to 20 characters, also spaces and accented letters, but not \" / \\ [ ] : ; | = , + * ? < >. The password is optional: any password up to 127 characters, the same in both boxes. Without a password the account logs on at this computer only, not over the network.") :
        action==CPA_RENAME ? _("The name can have up to 20 characters, also spaces and accented letters, but not \" / \\ [ ] : ; | = , + * ? < >. Another account cannot already have it.") :
        action==CPA_TYPE ? _("Administrators can change every setting; standard users only their own.") :
        remove ? _("Without a password the account logs on at this computer by pressing Enter, but it cannot log on over the network (SSH). You can set a password again at any time.") :
        action==CPA_PASSWORD ? _("Type any password, up to 127 characters, the same in both boxes. Leave both boxes empty for no password: the account then logs on at this computer only, not over the network.") :
        action==CPA_PICTURE ? (pictures ? _("Pick a picture with the mouse or the arrow keys. It appears on the Welcome screen, in the Start menu and in User Accounts.") :
            _("No account pictures are installed. The account shows its initial.")) :
        action==CPA_ENABLE ? (t && t->flags&CPA_ENABLED ? _("The account will not appear on the Welcome screen and cannot log on.") :
            _("The account will appear on the Welcome screen.")) :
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
    for(unsigned i=4;i<d->count;i++)if(d->items[i].kind==DU_EDIT || d->items[i].kind==DU_CANVAS || d->items[i].kind==DU_CHECKBOX ||
                                       d->items[i].kind==DU_LISTVIEW){d->focus=(int)i;break;}
}
static void accounts_properties_change(struct du_ui *u, const struct du_event *e, void *ctx)
{
    struct cp_app *a=ctx;
    if(e->type!=DU_EV_ACTIVATE || e->id<UA_TASK0 || e->id>=UA_TASK0+UA_TASKS)return;
    unsigned k=(unsigned)(e->id-UA_TASK0);const struct cpa_record *t=accounts_target(a);
    if(!accounts_task_allowed(a,k,t))return;
    accounts_trace(a,"open",account_actions[k],1);
    du_dialog_close(u);accounts_open_task(a,k);
}
/* fx-acctpics: the account's picture left of its name, type and state. */
static void accounts_properties_paint(struct du_ui *u, void *ctx)
{
    struct cp_app *a=ctx; const struct cpa_record *t=accounts_target(a);
    for (unsigned i=4;t && i<u->dialog.count;i++) if (u->dialog.items[i].id==UA_LINE0) {
        struct du_rect r=u->dialog.items[i].box;
        du_account_picture_draw(&u->canvas,r.x-UA_PROPERTIES_PICTURE-8,r.y,UA_PROPERTIES_PICTURE,t->picture,t->uid,t->name,0);
        break;
    }
}
static void accounts_properties(struct cp_app *a)
{
    const struct cpa_record *t=accounts_target(a);if(!t)return;
    const char *buttons[]={_("Close")};int line=accounts_line(),y=8;unsigned slot=4;
    int rows=3*(line+4)+4;
    if(rows<UA_PROPERTIES_PICTURE+8) rows=UA_PROPERTIES_PICTURE+8;
    du_form_dialog(a->ui,UA_PROPERTIES,_("Properties"),"",CP_WIDTH-16,DESK_FRAME_TITLE+6*(24+8)+rows+40,buttons,1,0);
    struct du_dialog *d=&a->ui->dialog;d->changed=accounts_properties_change;d->sheet_ctx=a;d->paint=accounts_properties_paint;
    int text_x=DESK_FRAME_BORDER+8+UA_PROPERTIES_PICTURE+8, text_w=d->box.w-DESK_FRAME_BORDER-8-text_x;
    const char *lines[3]={t->name,account_type(t),accounts_safe_recovery(a,t) ? _("The account is on while CiukiOS runs in Safe Mode.") :
        t->flags&CPA_ENABLED ? _("The account is on.") : _("The account is off.")};
    for(unsigned i=0;i<3;i++) du_property_control(a->ui,slot++,DU_LABEL,UA_LINE0+(int)i,(struct du_rect){text_x,y+(int)i*(line+4),text_w,line},lines[i]);
    y+=rows;
    const unsigned tasks[]={1,4,3,5,6};
    const char *labels[]={C_("dialog:accounts properties","Change the &name"),C_("dialog:accounts properties","Change the account &type"),
        C_("dialog:accounts properties","Change the p&icture"),t->flags&CPA_ENABLED ? C_("dialog:accounts properties","Turn o&ff the account") :
        C_("dialog:accounts properties","Turn &on the account"),C_("dialog:accounts properties","&Delete the account")};
    for(unsigned i=0;i<5;i++) {
        unsigned k=tasks[i];accounts_control(a,&slot,DU_BUTTON,UA_TASK0+(int)k,y,24,labels[i])->disabled=!accounts_task_allowed(a,k,t);y+=24+8;
    }
}
static int accounts_event(struct cp_app *a, const struct du_event *e)
{
    if(passwords_event(a,e))return 1;
    if(e->type==DU_EV_DIALOG && (e->id==UA_FORM_HEAD || e->id==UA_PROPERTIES)){build(a);return 1;}
    if(e->id==UA_LIST && e->type==DU_EV_SELECT && e->index>=0 && (unsigned)e->index<a->account_count) {
        a->account_uid=a->account_shown[e->index];a->account_note[0]=0;accounts_wipe(a);build(a);
        accounts_trace(a,"select",CPA_READ,1);return 1;
    }
    if(e->type!=DU_EV_ACTIVATE)return 0;
    if(e->id==UA_PROPERTIES){if(!a->account_busy && accounts_target(a))accounts_properties(a);return 1;}
    if(e->id>=UA_TASK0 && e->id<UA_TASK0+UA_TASKS) {
        unsigned k=(unsigned)(e->id-UA_TASK0);const struct cpa_record *t=accounts_target(a);
        int ok=!a->account_busy && accounts_task_allowed(a,k,t);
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
    if (v.valid) {
        a->accounts=v; a->account_loaded=1;
        /* fx-uipolish: Safe Mode (CIUKI_BOOT_SAFE_MODE); unknown counts as a normal boot. */
        a->account_safe=a->host.safe_mode && a->host.safe_mode(a->host.ctx)>0;
    }
    if (e==-EPERM && !a->accounts.valid) e=-EIO;
    if (a->account_action==CPA_READ) {
        /* fx-uaccounts: a finished READ, failed or not, is not re-submitted
         * by the rebuild below (that loop kept "Reading the accounts..." on
         * the page and hid the error); opening the page again retries. */
        a->account_loaded=1;
        a->account_note[0]=0;
        if (e) { char line[96]; snprintf(line,sizeof(line),_("The account service is not available (%d). Try again later."),e); accounts_note(a,line); }
        if (!a->account_uid) a->account_uid=a->accounts.self_uid;
        /* fx-areafix-life2: --panel=passwords opens the Passwords Properties
         * sheet; its Change CiukiOS Password... opens the own-password task. */
        if (a->page==CP_PASSWORDS) a->account_uid=a->accounts.self_uid;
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
}
