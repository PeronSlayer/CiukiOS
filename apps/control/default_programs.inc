/* SPDX-License-Identifier: MIT
 * cpaudit: Programs > Default Programs (default_programs.h). The page used to
 * be an alias of Internet Options > Programs: one "Make NetSurf the default"
 * button and the generic executable icon. It is now its own applet, after
 * Windows XP SP1's Set Program Access and Defaults (Custom): one choice per
 * activity, read and applied by the host's worker, never on the UI thread. */
static const char *const dp_kind_labels[CP_DEFAULT_KINDS]={N_("&Web browser:"),N_("&E-mail program:"),N_("&Music player:")};
static int dp_dirty(const struct cp_app *a)
{
    if(!a->defaults_loaded)return 0;
    for(unsigned k=0;k<CP_DEFAULT_KINDS;k++)
        if(a->defaults_selected[k]>=0 && a->defaults_selected[k]!=a->defaults.current[k])return 1;
    return 0;
}
static void dp_sync(struct cp_app *a)
{
    struct du_widget *w=du_get(a->ui,DP_APPLY);
    if(w){int disabled=a->defaults_busy || !dp_dirty(a);if(w->disabled!=disabled){w->disabled=disabled;du_invalidate_widget(a->ui,w->id);}}
}
static void dp_begin(struct cp_app *a,const int *selected)
{
    if(a->defaults_busy)return;
    int e=0;
    if(!a->host.defaults_begin || (e=a->host.defaults_begin(a->host.ctx,selected))){
        if(selected)return;   /* the shown view stays; the caller reports it */
        memset(&a->defaults,0,sizeof(a->defaults));a->defaults.error=e ? e : -ENOSYS;a->defaults_loaded=1;
        for(unsigned k=0;k<CP_DEFAULT_KINDS;k++)a->defaults_selected[k]=-1;
        return;
    }
    a->defaults_busy=selected ? 2 : 1;
}
static const char *dp_result_text(const struct cp_app *a)
{
    const struct cp_defaults_view *v=&a->defaults;int denied=0,failed=0,saved=0;
    for(unsigned k=0;k<CP_DEFAULT_KINDS;k++){
        if(!v->results[k])saved++;
        else if(v->results[k]==-EACCES || v->results[k]==-EPERM)denied++;
        else if(v->results[k]<0)failed++;
    }
    if(failed)return _("Some default programs could not be changed. Try again.");
    if(denied)return _("Only an administrator can change which program opens these files and links.");
    return saved ? _("Your default programs were saved.") : _("No changes to save.");
}
static void dp_poll(struct cp_app *a)
{
    if(!a->defaults_busy || !a->host.defaults_poll || a->host.defaults_poll(a->host.ctx,&a->defaults)<=0)return;
    int applying=a->defaults_busy==2;
    a->defaults_busy=0;a->defaults_loaded=1;
    for(unsigned k=0;k<CP_DEFAULT_KINDS;k++){
        if(a->defaults.count[k]>CP_DEFAULT_CHOICES)a->defaults.count[k]=0;
        a->defaults_selected[k]=a->defaults.current[k]<(int)a->defaults.count[k] ? a->defaults.current[k] : -1;
    }
    int ok=applying && !a->defaults.error;
    for(unsigned k=0;applying && k<CP_DEFAULT_KINDS;k++)if(a->defaults.results[k]<0)ok=0;
    if(applying && ok && a->defaults_close){a->defaults_close=0;a->quit=1;return;}
    a->defaults_close=0;
    if(a->page==CP_DEFAULT_PROGRAMS)build(a);
    if(applying)text(a,C_STATUS,dp_result_text(a));
    else if(a->defaults.error)text(a,C_STATUS,_("The current default programs could not be read completely."));
}
static void dp_build(struct cp_app *a)
{
    if(!a->defaults_loaded && !a->defaults_busy)dp_begin(a,NULL);
    add(a,DU_LABEL,DP_INTRO,24,44,508,36,_("Choose the programs CiukiOS uses to browse the Web, send e-mail and play music."));
    /* The combos start after the longest label (Italian "Programma di posta
     * elettronica:"), never under it. */
    int column=150;
    for(unsigned k=0;k<CP_DEFAULT_KINDS;k++){int w=du_label_width(_(dp_kind_labels[k]))+12;if(w>column)column=w;}
    if(column>260)column=260;
    for(unsigned k=0;k<CP_DEFAULT_KINDS;k++){
        int y=94+(int)k*44;
        struct du_widget *label=add(a,DU_LABEL,DP_LABEL0+(int)k,24,y+4,column,18,_(dp_kind_labels[k]));
        label->buddy=DP_CHOICE0+(int)k;
        unsigned count=a->defaults_loaded ? a->defaults.count[k] : 0;
        /* No present default (mail: no client chosen) or nothing to choose:
         * a first row says so, as Windows' "(None)" entries do. */
        unsigned offset=a->defaults_loaded && (!count || a->defaults.current[k]<0) ? 1 : 0;
        a->defaults_offset[k]=(int)offset;
        if(offset){
            snprintf(a->defaults_labels[k][0],sizeof(a->defaults_labels[k][0]),"%s",!count ?
                (k==CP_DEFAULT_MAIL ? _("(No e-mail program is registered)") : _("(No program of this kind is installed)")) : _("(None)"));
            a->defaults_items[k][0]=(struct du_item){.text={a->defaults_labels[k][0]}};
        }
        for(unsigned i=0;i<count;i++){
            const struct cp_default_choice *c=&a->defaults.choices[k][i];
            const char *name=c->builtin ? D_("desktop",c->label) : c->label;   /* catalogue names (l10n_shared.inc) */
            if(c->current_only)snprintf(a->defaults_labels[k][i+offset],sizeof(a->defaults_labels[k][0]),_("%s (current)"),name);
            else snprintf(a->defaults_labels[k][i+offset],sizeof(a->defaults_labels[k][0]),"%s",name);
            a->defaults_items[k][i+offset]=(struct du_item){.text={a->defaults_labels[k][i+offset]}};
        }
        struct du_widget *w=add(a,DU_COMBO,DP_CHOICE0+(int)k,30+column,y,532-30-column,24,"");
        int value=!a->defaults_loaded ? -1 : !count || a->defaults_selected[k]<0 ? (offset ? 0 : -1) : a->defaults_selected[k]+(int)offset;
        du_combo_set(w,a->defaults_items[k],count+offset,value);
        w->disabled=a->defaults_busy || !count;
    }
    add(a,DU_LABEL,DP_NOTE,24,232,508,36,_("Your choice also sets which program opens Web pages, links and music files."));
    int types_width=du_label_width(_("File &Types..."))+28;if(types_width<180)types_width=180;
    struct du_widget *types=add(a,DU_BUTTON,DP_FILE_TYPES,24,280,types_width,24,_("File &Types..."));
    types->disabled=!a->host.internet_programs;
    add(a,DU_LABEL,DP_STATE,24,318,508,18,a->defaults_busy==1 ? _("Reading the current default programs...") :
        a->defaults_busy==2 ? _("Saving your choices...") :
        a->defaults_loaded && a->defaults.error ? _("The current default programs could not be read completely.") : "");
    property_commands(a,DP_APPLY);
    dp_sync(a);
}
static int dp_event(struct cp_app *a,const struct du_event *e)
{
    if(a->page!=CP_DEFAULT_PROGRAMS)return 0;
    if(e->id>=DP_CHOICE0 && e->id<DP_CHOICE0+CP_DEFAULT_KINDS && e->type==DU_EV_SELECT){
        unsigned k=(unsigned)(e->id-DP_CHOICE0);
        int choice=e->index-a->defaults_offset[k];
        if(choice>=0 && (unsigned)choice<a->defaults.count[k])a->defaults_selected[k]=choice;
        else if(e->index>=0 && choice<0)a->defaults_selected[k]=-1;
        text(a,C_STATUS,dp_dirty(a) ? _("Changes are pending. Choose Apply to save.") : "");
        dp_sync(a);return 1;
    }
    if(e->id==DP_FILE_TYPES && e->type==DU_EV_ACTIVATE){
        text(a,C_STATUS,a->host.internet_programs && !a->host.internet_programs(a->host.ctx) ? _("File Types opened in Files.") : _("File Types could not be opened."));
        return 1;
    }
    if((e->id==DP_APPLY || e->id==CP_OK) && e->type==DU_EV_ACTIVATE){
        if(a->defaults_busy){text(a,C_STATUS,_("Please wait..."));return 1;}
        if(!dp_dirty(a)){if(e->id==CP_OK)a->quit=1;return 1;}
        a->defaults_close=e->id==CP_OK;
        int selected[CP_DEFAULT_KINDS];memcpy(selected,a->defaults_selected,sizeof(selected));
        dp_begin(a,selected);
        if(a->defaults_busy)build(a);
        else text(a,C_STATUS,_("Your choices could not be saved."));
        return 1;
    }
    return 0;
}
